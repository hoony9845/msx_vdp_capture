/*
 * Replays a recorded VDP port trace through the capture pipeline of the
 * firmware (snoop.c -> capture.c -> videnc.c / avi.c / png.c) on the PC.
 *
 *   replay <trace.txt> <out_dir> [--avi file.avi] [--fps-div n] [--width w]
 *          [--chip msx|v9968|v9990] [--port hex]
 *
 * --chip: the VDP to follow (default: the MSX's own VDP at 98h), --port its
 * base port (default 98h / 88h / 60h). Accesses to other ports are ignored.
 * --switch-at clk: start with the MSX VDP at 98h and change to --chip at
 * this Z80 clock count, as the cartridge does once the SD card is mounted
 * (a V9968 at 98h keeps the state: snoop_promote_v9968).
 * --window B A: also write the B frames before each shot (<name>__o-1 ..)
 * and the A frames after it (<name>__o1 ..): openMSX's screenshot of a
 * cartridge VDP running on its own timing may show a neighbouring frame.
 *
 * Trace lines (Z80 clock counts, 3.58MHz; see tools/test/record.tcl):
 *   w <port> <value> <clk>   OUT to a VDP port
 *   r <port> <clk>           IN from a VDP port
 *   i <clk>                  /INT asserted (any interrupt source)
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
#include <time.h>
#include "avi.h"
#include "capture.h"
#include "png.h"
#include "snoop.h"

static uint8_t vram[V9990_VRAM_SIZE];
static uint8_t vram_ext[V9990_VRAM_SIZE];   /* --switch-at: the new chip's (PSRAM on the cartridge) */
static geo3d_t geo;
static uint16_t shot_buf[CAPTURE_SHOT_DOTS_V9990 > CAPTURE_SHOT_W * CAPTURE_SHOT_H ?
                         CAPTURE_SHOT_DOTS_V9990 : CAPTURE_SHOT_W * CAPTURE_SHOT_H];
static uint16_t last_frame[sizeof(shot_buf) / 2];   /* packed: last_w x last_h */
static unsigned last_w, last_h;
/* --window: previous whole frames, and shots waiting for later frames */
#define WIN_MAX 8
static unsigned win_before, win_after;
static struct { uint16_t *pix; unsigned w, h; } hist[WIN_MAX];   /* hist[0] = newest */
static struct { char name[128]; unsigned left; } after_q[64];
static unsigned after_n;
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

static FILE *avi_map;               /* <out_dir>/avi_map.txt: shot -> AVI frame */
static uint32_t last_avi_frame;     /* AVI frame of the last whole picture */
static char pending_shot[128];
static const char *out_dir;
static double cost_sum, cost_max;
static unsigned long cost_n;
static bool shot_next;          /* --shot-next: the frame after the trace position */
static void write_shot(const char *dir, const char *name);

