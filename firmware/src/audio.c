/*
 * Audio input (see audio.h).
 */
#include <assert.h>
#include "pico/stdlib.h"
#include "hardware/clocks.h"
#include "hardware/dma.h"
#include "hardware/pio.h"
#include "board_pins.h"
#include "audio.h"
#include "audio.pio.h"

static_assert(PIN_ADC_BCK == i2s_in_PIN_BCK && PIN_ADC_LRCK == i2s_in_PIN_LRCK, "audio.pio pins");

#define RING_BITS  13                           /* 8KB = 1024 stereo samples, 21.8ms */
#define RING_WORDS ((1u << RING_BITS) / 4u)

/* at 0x20076000 (memmap_capture.ld) */
static uint32_t ring[RING_WORDS] __attribute__((aligned(1u << RING_BITS), section(".dma_ring.audio")));
static int dma_ch = -1;
static uint32_t tail;
static volatile uint32_t count;
static uint32_t last_count, last_change_us;

uint32_t *audio_fifo;
uint32_t audio_fifo_mask;

void audio_init(uint32_t *fifo, uint32_t entries) {
    audio_fifo = fifo;
    audio_fifo_mask = entries - 1u;

    /* SCKI: clk_sys / n = 12MHz, integer divider (no jitter) */
    clock_gpio_init(PIN_ADC_SCKI, CLOCKS_CLK_GPOUT0_CTRL_AUXSRC_VALUE_CLK_SYS, (float)(clock_get_hz(clk_sys) / AUDIO_SCKI_HZ));

    PIO pio = pio0;
    uint sm = (uint)pio_claim_unused_sm(pio, true);
    uint offset = pio_add_program(pio, &i2s_in_program);
    const uint pins[] = { PIN_ADC_BCK, PIN_ADC_LRCK, PIN_ADC_DOUT };
    for (unsigned i = 0; i < 3; i++) {
        pio_gpio_init(pio, pins[i]);
        gpio_set_pulls(pins[i], false, true);   /* defined level without an ADC */
    }
    pio_sm_set_consecutive_pindirs(pio, sm, PIN_ADC_BCK, 3, false);
    pio_sm_config c = i2s_in_program_get_default_config(offset);
    sm_config_set_in_pins(&c, PIN_ADC_DOUT);
    sm_config_set_in_shift(&c, false, true, 32);
    sm_config_set_fifo_join(&c, PIO_FIFO_JOIN_RX);
    pio_sm_init(pio, sm, offset, &c);

    dma_ch = dma_claim_unused_channel(true);
    dma_channel_config dc = dma_channel_get_default_config(dma_ch);
    channel_config_set_transfer_data_size(&dc, DMA_SIZE_32);
    channel_config_set_read_increment(&dc, false);
    channel_config_set_write_increment(&dc, true);
    channel_config_set_ring(&dc, true, RING_BITS);
    channel_config_set_dreq(&dc, pio_get_dreq(pio, sm, false));
    dma_channel_configure(dma_ch, &dc, ring, &pio->rxf[sm],
                          (DMA_CH0_TRANS_COUNT_MODE_VALUE_ENDLESS << DMA_CH0_TRANS_COUNT_MODE_LSB) | 1u,
                          true);
    tail = 0;
    pio_sm_set_enabled(pio, sm, true);
    last_change_us = time_us_32();
}

void __not_in_flash_func(audio_poll)(void) {
    if (dma_ch < 0) return;
    uint32_t head = ((dma_hw->ch[dma_ch].write_addr - (uintptr_t)ring) / 4u) & (RING_WORDS - 1u);
    head &= ~1u;                                /* whole left/right pairs only */
    uint32_t n = count;
    while (tail != head) {
        /* bit 31 = delay bit, bits 30..7 = 24-bit sample: keep the top 16 */
        int32_t l = (int32_t)(ring[tail] << 1) >> 16;
        int32_t r = (int32_t)(ring[tail + 1u] << 1) >> 16;
        audio_fifo[n & audio_fifo_mask] = (uint16_t)l | ((uint32_t)(uint16_t)r << 16);
        n++;
        tail = (tail + 2u) & (RING_WORDS - 1u);
    }
    count = n;
}

uint32_t __not_in_flash_func(audio_count)(void) { return count; }

bool audio_active(void) {
    uint32_t now = time_us_32(), c = count;
    if (c != last_count) {
        last_count = c;
        last_change_us = now;
    }
    return dma_ch >= 0 && now - last_change_us < 100000u;
}
