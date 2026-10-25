/*
 * Minimal AVI 1.0 writer for one MS-RLE8 video stream with palette changes
 * ('00dc' frames, '00pc' AVIPALCHANGE chunks, idx1 index). The index is
 * kept in a second (temporary) file while recording and appended at the
 * end. Files stay below 1GB (the caller starts a new file at avi_full()).
 */
#ifndef AVI_H
#define AVI_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    void *h;
    /* all return 0 on success */
    int (*write)(void *h, const void *data, uint32_t len);
    int (*read)(void *h, void *data, uint32_t len);
    int (*seek)(void *h, uint32_t pos);
} avi_io_t;

#define AVI_HEADER_SIZE   2048u          /* 'movi' data starts here */
#define AVI_MAX_BYTES     (1000u << 20)

typedef struct {
    avi_io_t io;                         /* the .avi */
    avi_io_t idx;                        /* temporary index file */
    unsigned w, h;
    uint32_t rate, scale;                /* frames per second = rate / scale */
    uint32_t pos;                        /* file size so far */
    uint32_t frames, idx_entries, max_chunk;
    uint8_t  idx_buf[512];
    unsigned idx_fill;
    uint32_t first_pal[256];             /* 0x00RRGGBB, for strf */
    bool     have_pal;
    int      error;
} avi_t;

int avi_begin(avi_t *a, avi_io_t io, avi_io_t idx, unsigned w, unsigned h,
              uint32_t rate, uint32_t scale);
/* Palette change: `count` entries from `first`, 0x00RRGGBB. */
int avi_palette(avi_t *a, unsigned first, unsigned count, const uint32_t *rgb);
int avi_frame(avi_t *a, const uint8_t *data, uint32_t len, bool key);
int avi_end(avi_t *a);
static inline bool avi_full(const avi_t *a) {
    return a->pos + (uint64_t)a->idx_entries * 16u + 2u * 1024u * 1024u > AVI_MAX_BYTES;
}

#endif
