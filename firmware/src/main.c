/*
 * MSX VDP capture cartridge (RP2350B, Waveshare Core2350B B1/B2).
 *
 * The MSX's own VDP (or an external V9968 / V9990 cartridge, chosen with
 * the DIP switch) is rebuilt from the I/O cycles on the cartridge slot, every
 * display line is rendered with the registers it had on screen, and the
 * pictures go to the SD card as PNG screenshots or AVI (RLE8) videos.
 *
 *   core1          : bus snooping, VDP state, scan timing (bus.c)
 *   core0 IRQ      : line snapshots -> render -> screenshot / video encoder,
 *                    audio samples DMA ring -> PSRAM FIFO (audio.c)
 *   core0 main loop: buttons, LEDs, SD card files, USB serial (storage.c)
 *   SRAM           : pool (below), encoder tables
 *   PSRAM          : audio FIFO, external chip's VRAM, screenshot buffer,
 *                    encoded frames waiting for the card
 *
 * SRAM pool, by the chip followed:
 *   MSX VDP : VRAM 128KB | previous video frame (512 x 212)
 *   V9968   : geo3d (50KB) | previous video frame       (VRAM in PSRAM)
 *   V9990   : previous video frame (512 x 240)          (VRAM in PSRAM)
 */
#include <assert.h>
#include <stdio.h>
#include "diag.h"
#include <string.h>
#include "pico/multicore.h"
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/irq.h"
#include "hardware/structs/qmi.h"
#include "hardware/structs/sio.h"
#include "hardware/vreg.h"
#include "audio.h"
#include "board_pins.h"
#include "bus.h"
#include "capture.h"
#include "config.h"
#include "psram.h"
#include "sd_spi.h"
#include "storage.h"
#include "ui.h"

/* 384MHz at 1.30V like msx_v9990 (same Core2350B): recording the picture needs
 * about twice the render time of the line interrupt that 240MHz gave. pll_sys
 * makes it directly (1536MHz / 4); pll_usb stays at 48MHz for USB. */
#define SYS_CLOCK_KHZ 384000u

#define POOL_PREV_MSX  V9968_VRAM_SIZE_V58
#define POOL_GEO_SIZE  ((sizeof(geo3d_t) + 63u) & ~63u)
#define POOL_SIZE      (V9968_VRAM_SIZE_V58 + VIDENC_MAX_W * CAPTURE_VIDEO_H)
static_assert(POOL_GEO_SIZE + VIDENC_MAX_W * CAPTURE_VIDEO_H <= POOL_SIZE, "pool: V9968");
static_assert(VIDENC_MAX_W * VIDENC_MAX_H <= POOL_SIZE, "pool: V9990");
/* The V9990 renderer's work buffers: in the pool behind the previous frame
 * (the V9990 does not use the rest of it) */
#define POOL_V9990_BUFS ((VIDENC_MAX_W * VIDENC_MAX_H + 63u) & ~63u)
static uint8_t pool[POOL_SIZE] __attribute__((aligned(64)));
static videnc_t enc;
static capture_t cap;
static uint32_t __not_in_flash_func(prof_now_us)(void) { return timer_hw->timerawl; }

/* Slow the flash down before raising clk_sys (must run from RAM). */
static void __not_in_flash_func(set_flash_divisor)(uint32_t clkdiv, uint32_t rxdelay) {
    uint32_t t = qmi_hw->m[0].timing;
    t &= ~(QMI_M0_TIMING_CLKDIV_BITS | QMI_M0_TIMING_RXDELAY_BITS);
    t |= clkdiv << QMI_M0_TIMING_CLKDIV_LSB | rxdelay << QMI_M0_TIMING_RXDELAY_LSB;
    qmi_hw->m[0].timing = t;
}

static void init_clocks(void) {
    vreg_set_voltage(VREG_VOLTAGE_1_30);
    sleep_ms(10);
    set_flash_divisor(5, 3);                     /* 76.8MHz flash at 384MHz */
    set_sys_clock_khz(SYS_CLOCK_KHZ, true);
}

/* Time spent in capture_line, per line (microseconds): lines of a recorded
 * or screenshot frame against the others (stat prints it) */
static struct { uint32_t n, sum, max; } line_cost[2];

