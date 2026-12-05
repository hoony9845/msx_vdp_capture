#ifndef PSRAM_H
#define PSRAM_H

#include <stddef.h>
#include <stdint.h>

/* Cached, memory mapped PSRAM window (QMI chip select 1). */
#define PSRAM_BASE ((uint8_t *)0x11000000u)

/* Detects and configures the PSRAM. Returns its size in bytes, 0 if absent. */
size_t psram_init(void);

/* Reads from the PSRAM window with one streaming burst (DMA from the XIP
 * stream) instead of cache misses, for the renderer's rows. Call
 * psram_stream_init() once after psram_init(). */
void psram_stream_init(void);
void psram_stream_read(void *dst, const void *src, uint32_t len);

#endif
