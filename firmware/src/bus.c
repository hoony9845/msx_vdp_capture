/*
 * MSX bus side of the capture cartridge (runs on core1).
 *
 *   PIO io_snoop -> DMA -> 32KB ring (8192 I/O cycles) -> core1 -> snoop_io()
 *     (the cycles on the followed chip's ports: MSX VDP 98h-9Bh, V9968
 *     88h-8Fh or V9990 60h-6Fh)
 *   CLOCK pin -> PWM counter (Z80 clocks) -> snoop_advance() -> line callback
 *   /INT falling edge -> snoop_int_edge() (frame phase)
 *   line callback -> line_queue + SIO FIFO -> core0 (capture.c)
 *
 * The ring is large so that core1 may hold events back while the command
 * engine catches up (snoop_io_must_wait) without losing any.
 */
#include <assert.h>
#include "pico/stdlib.h"
#include "pico/multicore.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/gpio.h"
#include "hardware/irq.h"
#include "hardware/pio.h"
#include "hardware/pwm.h"
#include "hardware/structs/sio.h"
#include "hardware/sync.h"
#include "hardware/timer.h"
#include "board_pins.h"
#include "bus.h"
#include "bus.pio.h"

static_assert(PIN_IORQ == io_snoop_PIN_IORQ, "bus.pio PIN_IORQ mismatch");
static_assert(PIN_A0 == 0 && PIN_D0 == 8 && PIN_RD == 16 && PIN_WR == 17, "bus word layout");
static_assert((LINE_QUEUE_SIZE & (LINE_QUEUE_SIZE - 1)) == 0, "queue size");

#define RING_BITS   15                          /* 32KB = 8192 events */
#define RING_WORDS  ((1u << RING_BITS) / 4u)
#define EVENTS_PER_PASS 32u                     /* then look at the time again */
#define CATCH_UP_BUDGET 2048u                   /* command engine clocks per pass */

#define Z80_HZ      3579545u
#define CLK_CHECK_US 250000u                    /* re-check the CLOCK pin */

/* at 0x20078000 (memmap_capture.ld) */
static uint32_t ring[RING_WORDS] __attribute__((aligned(1u << RING_BITS), section(".dma_ring.bus")));
line_queue_t line_queue;
snoop_t snoop;

static bus_config_t cfg;
static volatile uint8_t vdp_base, vdp_mask = 0xFC;
static volatile int ctrl_port;
static PIO bus_pio = pio0;
static uint sm;
static int dma_ring;
static uint clk_slice;
static volatile uint8_t ctrl_command;
static volatile uint32_t ring_peak;
/* events held back for the command engine (snoop_io_must_wait) */
static volatile uint32_t cmd_waits, cmd_wait_us_sum, cmd_wait_us_max;
static volatile bool in_reset;

/* chip switch request from core0 (bus_set_chip) */
static struct {
    snoop_chip_t chip;
    uint8_t port;
    uint8_t *vram;
    geo3d_t *geo;
    bool keep;
} chip_req;
static volatile bool chip_req_pending;

/* ---- Z80 clock timebase ---------------------------------------------- */

static bool use_pin;                    /* CLOCK pin counts, else the us timer */
static uint32_t clk_acc;
static uint16_t clk_last;
static uint32_t us_last, us_frac;

static inline uint32_t __not_in_flash_func(clk_now)(void) {
    uint16_t c = (uint16_t)pwm_hw->slice[clk_slice].ctr;
    uint32_t us = timer_hw->timerawl;
    if (use_pin) {
        clk_acc += (uint16_t)(c - clk_last);
    } else {
        /* 3.579545 clocks per us in 16.16 fixed point */
        us_frac += (us - us_last) * 234589u;
        clk_acc += us_frac >> 16;
        us_frac &= 0xFFFFu;
    }
    clk_last = c;
    us_last = us;
    return clk_acc;
}

