/*
 * Unit tests of the encoder side: videnc.c round trip through an RLE8
 * decoder (exact colours, delta frames, palette growth, cube fallback),
 * plus the snoop timing (frame sync, line interrupts on /INT), and an AVI
 * with sound (written to build-host/test_audio.avi for ffmpeg checks).
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "avi.h"
#include "capture.h"
#include "snoop.h"
#include "videnc.h"

static int failures;
#define CHECK(c, ...) do { if (!(c)) { failures++; printf("FAIL %s:%d: ", __FILE__, __LINE__); \
                                       printf(__VA_ARGS__); printf("\n"); } } while (0)

/* ---- reference RLE8 decoder (bottom-up, delta frames keep pixels) ---- */
static uint8_t dec[VIDENC_MAX_W * VIDENC_MAX_H];
static uint16_t dec_pal[256];

static int rle8_decode(const uint8_t *d, uint32_t len, unsigned w, unsigned h) {
    int x = 0, y = (int)h - 1;
    uint32_t i = 0;
    while (i + 1 < len) {
        uint8_t a = d[i++], b = d[i++];
        if (a) {
            for (unsigned k = 0; k < a; k++, x++) {
                if (x >= (int)w || y < 0) return -1;
                dec[y * w + x] = b;
            }
        } else if (b == 0) { x = 0; y--; }
        else if (b == 1) { return 0; }
        else if (b == 2) { x += d[i]; y -= d[i + 1]; i += 2; }
        else {
            for (unsigned k = 0; k < b; k++, x++) {
                if (x >= (int)w || y < 0) return -1;
                dec[y * w + x] = d[i + k];
            }
            i += b + (b & 1);
        }
    }
    return -2;              /* no end of bitmap */
}

static uint8_t prev[VIDENC_MAX_W * VIDENC_MAX_H];
static uint8_t out[VIDENC_FRAME_MAX(VIDENC_MAX_W, VIDENC_MAX_H)];
static videnc_t enc;
static uint16_t pic[VIDENC_MAX_H][VIDENC_MAX_W];

static unsigned dist(uint16_t a, uint16_t b) {
    int dr = ((a >> 10) & 31) - ((b >> 10) & 31), dg = ((a >> 5) & 31) - ((b >> 5) & 31),
        db = (a & 31) - (b & 31);
    return (unsigned)(abs(dr) + abs(dg) + abs(db));  /* L1 */
}

/* encode pic, decode, compare; returns worst colour distance */
static unsigned round_trip(unsigned w, unsigned h, bool force_key, uint32_t *bytes, bool *key) {
    videnc_begin_frame(&enc, out, sizeof(out), force_key);
    for (unsigned y = 0; y < h; y++) videnc_row(&enc, y, pic[y], w);
    videnc_frame_t f;
    videnc_end_frame(&enc, &f);
    for (unsigned i = 0; i < f.pal_count; i++) dec_pal[f.pal_first + i] = f.pal[f.pal_first + i];
    int r = rle8_decode(f.data, f.len, w, h);
    CHECK(r == 0, "decode error %d", r);
    unsigned worst = 0;
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            unsigned d = dist(dec_pal[dec[y * w + x]], pic[y][x]);
            if (d > worst) worst = d;
        }
    if (bytes) *bytes = f.len;
    if (key) *key = f.key;
    return worst;
}

