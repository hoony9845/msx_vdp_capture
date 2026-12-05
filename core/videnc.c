/*
 * MS-RLE8 frame encoder with an adaptive palette (see videnc.h).
 *
 * RLE8 codes: (n, c) = n dots of c; (0, 0) end of line; (0, 1) end of
 * bitmap; (0, 2, dx, dy) skip; (0, n, c1..cn [pad]) n >= 3 literal dots,
 * padded to an even length.
 */
#include <string.h>
#include "videnc.h"

#ifndef VIDENC_HOT
#if defined(PICO_ON_DEVICE) && PICO_ON_DEVICE
#define VIDENC_HOT __attribute__((section(".time_critical.videnc")))
#else
#define VIDENC_HOT
#endif
#endif

#define GAP_MERGE 4     /* unchanged gaps shorter than this stay in a span */

static inline bool bit_test(const uint32_t *b, unsigned i) { return b[i >> 5] & (1u << (i & 31)); }
static inline void bit_set(uint32_t *b, unsigned i) { b[i >> 5] |= 1u << (i & 31); }

/* ------------------------------------------------------------------ */
/* Palette                                                             */
/* ------------------------------------------------------------------ */

static unsigned cube_level(unsigned v5, unsigned n) { return (v5 * (n - 1) + 15) / 31; }

static void palette_reset(videnc_t *e) {
    memcpy(e->old_pal, e->pal, sizeof(e->pal));
    memset(e->pal, 0, sizeof(e->pal));
    e->pal_lo = 0;
    e->pal_hi = 255;
    if (!e->cube) {
        memset(e->assigned, 0, sizeof(e->assigned));
        e->npal = 0;
        return;
    }
    /* 6 x 7 x 6 cube; green gets the extra level */
    for (unsigned r = 0; r < 6; r++)
        for (unsigned g = 0; g < 7; g++)
            for (unsigned b = 0; b < 6; b++)
                e->pal[(r * 7 + g) * 6 + b] = (uint16_t)(((r * 31 + 2) / 5) << 10 |
                                                         ((g * 31 + 3) / 6) << 5 |
                                                         ((b * 31 + 2) / 5));
    for (unsigned c = 0; c < 32768; c++) {
        unsigned r = cube_level((c >> 10) & 31, 6), g = cube_level((c >> 5) & 31, 7),
                 b = cube_level(c & 31, 6);
        e->lut[c] = (uint8_t)((r * 7 + g) * 6 + b);
    }
    memset(e->assigned, 0xFF, sizeof(e->assigned));
    e->npal = VIDENC_CUBE_COLOURS;
}

static unsigned nearest(const videnc_t *e, uint16_t c) {
    int r = (c >> 10) & 31, g = (c >> 5) & 31, b = c & 31;
    unsigned best = 0, best_d = ~0u;
    for (unsigned i = 0; i < e->npal; i++) {
        int dr = r - ((e->pal[i] >> 10) & 31), dg = g - ((e->pal[i] >> 5) & 31),
            db = b - (e->pal[i] & 31);
        unsigned d = (unsigned)(3 * dr * dr + 4 * dg * dg + 2 * db * db);
        if (d < best_d) { best_d = d; best = i; }
    }
    return best;
}

static VIDENC_HOT uint8_t map_colour(videnc_t *e, uint16_t c) {
    c &= 0x7FFF;
    /* the colours of a frame are counted only for the cube palette: they
     * decide when it can be left (the adaptive one needs no count) */
    if (e->cube && !bit_test(e->seen, c)) {
        bit_set(e->seen, c);
        e->distinct++;
    }
    if (bit_test(e->assigned, c)) return e->lut[c];
    unsigned i;
    if (e->npal < 256) {
        i = e->npal++;
        e->pal[i] = c;
        if (e->pal_lo < 0 || (int)i < e->pal_lo) e->pal_lo = (int)i;
        if ((int)i > e->pal_hi) e->pal_hi = (int)i;
    } else {
        e->overflow = true;         /* until the next key frame: nearest entry */
        i = nearest(e, c);
    }
    e->lut[c] = (uint8_t)i;
    bit_set(e->assigned, c);
    return (uint8_t)i;
}

/* map_colour for a colour already in the palette (the usual case), without
 * the call: the adaptive palette needs only the assigned bit and the table */
static inline VIDENC_HOT uint8_t map_fast(videnc_t *e, uint16_t c) {
    c &= 0x7FFF;
    if (!e->cube && bit_test(e->assigned, c)) return e->lut[c];
    return map_colour(e, c);
}