/* core1 queued line snapshots: render them (capture.c) */
/* Time this interrupt may spend on one frame's lines. The loop below runs
 * as long as lines are queued, so a picture that costs more than a frame
 * period (a full-screen video in SCREEN 2 comes close) can leave the main loop (SD,
 * USB, LEDs) no time at all. Past the budget the rest
 * of the frame's lines are skipped: the encoder takes rows it was not given
 * as unchanged, so the bottom of that picture stays as it was. */
#define SHED_BUDGET_PERCENT 250u
/* A frame that costs more than its period is no reason to cut it short as
 * long as the queue is not backing up: the frames after it (a video of 24
 * fps changes the picture every 2.5th frame) are cheap and catch up. */
#define SHED_BACKLOG 128u
/* ... unless the writer falls behind (few free slots): the main loop that
 * writes them gets its time only between the lines. A picture that costs a
 * whole frame period (SCREEN 7 scrolling: 92 us a line) took all of it, and
 * 17% of the frames were lost for want of a slot. */
#define SHED_LOW_SLOTS 12u
#define SHED_BUDGET_LOW_PERCENT 250u
/* A frame cut short leaves the rest of its picture as the frame before had it
 * (a line across a scrolling picture). So it is the frame after a heavy one that
 * is skipped whole (it repeats the picture, like a frame without a slot), and
 * the cut above is left for a queue that really overflows. */
#define DROP_BUDGET_PERCENT 100u
#define DROP_BUDGET_LOW_PERCENT 75u
static bool drop_next;
static uint32_t last_reset[4];      /* diag.h: what the registers held after a watchdog restart */
static bool last_reset_valid;
static void print_last_reset(const char *what) {
    if ((last_reset[0] & 0xFFFFu) == DIAG_FAULT)
        printf("%s: HARD FAULT at PC %08lX, LR %08lX\n", what, (unsigned long)last_reset[1],
               (unsigned long)last_reset[2]);
    else
        printf("%s by the watchdog: stuck at step %lu (arg %lu), line interrupt %ld ms after the last feed\n",
               what, (unsigned long)(last_reset[0] & 0xFFFFu), (unsigned long)last_reset[1],
               (long)(int32_t)(last_reset[2] - last_reset[3]) / 1000);
}
/* Lines that took more than SLOW_LINE_US in capture_line: how many (a frame's
 * first line, its last, any other), and the last few with the time in each
 * stage (apply, render, encode, frame end) */
#define SLOW_LINE_US 400u
static struct { uint16_t line, height; uint32_t dt, st[4]; } slow_ev[8];
static volatile uint32_t slow_n, slow_cat[3], slow_us[3];
/* Per recorded frame: the time its lines took in capture_line (1 ms bins, the
 * last one is 19 ms and more), and for frames that were cut short and those
 * that were not: how many, and the time in render and in encode */
static volatile uint32_t busy_hist[20];
static volatile struct { uint32_t n, render, encode, lines; } frame_cls[2];
static uint32_t frame_st0[4], frame_lines;
static uint32_t frame_busy_us;
static bool shedding;
static volatile uint32_t frames_shed, lines_shed;

