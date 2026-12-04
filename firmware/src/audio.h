/*
 * Audio input: PCM1808 ADC (master mode, 256 fs) -> PIO (I2S) -> DMA ring
 * in SRAM -> audio_poll() -> 16-bit stereo FIFO in PSRAM -> storage.c.
 *
 * SCKI = clk_sys / 20 = 12MHz from GPOUT2 (GP24), so fs = 46875Hz on the
 * RP2350's crystal. The MSX runs on its own crystal: storage.c measures the
 * real rate against the VDP frame rate and writes that into the AVI.
 */
#ifndef AUDIO_H
#define AUDIO_H

#include <stdbool.h>
#include <stdint.h>

#define AUDIO_SCKI_HZ     12000000u     /* clk_sys must be a multiple of it */
#define AUDIO_RATE        46875u        /* 240MHz / 20 / 256 */

/* fifo: power-of-two number of 32-bit entries (L in bits 0-15, R in 16-31) */
void audio_init(uint32_t *fifo, uint32_t entries);
/* Moves new samples from the DMA ring into the FIFO (core0 line interrupt) */
void audio_poll(void);
/* Samples (stereo pairs) received since boot; the FIFO holds the newest */
uint32_t audio_count(void);
extern uint32_t *audio_fifo;
extern uint32_t audio_fifo_mask;
static inline uint32_t audio_fifo_entries(void) { return audio_fifo_mask + 1u; }
/* An ADC is delivering samples (some arrived in the last 100ms) */
bool audio_active(void);

#endif