static void test_videnc(void) {
    const unsigned w = 256, h = 212;
    videnc_init(&enc, w, h, prev, 60);
    srand(1);
    /* 1: 16-colour picture with runs and noise */
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++)
            pic[y][x] = (uint16_t)(((x / 8 + y / 8) & 1) ? 0x7C00u + (x & 15) : (unsigned)(rand() % 16) * 0x421u);
    uint32_t n;
    bool key;
    unsigned d;
    CHECK(round_trip(w, h, false, &n, &key) == 0, "frame 1 not exact");
    CHECK(key, "first frame must be a key frame");
    /* 2: unchanged -> end of bitmap only */
    CHECK(round_trip(w, h, false, &n, &key) == 0 && n == 2 && !key, "static frame: %u bytes", n);
    /* 3: small change with a new colour: delta frame with palette growth */
    for (unsigned y = 50; y < 60; y++)
        for (unsigned x = 100; x < 120; x++) pic[y][x] = 0x1234;
    d = round_trip(w, h, false, &n, &key);
    CHECK(d == 0 && !key && n < 200, "delta: %u bytes, distance %u, key %d", n, d, key);
    /* 4: 256-colour picture (SCREEN 8 like) stays exact */
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) {
            unsigned c = (x + y * 3) & 255;
            pic[y][x] = (uint16_t)(((c >> 2) & 7) << 12 | ((c >> 5) << 7) | (c & 3) << 3);
        }
    d = round_trip(w, h, true, &n, &key);
    CHECK(d == 0 && key, "256 colours: distance %u", d);
    for (int k = 0; k < 5; k++) CHECK(round_trip(w, h, false, &n, &key) == 0, "256 colours repeat");
    /* 5: YJK-like gradient (thousands of colours): first frame approximates,
     *    the next key frame switches to the colour cube */
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++)
            pic[y][x] = (uint16_t)((x >> 3) << 10 | (y * 31 / h) << 5 | ((x + y) & 31));
    d = round_trip(w, h, false, &n, &key);
    printf("  overflow frame: distance %u\n", d);
    d = round_trip(w, h, false, &n, &key);
    CHECK(key && enc.cube && d <= 12, "cube frame: key %d cube %d distance %u", key, enc.cube, d);
    /* 6: back to few colours: next key frame leaves the cube */
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < w; x++) pic[y][x] = (uint16_t)((x / 32) * 0x0841);
    round_trip(w, h, false, &n, &key);
    d = round_trip(w, h, true, &n, &key);
    CHECK(d == 0 && !enc.cube, "palette after cube: distance %u cube %d", d, enc.cube);
    /* 7: 512-dot rows into a 256 canvas and 256 into 512 */
    videnc_init(&enc, 512, h, prev, 60);
    for (unsigned y = 0; y < h; y++)
        for (unsigned x = 0; x < 512; x++) pic[y][x] = (uint16_t)((x & 1) ? 0x001Fu : 0x7C00u);
    CHECK(round_trip(512, h, false, &n, &key) == 0, "512 wide");
    printf("  512 wide alternating dots: %u bytes\n", n);
    /* 8: the worst row for the encoder: 3 changed dots (each different, so a
     * literal of 3 plus its pad) then 4 unchanged ones, over and over. The
     * skip code makes this 10 bytes per 7 dots: more than the 5/4 of a
     * plain row. A row bigger than VIDENC_ROW_MAX overflows put_row's buffer
     * (it did: a hard fault in the middle of a recording at 512 dots). */
    static const uint16_t worst3[3] = { 0x001F, 0x03E0, 0x7C00 };
    for (unsigned w2 = 256; w2 <= 512; w2 *= 2) {
        videnc_init(&enc, w2, h, prev, 600);
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w2; x++) pic[y][x] = 0;
        round_trip(w2, h, true, &n, &key);                  /* the reference picture */
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w2; x++) pic[y][x] = x % 7 < 3 ? worst3[x % 7] : 0;
        CHECK(round_trip(w2, h, false, &n, &key) == 0, "worst row, %u wide", w2);
        CHECK(n / h <= VIDENC_ROW_MAX(w2), "worst row at %u dots: %u bytes per row, VIDENC_ROW_MAX is %u",
              w2, n / h, (unsigned)VIDENC_ROW_MAX(w2));
        printf("  worst delta row, %u wide: %u bytes (VIDENC_ROW_MAX %u)\n", w2, n / h, (unsigned)VIDENC_ROW_MAX(w2));
    }
}

