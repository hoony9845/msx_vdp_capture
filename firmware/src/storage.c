/*
 * SD card side of the capture cartridge (see storage.h).
 *
 * Slots: the capture pipeline (core0 interrupt) takes free slots, encodes a
 * frame into one and queues it as ready; this file (core0 main loop) writes
 * ready slots into the AVI and frees them. Both queues are single-producer
 * single-consumer rings between the interrupt and the main loop.
 *
 * File rotation: an AVI is closed at ~1GB. The next file has to start with
 * a key frame, so the writer asks for one and keeps appending to the old
 * file until it arrives.
 *
 * PSRAM: audio FIFO | external chip's VRAM (V9968 256KB, V9990 512KB) |
 * screenshot buffer | frame slots. Everything after the FIFO is laid out
 * again when the followed chip changes (storage_layout).
 *
 * Audio: every slot carries the audio sample count at the start of its
 * frame. Before a frame goes into the file, the audio up to that point is
 * written from the PSRAM FIFO (audio.c), so the two streams start and end
 * together and the file is interleaved frame by frame. The ADC runs on the
 * RP2350's crystal, the frames on the MSX's: at the end the sample rate is
 * measured against the frame rate and written into the header.
 */
#include <stdio.h>
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/sync.h"
#include "ff.h"
#include "audio.h"
#include "avi.h"
#include "bus.h"
#include "config.h"
#include "diag.h"
#include "png.h"
#include "sd_spi.h"
#include "storage.h"
#include "ui.h"

#define MAX_SLOTS    64u                 /* power of two */
#define WRITE_BUF    32768u

static capture_t *cap;
static uint16_t *shot_buf;
static uint8_t *psram_base;
static size_t psram_size, psram_fixed;     /* bytes used by the audio FIFO */

/* ---- slot queues ------------------------------------------------------ */

static capture_slot_t *slots[MAX_SLOTS];
static unsigned nslots;
static capture_slot_t *free_q[MAX_SLOTS], *ready_q[MAX_SLOTS];
static volatile uint32_t free_head, free_tail, ready_head, ready_tail;

static capture_slot_t *__not_in_flash_func(slot_get)(void *ctx) {
    (void)ctx;
    if (free_tail == free_head) return NULL;
    capture_slot_t *s = free_q[free_tail % MAX_SLOTS];
    free_tail++;
    return s;
}

static void __not_in_flash_func(slot_put)(void *ctx, capture_slot_t *s) {
    (void)ctx;
    ready_q[ready_head % MAX_SLOTS] = s;
    __compiler_memory_barrier();
    ready_head++;
}

unsigned __not_in_flash_func(storage_slots_free)(void) { return (unsigned)(free_head - free_tail); }

static void slot_free(capture_slot_t *s) {
    free_q[free_head % MAX_SLOTS] = s;
    __compiler_memory_barrier();
    free_head++;
}

/* ---- buffered files ----------------------------------------------------- */

typedef struct {
    FIL f;
    uint8_t *buf;
    uint32_t n, cap;
} bfile_t;

static uint8_t write_buf[WRITE_BUF] __attribute__((aligned(4)));
static bool avi_expanded;                       /* the AVI's clusters were reserved (f_expand) */

static int bf_flush(bfile_t *b) {
    if (!b->n) return 0;
    UINT bw;
    FRESULT r = f_write(&b->f, b->buf, b->n, &bw);
    int err = (r != FR_OK || bw != b->n) ? -1 : 0;
    if (err) printf("write error: FRESULT %d, %u of %u bytes\n", (int)r, (unsigned)bw, (unsigned)b->n);
    b->n = 0;
    return err;
}

