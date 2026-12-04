/*
 * Minimal AVI 1.0 writer: one MS-RLE8 video stream with palette changes
 * ('00dc' frames, '00pc' AVIPALCHANGE chunks) and optionally one 16-bit PCM
 * audio stream ('01wb'), with an idx1 index. The index is kept in a second
 * (temporary) file while recording and appended at the end. Files stay
 * below 1GB (the caller starts a new file at avi_full()).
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
    uint32_t audio_rate;                 /* samples per second, 0 = no audio */
    unsigned audio_channels;             /* 1 or 2, 16-bit samples */
    uint32_t audio_frames;               /* samples (per channel) written */
    uint32_t max_audio_chunk;
    uint32_t pos;                        /* file size so far */
    uint32_t frames, idx_entries, max_chunk;
    uint8_t  idx_buf[4096];   /* few, large writes: a card stalls on small ones between the stream */
    unsigned idx_fill;
    uint32_t first_pal[256];             /* 0x00RRGGBB, for strf */
    bool     have_pal;
    int      error;
} avi_t;

/* audio_rate = 0: video only */
int avi_begin(avi_t *a, avi_io_t io, avi_io_t idx, unsigned w, unsigned h,
              uint32_t rate, uint32_t scale, uint32_t audio_rate, unsigned audio_channels);
/* Palette change: `count` entries from `first`, 0x00RRGGBB. */
int avi_palette(avi_t *a, unsigned first, unsigned count, const uint32_t *rgb);
int avi_frame(avi_t *a, const uint8_t *data, uint32_t len, bool key);
/* `frames` audio samples, channels interleaved, 16-bit little endian */
int avi_audio(avi_t *a, const int16_t *samples, uint32_t frames);
/* Sample rate written to the header at avi_end() (the measured one) */
static inline void avi_set_audio_rate(avi_t *a, uint32_t rate) { if (a->audio_rate) a->audio_rate = rate; }
int avi_end(avi_t *a);
static inline bool avi_full(const avi_t *a) {
    return a->pos + (uint64_t)a->idx_entries * 16u + 2u * 1024u * 1024u > AVI_MAX_BYTES;
}

#endif