/* ---- the video's width follows the screen mode (width=auto) ---- */
static capture_slot_t *fw_slot;
static capture_slot_t *fw_get(void *ctx) { (void)ctx; return fw_slot; }
static void fw_put(void *ctx, capture_slot_t *s) { (void)ctx; (void)s; }

/* one whole picture of the MSX VDP in the mode given by R#0 / R#1 */
static void fw_frame(capture_t *c, unsigned f, unsigned r0, unsigned r1) {
    snoop_line_t l;
    memset(&l, 0, sizeof(l));
    l.height = 212;
    l.frame = f;
    l.chip = SNOOP_CHIP_MSX;
    l.v.regs[0] = (uint8_t)r0;
    l.v.regs[1] = (uint8_t)r1;
    for (unsigned y = 0; y <= 212; y++) {
        l.line = (uint16_t)y;
        capture_line(c, &l);
    }
}

static void test_follow_width(void) {
    static uint8_t fw_vram[V9968_VRAM_SIZE_V58];
    static uint8_t fw_prev[VIDENC_MAX_W * VIDENC_MAX_H];
    static videnc_t fw_enc;
    static capture_t c;
    capture_init(&c, fw_vram, NULL, &fw_enc, fw_prev);
    c.slot_cap = VIDENC_FRAME_MAX(VIDENC_MAX_W, CAPTURE_VIDEO_H);
    fw_slot = malloc(sizeof(capture_slot_t) + c.slot_cap);
    c.slot_get = fw_get;
    c.slot_put = fw_put;
    enum { G4 = 0x06, G5 = 0x08 };                 /* R#0: SCREEN 5 (256 dots), SCREEN 6 (512) */
    unsigned f = 0;
    c.follow_width = true;
    capture_rec_start(&c, 256, CAPTURE_VIDEO_H, 1, 1, 60);
    for (int i = 0; i < 5; i++) fw_frame(&c, f++, G4, 0x60);
    CHECK(c.rec == REC_ON && !c.resize_pending, "256 dots, in a 256 mode: the recording goes on");
    /* a flicker into the other mode, shorter than CAPTURE_FOLLOW_FRAMES: no new file */
    for (int i = 0; i < 10; i++) fw_frame(&c, f++, G5, 0x60);
    for (int i = 0; i < 5; i++) fw_frame(&c, f++, G4, 0x60);
    for (int i = 0; i < 10; i++) fw_frame(&c, f++, G5, 0x60);
    CHECK(c.rec == REC_ON && !c.resize_pending, "a short flicker into 512 dots: no new file");
    /* a mode that stays: the recording stops, asking for the new width */
    for (unsigned i = 0; i < CAPTURE_FOLLOW_FRAMES - 11; i++) fw_frame(&c, f++, G5, 0x60);
    CHECK(c.rec == REC_ON && !c.resize_pending, "one frame short of the limit");
    fw_frame(&c, f++, G5, 0x60);
    CHECK(c.rec == REC_STOPPED && c.resize_pending && c.resize_w == 512, "512 dots for good: rec %d width %u",
          c.rec, c.resize_w);
    /* the next file at 512 dots: the same mode goes on without a request */
    c.resize_pending = false;
    capture_rec_start(&c, 512, CAPTURE_VIDEO_H, 1, 1, 60);
    for (int i = 0; i < 60; i++) fw_frame(&c, f++, G5, 0x60);
    CHECK(c.rec == REC_ON && !c.resize_pending, "512 dots in a 512 mode: the recording goes on");
    /* a width set by hand never follows */
    c.follow_width = false;
    for (int i = 0; i < 60; i++) fw_frame(&c, f++, G4, 0x60);
    CHECK(c.rec == REC_ON && !c.resize_pending, "fixed width: no new file");
    free(fw_slot);
    printf("  follows a stable mode, not a flicker, not a fixed width\n");
}

