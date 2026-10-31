/*
 * Replays a recorded VDP port trace through the capture pipeline of the
 * firmware (snoop.c -> capture.c -> videnc.c / avi.c / png.c) on the PC.
 *
 *   replay <trace.txt> <out_dir> [--avi file.avi] [--fps-div n] [--width 256|512]
 *
 * Trace lines (Z80 clock counts, 3.58MHz; see tools/test/record.tcl):
 *   w <port> <value> <clk>   OUT to port 98h-9Bh
 *   r <port> <clk>           IN from port 98h-9Bh
 *   i <clk>                  /INT asserted (VDP frame or line interrupt)
 *   s <name> <clk>           reference screenshot taken here: we write
 *                            <out_dir>/<name>.png from the last whole frame
 *
 * Every frame is captured as a screenshot internally so that the picture
 * at any trace position is available. With --avi the whole run is also
 * recorded the way the cartridge does it.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "avi.h"
#include "capture.h"
#include "png.h"
#include "snoop.h"

static uint8_t vram[V9968_VRAM_SIZE];
static uint16_t shot_buf[CAPTURE_SHOT_W * CAPTURE_SHOT_H];
static uint16_t last_frame[CAPTURE_SHOT_W * CAPTURE_SHOT_H];
static unsigned last_w, last_h;
static uint8_t enc_prev[VIDENC_MAX_W * VIDENC_MAX_H];
static videnc_t enc;
static snoop_t snoop;
static capture_t cap;

static capture_slot_t *slot;
static bool slot_busy;
static avi_t avi;
static bool recording;
static FILE *avi_f, *idx_f;
static uint32_t frames_written;

/* ---- file io for avi.c ---- */
static int f_write(void *h, const void *d, uint32_t n) { return fwrite(d, 1, n, h) == n ? 0 : -1; }
static int f_read(void *h, void *d, uint32_t n) { return fread(d, 1, n, h) == n ? 0 : -1; }
static int f_seek(void *h, uint32_t pos) { return fseek(h, (long)pos, SEEK_SET); }

/* ---- capture callbacks ---- */
static capture_slot_t *slot_get(void *ctx) {
    (void)ctx;
    if (slot_busy) return NULL;
    slot_busy = true;
    return slot;
}

static void slot_put(void *ctx, capture_slot_t *s) {
    (void)ctx;
    if (recording) {
        if (s->pal_count) {
            uint32_t rgb[256];
            for (unsigned i = 0; i < s->pal_count; i++) rgb[i] = videnc_c15_to_rgb(s->pal[s->pal_first + i]);
            avi_palette(&avi, s->pal_first, s->pal_count, rgb);
        }
        static const uint8_t repeat[2] = { 0, 1 };
        for (unsigned k = 0; k < s->repeats_before; k++) avi_frame(&avi, repeat, 2, false);
        avi_frame(&avi, s->data + s->offset, s->len, s->key);
        frames_written++;
    }
    slot_busy = false;
}

static char pending_shot[128];
static const char *out_dir;
static bool shot_next;          /* --shot-next: the frame after the trace position */
static void write_shot(const char *dir, const char *name);

static void on_line(void *ctx, snoop_t *s, unsigned line) {
    (void)ctx;
    snoop_line_t l;
    snoop_capture_line(s, line, &l);
    capture_line(&cap, &l);
    if (cap.shot == SHOT_READY) {
        memcpy(last_frame, shot_buf, sizeof(last_frame));
        last_w = capture_shot_width(&cap);
        last_h = cap.shot_h;
        cap.shot = SHOT_IDLE;
        capture_shot_request(&cap);     /* capture every frame */
        if (pending_shot[0]) {
            write_shot(out_dir, pending_shot);
            pending_shot[0] = 0;
        }
    }
    if (cap.shot == SHOT_IDLE) capture_shot_request(&cap);
}

/* ---- png ---- */
typedef struct { const uint16_t *buf; unsigned w; } png_src_t;

static void png_row(void *ctx, unsigned y, uint8_t *rgb) {
    const png_src_t *p = ctx;
    const uint16_t *row = p->buf + y * CAPTURE_SHOT_W;
    unsigned step = p->w == 256 ? 2 : 1;
    for (unsigned x = 0; x < p->w; x++) {
        uint32_t c = videnc_c15_to_rgb(row[x * step]);
        rgb[3 * x] = (uint8_t)(c >> 16);
        rgb[3 * x + 1] = (uint8_t)(c >> 8);
        rgb[3 * x + 2] = (uint8_t)c;
    }
}

