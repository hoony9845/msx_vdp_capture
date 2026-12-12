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
    v9968_init(&c->shadow, vram, V9968_VRAM_SIZE_V58);   /* clears VRAM: call before snooping */
    c->shadow.gamma = false;
    c->shot_buf = shot_buf;
    c->enc = enc;
    c->enc_prev = enc_prev;
}

void capture_set_chip(capture_t *c, const snoop_t *live, uint8_t *vram, uint8_t *enc_prev) {
    c->chip = live->chip;
    c->live = &live->vdp;
    c->enc_prev = enc_prev;
    /* the shadows only borrow the live VRAM: copy the chip's init state */
    if (c->chip == SNOOP_CHIP_V9990) {
        c->gshadow = live->gfx;
        c->gshadow.vram = vram;
        c->gshadow.vram1 = vram + V9990_VRAM_SIZE / 2;          /* the V9990's 512KB in one piece */
    } else {
        c->shadow = live->vdp;
        c->shadow.vram = vram;
        c->shadow.geo = NULL;
        c->shadow.gamma = false;
    }
    c->in_frame = false;
    c->shot = SHOT_IDLE;
}

void capture_video_size(const snoop_t *s, unsigned width, unsigned *w, unsigned *h, unsigned *vdiv) {
    if (s->chip != SNOOP_CHIP_V9990) {
        *w = width == 256 || width == 512 ? width : snoop_display_width(s);
        *h = CAPTURE_VIDEO_H;
        *vdiv = 1;
        return;
    }
    unsigned dw = snoop_display_width(s), dh = snoop_height(s);
    if (width == 256 || width == 512) dw = width;
    while (dw > VIDENC_MAX_W) dw /= 2;                   /* 768 -> 384, 1024 -> 512, 640 -> 320 */
    *vdiv = dh > VIDENC_MAX_H ? 2 : 1;                   /* 400 / 480 lines */
    *w = dw;
    *h = dh / *vdiv;
    if (*h > VIDENC_MAX_H) *h = VIDENC_MAX_H;
}

void capture_rec_start(capture_t *c, unsigned w, unsigned h, unsigned vdiv,
                       unsigned fps_div, unsigned key_interval) {
    if (c->rec != REC_OFF && c->rec != REC_STOPPED) return;
    c->vw = w > VIDENC_MAX_W ? VIDENC_MAX_W : w;
    c->vh = h > VIDENC_MAX_H ? VIDENC_MAX_H : h;
    c->vdiv = vdiv ? vdiv : 1;
    c->fps_div = fps_div ? fps_div : 1;
    c->key_interval = key_interval;
    c->width_votes = 0;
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
        c->enc->now_us = c->now_us;
        c->div_count = 0;
        c->lost = 0;
        c->frames = c->lost_total = 0;
        c->enc_bytes = c->enc_max = 0;                  /* per recording, like frames */
        memset(c->prof_us, 0, sizeof(c->prof_us));
        memset(v9968_prof_us, 0, sizeof(v9968_prof_us));
        c->rec = REC_ON;
        break;
    case REC_STOP:
        c->rec_audio_end = audio;
        c->rec = REC_STOPPED;           /* the writer closes the file */
        break;
    default:
        break;
    }
    if (c->rec == REC_ON && c->follow_width && c->chip != SNOOP_CHIP_V9990) {
        unsigned w = snoop_line_width(l);
        c->width_votes = w == c->vw ? 0 : c->width_votes + 1;
        if (c->width_votes >= CAPTURE_FOLLOW_FRAMES) {
            c->width_votes = 0;
            c->resize_w = w;
            c->rec_audio_end = audio;
            c->resize_pending = true;
            c->rec = REC_STOPPED;           /* the writer closes the file, opens the next */
            return;
        }
    }
    if (c->rec != REC_ON) return;
    if (c->div_count++ % c->fps_div) return;

    c->slot = c->drop_frame ? NULL : c->slot_get(c->ctx);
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
    height /= c->vdiv;
    return height < c->vh ? (c->vh - height) / 2 : 0;
}

static CAPTURE_HOT void frame_end(capture_t *c, const snoop_line_t *l) {
    c->in_frame = false;
    if (c->shot == SHOT_CAPTURING) c->shot = SHOT_READY;
    if (!c->slot) return;

    unsigned off = video_offset(c, l->height);
    for (unsigned y = off + l->height / c->vdiv; y < c->vh; y++) videnc_fill_row(c->enc, y, c->border);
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
    c->enc_bytes += f.len;
    if (f.len > c->enc_max) c->enc_max = f.len;
    c->slot_put(c->ctx, s);
}

/* RGB565 (5-bit sources: green's low bit is a copy) -> 15-bit */
static CAPTURE_HOT void rgb565_to_c15(uint16_t *p, unsigned n) {
    for (unsigned i = 0; i < n; i++) {
        uint16_t v = p[i];
        p[i] = (uint16_t)(((v >> 1) & 0x7FE0u) | (v & 0x1Fu));
    }
}