static void __not_in_flash_func(line_irq)(void) {
    while (sio_hw->fifo_st & SIO_FIFO_ST_VLD_BITS) (void)sio_hw->fifo_rd;
    multicore_fifo_clear_irq();
    audio_poll();                       /* before the frames read the count */
    line_queue_t *q = &line_queue;
    while (q->tail != q->head) {
        /* a recording's lines keep this loop busy for far longer than the
         * ADC's DMA ring holds (1024 samples, 22 ms): empty it on the way,
         * before each line (a frame start reads the count) */
        audio_poll();
        diag_irq();
        const snoop_line_t *l = &q->q[q->tail & (LINE_QUEUE_SIZE - 1u)];
        if (l->line == 0) {
            frame_busy_us = 0;
            shedding = false;
            cap.drop_frame = drop_next;
            drop_next = false;
            for (unsigned s = 0; s < 4; s++) frame_st0[s] = cap.prof_us[s];
            frame_lines = 0;
        }
        if (shedding && l->line != 0 && l->line < l->height && cap.shot != SHOT_CAPTURING) {
            lines_shed++;               /* not drawn, not encoded */
            __dmb();
            q->tail++;
            continue;
        }
        unsigned enc_frame = cap.slot != NULL || cap.shot == SHOT_CAPTURING;
        uint32_t st0[4] = { cap.prof_us[0], cap.prof_us[1], cap.prof_us[2], cap.prof_us[3] };
        uint32_t t0 = time_us_32();
        capture_line(&cap, l);
        uint32_t dt = time_us_32() - t0;
        if (dt > SLOW_LINE_US && enc_frame) {
            unsigned k = l->line == 0 ? 0 : (l->line + 1u >= l->height ? 1 : 2);
            slow_cat[k]++;
            slow_us[k] += dt;
            unsigned i = slow_n++ & 7u;
            slow_ev[i].line = (uint16_t)l->line;
            slow_ev[i].height = (uint16_t)l->height;
            slow_ev[i].dt = dt;
            for (unsigned s = 0; s < 4; s++) slow_ev[i].st[s] = cap.prof_us[s] - st0[s];
        }
        frame_busy_us += dt;
        if (!shedding && cap.slot && cap.shot != SHOT_CAPTURING &&
            (frame_busy_us > (snoop_pal_timing(&snoop) ? 19950u : 16683u) *
                             (storage_slots_free() < SHED_LOW_SLOTS ? SHED_BUDGET_LOW_PERCENT : SHED_BUDGET_PERCENT) / 100u ||
             q->head - q->tail > SHED_BACKLOG)) {
            shedding = true;
            frames_shed++;
        }
        if (enc_frame && l->line < l->height) frame_lines++;
        if (enc_frame && l->line == l->height) {
            unsigned b = frame_busy_us / 1000u;
            busy_hist[b > 19 ? 19 : b]++;
            unsigned k = shedding;
            drop_next = shedding || frame_busy_us > (snoop_pal_timing(&snoop) ? 19950u : 16683u) *
                        (storage_slots_free() < SHED_LOW_SLOTS ? DROP_BUDGET_LOW_PERCENT : DROP_BUDGET_PERCENT) / 100u;
            frame_cls[k].n++;
            frame_cls[k].render += cap.prof_us[1] - frame_st0[1];
            frame_cls[k].encode += cap.prof_us[2] - frame_st0[2];
            frame_cls[k].lines += frame_lines;
        }
        line_cost[enc_frame].n++;
        line_cost[enc_frame].sum += dt;
        if (dt > line_cost[enc_frame].max) line_cost[enc_frame].max = dt;
        __dmb();
        q->tail++;
    }
}

static uint32_t __not_in_flash_func(audio_now)(void *ctx) {
    (void)ctx;
    return audio_count();
}

static uint8_t followed_port;       /* base port of the chip followed */
static int followed_ctrl;

/* The V9968 at the MSX VDP's ports (98h, DIP 3) is the MSX's own VDP: it
 * gets the MSX LED and name. The V9968 core follows it, but the cartridge's
 * silkscreen says 98h. */
static bool is_msx_vdp(void) {
    return snoop.chip == SNOOP_CHIP_MSX ||
           (snoop.chip == SNOOP_CHIP_V9968 && (followed_port & 0xF8) == (config.vdp_port & 0xF8));
}

/* The chip the DIP switch asks for (ui.h), and its base port. */
static snoop_chip_t wanted_chip(uint8_t *port) {
    unsigned d = ui_dip();
    /* 1. the DIP switches. 2. all off: chip= of CAPTURE.INI, the number of
     * the switch (1 the V9968 at 88h, 2 the V9990, 3 the V9968 at 98h;
     * anything else or no line: 3).
     * Until the INI was read (a card that is being mounted) the MSX VDP
     * stays, so the chip is not switched twice while the BIOS boots. */
    bool ini_known = storage_mounted() || !sd_present() || storage_error();
    if (!d && ini_known)
        d = config.chip == 2 ? DIP_V9990 : config.chip == 1 ? DIP_V9968 : DIP_98H;
    if (d & DIP_V9990) {
        *port = snoop_default_port(SNOOP_CHIP_V9990);
        return SNOOP_CHIP_V9990;
    }
    if (d & DIP_98H) {
        *port = config.vdp_port;
        return SNOOP_CHIP_V9968;
    }
    if (d & DIP_V9968) {
        *port = snoop_default_port(SNOOP_CHIP_V9968);
        return SNOOP_CHIP_V9968;
    }
    *port = config.vdp_port;
    return SNOOP_CHIP_MSX;
}