/* ------------------------------------------------------------------ */
/* RLE8                                                                */
/* ------------------------------------------------------------------ */

static VIDENC_HOT unsigned encode_span(uint8_t *o, const uint8_t *p, unsigned n) {
    unsigned k = 0, i = 0;
    while (i < n) {
        unsigned run = 1;
        while (i + run < n && p[i + run] == p[i] && run < 255) run++;
        if (run >= 3) {
            o[k++] = (uint8_t)run;
            o[k++] = p[i];
            i += run;
            continue;
        }
        /* literal dots up to the next run of 3 */
        unsigned j = i;
        while (j < n && j - i < 255) {
            if (j + 2 < n && p[j] == p[j + 1] && p[j] == p[j + 2]) break;
            j++;
        }
        unsigned lit = j - i;
        if (lit < 3) {
            for (unsigned m = 0; m < lit; m++) {
                o[k++] = 1;
                o[k++] = p[i + m];
            }
        } else {
            o[k++] = 0;
            o[k++] = (uint8_t)lit;
            memcpy(o + k, p + i, lit);
            k += lit;
            if (lit & 1) o[k++] = 0;
        }
        i = j;
    }
    return k;
}

/* One row, against `ref` (NULL: key frame). Ends with end-of-line. */
static VIDENC_HOT unsigned encode_row(uint8_t *o, const uint8_t *cur, const uint8_t *ref, unsigned w) {
    unsigned k = 0, x = 0;
    while (x < w) {
        unsigned e = w;
        if (ref) {
            unsigned s = x;
            while (x < w && cur[x] == ref[x]) x++;
            if (x == w) break;
            for (unsigned skip = x - s; skip; ) {
                unsigned d = skip > 255 ? 255 : skip;
                o[k++] = 0; o[k++] = 2; o[k++] = (uint8_t)d; o[k++] = 0;
                skip -= d;
            }
            e = x;
            while (e < w) {
                if (cur[e] != ref[e]) { e++; continue; }
                unsigned g = e;
                while (g < w && cur[g] == ref[g] && g - e < GAP_MERGE) g++;
                if (g < w && g - e < GAP_MERGE) e = g;      /* short gap: keep going */
                else break;
            }
        }
        k += encode_span(o + k, cur + x, e - x);
        x = e;
    }
    o[k++] = 0;
    o[k++] = 0;
    return k;
}

/* ------------------------------------------------------------------ */
/* Frames                                                              */
/* ------------------------------------------------------------------ */

void videnc_init(videnc_t *e, unsigned w, unsigned h, uint8_t *prev, uint32_t key_interval) {
    memset(e, 0, sizeof(*e));
    e->w = w > VIDENC_MAX_W ? VIDENC_MAX_W : w;
    e->h = h > VIDENC_MAX_H ? VIDENC_MAX_H : h;
    e->prev = prev;
    e->key_interval = key_interval ? key_interval : 1;
    memset(prev, 0, e->w * e->h);
    e->since_key = e->key_interval;          /* first frame is a key frame */
}

VIDENC_HOT void videnc_begin_frame(videnc_t *e, uint8_t *out, uint32_t cap, bool force_key) {
    e->out = out;
    e->cap = cap;
    e->pos = cap - 2;
    out[cap - 2] = 0;                        /* end of bitmap */
    out[cap - 1] = 1;
    e->next_row = 0;
    e->changed = false;
    e->pal_lo = e->pal_hi = -1;
    e->remap = false;
    e->skipped = 0;

    bool key = force_key || e->since_key >= e->key_interval || e->last_overflow;
    if (key) {
        /* palette strategy for the next stretch */
        if (e->last_overflow) e->cube = true;
        else if (e->cube && e->last_distinct <= 256) e->cube = false;
        palette_reset(e);
        e->remap = true;                     /* rows we do not get: re-map prev */
        e->since_key = 0;
    } else {
        e->since_key++;
    }
    e->key = key;
    e->overflow = false;
    memset(e->seen, 0, sizeof(e->seen));
    e->distinct = 0;
}

/* Runs of unchanged rows become one skip (0, 2, 0, dy) instead of an
 * end-of-line each. The stream runs bottom-up, so unchanged rows at the top
 * (placed first, at the end of the stream) need nothing at all. */