/* ---- snoop timing ---- */
static unsigned lines_seen, frames_seen;
static void count_line(void *ctx, snoop_t *s, unsigned line) {
    (void)ctx;
    if (line == snoop_height(s)) frames_seen++;
    else lines_seen++;
}

static uint8_t vram[V9990_VRAM_SIZE];

static void reg(snoop_t *s, unsigned r, uint8_t v) {
    snoop_io(s, 1, false, v);
    snoop_io(s, 1, false, (uint8_t)(0x80 | r));
}

static void test_snoop(void) {
    snoop_t s;
    snoop_init(&s, vram, count_line, NULL);
    reg(&s, 1, 0x60);               /* display on, IE0 */
    reg(&s, 9, 0x80);               /* 212 lines, NTSC */
    reg(&s, 0, 0x16);               /* IE1 + G4 */
    reg(&s, 19, 100);
    const uint32_t frame = SNOOP_LINES_NTSC * SNOOP_CLK_PER_LINE;
    uint32_t t0 = 12345;            /* vblank edge = end of line 211 */
    for (int f = 0; f < 20; f++) {
        uint32_t vb = t0 + (uint32_t)f * frame + (uint32_t)(f * 3);     /* slight drift */
        uint32_t li = vb - (212 - 101) * SNOOP_CLK_PER_LINE;             /* line interrupt */
        snoop_int_edge(&s, li);
        snoop_int_edge(&s, vb);
    }
    snoop_advance(&s, t0 + 20 * frame);
    printf("  frames %u lines %u resyncs %u ignored %u\n", frames_seen, lines_seen, s.resyncs, s.int_ignored);
    CHECK(frames_seen == 20, "frames %u", frames_seen);
    CHECK(lines_seen >= 19 * 212 && lines_seen <= 20 * 212 + 212, "lines %u", lines_seen);
    CHECK(s.int_ignored >= 19, "line interrupts must be ignored (%u)", s.int_ignored);
    /* phase follows the edges: we are at line 212 + 262... modulo */
    CHECK(s.locked, "not locked");
}

/* V9990: the MSX VDP's frame interrupts (not acknowledged at the V9990) and
 * the V9990's own (acknowledged by a P#6 write) share /INT with different
 * phases; the snooper must follow the V9990's. */
static void gfx_line(void *ctx, snoop_t *s, unsigned line) {
    (void)ctx;
    if (line == snoop_height(s)) frames_seen++;
}

static void gfx_reg(snoop_t *s, unsigned r, uint8_t v) {
    snoop_io(s, 4, false, (uint8_t)r);          /* P#4 select */
    snoop_io(s, 3, false, v);                   /* P#3 data */
}

static void test_snoop_v9990(void) {
    static snoop_t s;
    snoop_init(&s, vram, gfx_line, NULL);
    snoop_set_chip(&s, SNOOP_CHIP_V9990, vram, NULL);
    gfx_reg(&s, 6, 0x80);           /* bitmap B1 */
    gfx_reg(&s, 7, 0x00);           /* NTSC, 212 lines */
    gfx_reg(&s, 8, 0x80);           /* display on */
    gfx_reg(&s, 9, 0x01);           /* IEV */
    frames_seen = 0;
    const uint32_t frame = SNOOP_LINES_NTSC * SNOOP_CLK_PER_LINE;
    uint32_t t0 = 50000, vb = 0;
    for (int f = 0; f < 30; f++) {
        uint32_t msx = t0 + (uint32_t)f * frame;                        /* MSX VDP */
        vb = t0 + 90 * SNOOP_CLK_PER_LINE + (uint32_t)f * (frame + 2);  /* V9990, drifting */
        snoop_advance(&s, msx);
        snoop_int_edge(&s, msx);
        snoop_advance(&s, msx + 300);
        snoop_io(&s, 0, true, 0);                                       /* unrelated read */
        snoop_advance(&s, vb);
        snoop_int_edge(&s, vb);
        snoop_advance(&s, vb + 500);                                    /* handler */
        snoop_io(&s, 6, false, 0x01);                                   /* acknowledge VI */
    }
    snoop_advance(&s, vb + 1000);
    /* the last V9990 edge was the start of line 212 */
    uint32_t since = s.line_clk - vb;
    printf("  V9990: frames %u acks %u resyncs %u ignored %u, line %u at edge + %u\n",
           frames_seen, s.acks, s.resyncs, s.int_ignored, s.line, since);
    CHECK(s.acks == 30, "acks %u", s.acks);
    CHECK(s.locked, "not locked");
    CHECK(since % SNOOP_CLK_PER_LINE == 0 && s.line == 212 + since / SNOOP_CLK_PER_LINE,
          "phase: line %u at edge + %u", s.line, since);
    CHECK(frames_seen >= 29 && frames_seen <= 31, "frames %u", frames_seen);
}