/* Follows the chip of the DIP switch. The setting at power-on applies
 * right away; a change later waits until nothing is being saved. An
 * external chip's state starts when this runs (the BIOS does not touch
 * it, software that uses it loads later). A V9968 at the MSX VDP's own
 * ports (MSX2++ built-in, or the cartridge set to 98h) is the MSX's VDP:
 * it takes over the state. */
static void halt(const char *why);

static void select_chip(snoop_chip_t chip, uint8_t port) {
    uint8_t *vram = storage_layout(chip), *prev;
    geo3d_t *geo = NULL;
    switch (chip) {
    case SNOOP_CHIP_V9990:
        prev = pool;
        if (POOL_V9990_BUFS + v9990_render_buffers_size > POOL_SIZE) halt("pool: V9990 render buffers");
        v9990_render_set_buffers(pool + POOL_V9990_BUFS);
        break;
    case SNOOP_CHIP_V9968:
        geo = (geo3d_t *)pool;
        prev = pool + POOL_GEO_SIZE;
        break;
    default:
        vram = pool;
        prev = pool + POOL_PREV_MSX;
        break;
    }
    bool keep = chip == SNOOP_CHIP_V9968 && snoop.chip == SNOOP_CHIP_MSX &&
                (port & 0xF8) == (config.vdp_port & 0xF8);
    irq_set_enabled(SIO_IRQ_FIFO, false);
    bus_set_chip(chip, port, vram, geo, keep);
    capture_set_chip(&cap, &snoop, vram, prev);
    line_queue.tail = line_queue.head;              /* lines of the old chip */
    irq_set_enabled(SIO_IRQ_FIFO, true);
    followed_port = port;
    printf("following the %s at %02Xh%s\n", snoop_chip_name(chip), port, keep ? " (state kept)" : "");
}

static void halt(const char *why) {
    printf("halted: %s\n", why);
    ui_set_status(STAT_ERROR);
    for (;;) ui_poll();
}

