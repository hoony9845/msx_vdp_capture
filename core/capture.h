/*
 * Capture pipeline: takes the line snapshots of snoop.c in scan order,
 * renders the lines that are needed and feeds
 *   - the screenshot buffer (one whole frame, 15-bit colours), and
 *   - the video encoder (one RLE8 frame per "slot", handed to the writer).
 *
 * Pictures of the MSX VDP and the V9968 are 256 or 512 dots wide (lines
 * of both widths can be mixed, the screenshot is 512 wide then), those of
 * the V9990 256 to 1024 dots: one width per screenshot (the mode at its
 * first line) and per video (chosen when recording starts).
 *
 * Runs on the render side (firmware: core0 interrupt). The file side
 * (firmware: core0 main loop, host: replay tool) talks to it through the
 * request flags and the slot callbacks only.
 */
#ifndef CAPTURE_H
#define CAPTURE_H

#include <stdbool.h>
#include <stdint.h>
#include "snoop.h"
#include "videnc.h"

#define CAPTURE_SHOT_W   512u        /* MSX VDP / V9968: 512 x 424 */
#define CAPTURE_SHOT_H   424u
#define CAPTURE_SHOT_DOTS_V9990 (640u * 480u)   /* B6; 1024 x 240 fits too */
#define CAPTURE_VIDEO_H  212u
#define CAPTURE_ROW_MAX  1024u

/* One encoded video frame on its way to the file */
typedef struct {
    uint32_t len;
    uint32_t offset;                 /* the frame is data[offset .. offset + len) */
    uint32_t audio_pos;              /* audio sample count when the frame began */
    uint16_t repeats_before;         /* frames lost before this one (no slot) */
    uint8_t  key;
    uint8_t  pad;
    uint16_t pal_first, pal_count;
    uint16_t pal[256];               /* 15-bit colours */
    uint8_t  data[];                 /* capture_t.slot_cap bytes */
} capture_slot_t;

enum { SHOT_IDLE = 0, SHOT_REQUESTED, SHOT_CAPTURING, SHOT_READY };
/* frames a new dot width must last before the file follows it (a mode set in
 * two steps, a picture that flickers between two modes: no new file) */
#define CAPTURE_FOLLOW_FRAMES 20u

enum { REC_OFF = 0, REC_START, REC_ON, REC_STOP, REC_STOPPED };

typedef struct {
    /* platform */
    capture_slot_t *(*slot_get)(void *ctx);           /* NULL: none free */
    void (*slot_put)(void *ctx, capture_slot_t *slot);
    /* optional: running count of audio samples received (NULL: no audio) */
    uint32_t (*audio_now)(void *ctx);
    void *ctx;
    uint32_t slot_cap;

    snoop_chip_t chip;
    v9968_t  shadow;                 /* registers of the line being drawn */
    v9990_t  gshadow;                /* ... V9990 */
    const v9968_t *live;             /* V9968: palette entries 16-255 (EPAL) */
    uint16_t row[2][CAPTURE_ROW_MAX];

    /* screenshot: CAPTURE_SHOT_W x CAPTURE_SHOT_H (MSX VDP, V9968), or
     * shot_w x shot_h dots in a row (V9990, CAPTURE_SHOT_DOTS_V9990) */
    volatile uint8_t shot;           /* SHOT_* */
    uint16_t *shot_buf;
    unsigned shot_h;                 /* lines captured */
    bool     shot_hires;             /* some line had 512 dots */
    bool     shot_wide[CAPTURE_SHOT_H]; /* MSX: line y has 512 dots (else 256) */
    unsigned shot_w;                 /* V9990: width of this screenshot */

    /* video */
    volatile uint8_t rec;            /* REC_* */
    volatile bool force_key;         /* next encoded frame is a key frame */
    bool drop_frame;                 /* skip the next frame whole (counted as lost, the picture repeats) */
    volatile uint32_t rec_audio_start, rec_audio_end;   /* audio of the recording */
    videnc_t *enc;
    uint8_t  *enc_prev;              /* VIDENC_MAX_W * VIDENC_MAX_H */
    unsigned vw, vh, fps_div, key_interval;
    unsigned vdiv;                   /* video uses every vdiv-th line (V9990 B5/B6: 2) */
    /* width=auto: the file's width follows the screen mode (MSX VDP, V9968). When
     * the dot width has been another one for CAPTURE_FOLLOW_FRAMES frames in a
     * row, the recording stops with resize_pending set and resize_w = the new
     * width: the writer closes the file and starts the next one with it. */
    bool follow_width;
    volatile bool resize_pending;
    unsigned resize_w, width_votes;
    unsigned div_count;
    capture_slot_t *slot;            /* frame being encoded */
    unsigned lost;
    bool     in_frame;               /* line 0 of this frame was seen */
    uint32_t enc_bytes, enc_max;     /* encoded video bytes over all frames, largest frame */
    /* optional profiling (firmware sets now_us): time in each stage of capture_line, us */
    uint32_t (*now_us)(void);
    uint32_t prof_us[4];             /* apply line, render, encode row, frame end */
    unsigned last_line;
    unsigned last_height;
    uint16_t border;

    /* statistics */
    volatile uint32_t frames, lost_total, lines_missed;
} capture_t;