/* Every 250ms: is the CLOCK pin there and at 3.58MHz (+-3%)? Machines
 * with a turbo CPU clock or none on the slot fall back to the timer (the
 * /INT edges keep the phase right; only the line spacing loses a little).
 * The pin is counted in 32 bits by sampling the 16-bit PWM counter often
 * (it wraps every 18ms). */
static uint32_t pin_acc;
static uint16_t pin_last;
static uint32_t pin_ref_us, pin_ref_count;

static void __not_in_flash_func(clk_track)(void) {
    uint16_t c = (uint16_t)pwm_hw->slice[clk_slice].ctr;
    pin_acc += (uint16_t)(c - pin_last);
    pin_last = c;
    uint32_t us = timer_hw->timerawl;
    uint32_t dt = us - pin_ref_us;
    if (dt < CLK_CHECK_US) return;
    uint32_t n = pin_acc - pin_ref_count;
    uint32_t expect = (uint32_t)((uint64_t)dt * Z80_HZ / 1000000u);
    bool ok = n > expect - expect / 32u && n < expect + expect / 32u;
    if (ok != use_pin) {
        clk_now();                      /* bring clk_acc up to date first */
        use_pin = ok;
    }
    pin_ref_us = us;
    pin_ref_count = pin_acc;
}

static void clk_init(void) {
    clk_slice = pwm_gpio_to_slice_num(PIN_CLOCK);
    pwm_config c = pwm_get_default_config();
    pwm_config_set_clkdiv_mode(&c, PWM_DIV_B_RISING);
    pwm_config_set_clkdiv_int(&c, 1);
    pwm_config_set_wrap(&c, 0xFFFF);
    pwm_init(clk_slice, &c, true);
    gpio_set_function(PIN_CLOCK, GPIO_FUNC_PWM);
    gpio_set_pulls(PIN_CLOCK, false, true);
    clk_last = pin_last = (uint16_t)pwm_hw->slice[clk_slice].ctr;
    us_last = pin_ref_us = timer_hw->timerawl;
}

/* ---- line snapshots to core0 ----------------------------------------- */

static void __not_in_flash_func(on_line)(void *ctx, snoop_t *s, unsigned line) {
    (void)ctx;
    line_queue_t *q = &line_queue;
    uint32_t h = q->head;
    if (h - q->tail >= LINE_QUEUE_SIZE) {
        q->dropped++;
        return;
    }
    snoop_capture_line(s, line, &q->q[h & (LINE_QUEUE_SIZE - 1u)]);
    __dmb();
    q->head = h + 1u;
    if (sio_hw->fifo_st & SIO_FIFO_ST_RDY_BITS) sio_hw->fifo_wr = h;   /* wake core0 */
}

/* ---- init ------------------------------------------------------------ */

void bus_init(const bus_config_t *c, uint8_t *vram) {
    cfg = *c;
    bus_set_ports(cfg.vdp_port, cfg.ctrl_port);
    snoop_init(&snoop, vram, on_line, NULL);
    snoop.vdp_type = cfg.vdp_type;
    snoop.palette_mode = cfg.palette;

    for (uint pin = 0; pin < BUS_PINS; pin++) {
        pio_gpio_init(bus_pio, pin);
        gpio_set_pulls(pin, false, false);
    }
    const uint inputs[] = { PIN_IORQ, PIN_M1, PIN_INT, PIN_RESET };
    for (unsigned i = 0; i < sizeof(inputs) / sizeof(inputs[0]); i++) {
        gpio_init(inputs[i]);
        gpio_set_dir(inputs[i], GPIO_IN);
        gpio_pull_up(inputs[i]);            /* defined levels with the MSX off */
    }
    clk_init();

    sm = (uint)pio_claim_unused_sm(bus_pio, true);
    uint offset = pio_add_program(bus_pio, &io_snoop_program);
    pio_sm_config pc = io_snoop_program_get_default_config(offset);
    sm_config_set_in_pins(&pc, PIN_A0);
    sm_config_set_in_shift(&pc, false, false, 32);
    sm_config_set_fifo_join(&pc, PIO_FIFO_JOIN_RX);
    /* the sample delay of bus.pio is 33 PIO clocks = 137ns at 240MHz: keep it */
    sm_config_set_clkdiv(&pc, (float)clock_get_hz(clk_sys) / 240000000.0f);
    pio_sm_set_consecutive_pindirs(bus_pio, sm, PIN_A0, BUS_PINS, false);
    pio_sm_init(bus_pio, sm, offset, &pc);

    dma_ring = dma_claim_unused_channel(true);
    dma_channel_config dc = dma_channel_get_default_config(dma_ring);
    channel_config_set_transfer_data_size(&dc, DMA_SIZE_32);
    channel_config_set_read_increment(&dc, false);
    channel_config_set_write_increment(&dc, true);
    channel_config_set_ring(&dc, true, RING_BITS);
    channel_config_set_dreq(&dc, pio_get_dreq(bus_pio, sm, false));
    channel_config_set_high_priority(&dc, true);
    dma_channel_configure(dma_ring, &dc, ring, &bus_pio->rxf[sm],
                          (DMA_CH0_TRANS_COUNT_MODE_VALUE_ENDLESS << DMA_CH0_TRANS_COUNT_MODE_LSB) | 1u,
                          true);
    pio_sm_set_enabled(bus_pio, sm, true);
}

