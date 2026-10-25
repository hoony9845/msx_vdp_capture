/*
 * PNG writer (see png.h). One IDAT chunk whose length is known up front:
 * the zlib stream is 2 + raw + 5 per stored block + 4 bytes.
 */
#include <string.h>
#include "png.h"

#define BLOCK_MAX 65535u
#define ROW_MAX   (1u + 3u * 1024u)

static uint32_t crc_table[256];

static void crc_init(void) {
    if (crc_table[1]) return;
    for (uint32_t n = 0; n < 256; n++) {
        uint32_t c = n;
        for (int k = 0; k < 8; k++) c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
        crc_table[n] = c;
    }
}

static uint32_t crc_update(uint32_t crc, const uint8_t *p, uint32_t n) {
    while (n--) crc = crc_table[(crc ^ *p++) & 0xFF] ^ (crc >> 8);
    return crc;
}

typedef struct {
    png_write_fn write;
    void *h;
    uint32_t crc;
    int err;
} out_t;

static void out(out_t *o, const void *d, uint32_t n) {
    if (o->err) return;
    o->crc = crc_update(o->crc, d, n);
    o->err = o->write(o->h, d, n);
}

static void be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
}

static void chunk_start(out_t *o, const char *type, uint32_t len) {
    uint8_t b[8];
    be32(b, len);
    memcpy(b + 4, type, 4);
    if (!o->err) o->err = o->write(o->h, b, 4);
    o->crc = 0xFFFFFFFFu;
    out(o, b + 4, 4);
}

static void chunk_end(out_t *o) {
    uint8_t b[4];
    be32(b, o->crc ^ 0xFFFFFFFFu);
    if (!o->err) o->err = o->write(o->h, b, 4);
}

int png_write(png_write_fn write, void *h, unsigned w, unsigned hgt,
              png_row_fn row, void *ctx) {
    static uint8_t line[ROW_MAX];
    crc_init();
    if (w == 0 || 1u + 3u * w > ROW_MAX) return -1;
    out_t o = { write, h, 0, 0 };

    static const uint8_t sig[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1A, '\n' };
    o.err = write(h, sig, 8);

    uint8_t ihdr[13];
    be32(ihdr, w);
    be32(ihdr + 4, hgt);
    ihdr[8] = 8;        /* bit depth */
    ihdr[9] = 2;        /* RGB */
    ihdr[10] = ihdr[11] = ihdr[12] = 0;
    chunk_start(&o, "IHDR", 13);
    out(&o, ihdr, 13);
    chunk_end(&o);

    uint32_t stride = 1u + 3u * w;
    uint32_t raw = stride * hgt;
    uint32_t blocks = (raw + BLOCK_MAX - 1) / BLOCK_MAX;
    chunk_start(&o, "IDAT", 2 + raw + 5 * blocks + 4);
    static const uint8_t zhdr[2] = { 0x78, 0x01 };
    out(&o, zhdr, 2);

    uint32_t s1 = 1, s2 = 0;            /* Adler-32 */
    uint32_t left = raw, block_left = 0;
    for (unsigned y = 0; y < hgt; y++) {
        line[0] = 0;                    /* filter: none */
        row(ctx, y, line + 1);
        for (uint32_t i = 0; i < stride; i++) {
            s1 += line[i];
            if (s1 >= 65521) s1 -= 65521;
            s2 += s1;
            if (s2 >= 65521) s2 -= 65521;
        }
        uint32_t done = 0;
        while (done < stride) {
            if (block_left == 0) {
                block_left = left > BLOCK_MAX ? BLOCK_MAX : left;
                uint8_t bh[5] = { (uint8_t)(left == block_left), (uint8_t)block_left,
                                  (uint8_t)(block_left >> 8), (uint8_t)~block_left,
                                  (uint8_t)(~block_left >> 8) };
                out(&o, bh, 5);
            }
            uint32_t n = stride - done < block_left ? stride - done : block_left;
            out(&o, line + done, n);
            done += n;
            block_left -= n;
            left -= n;
        }
    }
    uint8_t ad[4];
    be32(ad, s2 << 16 | s1);
    out(&o, ad, 4);
    chunk_end(&o);

    chunk_start(&o, "IEND", 0);
    chunk_end(&o);
    return o.err;
}
