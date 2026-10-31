/*
 * Capture pipeline: takes the line snapshots of snoop.c in scan order,
 * renders the lines that are needed and feeds
 *   - the screenshot buffer (one whole frame, 15-bit colours), and
 *   - the video encoder (one RLE8 frame per "slot", handed to the writer).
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

#define CAPTURE_SHOT_W   512u
#define CAPTURE_SHOT_H   424u
#define CAPTURE_VIDEO_H  212u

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
enum { REC_OFF = 0, REC_START, REC_ON, REC_STOP, REC_STOPPED };

typedef struct {
    /* platform */
    capture_slot_t *(*slot_get)(void *ctx);           /* NULL: none free */
    void (*slot_put)(void *ctx, capture_slot_t *slot);
    /* optional: running count of audio samples received (NULL: no audio) */
    uint32_t (*audio_now)(void *ctx);
    void *ctx;
    uint32_t slot_cap;

    v9968_t  shadow;                 /* registers of the line being drawn */
    uint16_t row[2][512];

    /* screenshot: buffer of CAPTURE_SHOT_W x CAPTURE_SHOT_H */
    volatile uint8_t shot;           /* SHOT_* */
    uint16_t *shot_buf;
    unsigned shot_h;                 /* lines captured */
    bool     shot_hires;             /* some line had 512 dots */

    /* video */
    volatile uint8_t rec;            /* REC_* */
    volatile bool force_key;         /* next encoded frame is a key frame */
    volatile uint32_t rec_audio_start, rec_audio_end;   /* audio of the recording */
    videnc_t *enc;
    uint8_t  *enc_prev;              /* VIDENC_MAX_W * VIDENC_MAX_H */
    unsigned vw, vh, fps_div, key_interval;
    unsigned div_count;
    capture_slot_t *slot;            /* frame being encoded */
    unsigned lost;
    bool     in_frame;               /* line 0 of this frame was seen */
    unsigned last_line;
    unsigned last_height;
    uint16_t border;

    /* statistics */
    volatile uint32_t frames, lost_total, lines_missed;
} capture_t;

void capture_init(capture_t *c, uint8_t *vram, uint16_t *shot_buf,
                  videnc_t *enc, uint8_t *enc_prev);
/* Render side: every snapshot, in order (line == height: end of picture). */
void capture_line(capture_t *c, const snoop_line_t *l);

/* File side */
static inline bool capture_shot_request(capture_t *c) {
    if (c->shot != SHOT_IDLE) return false;
    c->shot = SHOT_REQUESTED;
    return true;
}
/* Width of the finished screenshot (256 unless a line had 512 dots) */
static inline unsigned capture_shot_width(const capture_t *c) { return c->shot_hires ? 512 : 256; }
/* Begins recording at the next frame: w = 256 or 512 (VIDENC_MAX_W). */
void capture_rec_start(capture_t *c, unsigned w, unsigned fps_div, unsigned key_interval);
static inline void capture_rec_stop(capture_t *c) { if (c->rec == REC_ON || c->rec == REC_START) c->rec = REC_STOP; }
/* True when a 15-bit colour line would be 512 dots in this mode */
bool capture_mode_hires(const uint8_t regs[28]);

#endif
