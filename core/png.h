/*
 * Streaming PNG writer: 8-bit RGB, no filtering, zlib "stored" blocks (no
 * compression, so it needs no memory and very little CPU).
 */
#ifndef PNG_H
#define PNG_H

#include <stdint.h>

typedef int (*png_write_fn)(void *h, const void *data, uint32_t len);   /* 0 = ok */
/* Fills `rgb` (3 * w bytes) with row y. */
typedef void (*png_row_fn)(void *ctx, unsigned y, uint8_t *rgb);

int png_write(png_write_fn write, void *h, unsigned w, unsigned hgt,
              png_row_fn row, void *ctx);

#endif