static void write_shot(const char *dir, const char *name) {
    if (!last_h) return;
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    png_src_t src = { last_frame, last_w };
    png_write(f_write, f, last_w, last_h, png_row, &src);
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <trace.txt> <out_dir> [--avi f.avi] [--fps-div n] [--width w]\n", argv[0]);
        return 1;
    }
    const char *avi_path = NULL;
    unsigned fps_div = 1, width = 0;
    for (int i = 3; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--avi")) avi_path = argv[++i];
        else if (!strcmp(argv[i], "--fps-div")) fps_div = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--width")) width = (unsigned)atoi(argv[++i]);
    }
    for (int i = 3; i < argc; i++) if (!strcmp(argv[i], "--shot-next")) shot_next = true;
    out_dir = argv[2];
    FILE *in = fopen(argv[1], "r");
    if (!in) { perror(argv[1]); return 1; }

    capture_init(&cap, vram, shot_buf, &enc, enc_prev);
    cap.slot_get = slot_get;
    cap.slot_put = slot_put;
    cap.slot_cap = VIDENC_FRAME_MAX(VIDENC_MAX_W, VIDENC_MAX_H);
    slot = malloc(sizeof(capture_slot_t) + cap.slot_cap);
    snoop_init(&snoop, vram, on_line, NULL);

    char line[256];
    uint32_t clk = 0;
    unsigned waits = 0;
    while (fgets(line, sizeof(line), in)) {
        char op[8], name[128];
        unsigned port, val;
        unsigned long long t;
        if (sscanf(line, "w %x %x %llu", &port, &val, &t) == 3 && line[0] == 'w') {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            while (snoop_io_must_wait(&snoop, port & 3, false, (uint8_t)val)) {
                snoop_cmd_catch_up(&snoop, 1u << 20);
                waits++;
            }
            snoop_io(&snoop, port & 3, false, (uint8_t)val);
        } else if (line[0] == 'r' && sscanf(line, "r %x %llu", &port, &t) == 2) {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            while (snoop_io_must_wait(&snoop, port & 3, true, 0)) {
                snoop_cmd_catch_up(&snoop, 1u << 20);
                waits++;
            }
            snoop_io(&snoop, port & 3, true, 0);
        } else if (line[0] == 'i' && sscanf(line, "i %llu", &t) == 1) {
            clk = (uint32_t)t;
            snoop_int_edge(&snoop, clk);
        } else if (line[0] == 's' && sscanf(line, "%7s %127s %llu", op, name, &t) == 3) {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            if (shot_next) snprintf(pending_shot, sizeof(pending_shot), "%s", name);
            else write_shot(argv[2], name);
            if (avi_path && !recording) {
                /* start recording at the first reference shot */
                avi_f = fopen(avi_path, "w+b");
                idx_f = tmpfile();
                if (!avi_f || !idx_f) { perror(avi_path); return 1; }
                unsigned w = width ? width : (capture_mode_hires(snoop.vdp.regs) ? 512 : 256);
                bool pal = snoop_pal_timing(&snoop);
                avi_io_t io = { avi_f, f_write, f_read, f_seek }, ix = { idx_f, f_write, f_read, f_seek };
                /* 21477270 / 1368 / 262 (313 for PAL) frames per second */
                avi_begin(&avi, io, ix, w, CAPTURE_VIDEO_H, 21477270u,
                          (pal ? 1368u * 313u : 1368u * 262u) * fps_div, 0, 0);
                capture_rec_start(&cap, w, fps_div, 120);
                recording = true;
            }
        }
    }
    if (recording) {
        capture_rec_stop(&cap);
        snoop_advance(&snoop, clk + 3 * SNOOP_LINES_PAL * SNOOP_CLK_PER_LINE);
        avi_end(&avi);
        fclose(avi_f);
        printf("avi: %u frames (%u lost)\n", frames_written, cap.lost_total);
    }
    printf("events %u, frames %u, resyncs %u, int ignored %u, cmd waits %u, lines missed %u\n",
           snoop.events, snoop.frame, snoop.resyncs, snoop.int_ignored, waits, cap.lines_missed);
    return 0;
}