/* One V9990 line: the renderer scales to the width asked for */
static CAPTURE_HOT void gfx_line(capture_t *c, const snoop_line_t *l, bool shot) {
    v9990_t *g = &c->gshadow;
    snoop_apply_line_gfx(g, l);
    if (l->line == 0) g->frame++;       /* the renderer's name table cache goes by frame */
    unsigned y = l->line;
    uint16_t bd = v9990_backdrop_rgb565(g);
    rgb565_to_c15(&bd, 1);
    c->border = bd;

    /* interlaced pictures (IL + EO): both fields' lines into the
     * screenshot, the video takes the even field's */
    unsigned dh = v9990_display_height(g);
    bool il = dh > l->height;
    unsigned dl = il ? 2u * y : y;
    unsigned vw = 0;
    bool video = c->slot && y % c->vdiv == 0;
    if (shot) {
        if (y == 0) {
            unsigned w = v9990_display_width(g);
            while (w * dh > CAPTURE_SHOT_DOTS_V9990 && w > 256) w /= 2;
            c->shot_w = w;
        }
        for (unsigned k = 0; k <= (il ? 1u : 0u); k++) {
            unsigned sy = dl + k;
            if ((sy + 1u) * c->shot_w > CAPTURE_SHOT_DOTS_V9990) break;
            uint16_t *dst = c->shot_buf + sy * c->shot_w;
            v9990_render_line(g, sy, dst, c->shot_w);
            rgb565_to_c15(dst, c->shot_w);
            if (sy + 1 > c->shot_h) c->shot_h = sy + 1;
            if (k == 0 && video && c->vw == c->shot_w) {
                memcpy(c->row[0], dst, c->vw * 2u);
                vw = c->vw;
            }
        }
    }
    if (video) {
        unsigned vy = video_offset(c, l->height) + y / c->vdiv;
        if (y == 0)
            for (unsigned k = 0; k < video_offset(c, l->height); k++) videnc_fill_row(c->enc, k, c->border);
        if (vy >= c->vh) return;
        if (!vw) {
            v9990_render_line(g, dl, c->row[0], c->vw);
            rgb565_to_c15(c->row[0], c->vw);
        }
        videnc_row(c->enc, vy, c->row[0], c->vw);
    }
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
        uint32_t t = c->now_us ? c->now_us() : 0;
        frame_end(c, l);
        if (c->now_us) c->prof_us[3] += c->now_us() - t;
        return;
    }

    bool shot = c->shot == SHOT_CAPTURING;
    if (!shot && !c->slot) return;

    if (c->chip == SNOOP_CHIP_V9990) {
        gfx_line(c, l, shot);
        return;
    }
    uint32_t t0 = c->now_us ? c->now_us() : 0;
    snoop_apply_line(&c->shadow, l);
    if (c->chip == SNOOP_CHIP_V9968 && v9968_epal(&c->shadow))
        memcpy(&c->shadow.palette[16], &c->live->palette[16], 240 * 2);
    v9968_t *v = &c->shadow;
    bool il = v9968_display_height(v) > l->height;     /* interlaced picture */
    unsigned dl = il ? 2u * l->line : l->line;
    uint32_t t1 = c->now_us ? c->now_us() : 0;
    unsigned n = v9968_render_line_c15(v, dl, c->row[0]);
    c->border = v9968_border_c15(v);
    uint32_t t2 = c->now_us ? c->now_us() : 0;
    c->prof_us[0] += t1 - t0;
    c->prof_us[1] += t2 - t1;

    if (shot) {
        unsigned lines = il ? 2 : 1;
        for (unsigned k = 0; k < lines; k++) {
            unsigned y = dl + k;
            if (y >= CAPTURE_SHOT_H) break;
            uint16_t *src = c->row[k];
            unsigned m = k ? v9968_render_line_c15(v, y, src) : n;
            uint16_t *dst = c->shot_buf + y * CAPTURE_SHOT_W;
            /* PSRAM stores are slow (one bus transaction each): the line goes
             * in as it is, in words; a 256-dot line is widened on read */
            const uint32_t *s32 = (const uint32_t *)src;
            uint32_t *d32 = (uint32_t *)dst;
            for (unsigned x = 0; x < m / 2u; x++) d32[x] = s32[x];
            c->shot_wide[y] = m == 512;
            if (m == 512) c->shot_hires = true;
            if (y + 1 > c->shot_h) c->shot_h = y + 1;
        }
    }

    if (c->slot) {
        unsigned off = video_offset(c, l->height);
        if (l->line == 0)
            for (unsigned y = 0; y < off; y++) videnc_fill_row(c->enc, y, c->border);
        videnc_row(c->enc, off + l->line, c->row[0], n);
        if (c->now_us) c->prof_us[2] += c->now_us() - t2;
    }
}