/* MSX VDP -> built-in V9968 at 98h: the state followed since power-on is
 * kept (VRAM, registers, palette, scan phase), then the V9968 ports work. */
static uint8_t vram2[V9968_VRAM_SIZE];
static geo3d_t geo;

static void test_promote_v9968(void) {
    static snoop_t s;
    snoop_init(&s, vram, NULL, NULL);
    reg(&s, 1, 0x60);
    reg(&s, 9, 0x80);
    reg(&s, 14, 0x01);                          /* VRAM 0x4000 + 0x123 */
    snoop_io(&s, 1, false, 0x23);
    snoop_io(&s, 1, false, 0x40 | 0x01);
    for (int i = 0; i < 16; i++) snoop_io(&s, 0, false, (uint8_t)(0xA0 + i));
    reg(&s, 16, 3);                             /* palette 3 */
    snoop_io(&s, 2, false, 0x70);
    snoop_io(&s, 2, false, 0x05);
    snoop_advance(&s, 100000);
    snoop_int_edge(&s, 100000);
    unsigned line = s.line;
    uint32_t line_clk = s.line_clk;
    uint16_t pal3 = s.vdp.palette[3];

    memset(vram2, 0x55, sizeof(vram2));
    snoop_promote_v9968(&s, vram2, &geo);
    CHECK(s.chip == SNOOP_CHIP_V9968, "chip %d", s.chip);
    CHECK(!memcmp(vram2 + 0x4123, "\xA0\xA1\xA2\xA3", 4), "VRAM kept");
    CHECK(vram2[V9968_VRAM_SIZE_V58] == 0 && vram2[V9968_VRAM_SIZE - 1] == 0, "upper VRAM cleared");
    CHECK(s.vdp.regs[1] == 0x60 && s.vdp.regs[9] == 0x80, "registers kept");
    CHECK(s.vdp.palette[3] == pal3, "palette kept");
    CHECK(s.line == line && s.line_clk == line_clk && s.locked, "scan phase kept");
    CHECK(s.vdp.vram_mask == V9968_VRAM_SIZE - 1u && s.vdp.geo == &geo, "V9968 setup");

    /* V9968 extensions through the 8-port block: unlock (port 4), R#21 = 0
     * (V9968 mode), R#20; VRAM above 128KB; geo3d answers on port 5 */
    snoop_io(&s, 4, false, 0x00);
    reg(&s, 21, 0x00);
    reg(&s, 20, 0x08);
    CHECK(s.vdp.regs[21] == 0 && s.vdp.regs[20] == 0x08, "R#20/R#21 after unlock: %02X %02X",
          s.vdp.regs[20], s.vdp.regs[21]);
    reg(&s, 14, 0x0C);                          /* VRAM 0x30000 */
    snoop_io(&s, 1, false, 0x00);
    snoop_io(&s, 1, false, 0x40);
    snoop_io(&s, 0, false, 0x77);
    CHECK(vram2[0x30000] == 0x77, "VRAM above 128KB: %02X", vram2[0x30000]);
    CHECK(v9968_peek_port(&s.vdp, 5) != 0xFF, "geo3d status");
    printf("  promote: VRAM, registers, palette, phase kept; V9968 ports work\n");
}