static int bf_write(void *h, const void *data, uint32_t len) {
    bfile_t *b = h;
    const uint8_t *p = data;
    if (!b->cap) {
        UINT bw;
        FRESULT r = f_write(&b->f, p, len, &bw);
        if (r != FR_OK || bw != len) printf("write error (unbuffered): FRESULT %d, %u of %u bytes\n", (int)r, (unsigned)bw, (unsigned)len);
        return (r == FR_OK && bw == len) ? 0 : -1;
    }
    while (len) {
        uint32_t n = b->cap - b->n < len ? b->cap - b->n : len;
        memcpy(b->buf + b->n, p, n);    /* from PSRAM too: the DMA reads SRAM */
        b->n += n;
        p += n;
        len -= n;
        if (b->n == b->cap && bf_flush(b)) return -1;
    }
    return 0;
}

static int bf_read(void *h, void *data, uint32_t len) {
    bfile_t *b = h;
    if (bf_flush(b)) return -1;
    UINT br;
    return (f_read(&b->f, data, len, &br) == FR_OK && br == len) ? 0 : -1;
}

static int bf_seek(void *h, uint32_t pos) {
    bfile_t *b = h;
    if (bf_flush(b)) return -1;
    return f_lseek(&b->f, pos) == FR_OK ? 0 : -1;
}

/* ---- state -------------------------------------------------------------- */

static FATFS fs;
static bool mounted, card_error;
static unsigned next_shot = 1, next_vid = 1;

typedef enum { R_IDLE, R_RUNNING, R_STOPPING } rec_state_t;
static rec_state_t rec_state;
static bfile_t avi_file, idx_file;
static avi_t avi;
static char avi_name[32], idx_name[32];
static unsigned rec_w, rec_h, rec_vdiv;
static bool rotate_pending;
static uint32_t lost_mark, lost_mark_ms;
static bool dropping;
static bool rec_audio, audio_started;
static unsigned rec_channels;
static uint32_t audio_rd;                 /* next audio sample to write */
static uint32_t audio_lost;
static int16_t audio_buf[2 * 1024];

bool storage_mounted(void) { return mounted; }
bool storage_error(void) { return card_error; }
bool storage_recording(void) { return rec_state != R_IDLE; }
bool storage_dropping(void) { return dropping; }

static unsigned highest(const char *pattern, unsigned digits_at) {
    DIR d;
    FILINFO fi;
    unsigned best = 0;
    FRESULT r = f_findfirst(&d, &fi, CAPTURE_DIR, pattern);
    while (r == FR_OK && fi.fname[0]) {
        unsigned n = 0;
        for (const char *p = fi.fname + digits_at; *p >= '0' && *p <= '9'; p++) n = n * 10 + (unsigned)(*p - '0');
        if (n > best) best = n;
        r = f_findnext(&d, &fi);
    }
    f_closedir(&d);
    return best;
}

/* The first f_expand after a mount looks for free clusters from the start of
 * the FAT: 5.5 s on a 32GB card with some GB of files in front of the free
 * space, in the middle of the first press of REC (the next ones took 59 ms:
 * FatFs keeps where it stopped). Do that search now, once, with a small
 * file, while nobody is waiting. */