static VIDENC_HOT void flush_skipped(videnc_t *e) {
    if (e->pos == e->cap - 2) e->skipped = 0;
    while (e->skipped) {
        unsigned d = e->skipped > 255 ? 255 : e->skipped;
        e->pos -= 4;
        e->out[e->pos] = 0; e->out[e->pos + 1] = 2;
        e->out[e->pos + 2] = 0; e->out[e->pos + 3] = (uint8_t)d;
        e->skipped -= d;
    }
}

static VIDENC_HOT void put_row(videnc_t *e, unsigned y) {
    uint8_t *ref = e->prev + y * e->w;
    uint8_t tmp[VIDENC_ROW_MAX(VIDENC_MAX_W)];
    uint32_t t0 = e->now_us ? e->now_us() : 0;
    unsigned n = encode_row(tmp, e->cur, e->key ? NULL : ref, e->w);
    uint32_t t1 = e->now_us ? e->now_us() : 0;
    e->prof_us[1] += t1 - t0;
    if (n == 2) {                   /* unchanged (delta frame) */
        e->skipped++;
        return;
    }
    e->changed = true;
    flush_skipped(e);
    e->pos -= n;
    uint32_t t2 = e->now_us ? e->now_us() : 0;
    memcpy(e->out + e->pos, tmp, n);
    uint32_t t3 = e->now_us ? e->now_us() : 0;
    memcpy(ref, e->cur, e->w);
    if (e->now_us) e->prof_us[2] += t3 - t2;
}

/* rows the caller skipped: unchanged, or re-mapped on a key frame */
static VIDENC_HOT void fill_missing(videnc_t *e, unsigned upto) {
    while (e->next_row < upto && e->next_row < e->h) {
        unsigned y = e->next_row++;
        if (e->key) {
            const uint8_t *p = e->prev + y * e->w;
            for (unsigned x = 0; x < e->w; x++) e->cur[x] = map_colour(e, e->old_pal[p[x]]);
            put_row(e, y);
        } else {
            e->skipped++;
        }
    }
}

VIDENC_HOT void videnc_row(videnc_t *e, unsigned y, const uint16_t *c15, unsigned n) {
    if (y >= e->h || y < e->next_row) return;
    fill_missing(e, y);
    uint32_t tm = e->now_us ? e->now_us() : 0;
    unsigned w = e->w;
    /* the last two colours are remembered: a run of one colour is mapped
     * once, and so is a picture of two colours alternating (SCREEN 2 cells) */
    uint32_t pc = 0x10000u, pc2 = 0x10000u;  /* no colour */
    uint8_t pi = 0, pi2 = 0;
#define MAP_RUN(c) ((uint32_t)(c) == pc ? pi : (uint32_t)(c) == pc2 ? pi2 : \
                    (pc2 = pc, pi2 = pi, pc = (c), pi = map_fast(e, (uint16_t)pc)))
    if (n == w) {
        for (unsigned x = 0; x < w; x++) e->cur[x] = MAP_RUN(c15[x]);
    } else if (n == 2 * w) {
        for (unsigned x = 0; x < w; x++) e->cur[x] = MAP_RUN(c15[2 * x]);
    } else if (2 * n == w) {
        for (unsigned x = 0; x < n; x++) e->cur[2 * x] = e->cur[2 * x + 1] = MAP_RUN(c15[x]);
    } else {
        for (unsigned x = 0; x < w; x++) e->cur[x] = map_fast(e, c15[(x * n) / w]);
    }
#undef MAP_RUN
    e->next_row = y + 1;
    if (e->now_us) e->prof_us[0] += e->now_us() - tm;
    put_row(e, y);
}

VIDENC_HOT void videnc_fill_row(videnc_t *e, unsigned y, uint16_t c15) {
    if (y >= e->h || y < e->next_row) return;
    fill_missing(e, y);
    memset(e->cur, map_colour(e, c15), e->w);
    e->next_row = y + 1;
    put_row(e, y);
}

void videnc_end_frame(videnc_t *e, videnc_frame_t *f) {
    fill_missing(e, e->h);
    flush_skipped(e);                                   /* bottom rows */
    if (!e->key && !e->changed) e->pos = e->cap - 2;   /* just end of bitmap */
    f->data = e->out + e->pos;
    f->len = e->cap - e->pos;
    f->key = e->key;
    f->pal = e->pal;
    if (e->pal_lo >= 0) {
        f->pal_first = (unsigned)e->pal_lo;
        f->pal_count = (unsigned)(e->pal_hi - e->pal_lo + 1);
    } else {
        f->pal_first = f->pal_count = 0;
    }
    e->last_overflow = e->overflow;
    e->last_distinct = e->distinct;
}