/* ---- AVI with sound: 120 NTSC frames + 440Hz (L) / 880Hz (R) at the
 * nominal 46875Hz, header rate patched to the "measured" 46870Hz ---- */
static int fw(void *h, const void *d, uint32_t n) { return fwrite(d, 1, n, h) == n ? 0 : -1; }
static int fr(void *h, void *d, uint32_t n) { return fread(d, 1, n, h) == n ? 0 : -1; }
static int fs(void *h, uint32_t pos) { return fseek(h, (long)pos, SEEK_SET); }

static void test_avi_audio(const char *path) {
    FILE *f = fopen(path, "w+b"), *ix = tmpfile();
    CHECK(f && ix, "cannot create %s", path);
    if (!f || !ix) return;
    avi_t a;
    avi_io_t io = { f, fw, fr, fs }, iio = { ix, fw, fr, fs };
    const unsigned w = 256, h = 212, frames = 120, rate = 46875;
    const double fps = 21477270.0 / (1368.0 * 262.0);
    avi_begin(&a, io, iio, w, h, 21477270u, 1368u * 262u, rate, 2);
    videnc_init(&enc, w, h, prev, 60);
    static int16_t pcm[2 * 2000];
    uint64_t done = 0;
    for (unsigned n = 0; n < frames; n++) {
        uint64_t upto = (uint64_t)((n + 1) * rate / fps);       /* samples up to the frame end */
        uint32_t k = (uint32_t)(upto - done);
        for (uint32_t i = 0; i < k; i++) {
            double t = (double)(done + i) / rate;
            pcm[2 * i] = (int16_t)(12000 * sin(2 * M_PI * 440 * t));
            pcm[2 * i + 1] = (int16_t)(12000 * sin(2 * M_PI * 880 * t));
        }
        avi_audio(&a, pcm, k);
        done = upto;
        for (unsigned y = 0; y < h; y++)
            for (unsigned x = 0; x < w; x++) pic[y][x] = (uint16_t)(((x + n * 2) / 32 & 7) * 0x0C63);
        videnc_begin_frame(&enc, out, sizeof(out), false);
        for (unsigned y = 0; y < h; y++) videnc_row(&enc, y, pic[y], w);
        videnc_frame_t fr_;
        videnc_end_frame(&enc, &fr_);
        if (fr_.pal_count) {
            uint32_t rgb[256];
            for (unsigned i = 0; i < fr_.pal_count; i++) rgb[i] = videnc_c15_to_rgb(fr_.pal[fr_.pal_first + i]);
            avi_palette(&a, fr_.pal_first, fr_.pal_count, rgb);
        }
        avi_frame(&a, fr_.data, fr_.len, fr_.key);
    }
    avi_set_audio_rate(&a, 46870);
    CHECK(avi_end(&a) == 0, "avi_end failed");
    CHECK(a.audio_frames == done && a.frames == frames, "counts %u/%u", a.audio_frames, a.frames);
    fclose(f);
    fclose(ix);
    printf("  %s: %u frames, %u audio samples\n", path, a.frames, a.audio_frames);
}

int main(int argc, char **argv) {
    printf("follow width\n");
    test_follow_width();
    printf("videnc\n");
    test_videnc();
    printf("snoop\n");
    test_snoop();
    test_snoop_v9990();
    test_promote_v9968();
    printf("avi with audio\n");
    test_avi_audio(argc > 1 ? argv[1] : "test_audio.avi");
    printf(failures ? "%d FAILURES\n" : "all tests passed\n", failures);
    return failures != 0;
}