void bus_set_ports(uint8_t vdp_port, int ctrl) {
    vdp_base = vdp_port & vdp_mask;
    ctrl_port = ctrl;
}

void bus_set_chip(snoop_chip_t chip, uint8_t port, uint8_t *vram, geo3d_t *geo, bool keep) {
    chip_req.keep = keep;
    chip_req.chip = chip;
    chip_req.port = port;
    chip_req.vram = vram;
    chip_req.geo = geo;
    __dmb();
    chip_req_pending = true;
    while (chip_req_pending) tight_loop_contents();
}

static void __not_in_flash_func(take_chip_request)(void) {
    if (chip_req.keep) snoop_promote_v9968(&snoop, chip_req.vram, chip_req.geo);
    else snoop_set_chip(&snoop, chip_req.chip, chip_req.vram, chip_req.geo);
    vdp_mask = snoop_port_mask(chip_req.chip);
    vdp_base = chip_req.port & vdp_mask;
    __dmb();
    chip_req_pending = false;
}

uint8_t bus_take_ctrl_command(void) {
    uint8_t c = ctrl_command;
    ctrl_command = 0;
    return c;
}

bool bus_clock_from_slot(void) { return use_pin; }
uint32_t bus_ring_peak(void) { return ring_peak; }
void bus_cmd_wait_stats(uint32_t *n, uint32_t *sum_us, uint32_t *max_us) {
    *n = cmd_waits;
    *sum_us = cmd_wait_us_sum;
    *max_us = cmd_wait_us_max;
}
bool bus_in_reset(void) { return in_reset; }

/* ---- /INT edge timestamps ---------------------------------------------- */

/* The core1 loop reads the pin once per pass, and a pass can last several
 * lines (command engine work, line callbacks): an edge noticed late puts every
 * later line, and so the next frame's register writes, too early. So the
 * falling edges are timed by a GPIO interrupt on core1 (microseconds) and the
 * loop subtracts the age from its clock. */
#define INT_STAMPS 8u
static volatile uint32_t int_stamp_us[INT_STAMPS];
static volatile uint32_t int_stamp_head;                /* written by the interrupt */
static volatile uint32_t int_late_max_clk, int_late_over_line;

static void __not_in_flash_func(int_irq)(void) {
    uint32_t us = timer_hw->timerawl;
    gpio_acknowledge_irq(PIN_INT, GPIO_IRQ_EDGE_FALL);
    int_stamp_us[int_stamp_head & (INT_STAMPS - 1u)] = us;
    int_stamp_head = int_stamp_head + 1u;
}

void bus_int_late_stats(uint32_t *max_clk, uint32_t *over_line) {
    *max_clk = int_late_max_clk;
    *over_line = int_late_over_line;
}

