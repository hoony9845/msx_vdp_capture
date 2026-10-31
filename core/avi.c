/*
 * AVI writer (see avi.h). Layout:
 *
 *   RIFF 'AVI '
 *     LIST 'hdrl'  avih, LIST 'strl' (strh, strf = BITMAPINFOHEADER + 256 RGBQUAD)
 *                  [LIST 'strl' (strh 'auds', strf = WAVEFORMATEX, PCM)]
 *     JUNK         pads the header to AVI_HEADER_SIZE - 12
 *     LIST 'movi'  00pc / 00dc chunks
 *     idx1
 */
#include <string.h>
#include "avi.h"

#define AVIF_HASINDEX            0x00000010u
#define AVISF_VIDEO_PALCHANGES   0x00010000u
#define AVIIF_KEYFRAME           0x00000010u
#define AVIIF_NO_TIME            0x00000100u
#define BI_RLE8                  1u

static void put16(uint8_t *p, uint32_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
static void put32(uint8_t *p, uint32_t v) { put16(p, v); put16(p + 2, v >> 16); }
static void fourcc(uint8_t *p, const char *s) { memcpy(p, s, 4); }

static int wr(avi_t *a, const void *d, uint32_t n) {
    if (a->error) return a->error;
    a->error = a->io.write(a->io.h, d, n);
    a->pos += n;
    return a->error;
}

/* movi offset of the next chunk, relative to the 'movi' fourcc */
#define MOVI_FOURCC_POS (AVI_HEADER_SIZE - 4u)

static int index_add(avi_t *a, const char *id, uint32_t flags, uint32_t chunk_pos, uint32_t len) {
    uint8_t *e = a->idx_buf + a->idx_fill;
    fourcc(e, id);
    put32(e + 4, flags);
    put32(e + 8, chunk_pos - MOVI_FOURCC_POS);
    put32(e + 12, len);
    a->idx_fill += 16;
    a->idx_entries++;
    if (a->idx_fill == sizeof(a->idx_buf)) {
        if (!a->error) a->error = a->idx.write(a->idx.h, a->idx_buf, a->idx_fill);
        a->idx_fill = 0;
    }
    return a->error;
}

static void build_header(const avi_t *a, uint8_t *h, uint32_t movi_size, uint32_t riff_size) {
    memset(h, 0, AVI_HEADER_SIZE);
    uint32_t us_per_frame = (uint32_t)((1000000ull * a->scale + a->rate / 2) / a->rate);
    uint32_t strf_size = 40 + 256 * 4;
    uint32_t strl_size = 4 + (8 + 56) + (8 + strf_size);
    uint32_t astrl_size = 4 + (8 + 56) + (8 + 18);
    uint32_t hdrl_size = 4 + (8 + 56) + (8 + strl_size) + (a->audio_rate ? 8 + astrl_size : 0);
    uint32_t block = 2u * a->audio_channels;

    uint8_t *p = h;
    fourcc(p, "RIFF"); put32(p + 4, riff_size); fourcc(p + 8, "AVI "); p += 12;
    fourcc(p, "LIST"); put32(p + 4, hdrl_size); fourcc(p + 8, "hdrl"); p += 12;

    fourcc(p, "avih"); put32(p + 4, 56); p += 8;
    put32(p + 0, us_per_frame);
    put32(p + 4, a->max_chunk * (a->rate / a->scale + 1));    /* max bytes/s */
    put32(p + 12, AVIF_HASINDEX);
    put32(p + 16, a->frames);
    put32(p + 24, a->audio_rate ? 2 : 1);                    /* streams */
    put32(p + 28, a->max_chunk);
    put32(p + 32, a->w);
    put32(p + 36, a->h);
    p += 56;

    fourcc(p, "LIST"); put32(p + 4, strl_size); fourcc(p + 8, "strl"); p += 12;
    fourcc(p, "strh"); put32(p + 4, 56); p += 8;
    fourcc(p + 0, "vids");
    fourcc(p + 4, "mrle");
    put32(p + 8, AVISF_VIDEO_PALCHANGES);
    put32(p + 20, a->scale);
    put32(p + 24, a->rate);
    put32(p + 32, a->frames);                                /* length */
    put32(p + 36, a->max_chunk);
    put32(p + 40, 0xFFFFFFFFu);                              /* quality */
    put16(p + 52, a->w);                                     /* rcFrame */
    put16(p + 54, a->h);
    p += 56;

    fourcc(p, "strf"); put32(p + 4, strf_size); p += 8;
    put32(p + 0, 40);
    put32(p + 4, a->w);
    put32(p + 8, a->h);                                      /* bottom-up */
    put16(p + 12, 1);
    put16(p + 14, 8);
    put32(p + 16, BI_RLE8);
    put32(p + 20, a->w * a->h);
    put32(p + 32, 256);
    p += 40;
    for (unsigned i = 0; i < 256; i++, p += 4) {             /* RGBQUAD: B G R 0 */
        uint32_t c = a->have_pal ? a->first_pal[i] : 0;
        p[0] = (uint8_t)c; p[1] = (uint8_t)(c >> 8); p[2] = (uint8_t)(c >> 16);
    }

    if (a->audio_rate) {
        fourcc(p, "LIST"); put32(p + 4, astrl_size); fourcc(p + 8, "strl"); p += 12;
        fourcc(p, "strh"); put32(p + 4, 56); p += 8;
        fourcc(p + 0, "auds");
        put32(p + 20, block);                                /* scale */
        put32(p + 24, a->audio_rate * block);                /* rate: bytes/s */
        put32(p + 32, a->audio_frames);                      /* length in blocks */
        put32(p + 36, a->max_audio_chunk);
        put32(p + 40, 0xFFFFFFFFu);
        put32(p + 44, block);                                /* sample size */
        p += 56;
        fourcc(p, "strf"); put32(p + 4, 18); p += 8;
        put16(p + 0, 1);                                     /* WAVE_FORMAT_PCM */
        put16(p + 2, a->audio_channels);
        put32(p + 4, a->audio_rate);
        put32(p + 8, a->audio_rate * block);
        put16(p + 12, block);
        put16(p + 14, 16);
        put16(p + 16, 0);
        p += 18;
    }

    uint32_t used = (uint32_t)(p - h);
    uint32_t junk = AVI_HEADER_SIZE - 12 - used - 8;
    fourcc(p, "JUNK"); put32(p + 4, junk); p += 8 + junk;
    fourcc(p, "LIST"); put32(p + 4, movi_size); fourcc(p + 8, "movi");
}

int avi_begin(avi_t *a, avi_io_t io, avi_io_t idx, unsigned w, unsigned h,
              uint32_t rate, uint32_t scale, uint32_t audio_rate, unsigned audio_channels) {
    memset(a, 0, sizeof(*a));
    a->io = io;
    a->idx = idx;
    a->w = w;
    a->h = h;
    a->rate = rate;
    a->scale = scale;
    a->audio_rate = audio_rate;
    a->audio_channels = audio_channels ? audio_channels : 2;
    static uint8_t hdr[AVI_HEADER_SIZE];
    build_header(a, hdr, 4, 0);
    return wr(a, hdr, AVI_HEADER_SIZE);
}

int avi_palette(avi_t *a, unsigned first, unsigned count, const uint32_t *rgb) {
    if (count == 0) return a->error;
    if (!a->have_pal) {
        for (unsigned i = 0; i < count; i++) a->first_pal[first + i] = rgb[i];
        if (first == 0 && count == 256) a->have_pal = true;
    }
    uint8_t buf[8 + 4 + 1024];
    uint32_t len = 4 + 4 * count;
    fourcc(buf, "00pc");
    put32(buf + 4, len);
    buf[8] = (uint8_t)first;
    buf[9] = (uint8_t)(count & 0xFF);                        /* 0 = 256 */
    put16(buf + 10, 0);
    for (unsigned i = 0; i < count; i++) {                   /* PALETTEENTRY: R G B flags */
        uint8_t *e = buf + 12 + 4 * i;
        e[0] = (uint8_t)(rgb[i] >> 16); e[1] = (uint8_t)(rgb[i] >> 8); e[2] = (uint8_t)rgb[i]; e[3] = 0;
    }
    index_add(a, "00pc", AVIIF_NO_TIME, a->pos, len);
    return wr(a, buf, 8 + len);
}

int avi_frame(avi_t *a, const uint8_t *data, uint32_t len, bool key) {
    uint8_t h[8];
    fourcc(h, "00dc");
    put32(h + 4, len);
    index_add(a, "00dc", key ? AVIIF_KEYFRAME : 0, a->pos, len);
    wr(a, h, 8);
    wr(a, data, len);
    if (len & 1) wr(a, "", 1);
    if (len > a->max_chunk) a->max_chunk = len;
    a->frames++;
    return a->error;
}

int avi_audio(avi_t *a, const int16_t *samples, uint32_t frames) {
    if (!a->audio_rate || !frames) return a->error;
    uint32_t len = frames * 2u * a->audio_channels;
    uint8_t h[8];
    fourcc(h, "01wb");
    put32(h + 4, len);
    index_add(a, "01wb", AVIIF_KEYFRAME, a->pos, len);
    wr(a, h, 8);
    wr(a, samples, len);                /* the RP2350 and PCs are little endian */
    if (len > a->max_audio_chunk) a->max_audio_chunk = len;
    a->audio_frames += frames;
    return a->error;
}

int avi_end(avi_t *a) {
    uint32_t movi_end = a->pos;
    /* idx1: copy the temporary index back */
    if (a->idx_fill && !a->error) a->error = a->idx.write(a->idx.h, a->idx_buf, a->idx_fill);
    uint8_t h[8];
    fourcc(h, "idx1");
    put32(h + 4, a->idx_entries * 16u);
    wr(a, h, 8);
    if (!a->error) a->error = a->idx.seek(a->idx.h, 0);
    for (uint32_t left = a->idx_entries * 16u; left && !a->error; ) {
        uint32_t n = left > sizeof(a->idx_buf) ? sizeof(a->idx_buf) : left;
        a->error = a->idx.read(a->idx.h, a->idx_buf, n);
        if (!a->error) wr(a, a->idx_buf, n);
        left -= n;
    }
    uint32_t size = a->pos;
    /* patch the header: sizes, frame counts, first palette */
    static uint8_t hdr[AVI_HEADER_SIZE];
    build_header(a, hdr, movi_end - MOVI_FOURCC_POS, size - 8);
    if (!a->error) a->error = a->io.seek(a->io.h, 0);
    if (!a->error) a->error = a->io.write(a->io.h, hdr, AVI_HEADER_SIZE);
    return a->error;
}