static void on_line(void *ctx, snoop_t *s, unsigned line) {
    (void)ctx;
    snoop_line_t l;
    snoop_capture_line(s, line, &l);
    struct timespec t0, t1;
    clock_gettime(CLOCK_MONOTONIC, &t0);
    capture_line(&cap, &l);
    clock_gettime(CLOCK_MONOTONIC, &t1);
    if (recording) {                    /* host cost of a line while recording (--cost) */
        double us = (double)(t1.tv_sec - t0.tv_sec) * 1e6 + (double)(t1.tv_nsec - t0.tv_nsec) / 1e3;
        cost_sum += us;
        cost_n++;
        if (us > cost_max) cost_max = us;
    }
    if (cap.shot == SHOT_READY) {
        last_avi_frame = avi.frames ? avi.frames - 1 : 0;
        last_w = capture_shot_width(&cap);
        last_h = cap.shot_h;
        if (win_before) {
            uint16_t *old = hist[WIN_MAX - 1].pix;
            memmove(&hist[1], &hist[0], sizeof(hist[0]) * (WIN_MAX - 1));
            hist[0].pix = old ? old : malloc(sizeof(last_frame));
            memcpy(hist[0].pix, last_frame, sizeof(last_frame));
            hist[0].w = last_w;
            hist[0].h = last_h;
        }
        for (unsigned y = 0; y < last_h; y++) {
            unsigned step;
            static uint16_t tmp[CAPTURE_SHOT_W];
            const uint16_t *row = capture_shot_row(&cap, y, &step, tmp);
            for (unsigned x = 0; x < last_w; x++) last_frame[y * last_w + x] = row[x * step];
        }
        /* shots waiting for frames after their position */
        for (unsigned i = 0; i < after_n; i++) {
            unsigned k = win_after - --after_q[i].left;
            char n2[160];
            snprintf(n2, sizeof(n2), "%s__o%u", after_q[i].name, k);
            write_shot(out_dir, n2);
            if (!after_q[i].left) after_q[i--] = after_q[--after_n];
        }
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
    const uint16_t *row = p->buf + y * p->w;
    for (unsigned x = 0; x < p->w; x++) {
        uint32_t c = videnc_c15_to_rgb(row[x]);
        rgb[3 * x] = (uint8_t)(c >> 16);
        rgb[3 * x + 1] = (uint8_t)(c >> 8);
        rgb[3 * x + 2] = (uint8_t)c;
    }
}

static void write_png(const char *dir, const char *name, const uint16_t *pix, unsigned w, unsigned h);

static void write_shot(const char *dir, const char *name) {
    if (!last_h) return;
    write_png(dir, name, last_frame, last_w, last_h);
}

static void write_window(const char *dir, const char *name) {
    for (unsigned k = 0; k < win_before && k < WIN_MAX; k++) {
        if (!hist[k].pix) break;
        char n2[160];
        snprintf(n2, sizeof(n2), "%s__o-%u", name, k + 1);
        write_png(dir, n2, hist[k].pix, hist[k].w, hist[k].h);
    }
    if (win_after && after_n < 64) {
        snprintf(after_q[after_n].name, sizeof(after_q[0].name), "%s", name);
        after_q[after_n++].left = win_after;
    }
}

static void write_png(const char *dir, const char *name, const uint16_t *pix, unsigned w, unsigned h) {
    if (avi_map && avi.frames) fprintf(avi_map, "%s %u\n", name, last_avi_frame);
    char path[1024];
    snprintf(path, sizeof(path), "%s/%s.png", dir, name);
    FILE *f = fopen(path, "wb");
    if (!f) { perror(path); return; }
    png_src_t src = { pix, w };
    png_write(f_write, f, w, h, png_row, &src);
    fclose(f);
}

int main(int argc, char **argv) {
    if (argc < 3) {
        fprintf(stderr, "usage: %s <trace.txt> <out_dir> [--avi f.avi] [--fps-div n] [--width w]"
                        " [--chip msx|v9968|v9990] [--port hex]\n", argv[0]);
        return 1;
    }
    const char *avi_path = NULL;
    unsigned fps_div = 1, width = 0;
    snoop_chip_t chip = SNOOP_CHIP_MSX;
    int base = -1;
    long long switch_at = -1;
    for (int i = 3; i + 1 < argc; i++) {
        if (!strcmp(argv[i], "--avi")) avi_path = argv[++i];
        else if (!strcmp(argv[i], "--fps-div")) fps_div = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--width")) width = (unsigned)atoi(argv[++i]);
        else if (!strcmp(argv[i], "--port")) base = (int)strtoul(argv[++i], NULL, 16);
        else if (!strcmp(argv[i], "--switch-at")) switch_at = atoll(argv[++i]);
        else if (!strcmp(argv[i], "--window") && i + 2 < argc) {
            win_before = (unsigned)atoi(argv[++i]);
            win_after = (unsigned)atoi(argv[++i]);
            if (win_before > WIN_MAX) win_before = WIN_MAX;
        }
        else if (!strcmp(argv[i], "--chip")) {
            const char *c = argv[++i];
            chip = !strcmp(c, "v9990") ? SNOOP_CHIP_V9990 : !strcmp(c, "v9968") ? SNOOP_CHIP_V9968 : SNOOP_CHIP_MSX;
        }
    }
    if (base < 0) base = snoop_default_port(chip);
    snoop_chip_t want = chip;
    int want_base = base;
    if (switch_at >= 0) {                 /* the MSX VDP first */
        chip = SNOOP_CHIP_MSX;
        base = 0x98;
    }
    uint8_t mask = snoop_port_mask(chip);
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
    if (chip != SNOOP_CHIP_MSX) {
        snoop_set_chip(&snoop, chip, vram, &geo);
        capture_set_chip(&cap, &snoop, vram, enc_prev);
    }

    char line[256];
    uint32_t clk = 0;
    bool switched = switch_at < 0;
    unsigned waits = 0;
    while (fgets(line, sizeof(line), in)) {
        char op[8], name[128];
        unsigned port, val;
        unsigned long long t;
        if (!switched) {
            const char *p = strrchr(line, ' ');                 /* time: the last field */
            unsigned long long now = p ? strtoull(p + 1, NULL, 10) : 0;
            if ((long long)now >= switch_at) {
                snoop_advance(&snoop, (uint32_t)switch_at);
                bool keep = want == SNOOP_CHIP_V9968 && (want_base & 0xF8) == 0x98;
                if (keep) snoop_promote_v9968(&snoop, vram_ext, &geo);
                else snoop_set_chip(&snoop, want, vram_ext, want == SNOOP_CHIP_V9968 ? &geo : NULL);
                capture_set_chip(&cap, &snoop, vram_ext, enc_prev);
                chip = want;
                base = want_base;
                mask = snoop_port_mask(chip);
                switched = true;
                printf("switched to the %s at %02Xh%s at %llu\n", snoop_chip_name(chip), base,
                       keep ? " (state kept)" : "", (unsigned long long)switch_at);
            }
        }
        if (sscanf(line, "w %x %x %llu", &port, &val, &t) == 3 && line[0] == 'w') {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            if ((port & mask) != (unsigned)base) continue;
            port &= (uint8_t)~mask;
            while (snoop_io_must_wait(&snoop, port, false, (uint8_t)val)) {
                snoop_cmd_catch_up(&snoop, 1u << 20);
                waits++;
            }
            snoop_io(&snoop, port, false, (uint8_t)val);
            if (getenv("REPLAY_IMMEDIATE")) while (snoop_cmd_catch_up(&snoop, 1u << 20)) { }
        } else if (line[0] == 'r' && sscanf(line, "r %x %llu", &port, &t) == 2) {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            if ((port & mask) != (unsigned)base) continue;
            port &= (uint8_t)~mask;
            while (snoop_io_must_wait(&snoop, port, true, 0)) {
                snoop_cmd_catch_up(&snoop, 1u << 20);
                waits++;
            }
            snoop_io(&snoop, port, true, 0);
        } else if (line[0] == 'i' && sscanf(line, "i %llu", &t) == 1) {
            clk = (uint32_t)t;
            snoop_int_edge(&snoop, clk);
        } else if (line[0] == 's' && sscanf(line, "%7s %127s %llu", op, name, &t) == 3) {
            clk = (uint32_t)t;
            snoop_advance(&snoop, clk);
            if (shot_next) snprintf(pending_shot, sizeof(pending_shot), "%s", name);
            else write_shot(argv[2], name);
            if (getenv("REPLAY_DUMP_VRAM") && chip != SNOOP_CHIP_V9990) {   /* the VRAM at the shot */
                char vp[1024];
                snprintf(vp, sizeof(vp), "%s/%s.vram", argv[2], name);
                FILE *vf = fopen(vp, "wb");
                if (vf) { fwrite(snoop.vdp.vram, 1, V9968_VRAM_SIZE, vf); fclose(vf); }
            }
            if (win_before || win_after) write_window(argv[2], name);
            if (avi_path && !recording) {
                /* start recording at the first reference shot */
                avi_f = fopen(avi_path, "w+b");
                idx_f = tmpfile();
                if (!avi_f || !idx_f) { perror(avi_path); return 1; }
                unsigned w, h, vdiv;
                capture_video_size(&snoop, width, &w, &h, &vdiv);
                avi_io_t io = { avi_f, f_write, f_read, f_seek }, ix = { idx_f, f_write, f_read, f_seek };
                /* 21477270 / 1368 / 262 (313 for PAL) frames per second */
                avi_begin(&avi, io, ix, w, h, 21477270u,
                          snoop_frame_master_clocks(&snoop) * fps_div, 0, 0);
                capture_rec_start(&cap, w, h, vdiv, fps_div, 120);
                char mp[1024];
                snprintf(mp, sizeof(mp), "%s/avi_map.txt", argv[2]);
                avi_map = fopen(mp, "w");
                recording = true;
            }
        }
    }
    if (recording) {
        capture_rec_stop(&cap);
        snoop_advance(&snoop, clk + 3 * SNOOP_LINES_PAL * SNOOP_CLK_PER_LINE);
        avi_end(&avi);
        if (avi_map) fclose(avi_map);
        fclose(avi_f);
        printf("avi: %u frames (%u lost)\n", frames_written, cap.lost_total);
    }
    printf("last acks (delay, line now, height, INT enable):");
    for (unsigned k = 0; k < 8; k++)
        printf(" (%d,%d,%d,%02X)", snoop.ack_ring[k][0], snoop.ack_ring[k][1], snoop.ack_ring[k][2], snoop.ack_ring[k][3]);
    printf("\nresync distance sum %ld\n", (long)snoop.resync_dist_sum);
    printf("%s: events %u, frames %u, resyncs %u, int ignored %u, acks %u, cmd waits %u, lines missed %u\n",
           snoop_chip_name(chip), snoop.events, snoop.frame, snoop.resyncs, snoop.int_ignored, snoop.acks,
           waits, cap.lines_missed);
    if (cost_n)
        printf("host cost of a line while recording: avg %.2f us, max %.1f us (%lu lines)\n",
               cost_sum / (double)cost_n, cost_max, cost_n);
    return 0;
}