static void usb_commands(void) {
    static char line[16];
    static unsigned n;
    int c = getchar_timeout_us(0);
    if (c < 0) return;
    if (c != '\r' && c != '\n') {
        if (n < sizeof(line) - 1) line[n++] = (char)c;
        return;
    }
    line[n] = 0;
    n = 0;
    if (!strcmp(line, "shot")) {
        storage_screenshot();
    } else if (!strcmp(line, "rec")) {
        storage_toggle_recording();
    } else if (!strcmp(line, "bench")) {
        storage_bench();
    } else if (!strcmp(line, "stat")) {
        storage_print_status();
        printf("%s at %02Xh: %lu events, frame %lu, resyncs %lu, /INT ignored %lu, acks %lu, %s, ring peak %lu, "
               "lines dropped %lu, missed %lu, %s\n",
               is_msx_vdp() ? "MSX VDP" : snoop_chip_name(snoop.chip), followed_port,
               (unsigned long)snoop.events, (unsigned long)snoop.frame, (unsigned long)snoop.resyncs,
               (unsigned long)snoop.int_ignored, (unsigned long)snoop.acks,
               bus_clock_from_slot() ? "CLOCK pin" : "timer (no CLOCK)", (unsigned long)bus_ring_peak(),
               (unsigned long)line_queue.dropped, (unsigned long)cap.lines_missed,
               snoop_pal_timing(&snoop) ? "50Hz" : "60Hz");
        printf("ack period (clk/16; 313 lines 4460, 262 lines 3733):");
        for (unsigned k = 0; k < 8; k++) printf(" %u", snoop.ack_period[k]);
        printf("\n");
        printf("resync distance (lines ahead(+)/behind(-)): sum %ld, last %d %d %d %d %d %d %d %d\n",
               (long)snoop.resync_dist_sum, snoop.resync_dist[0], snoop.resync_dist[1], snoop.resync_dist[2],
               snoop.resync_dist[3], snoop.resync_dist[4], snoop.resync_dist[5], snoop.resync_dist[6],
               snoop.resync_dist[7]);
        for (int k = 1; k >= 0; k--)
            if (line_cost[k].n)
                printf("line cost (%s): %lu lines, avg %lu.%lu us, max %lu us (a line lasts 63 us)\n",
                       k ? "recorded/shot frames" : "other frames", (unsigned long)line_cost[k].n,
                       (unsigned long)(line_cost[k].sum / line_cost[k].n),
                       (unsigned long)(line_cost[k].sum * 10u / line_cost[k].n % 10u),
                       (unsigned long)line_cost[k].max);
        if (last_reset_valid) print_last_reset("last restart");
        printf("overload: %lu frames cut short (%lu lines skipped to leave the main loop time)\n",
               (unsigned long)frames_shed, (unsigned long)lines_shed);
        printf("encode split, us per frame: colour map %lu, row coding %lu, copy to slot %lu\n",
               (unsigned long)(cap.frames ? enc.prof_us[0] / cap.frames : 0),
               (unsigned long)(cap.frames ? enc.prof_us[1] / cap.frames : 0),
               (unsigned long)(cap.frames ? enc.prof_us[2] / cap.frames : 0));
        printf("us per frame (avg): apply %lu, render %lu, encode %lu, frame end %lu (profiled lines of %lu frames)\n",
               (unsigned long)(cap.frames ? cap.prof_us[0] / cap.frames : 0),
               (unsigned long)(cap.frames ? cap.prof_us[1] / cap.frames : 0),
               (unsigned long)(cap.frames ? cap.prof_us[2] / cap.frames : 0),
               (unsigned long)(cap.frames ? cap.prof_us[3] / cap.frames : 0), (unsigned long)cap.frames);
        printf("time per recorded frame in capture_line (ms: frames):");
        for (unsigned b = 0; b < 20; b++) if (busy_hist[b]) printf(" %u:%lu", b, (unsigned long)busy_hist[b]);
        printf("\n");
        for (unsigned k = 0; k < 2; k++)
            if (frame_cls[k].n)
                printf("  %s: %lu frames, avg render %lu us, encode %lu us, %lu lines drawn\n",
                       k ? "cut short" : "complete ", (unsigned long)frame_cls[k].n,
                       (unsigned long)(frame_cls[k].render / frame_cls[k].n),
                       (unsigned long)(frame_cls[k].encode / frame_cls[k].n),
                       (unsigned long)(frame_cls[k].lines / frame_cls[k].n));
        printf("slow lines (> %u us in a recorded frame): %lu; first line %lu (%lu us), last line %lu (%lu us), others %lu (%lu us)\n",
               SLOW_LINE_US, (unsigned long)slow_n, (unsigned long)slow_cat[0], (unsigned long)slow_us[0],
               (unsigned long)slow_cat[1], (unsigned long)slow_us[1], (unsigned long)slow_cat[2],
               (unsigned long)slow_us[2]);
        for (unsigned k = 0; k < 8 && k < slow_n; k++) {
            unsigned i = (slow_n - 1u - k) & 7u;
            printf("  line %u/%u: %lu us = apply %lu, render %lu, encode %lu, frame end %lu\n", slow_ev[i].line,
                   slow_ev[i].height, (unsigned long)slow_ev[i].dt, (unsigned long)slow_ev[i].st[0],
                   (unsigned long)slow_ev[i].st[1], (unsigned long)slow_ev[i].st[2], (unsigned long)slow_ev[i].st[3]);
        }
        printf("render split, us per frame: background %lu, sprites %lu, composition %lu\n",
               (unsigned long)(cap.frames ? v9968_prof_us[0] / cap.frames : 0),
               (unsigned long)(cap.frames ? v9968_prof_us[1] / cap.frames : 0),
               (unsigned long)(cap.frames ? v9968_prof_us[2] / cap.frames : 0));
        {
            uint32_t cw, cs, cm;
            bus_cmd_wait_stats(&cw, &cs, &cm);
            printf("command engine waits: %lu (total %lu us, longest %lu us); encoded %lu frames, "
                   "avg %lu bytes, largest %lu bytes\n", (unsigned long)cw, (unsigned long)cs,
                   (unsigned long)cm, (unsigned long)cap.frames,
                   (unsigned long)(cap.frames ? cap.enc_bytes / cap.frames : 0), (unsigned long)cap.enc_max);
        }
        printf("audio: %s, %lu samples received\n", audio_active() ? "ADC running" : "no ADC signal",
               (unsigned long)audio_count());
        const uint8_t *r = snoop.chip == SNOOP_CHIP_V9990 ? snoop.gfx.regs : snoop.vdp.regs;
        printf("R#0-R#27:");
        for (int i = 0; i < 28; i++) printf(" %02X", r[i]);
        printf("\n");
    } else if (line[0]) {
        printf("commands: shot, rec, stat, bench\n");
    }
}

