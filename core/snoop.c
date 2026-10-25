/*
 * VDP bus snooper (see snoop.h).
 */
#include <string.h>
#include "snoop.h"

#ifndef SNOOP_HOT
#define SNOOP_HOT V9968_HOT
#endif

/* TMS9918A colours as openMSX 16 shows them (measured palette), 15-bit */
#define C15(r, g, b) (uint16_t)(((r) >> 3) << 10 | ((g) >> 3) << 5 | ((b) >> 3))
static const uint16_t tms_palette[16] = {
    C15(0, 4, 0),       C15(0, 4, 0),       C15(52, 192, 64),   C15(107, 214, 116),
    C15(83, 88, 221),   C15(122, 122, 237), C15(184, 97, 72),   C15(90, 226, 234),
    C15(218, 104, 81),  C15(254, 139, 116), C15(200, 200, 84),  C15(218, 213, 126),
    C15(48, 169, 56),   C15(180, 104, 175), C15(198, 208, 197), C15(249, 255, 248),
};

/* an edge this close to the predicted vertical blanking is taken as it */
#define SYNC_WINDOW_LINES 4

void snoop_init(snoop_t *s, uint8_t *vram, snoop_line_fn on_line, void *ctx) {
    memset(s, 0, sizeof(*s));
    v9968_init(&s->vdp, vram);
    s->on_line = on_line;
    s->ctx = ctx;
    snoop_reset(s);
}

void snoop_reset(snoop_t *s) {
    v9968_reset(&s->vdp);           /* V58 mode, R#20/R#21 locked */
    s->vdp.gamma = false;
    s->palette_written = false;
    s->r9_written = false;
}

/* 262 or 313 lines: R#9 bit 1 once software has written R#9 (V9938/V9958,
 * the new length applies from the next frame as on the real VDP); the
 * TMS9918 family has no R#9 (PAL machines use a TMS9929), so there the
 * length is measured from the /INT period. */
unsigned snoop_lines_per_frame(const snoop_t *s) {
    if (!s->r9_written && s->frame_lines) return s->frame_lines;
    return (s->vdp.regs[9] & 0x02) ? SNOOP_LINES_PAL : SNOOP_LINES_NTSC;
}

static bool period_is(uint32_t d, unsigned lines) {
    uint32_t f = lines * SNOOP_CLK_PER_LINE;
    return d > f - 2 * SNOOP_CLK_PER_LINE && d < f + 2 * SNOOP_CLK_PER_LINE;
}

/* ------------------------------------------------------------------ */
/* I/O                                                                 */
/* ------------------------------------------------------------------ */

SNOOP_HOT bool snoop_io_must_wait(const snoop_t *s, unsigned port, bool read, uint8_t data) {
    const v9968_t *v = &s->vdp;
    if (!v9968_cmd_busy(v) || v9968_cmd_waiting_cpu(v)) return false;
    if (read) return port == 1 && v->regs[15] == 7;              /* S#7 */
    if (port == 1) return v->second && (data & 0x80) && (data & 0x3F) >= 32;
    if (port == 3) return v->reg_ptr >= 32;
    return false;
}

SNOOP_HOT bool snoop_cmd_catch_up(snoop_t *s, unsigned budget) {
    v9968_t *v = &s->vdp;
    if (!v9968_cmd_busy(v) || v9968_cmd_waiting_cpu(v)) return false;
    v9968_cmd_step(v, budget);
    return v9968_cmd_busy(v) && !v9968_cmd_waiting_cpu(v);
}

SNOOP_HOT void snoop_io(snoop_t *s, unsigned port, bool read, uint8_t data) {
    v9968_t *v = &s->vdp;
    s->events++;
    port &= 3;
    if (read) {
        (void)v9968_read_port(v, (uint8_t)port);
        return;
    }
    if (s->vdp_type == SNOOP_VDP_TMS9918) {
        /* TMS9918: 3-bit register number, no palette / indirect ports */
        if (port >= 2) return;
        if (port == 1 && v->second && (data & 0x80)) data = 0x80 | (data & 0x07);
    }
    if (port == 2) s->palette_written = true;
    if ((port == 1 && v->second && data == 0x89) || (port == 3 && v->reg_ptr == 9))
        s->r9_written = true;
    v9968_write_port(v, (uint8_t)port, data);
}

/* ------------------------------------------------------------------ */
/* Timing                                                              */
/* ------------------------------------------------------------------ */

static SNOOP_HOT void enter_line(snoop_t *s, unsigned line) {
    unsigned total = snoop_lines_per_frame(s);
    if (line >= total) {
        line = 0;
        s->frame++;
        v9968_video_vblank_end(&s->vdp);     /* field, blink, sprite shuffle */
    }
    s->line = (uint16_t)line;
    if (line == snoop_height(s) && (s->vdp.regs[1] & 0x20)) {
        /* no /INT edge matched the vertical blanking for 3 frames (frame
         * length changed, line interrupts in the way...): take the next one */
        if (s->frames_unsynced++ >= 3) s->locked = false;
    }
    if (line <= snoop_height(s) && s->on_line) s->on_line(s->ctx, s, line);
}

