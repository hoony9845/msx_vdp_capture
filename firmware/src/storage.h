/*
 * SD card side (core0 main loop): mounting, file names, screenshots (PNG)
 * and recordings (AVI), fed by the capture pipeline through slots in PSRAM.
 */
#ifndef STORAGE_H
#define STORAGE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "capture.h"

#define CAPTURE_DIR "/MSXCAP"

/* psram/psram_size: the pool for the screenshot buffer, the audio FIFO and
 * the frame slots. Returns the audio FIFO (for audio_init) and its size. */
/* Lays the PSRAM out for a chip (MSX VDP at boot): returns the external
 * chip's VRAM (NULL for the MSX VDP). Only while storage_idle(). */
uint8_t *storage_layout(snoop_chip_t chip);
bool storage_idle(void);
uint32_t *storage_init(capture_t *cap, uint8_t *psram, size_t psram_size, uint32_t *audio_entries);
/* Call from the main loop: card detect, mounting, file writing. */
void storage_poll(void);

bool storage_mounted(void);
unsigned storage_slots_free(void);   /* free frame slots (the interrupt may call it) */
bool storage_error(void);
bool storage_recording(void);
bool storage_dropping(void);         /* frames lost in the last second */

void storage_screenshot(void);
void storage_toggle_recording(void);
void storage_print_status(void);
void storage_bench(void);                 /* USB "bench": SD write speed, plain vs f_expand */

#endif