/* Starts with the MSX VDP (vram: V9968_VRAM_SIZE_V58 bytes, cleared). */
void capture_init(capture_t *c, uint8_t *vram, uint16_t *shot_buf,
                  videnc_t *enc, uint8_t *enc_prev);
/* Follows the chip of snoop_set_chip() (same vram) from now on; `live`
 * is the snooper's chip. Not while recording. */
void capture_set_chip(capture_t *c, const snoop_t *live, uint8_t *vram, uint8_t *enc_prev);
/* Render side: every snapshot, in order (line == height: end of picture). */
void capture_line(capture_t *c, const snoop_line_t *l);

/* File side */
static inline bool capture_shot_request(capture_t *c) {
    if (c->shot != SHOT_IDLE) return false;
    c->shot = SHOT_REQUESTED;
    return true;
}
/* Width of the finished screenshot (MSX VDP: 256 unless a line had 512 dots) */
static inline unsigned capture_shot_width(const capture_t *c) {
    return c->chip == SNOOP_CHIP_V9990 ? c->shot_w : c->shot_hires ? 512 : 256;
}
/* Row y of the finished screenshot: dot x is row[x * *step]. `tmp`
 * (CAPTURE_SHOT_W entries) takes a 256-dot line widened to 512. */
static inline const uint16_t *capture_shot_row(const capture_t *c, unsigned y, unsigned *step, uint16_t *tmp) {
    *step = 1;
    if (c->chip == SNOOP_CHIP_V9990) return c->shot_buf + y * c->shot_w;
    const uint16_t *r = c->shot_buf + y * CAPTURE_SHOT_W;
    if (c->shot_hires && !c->shot_wide[y]) {
        for (unsigned x = 0; x < 256; x++) tmp[2 * x] = tmp[2 * x + 1] = r[x];
        return tmp;
    }
    return r;
}
/* Video size for the picture now on screen and the setting `width` (0 =
 * auto: 256 or 512 for the MSX VDP; the V9990's width, halved above 512).
 * vdiv: 2 when only every second line fits (V9990 400/480 lines). */
void capture_video_size(const snoop_t *s, unsigned width, unsigned *w, unsigned *h, unsigned *vdiv);
/* Begins recording at the next frame (sizes from capture_video_size). */
void capture_rec_start(capture_t *c, unsigned w, unsigned h, unsigned vdiv,
                       unsigned fps_div, unsigned key_interval);
static inline void capture_rec_stop(capture_t *c) { if (c->rec == REC_ON || c->rec == REC_START) c->rec = REC_STOP; }

#endif
