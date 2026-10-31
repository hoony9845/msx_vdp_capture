/*
 * Capture pipeline (see capture.h).
 */
#include <string.h>
#include "capture.h"

#ifndef CAPTURE_HOT
#define CAPTURE_HOT V9968_HOT
#endif

void capture_init(capture_t *c, uint8_t *vram, uint16_t *shot_buf,
                  videnc_t *enc, uint8_t *enc_prev) {
    memset(c, 0, sizeof(*c));
    v9968_init(&c->shadow, vram);       /* clears VRAM: call before snooping */
    c->shadow.gamma = false;
    c->shot_buf = shot_buf;
    c->enc = enc;
    c->enc_prev = enc_prev;
}

bool capture_mode_hires(const uint8_t regs[28]) {
    unsigned m = ((regs[0] >> 1) & 7u) << 2 | ((regs[1] >> 3) & 1u) << 1 | ((regs[1] >> 4) & 1u);
    return m == 0x10 || m == 0x14 || m == 0x09;          /* G5, G6, T2 */
}

void capture_rec_start(capture_t *c, unsigned w, unsigned fps_div, unsigned key_interval) {
    if (c->rec != REC_OFF && c->rec != REC_STOPPED) return;
    c->vw = w > VIDENC_MAX_W ? VIDENC_MAX_W : w;
    c->vh = CAPTURE_VIDEO_H;
    c->fps_div = fps_div ? fps_div : 1;
    c->key_interval = key_interval;
    c->rec = REC_START;
}

/* ------------------------------------------------------------------ */

static CAPTURE_HOT void frame_end(capture_t *c, const snoop_line_t *l);

static CAPTURE_HOT void frame_start(capture_t *c, const snoop_line_t *l) {
    if (c->in_frame) {
        /* the end of the previous picture was lost (queue overflow):
         * finish it now so that its slot and screenshot are not stuck */
        snoop_line_t end = *l;
        end.line = end.height = (uint16_t)c->last_height;
        frame_end(c, &end);
    }
    c->in_frame = true;
    c->last_height = l->height;
    c->last_line = 0;

    if (c->shot == SHOT_REQUESTED) {
        c->shot = SHOT_CAPTURING;
        c->shot_hires = false;
        c->shot_h = 0;
    }

    uint32_t audio = c->audio_now ? c->audio_now(c->ctx) : 0;
    switch (c->rec) {
    case REC_START:
        c->rec_audio_start = audio;
        videnc_init(c->enc, c->vw, c->vh, c->enc_prev, c->key_interval);
        c->div_count = 0;
        c->lost = 0;
        c->frames = c->lost_total = 0;
        c->rec = REC_ON;
        break;
    case REC_STOP:
        c->rec_audio_end = audio;
        c->rec = REC_STOPPED;           /* the writer closes the file */
        break;
    default:
        break;
    }
    if (c->rec != REC_ON) return;
    if (c->div_count++ % c->fps_div) return;

    c->slot = c->slot_get(c->ctx);
    if (!c->slot) {
        c->lost++;
        c->lost_total++;
        return;
    }
    c->slot->repeats_before = (uint16_t)(c->lost > 0xFFFF ? 0xFFFF : c->lost);
    c->slot->audio_pos = audio;
    c->lost = 0;
    videnc_begin_frame(c->enc, c->slot->data, c->slot_cap, c->force_key);
    c->force_key = false;
    (void)l;
}

static CAPTURE_HOT unsigned video_offset(const capture_t *c, unsigned height) {
    return height < c->vh ? (c->vh - height) / 2 : 0;
}

static CAPTURE_HOT void frame_end(capture_t *c, const snoop_line_t *l) {
    c->in_frame = false;
    if (c->shot == SHOT_CAPTURING) c->shot = SHOT_READY;
    if (!c->slot) return;

    unsigned off = video_offset(c, l->height);
    for (unsigned y = off + l->height; y < c->vh; y++) videnc_fill_row(c->enc, y, c->border);
    videnc_frame_t f;
    videnc_end_frame(c->enc, &f);

    capture_slot_t *s = c->slot;
    c->slot = NULL;
    /* the encoder fills the slot from its end */
    s->offset = (uint32_t)(f.data - s->data);
    s->len = f.len;
    s->key = f.key;
    s->pal_first = (uint16_t)f.pal_first;
    s->pal_count = (uint16_t)f.pal_count;
    if (f.pal_count) memcpy(&s->pal[f.pal_first], &f.pal[f.pal_first], f.pal_count * 2u);
    c->frames++;
    c->slot_put(c->ctx, s);
}

CAPTURE_HOT void capture_line(capture_t *c, const snoop_line_t *l) {
    if (l->line == 0) {
        frame_start(c, l);
    } else if (!c->in_frame) {
        return;                         /* joined mid-frame */
    } else if (l->line != c->last_line + 1u) {
        c->lines_missed += l->line - c->last_line - 1u;
    }
    c->last_line = l->line;
    if (l->line >= l->height) {
        frame_end(c, l);
        return;
    }

    bool shot = c->shot == SHOT_CAPTURING;
    if (!shot && !c->slot) return;

    snoop_apply_line(&c->shadow, l);
    v9968_t *v = &c->shadow;
    bool il = v9968_display_height(v) > l->height;     /* interlaced picture */
    unsigned dl = il ? 2u * l->line : l->line;
    unsigned n = v9968_render_line_c15(v, dl, c->row[0]);
    c->border = v9968_border_c15(v);

    if (shot) {
        unsigned lines = il ? 2 : 1;
        for (unsigned k = 0; k < lines; k++) {
            unsigned y = dl + k;
            if (y >= CAPTURE_SHOT_H) break;
            uint16_t *src = c->row[k];
            unsigned m = k ? v9968_render_line_c15(v, y, src) : n;
            uint16_t *dst = c->shot_buf + y * CAPTURE_SHOT_W;
            if (m == 512) {
                memcpy(dst, src, 512 * 2);
                c->shot_hires = true;
            } else {
                for (unsigned x = 0; x < 256; x++) dst[2 * x] = dst[2 * x + 1] = src[x];
            }
            if (y + 1 > c->shot_h) c->shot_h = y + 1;
        }
    }

    if (c->slot) {
        unsigned off = video_offset(c, l->height);
        if (l->line == 0)
            for (unsigned y = 0; y < off; y++) videnc_fill_row(c->enc, y, c->border);
        videnc_row(c->enc, off + l->line, c->row[0], n);
    }
}