static FIL warm_file;
static void warm_up_allocation(void) {
    uint32_t t0 = to_ms_since_boot(get_absolute_time());
    if (f_open(&warm_file, CAPTURE_DIR "/~WARM.TMP", FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
        f_expand(&warm_file, 1u << 20, 1);
        f_close(&warm_file);
        f_unlink(CAPTURE_DIR "/~WARM.TMP");
    }
    printf("free space searched in %lu ms\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) - t0));
}

static void try_mount(void) {
    if (sd_init() != 0 || f_mount(&fs, "", 1) != FR_OK) {
        card_error = sd_present();
        return;
    }
    f_mkdir(CAPTURE_DIR);
    config_load(CAPTURE_DIR "/CAPTURE.INI");
    snoop.vdp_type = (snoop_vdp_t)config.vdp_type;
    snoop.palette_mode = (snoop_palette_t)config.palette;
    /* ports (chip=, chip_port=, ctrl_port=): main.c applies them */
    next_shot = highest("SHOT*.PNG", 4) + 1;
    next_vid = highest("VID*.AVI", 3) + 1;
    mounted = true;
    card_error = false;
    printf("SD card: %lu MB, next SHOT%04u / VID%04u\n",
           (unsigned long)(sd_sectors() / 2048u), next_shot, next_vid);
    warm_up_allocation();
}

static void unmount(void) {
    f_mount(NULL, "", 0);
    mounted = false;
}

uint8_t *storage_layout(snoop_chip_t chip) {
    size_t used = psram_fixed;
    uint8_t *vram = NULL;
    if (chip != SNOOP_CHIP_MSX) {
        vram = psram_base + used;
        used += chip == SNOOP_CHIP_V9990 ? V9990_VRAM_SIZE : V9968_VRAM_SIZE;
    }
    shot_buf = (uint16_t *)(psram_base + used);
    used += 2u * (chip == SNOOP_CHIP_V9990 ? CAPTURE_SHOT_DOTS_V9990 : CAPTURE_SHOT_W * CAPTURE_SHOT_H);
    uint32_t slot_cap = VIDENC_FRAME_MAX(VIDENC_MAX_W, chip == SNOOP_CHIP_V9990 ? VIDENC_MAX_H : CAPTURE_VIDEO_H);
    size_t slot_size = (sizeof(capture_slot_t) + slot_cap + 31u) & ~31u;
    nslots = 0;
    while (nslots < MAX_SLOTS && used + slot_size <= psram_size) {
        slots[nslots++] = (capture_slot_t *)(psram_base + used);
        used += slot_size;
    }
    free_head = free_tail = ready_head = ready_tail = 0;
    for (unsigned i = 0; i < nslots; i++) slot_free(slots[i]);
    cap->shot_buf = shot_buf;
    cap->slot_cap = slot_cap;
    printf("PSRAM (%s): %sscreenshot buffer, %u frame slots of %u KB\n", snoop_chip_name(chip),
           vram ? "VRAM, " : "", nslots, (unsigned)(slot_size / 1024));
    return vram;
}

bool storage_idle(void) {
    return rec_state == R_IDLE && (cap->rec == REC_OFF || cap->rec == REC_STOPPED) && !cap->slot &&
           cap->shot == SHOT_IDLE;
}

uint32_t *storage_init(capture_t *c, uint8_t *psram, size_t size, uint32_t *audio_entries) {
    cap = c;
    psram_base = psram;
    psram_size = size;
    /* audio FIFO: 5.6s on an 8MB PSRAM, 1.4s on 2MB */
    uint32_t entries = size >= 8u * 1024u * 1024u ? 262144u : 65536u;
    uint32_t *fifo = (uint32_t *)psram;
    psram_fixed = entries * 4u;
    *audio_entries = entries;
    c->slot_get = slot_get;
    c->slot_put = slot_put;
    printf("PSRAM: audio FIFO %u KB\n", (unsigned)(entries / 256u));
    storage_layout(SNOOP_CHIP_MSX);
    sd_set_activity_cb(ui_sd_activity);
    sd_pins_init();
    return fifo;
}

/* ---- screenshots -------------------------------------------------------- */

typedef struct { unsigned w, h, ysh, xsh; } shot_fmt_t;

static void shot_row(void *ctx, unsigned y, uint8_t *rgb) {
    const shot_fmt_t *f = ctx;
    unsigned step;
    static uint16_t tmp[CAPTURE_SHOT_W];
    const uint16_t *row = capture_shot_row(cap, y >> f->ysh, &step, tmp);
    for (unsigned x = 0; x < f->w; x++) {
        uint32_t c = videnc_c15_to_rgb(row[(x >> f->xsh) * step]);
        rgb[3 * x] = (uint8_t)(c >> 16);
        rgb[3 * x + 1] = (uint8_t)(c >> 8);
        rgb[3 * x + 2] = (uint8_t)c;
    }
}

void storage_screenshot(void) {
    if (!mounted) return;
    capture_shot_request(cap);
}

static void save_screenshot(void) {
    shot_fmt_t f;
    unsigned w = capture_shot_width(cap), h = cap->shot_h;
    /* double: 256-dot pictures twice as wide, up to 240 lines twice as high
     * (interlaced pictures already have 424 lines): about 4:3 */
    f.xsh = config.shot_double && w <= 256 ? 1 : 0;
    f.ysh = config.shot_double && h <= 240 ? 1 : 0;
    f.w = w << f.xsh;
    f.h = h << f.ysh;
    char name[40];
    snprintf(name, sizeof(name), CAPTURE_DIR "/SHOT%04u.PNG", next_shot);
    bfile_t b = { .buf = write_buf, .cap = WRITE_BUF };
    bool busy = rec_state != R_IDLE;        /* the recorder owns write_buf */
    if (busy) b.cap = 0;
    if (f_open(&b.f, name, FA_WRITE | FA_CREATE_ALWAYS) == FR_OK) {
        int err = png_write(bf_write, &b, f.w, f.h, shot_row, &f);
        if (!err) err = bf_flush(&b);
        if (f_close(&b.f) != FR_OK) err = -1;
        if (!err) {
            printf("saved %s (%ux%u)\n", name, f.w, f.h);
            next_shot++;
            ui_flash_shot();
        } else {
            card_error = true;
        }
    } else {
        card_error = true;
    }
    cap->shot = SHOT_IDLE;
}

/* ---- recording ---------------------------------------------------------- */

static bool open_avi(void) {
    snprintf(avi_name, sizeof(avi_name), CAPTURE_DIR "/VID%04u.AVI", next_vid);
    snprintf(idx_name, sizeof(idx_name), CAPTURE_DIR "/~VID%04u.IDX", next_vid);
    avi_file = (bfile_t){ .buf = write_buf, .cap = WRITE_BUF };
    idx_file = (bfile_t){ .buf = NULL, .cap = 0 };
    uint32_t t0 = to_ms_since_boot(get_absolute_time());
    if (f_open(&avi_file.f, avi_name, FA_WRITE | FA_READ | FA_CREATE_ALWAYS) != FR_OK) return false;
    uint32_t t1 = to_ms_since_boot(get_absolute_time());
    /* One contiguous run of clusters, reserved up front: the stream then goes
     * out in big sequential writes, without cluster allocation and FAT updates
     * in between (a card stalls on those). close_avi() cuts it to length.
     * Only the start of the file: reserving all of it (1GB) took 8.6 s on a
     * 32GB card, and the REC button did nothing for that long. Past the
     * reserved part the file grows as usual. */
    avi_expanded = false;
    static const uint32_t expand_mb[] = { 64u, 16u };
    for (unsigned i = 0; i < sizeof(expand_mb) / sizeof(expand_mb[0]) && !avi_expanded; i++)
        avi_expanded = f_expand(&avi_file.f, (FSIZE_t)expand_mb[i] << 20, 1) == FR_OK;
    if (!avi_expanded) printf("no contiguous space to reserve: the file grows as it is written\n");
    uint32_t t2 = to_ms_since_boot(get_absolute_time());
    if (f_open(&idx_file.f, idx_name, FA_WRITE | FA_READ | FA_CREATE_ALWAYS) != FR_OK) {
        f_close(&avi_file.f);
        return false;
    }
    next_vid++;
    bool pal = snoop_pal_timing(&snoop);
    /* 21477270 / 1368 / lines per frame = 59.92 (NTSC) / 50.16 (PAL) fps */
    uint32_t scale = snoop_frame_master_clocks(&snoop) * config.fps_div;
    avi_io_t io = { &avi_file, bf_write, bf_read, bf_seek };
    avi_io_t ix = { &idx_file, bf_write, bf_read, bf_seek };
    avi_begin(&avi, io, ix, rec_w, rec_h, 21477270u, scale,
              rec_audio ? AUDIO_RATE : 0, rec_channels);
    uint32_t t3 = to_ms_since_boot(get_absolute_time());
    printf("opened in %lu ms: file %lu, reserve %lu, index file %lu\n", (unsigned long)(t3 - t0),
           (unsigned long)(t1 - t0), (unsigned long)(t2 - t1), (unsigned long)(t3 - t2));
    printf("recording %s (%s, %ux%u, %s, audio %s)\n", avi_name, snoop_chip_name(snoop.chip), rec_w, rec_h,
           pal ? "50Hz" : "60Hz", !rec_audio ? "off" : rec_channels == 1 ? "mono" : "stereo");
    return avi.error == 0;
}

/* Audio samples up to the absolute count `upto` into the file. Samples the
 * FIFO has already lost (the card stalled for seconds) become silence, so
 * the sound stays in sync. */
static void write_audio_upto(uint32_t upto) {
    if (!rec_audio || !audio_started) return;
    while ((int32_t)(upto - audio_rd) > 0 && !avi.error) {
        uint32_t n = upto - audio_rd;
        if (n > 1024u) n = 1024u;
        bool lost = audio_count() - audio_rd > audio_fifo_entries() - 2048u;
        for (uint32_t i = 0; i < n; i++) {
            uint32_t v = lost ? 0 : audio_fifo[(audio_rd + i) & audio_fifo_mask];
            if (rec_channels == 1) {
                audio_buf[i] = (int16_t)(uint16_t)v;                /* left (tip) only */
            } else {
                audio_buf[2 * i] = (int16_t)(uint16_t)v;
                audio_buf[2 * i + 1] = (int16_t)(uint16_t)(v >> 16);
            }
        }
        if (lost) audio_lost += n;
        avi_audio(&avi, audio_buf, n);
        audio_rd += n;
    }
}

static bool close_avi(void) {
    /* the ADC's real rate, measured against the MSX's frame rate */
    if (avi.audio_rate && avi.frames && avi.audio_frames) {
        uint64_t rate = ((uint64_t)avi.audio_frames * 21477270u * 2u / ((uint64_t)avi.frames * avi.scale) + 1u) / 2u;
        if (rate > AUDIO_RATE - AUDIO_RATE / 50u && rate < AUDIO_RATE + AUDIO_RATE / 50u)
            avi_set_audio_rate(&avi, (uint32_t)rate);
        printf("audio: %lu samples, %lu Hz measured, %lu lost\n", (unsigned long)avi.audio_frames,
               (unsigned long)rate, (unsigned long)audio_lost);
    }
    int err = avi_end(&avi);
    if (bf_flush(&avi_file)) err = -1;
    if (avi_expanded && (f_lseek(&avi_file.f, avi.pos) != FR_OK || f_truncate(&avi_file.f) != FR_OK))
        err = -1;                                  /* give back the reserved rest */
    if (f_close(&avi_file.f) != FR_OK) err = -1;
    f_close(&idx_file.f);
    f_unlink(idx_name);
    printf("closed %s: %lu frames, %lu KB%s\n", avi_name, (unsigned long)avi.frames,
           (unsigned long)(avi.pos / 1024u), err ? " (ERROR)" : "");
    return err == 0;
}

static void start_recording(void) {
    if (!mounted || rec_state != R_IDLE) return;
    /* the REC LED now: opening the file (it is reserved up front) takes a
     * while, and a button that seems to do nothing gets pressed again */
    uint32_t t_start = to_ms_since_boot(get_absolute_time());
    ui_set_rec(true, false);
    (void)ui_poll();
    capture_video_size(&snoop, config.width, &rec_w, &rec_h, &rec_vdiv);
    rec_audio = config.audio != AUDIO_OFF && audio_active();
    rec_channels = config.audio == AUDIO_MONO ? 1 : 2;
    audio_started = false;
    audio_lost = 0;
    if (!open_avi()) {
        card_error = true;
        return;
    }
    rotate_pending = false;
    lost_mark = 0;
    cap->follow_width = config.width == 0 && snoop.chip != SNOOP_CHIP_V9990;
    capture_rec_start(cap, rec_w, rec_h, rec_vdiv, config.fps_div, config.key_interval);
    rec_state = R_RUNNING;
    printf("recording started after %lu ms\n", (unsigned long)(to_ms_since_boot(get_absolute_time()) - t_start));
}

static void abort_recording(void) {
    capture_rec_stop(cap);
    rec_state = R_STOPPING;
    card_error = true;
}

void storage_toggle_recording(void) {
    if (rec_state == R_IDLE) start_recording();
    else if (rec_state == R_RUNNING) {
        cap->resize_pending = false;            /* stopped by hand while a new file was due */
        capture_rec_stop(cap);
        rec_state = R_STOPPING;
    }
}

static void write_slot(capture_slot_t *s) {
    if (!audio_started) {
        audio_rd = cap->rec_audio_start;    /* set when the first frame began */
        audio_started = true;
    }
    write_audio_upto(s->audio_pos);          /* the sound before this frame */
    if (rotate_pending && s->key) {
        close_avi();
        rotate_pending = false;
        if (!open_avi()) { abort_recording(); return; }
    }
    if (s->pal_count) {
        uint32_t rgb[256];
        for (unsigned i = 0; i < s->pal_count; i++) rgb[i] = videnc_c15_to_rgb(s->pal[s->pal_first + i]);
        avi_palette(&avi, s->pal_first, s->pal_count, rgb);
    }
    static const uint8_t repeat[2] = { 0, 1 };      /* end of bitmap: same picture */
    for (unsigned k = 0; k < s->repeats_before; k++) avi_frame(&avi, repeat, 2, false);
    avi_frame(&avi, s->data + s->offset, s->len, s->key);
    if (avi.error) { abort_recording(); return; }
    if (!rotate_pending && avi_full(&avi)) {
        rotate_pending = true;
        cap->force_key = true;
    }
}

static void service_recording(void) {
    /* a few frames per call, so that the buttons stay responsive */
    for (int n = 0; n < 4 && ready_tail != ready_head; n++) {
        capture_slot_t *s = ready_q[ready_tail % MAX_SLOTS];
        diag_at(DIAG_WRITE_SLOT, s->len);
        if (rec_state != R_IDLE && !card_error) write_slot(s);
        __compiler_memory_barrier();
        ready_tail++;
        slot_free(s);
    }

    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (now - lost_mark_ms >= 1000u) {
        dropping = cap->lost_total != lost_mark;
        lost_mark = cap->lost_total;
        lost_mark_ms = now;
    }

    /* the screen's dot width changed (width=auto): this file ends, the next one
     * has the new width */
    if (rec_state == R_RUNNING && cap->resize_pending && cap->rec == REC_STOPPED &&
        ready_tail == ready_head && !cap->slot) {
        if (!card_error) write_audio_upto(cap->rec_audio_end);
        printf("screen width now %u dots: next file\n", cap->resize_w);
        if (!close_avi()) card_error = true;
        cap->resize_pending = false;
        rec_state = R_IDLE;
        dropping = false;
        if (!card_error) start_recording();
    }

    if (rec_state == R_STOPPING && (cap->rec == REC_STOPPED || cap->rec == REC_OFF) &&
        ready_tail == ready_head && !cap->slot) {
        if (cap->rec == REC_STOPPED && !card_error) write_audio_upto(cap->rec_audio_end);
        diag_at(DIAG_CLOSE, 0);
        if (!close_avi()) card_error = true;
        cap->rec = REC_OFF;
        rec_state = R_IDLE;
        dropping = false;
    }
}

/* ---- main loop ------------------------------------------------------------ */

void storage_poll(void) {
    bool present = sd_present();
    if (!present && mounted) {
        if (rec_state != R_IDLE) {
            capture_rec_stop(cap);
            rec_state = R_STOPPING;
        }
        unmount();
    }
    static uint32_t last_try;
    uint32_t now = to_ms_since_boot(get_absolute_time());
    if (present && !mounted && now - last_try > 1000u) {
        last_try = now;
        try_mount();
    }
    if (!present) card_error = false;

    if (cap->shot == SHOT_READY) {
        if (mounted) save_screenshot();
        else cap->shot = SHOT_IDLE;
    }
    if (!mounted && rec_state != R_IDLE) {
        /* card pulled: drop everything */
        while (ready_tail != ready_head) {
            capture_slot_t *s = ready_q[ready_tail % MAX_SLOTS];
            ready_tail++;
            slot_free(s);
        }
        if (cap->rec == REC_STOPPED || cap->rec == REC_OFF) {
            cap->rec = REC_OFF;
            rec_state = R_IDLE;
        }
        return;
    }
    service_recording();
}

void storage_print_status(void) {
    printf("SD %s%s, recording %s, frames %lu, lost %lu, slots %u free of %u\n",
           mounted ? "mounted" : "not mounted", card_error ? " (error)" : "",
           rec_state == R_IDLE ? "off" : rec_state == R_RUNNING ? "on" : "stopping",
           (unsigned long)cap->frames, (unsigned long)cap->lost_total,
           (unsigned)(free_head - free_tail), nslots);
}

/* ---- SD speed test (USB command "bench") ---------------------------------- */

static void bench_one(const char *name, bool expand) {
    enum { CHUNK = WRITE_BUF, TOTAL = 4 * 1024 * 1024 };
    FIL f;
    if (f_open(&f, name, FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) { printf("bench: open failed\n"); return; }
    uint32_t t0 = time_us_32();
    if (expand && f_expand(&f, TOTAL, 1) != FR_OK) {
        printf("bench: f_expand failed\n");
        f_close(&f);
        f_unlink(name);
        return;
    }
    uint32_t t1 = time_us_32(), worst = 0;
    for (uint32_t done = 0; done < TOTAL; done += CHUNK) {
        UINT bw;
        uint32_t a = time_us_32();
        FRESULT r = f_write(&f, write_buf, CHUNK, &bw);
        uint32_t d = time_us_32() - a;
        if (d > worst) worst = d;
        if (r != FR_OK || bw != CHUNK) { printf("bench: write error %d\n", (int)r); break; }
    }
    f_sync(&f);
    uint32_t t2 = time_us_32();
    f_close(&f);
    f_unlink(name);
    printf("bench %s: %u KB in %lu ms = %lu KB/s (expand %lu ms), slowest 32KB write %lu ms\n",
           expand ? "f_expand" : "plain   ", TOTAL / 1024u, (unsigned long)((t2 - t1) / 1000u),
           (unsigned long)((uint64_t)TOTAL * 1000000u / 1024u / (t2 - t1)),
           (unsigned long)((t1 - t0) / 1000u), (unsigned long)(worst / 1000u));
}

void storage_bench(void) {
    if (!mounted || rec_state != R_IDLE) { printf("bench: needs a mounted card, not recording\n"); return; }
    memset(write_buf, 0x5A, sizeof(write_buf));
    bench_one(CAPTURE_DIR "/BENCH1.TMP", false);
    bench_one(CAPTURE_DIR "/BENCH2.TMP", true);
    bench_one(CAPTURE_DIR "/BENCH3.TMP", false);
    bench_one(CAPTURE_DIR "/BENCH4.TMP", true);
}
