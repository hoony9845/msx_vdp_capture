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

/* psram/psram_size: the pool for the screenshot buffer and the frame slots */
void storage_init(capture_t *cap, uint8_t *psram, size_t psram_size);
/* Call from the main loop: card detect, mounting, file writing. */
void storage_poll(void);

bool storage_mounted(void);
bool storage_error(void);
bool storage_recording(void);
bool storage_dropping(void);         /* frames lost in the last second */

void storage_screenshot(void);
void storage_toggle_recording(void);
void storage_print_status(void);

#endif