/* ---- core1 loop ------------------------------------------------------ */

static inline uint32_t __not_in_flash_func(ring_head)(void) {
    return ((dma_hw->ch[dma_ring].write_addr - (uintptr_t)ring) / 4u) & (RING_WORDS - 1u);
}

void __not_in_flash_func(bus_core1_main)(void) {
    uint32_t tail = ring_head();
    uint32_t int_tail = 0;
    bool int_prev = false;
    irq_set_exclusive_handler(IO_IRQ_BANK0, int_irq);       /* on this core */
    gpio_set_irq_enabled(PIN_INT, GPIO_IRQ_EDGE_FALL, true);
    irq_set_enabled(IO_IRQ_BANK0, true);
    bool waiting = false;
    uint32_t wait_t0 = 0;

    for (;;) {
        if (chip_req_pending) take_chip_request();
        /* the events first, then the time: an event is never stamped earlier
         * than it happened (snoop_advance below can take several lines) */
        uint32_t head = ring_head();
        clk_track();
        uint32_t now = clk_now();
        uint32_t us_pass = timer_hw->timerawl;
        snoop_advance(&snoop, now);

        uint32_t gpio = sio_hw->gpio_in;
        bool int_low = !(gpio & (1u << PIN_INT));
        if (snoop.chip == SNOOP_CHIP_MSX) {
            if (int_low && !int_prev) snoop_int_edge(&snoop, now);
            int_tail = int_stamp_head;
        } else {
            /* the edges timed by the interrupt, oldest first */
            uint32_t ihead = int_stamp_head;
            if (ihead - int_tail > INT_STAMPS) int_tail = ihead - INT_STAMPS;
            while (int_tail != ihead) {
                uint32_t age_us = us_pass - int_stamp_us[int_tail & (INT_STAMPS - 1u)];
                if ((int32_t)age_us < 0) age_us = 0;            /* edge after this pass began */
                if (age_us > 100000u) age_us = 0;               /* stale (chip switch...) */
                uint32_t age_clk = (uint32_t)(((uint64_t)age_us * 234589u) >> 16);
                if (age_clk > int_late_max_clk) int_late_max_clk = age_clk;
                if (age_clk > SNOOP_CLK_PER_LINE) int_late_over_line++;
                snoop_int_edge(&snoop, now - age_clk);
                int_tail++;
            }
        }
        int_prev = int_low;

        bool reset = !(gpio & (1u << PIN_RESET));
        if (reset && !in_reset) snoop_reset(&snoop);
        in_reset = reset;

        uint32_t fill = (head - tail) & (RING_WORDS - 1u);
        if (fill > ring_peak) ring_peak = fill;
        for (unsigned n = 0; n < EVENTS_PER_PASS && tail != head; n++) {
            uint32_t ev = ring[tail];
            bool rd = !(ev & (1u << 16)), wr = !(ev & (1u << 17));
            uint8_t port = (uint8_t)ev, data = (uint8_t)(ev >> 8);
            if (rd != wr) {                     /* else: INTA cycle or glitch */
                if ((port & vdp_mask) == vdp_base) {
                    unsigned off = port & (uint8_t)~vdp_mask;
                    if (snoop_io_must_wait(&snoop, off, rd, data)) {
                        if (!waiting) { waiting = true; wait_t0 = time_us_32(); cmd_waits++; }
                        snoop_cmd_catch_up(&snoop, CATCH_UP_BUDGET);
                        break;                  /* same event again next pass */
                    }
                    if (waiting) {
                        uint32_t w = time_us_32() - wait_t0;
                        waiting = false;
                        cmd_wait_us_sum += w;
                        if (w > cmd_wait_us_max) cmd_wait_us_max = w;
                    }
                    snoop_io(&snoop, off, rd, data);
                } else if (wr && (int)port == ctrl_port) {
                    ctrl_command = data;
                }
            }
            tail = (tail + 1u) & (RING_WORDS - 1u);
        }
    }
}