int main(void) {
    init_clocks();
    ui_init();

    /* the bus first: the MSX BIOS starts talking to the VDP right away */
    config_defaults(&config);
    capture_init(&cap, pool, NULL, &enc, pool + POOL_PREV_MSX);
    cap.now_us = prof_now_us;
    v9968_prof_now = prof_now_us;
    enc.now_us = prof_now_us;
    bus_config_t bc = { config.vdp_port, config.ctrl_port, SNOOP_VDP_AUTO, SNOOP_PAL_AUTO };
    bus_init(&bc, pool);
    followed_port = config.vdp_port;
    followed_ctrl = config.ctrl_port;
    multicore_launch_core1(bus_core1_main);

    irq_set_exclusive_handler(SIO_IRQ_FIFO, line_irq);
    irq_set_priority(SIO_IRQ_FIFO, PICO_HIGHEST_IRQ_PRIORITY);
    multicore_fifo_clear_irq();
    irq_set_enabled(SIO_IRQ_FIFO, true);

    stdio_init_all();
    size_t psram_size = psram_init();
    psram_stream_init();
    v9968_row_read = psram_stream_read;
    printf("MSX VDP capture: clk_sys %lu Hz, PSRAM %u KB\n",
           (unsigned long)clock_get_hz(clk_sys), (unsigned)(psram_size / 1024));
    if (psram_size < 2u * 1024u * 1024u) halt("PSRAM not found (Core2350B B1 or B2 needed)");
    uint32_t audio_entries;
    uint32_t *audio_fifo_mem = storage_init(&cap, PSRAM_BASE, psram_size, &audio_entries);
    audio_init(audio_fifo_mem, audio_entries);
    cap.audio_now = audio_now;

    if (watchdog_caused_reboot() && (watchdog_hw->scratch[0] & 0xFFFF0000u) == DIAG_MAGIC) {
        for (int i = 0; i < 4; i++) last_reset[i] = watchdog_hw->scratch[i];
        last_reset_valid = true;
        watchdog_hw->scratch[0] = 0;
        print_last_reset("RESTARTED");
    }
    watchdog_enable(DIAG_TIMEOUT_MS, true);

    for (;;) {
        diag_feed();
        diag_at(DIAG_UI, 0);
        unsigned b = ui_poll();
        if (b & BTN_SHOT) storage_screenshot();
        if (b & BTN_REC) storage_toggle_recording();
        switch (bus_take_ctrl_command()) {
        case 1: storage_screenshot(); break;
        case 2: storage_toggle_recording(); break;
        default: break;
        }
        diag_at(DIAG_STORAGE, 0);
        storage_poll();
        uint8_t port;
        snoop_chip_t chip = wanted_chip(&port);
        if (chip != snoop.chip || (chip != SNOOP_CHIP_MSX && port != followed_port)) {
            if (storage_idle()) select_chip(chip, port);
        } else if (port != followed_port || config.ctrl_port != followed_ctrl) {
            bus_set_ports(port, config.ctrl_port);      /* CAPTURE.INI read: state kept */
            followed_port = port;
            followed_ctrl = config.ctrl_port;
        }
        diag_at(DIAG_USB, 0);
        usb_commands();

        if (!sd_present()) ui_set_status(STAT_NO_CARD);
        else if (storage_error()) ui_set_status(STAT_ERROR);
        else if (!storage_mounted()) ui_set_status(STAT_BOOT);
        else if (bus_in_reset()) ui_set_status(STAT_MSX_OFF);
        else ui_set_status(STAT_READY);
        ui_set_rec(storage_recording(), storage_dropping());
        ui_set_chip(is_msx_vdp() ? SNOOP_CHIP_MSX : snoop.chip);
    }
}

/* A fault restarts the board through the watchdog, with the faulting PC kept
 * for `stat` (diag.h) */
void __not_in_flash_func(hardfault_c)(uint32_t *sp) {
    watchdog_hw->scratch[0] = DIAG_MAGIC | DIAG_FAULT;
    watchdog_hw->scratch[1] = sp[6];                /* PC */
    watchdog_hw->scratch[2] = sp[5];                /* LR */
    watchdog_hw->scratch[3] = sp[5];
    watchdog_reboot(0, 0, 0);
    for (;;) {}
}

void __attribute__((naked)) __not_in_flash_func(isr_hardfault)(void) {
    __asm volatile("tst lr, #4\n ite eq\n mrseq r0, msp\n mrsne r0, psp\n b hardfault_c\n");
}
