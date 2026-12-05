/*
 * Video frame encoder: 15-bit colour lines -> Microsoft RLE8 (BI_RLE8)
 * frames for an AVI file, with an adaptive 256-colour palette.
 *
 * Palette: every new colour gets the next free entry, so the pictures are
 * exact as long as a stretch between two key frames shows at most 256
 * colours (always, except YJK/YAE pictures). Entries are only added between
 * key frames, which keeps delta frames valid; the frame's palette change
 * goes into an AVI 'pc' chunk in front of it. When a frame runs out of
 * entries, the next key frame switches to a fixed 6x7x6 colour cube, and
 * back once a frame fits into the palette again.
 *
 * Frames: rows are compared with the previous picture, unchanged stretches
 * become RLE8 delta escapes, unchanged rows a bare end-of-line. Rows arrive
 * top to bottom (as the VDP scans) but RLE8 bitmaps are stored bottom-up,
 * so the output buffer is filled from its end towards the front.
 */
#ifndef VIDENC_H
#define VIDENC_H

#include <stdbool.h>
#include <stdint.h>

#define VIDENC_MAX_W     512
#define VIDENC_MAX_H     240          /* V9990 B2/B4 (MSX VDP: 212) */
/* worst case of one row: 3 different changed dots (a literal of 3 and its pad:
 * 6 bytes) and the 4-dot gap after them (a skip: 4 bytes), repeated = 10
 * bytes per 7 dots; other lengths of the changed stretch are cheaper per
 * dot (1: 6/5, 2: 8/6, 4: 10/8). Plus a skip in front of the row and its
 * end-of-line: 10 * ceil(w / 7) + 8, rounded up. A row bigger than this
 * overflows the encoder's row buffer (it did, at 5/4 per dot: a hard fault
 * in a recording at 512 dots; test_capture checks the worst row). */
#define VIDENC_ROW_MAX(w)    ((w) * 10u / 7u + 32u)
#define VIDENC_FRAME_MAX(w, h) ((h) * VIDENC_ROW_MAX(w) + 4u)
#define VIDENC_CUBE_COLOURS  252u

typedef struct {
    unsigned w, h;
    uint8_t *prev;                  /* w*h: the picture as a decoder has it */

    /* palette */
    uint8_t  lut[32768];            /* 15-bit colour -> entry (if assigned) */
    uint32_t assigned[1024];
    uint32_t seen[1024];            /* colours of the current frame */
    unsigned distinct;              /* ... and their number */
    uint16_t pal[256];
    uint16_t old_pal[256];          /* palette before the last reset */
    unsigned npal;
    bool     cube;
    bool     overflow;              /* this frame ran out of entries */
    bool     last_overflow;
    unsigned last_distinct;
    int      pal_lo, pal_hi;        /* entries changed this frame, -1 = none */

    /* frame being encoded */
    uint8_t *out;
    uint32_t cap, pos;              /* data = out[pos .. cap) */
    uint32_t (*now_us)(void);       /* optional profiling: us in colour mapping, row coding, slot copy */
    uint32_t prof_us[3];
    unsigned next_row;
    unsigned skipped;               /* unchanged rows not written yet */
    bool     key, changed, remap;
    uint32_t since_key, key_interval;
    uint8_t  cur[VIDENC_MAX_W];
} videnc_t;

typedef struct {
    const uint8_t *data;
    uint32_t len;
    bool key;
    unsigned pal_first, pal_count;  /* palette entries to send first (0 = none) */
    const uint16_t *pal;            /* 15-bit colours, pal[pal_first ...] */
} videnc_frame_t;

/* prev: w*h bytes. key_interval: frames between key frames. */
void videnc_init(videnc_t *e, unsigned w, unsigned h, uint8_t *prev, uint32_t key_interval);
/* out: VIDENC_FRAME_MAX(w, h) bytes for this frame's data. */
void videnc_begin_frame(videnc_t *e, uint8_t *out, uint32_t cap, bool force_key);
/* Row y of the picture from n source dots (n = w, 2w or w/2: scaled). */
void videnc_row(videnc_t *e, unsigned y, const uint16_t *c15, unsigned n);
/* Row y in one colour (border lines). */
void videnc_fill_row(videnc_t *e, unsigned y, uint16_t c15);
void videnc_end_frame(videnc_t *e, videnc_frame_t *f);

static inline uint32_t videnc_c15_to_rgb(uint16_t c) {   /* 0x00RRGGBB */
    unsigned r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31;
    return (uint32_t)((r << 3 | r >> 2) << 16 | (g << 3 | g >> 2) << 8 | (b << 3 | b >> 2));
}

#endif