SNOOP_HOT void snoop_advance(snoop_t *s, uint32_t clk) {
    while ((int32_t)(clk - s->line_clk) >= (int32_t)SNOOP_CLK_PER_LINE) {
        s->line_clk += SNOOP_CLK_PER_LINE;
        enter_line(s, s->line + 1u);
    }

    /* command engine: as fast as the real one (x2), never in big bursts */
    int32_t d = (int32_t)(clk - s->cmd_clk);
    s->cmd_clk = clk;
    v9968_t *v = &s->vdp;
    if (!v9968_cmd_busy(v)) {
        s->cmd_credit = 0;
        return;
    }
    if (d > 0) s->cmd_credit += d * (int32_t)SNOOP_CMD_PER_CLK;
    if (s->cmd_credit > 4096) s->cmd_credit = 4096;
    if (s->cmd_credit > 0)
        s->cmd_credit -= (int32_t)v9968_cmd_step(v, (unsigned)s->cmd_credit);
}

SNOOP_HOT void snoop_int_edge(snoop_t *s, uint32_t clk) {
    const v9968_t *v = &s->vdp;
    if (!(v->regs[1] & 0x20)) {              /* IE0 off: not the VDP's frame */
        s->int_ignored++;
        return;
    }
    /* frame length: with line interrupts there are several edges per
     * frame, so look for one frame period to any of the last three edges */
    for (unsigned k = 0; k < 3; k++) {
        uint32_t period = clk - s->edge_clk[k];
        if (period_is(period, SNOOP_LINES_NTSC)) { s->frame_lines = SNOOP_LINES_NTSC; break; }
        if (period_is(period, SNOOP_LINES_PAL))  { s->frame_lines = SNOOP_LINES_PAL;  break; }
    }
    s->edge_clk[2] = s->edge_clk[1];
    s->edge_clk[1] = s->edge_clk[0];
    s->edge_clk[0] = clk;
    snoop_advance(s, clk);
    unsigned h = snoop_height(s), total = snoop_lines_per_frame(s);
    int dist = (int)s->line - (int)h;        /* where we think we are */
    if (dist > (int)total / 2) dist -= (int)total;
    if (dist < -(int)total / 2) dist += (int)total;
    bool near = dist >= -SYNC_WINDOW_LINES && dist <= SYNC_WINDOW_LINES;

    if (s->locked && !near) {
        /* a line interrupt (IE1), another device on /INT, or real drift:
         * only follow it if the next edge comes exactly one frame later */
        uint32_t frame_clk = total * SNOOP_CLK_PER_LINE;
        int32_t err = (int32_t)(clk - s->cand_clk - frame_clk);
        bool confirmed = s->cand_valid && !(v->regs[0] & 0x10) &&
                         err > -(int32_t)(2 * SNOOP_CLK_PER_LINE) &&
                         err < (int32_t)(2 * SNOOP_CLK_PER_LINE);
        s->cand_clk = clk;
        s->cand_valid = true;
        if (!confirmed) {
            s->int_ignored++;
            return;
        }
    }
    s->cand_valid = false;
    s->frames_unsynced = 0;
    if (!near) s->resyncs++;

    /* finish the picture if we are behind, then take the edge's phase */
    if (dist < 0) {
        for (unsigned l = s->line + 1u; l <= h; l++) enter_line(s, l);
    }
    s->line = (uint16_t)h;
    s->line_clk = clk;
    s->locked = true;
}

/* ------------------------------------------------------------------ */
/* Snapshots                                                           */
/* ------------------------------------------------------------------ */

SNOOP_HOT void snoop_capture_line(const snoop_t *s, unsigned line, snoop_line_t *out) {
    const v9968_t *v = &s->vdp;
    memcpy(out->regs, v->regs, sizeof(out->regs));
    bool tms = s->palette_mode == SNOOP_PAL_TMS ||
               (s->palette_mode == SNOOP_PAL_AUTO && !s->palette_written);
    memcpy(out->palette, tms ? tms_palette : v->palette, sizeof(out->palette));
    out->field = v->field;
    out->blink_page = v->blink_page;
    out->shuffle_start = v->shuffle_start;
    out->line = (uint16_t)line;
    out->height = (uint16_t)snoop_height(s);
    out->frame = s->frame;
}

SNOOP_HOT void snoop_apply_line(v9968_t *shadow, const snoop_line_t *l) {
    memcpy(shadow->regs, l->regs, sizeof(l->regs));
    memcpy(shadow->palette, l->palette, sizeof(l->palette));
    shadow->field = l->field;
    shadow->blink_page = l->blink_page;
    shadow->shuffle_start = l->shuffle_start;
}
