/*
 * VDP bus snooper (see snoop.h).
 */
#include <string.h>
#include "snoop.h"
#include "v9990_regs.h"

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
    s->on_line = on_line;
    s->ctx = ctx;
    snoop_set_chip(s, SNOOP_CHIP_MSX, vram, NULL);
}

void snoop_set_chip(snoop_t *s, snoop_chip_t chip, uint8_t *vram, geo3d_t *geo) {
    s->chip = chip;
    switch (chip) {
    case SNOOP_CHIP_V9990:
        v9990_init(&s->gfx, vram);
        break;
    case SNOOP_CHIP_V9968:
        v9968_init(&s->vdp, vram, V9968_VRAM_SIZE);
        s->vdp.geo = geo;
        break;
    default:
        v9968_init(&s->vdp, vram, V9968_VRAM_SIZE_V58);
        break;
    }
    s->locked = false;
    s->cand_valid = false;
    s->ack_edge_valid = false;
    s->frame_lines = 0;
    s->cmd_credit = 0;
    snoop_reset(s);
}

void snoop_promote_v9968(snoop_t *s, uint8_t *vram, geo3d_t *geo) {
    if (s->chip != SNOOP_CHIP_MSX) {
        snoop_set_chip(s, SNOOP_CHIP_V9968, vram, geo);
        return;
    }
    v9968_t *v = &s->vdp;
    memcpy(vram, v->vram, V9968_VRAM_SIZE_V58);
    memset(vram + V9968_VRAM_SIZE_V58, 0, V9968_VRAM_SIZE - V9968_VRAM_SIZE_V58);
    v->vram = vram;
    v->vram_mask = V9968_VRAM_SIZE - 1u;
    if (geo) geo3d_reset(geo);
    v->geo = geo;
    s->chip = SNOOP_CHIP_V9968;
    s->ack_edge_valid = false;
}

void snoop_reset(snoop_t *s) {
    if (s->chip == SNOOP_CHIP_V9990) {
        v9990_reset(&s->gfx);
    } else {
        v9968_reset(&s->vdp);       /* V58 mode, R#20/R#21 locked; geo3d too */
        s->vdp.gamma = false;
    }
    s->palette_written = false;
    s->r9_written = false;
    s->ack_edge_valid = false;
}

/* ------------------------------------------------------------------ */
/* Chip properties                                                     */
/* ------------------------------------------------------------------ */

static inline bool is_gfx(const snoop_t *s) { return s->chip == SNOOP_CHIP_V9990; }

static inline bool hscan_31k(const snoop_t *s) {
    return is_gfx(s) && (s->gfx.regs[V9990_R_SCREEN_MODE1] & V9990_R7_HSCN);
}

unsigned snoop_clk_per_line(const snoop_t *s) {
    return hscan_31k(s) ? SNOOP_CLK_PER_LINE / 2u : SNOOP_CLK_PER_LINE;
}

/* 262 or 313 lines: R#9 bit 1 once software has written R#9 (V9938/V9958,
 * the new length applies from the next frame as on the real VDP); the
 * TMS9918 family has no R#9 (PAL machines use a TMS9929), so there the
 * length is measured from the /INT period. The V9990 has R#7 PAL and the
 * 31kHz modes (B5/B6). */
unsigned snoop_lines_per_frame(const snoop_t *s) {
    if (is_gfx(s)) {
        if (hscan_31k(s)) return SNOOP_LINES_31K;
        /* the real chip's frame rate does not follow R#7 PAL (Chase H.Q. sets it
         * on a 60Hz board: 261.6 lines measured), so use the measured length */
        if (s->frame_lines) return s->frame_lines;
        return (s->gfx.regs[V9990_R_SCREEN_MODE1] & V9990_R7_PAL) ? SNOOP_LINES_PAL : SNOOP_LINES_NTSC;
    }
    if (!s->r9_written && s->frame_lines) return s->frame_lines;
    return (s->vdp.regs[9] & 0x02) ? SNOOP_LINES_PAL : SNOOP_LINES_NTSC;
}

/* Display lines per field. The V9990's interlaced pictures are followed as
 * one field (its renderer has no EO line selection). */
unsigned snoop_height(const snoop_t *s) {
    if (!is_gfx(s)) return v9968_lines_per_field(&s->vdp);
    unsigned h = v9990_display_height(&s->gfx);
    uint8_t r7 = s->gfx.regs[V9990_R_SCREEN_MODE1];
    if ((r7 & (V9990_R7_IL | V9990_R7_EO)) == (V9990_R7_IL | V9990_R7_EO) && !(r7 & V9990_R7_HSCN))
        h /= 2;
    return h;
}

unsigned snoop_display_width(const snoop_t *s) {
    if (is_gfx(s)) return v9990_display_width(&s->gfx);
    unsigned m = ((s->vdp.regs[0] >> 1) & 7u) << 2 | ((s->vdp.regs[1] >> 3) & 1u) << 1 |
                 ((s->vdp.regs[1] >> 4) & 1u);
    return (m == 0x10 || m == 0x14 || m == 0x09) ? 512 : 256;      /* G5, G6, T2 */
}

/* the same for a line's register snapshot (MSX VDP, V9968) */
unsigned snoop_line_width(const snoop_line_t *l) {
    unsigned m = ((l->v.regs[0] >> 1) & 7u) << 2 | ((l->v.regs[1] >> 3) & 1u) << 1 |
                 ((l->v.regs[1] >> 4) & 1u);
    return (m == 0x10 || m == 0x14 || m == 0x09) ? 512 : 256;      /* G5, G6, T2 */
}

static inline bool frame_int_enabled(const snoop_t *s) {
    if (is_gfx(s)) return s->gfx.regs[V9990_R_INT_ENABLE] & V9990_INT_VI;
    return s->vdp.regs[1] & 0x20;                                    /* IE0 */
}

static inline bool line_int_enabled(const snoop_t *s) {
    if (is_gfx(s)) return s->gfx.regs[V9990_R_INT_ENABLE] & V9990_INT_HI;
    return s->vdp.regs[0] & 0x10;                                    /* IE1 */
}

static bool period_is(uint32_t d, unsigned lines, unsigned cpl) {
    uint32_t f = lines * cpl;
    return d > f - 2 * cpl && d < f + 2 * cpl;
}

/* ------------------------------------------------------------------ */
/* Command engines                                                     */
/* ------------------------------------------------------------------ */

static inline bool gfx_cmd_running(const v9990_t *g) {
    /* LMMC/CMMC are driven by the CPU's data writes */
    return g->cmd.op == V9990_CMD_LMMM || g->cmd.op == V9990_CMD_LMMV || g->cmd.op == V9990_CMD_CMMM;
}

static inline bool geo_running(const v9968_t *v) { return v->geo && v->geo->running; }

/* Busy and not waiting for the CPU */
static inline bool cmd_running(const snoop_t *s) {
    if (is_gfx(s)) return gfx_cmd_running(&s->gfx);
    const v9968_t *v = &s->vdp;
    if (geo_running(v)) return true;
    return v9968_cmd_busy(v) && !v9968_cmd_waiting_cpu(v);
}

/* Runs the engine for up to `budget` clocks, returns the clocks used. */
static SNOOP_HOT unsigned cmd_run(snoop_t *s, unsigned budget) {
    switch (s->chip) {
    case SNOOP_CHIP_V9990: {
        unsigned ops = budget / SNOOP_CMD_PER_CLK * SNOOP_V9990_OPS_PER_CLK;
        if (!ops) ops = 1;
        v9990_cmd_step(&s->gfx, ops);
        return budget;
    }
    case SNOOP_CHIP_V9968: {
        unsigned used = v9968_service(&s->vdp, budget);
        return used ? used : (geo_running(&s->vdp) ? 1u : 0u);
    }
    default:
        return v9968_cmd_step(&s->vdp, budget);
    }
}

/* ------------------------------------------------------------------ */
/* I/O                                                                 */
/* ------------------------------------------------------------------ */

SNOOP_HOT bool snoop_io_must_wait(const snoop_t *s, unsigned port, bool read, uint8_t data) {
    if (!cmd_running(s)) return false;
    if (is_gfx(s)) {
        /* a command register written through P#3 */
        unsigned r = s->gfx.reg_select & V9990_REGSEL_MASK;
        return !read && port == V9990_PORT_REG_DATA && r >= V9990_R_CMD_SX0 && r <= V9990_R_CMD_OP;
    }
    const v9968_t *v = &s->vdp;
    if (s->chip == SNOOP_CHIP_V9968 && !read &&
        (port == V9968_PORT_GEO_INDEX || port == V9968_PORT_GEO_DATA))
        return true;                                             /* next geo3d job */
    /* geo3d between two of its commands leaves the engine idle for a moment:
     * the CPU only sees it idle after the real geo3d finished, which is long
     * before ours, so its writes to the command registers must wait for it too */
    if (!geo_running(v) && (!v9968_cmd_busy(v) || v9968_cmd_waiting_cpu(v))) return false;
    if (read) return port == 1 && v->regs[15] == 7;              /* S#7 */
    if (port == 1) return v->second && (data & 0x80) && (data & 0x3F) >= 32;
    if (port == 3) return v->reg_ptr >= 32;
    return false;
}

SNOOP_HOT bool snoop_cmd_catch_up(snoop_t *s, unsigned budget) {
    if (!cmd_running(s)) return false;
    cmd_run(s, budget);
    return cmd_running(s);
}

static void frame_edge(snoop_t *s, uint32_t clk);

/* The external chip's frame interrupt was acknowledged: the pending edge
 * was its vertical blanking. */
static void acknowledged(snoop_t *s) {
    if (!s->ack_edge_valid) return;
    s->ack_edge_valid = false;
    if ((uint32_t)(s->now - s->ack_edge_clk) > SNOOP_ACK_WINDOW_LINES * snoop_clk_per_line(s)) return;
    if (!frame_int_enabled(s)) return;
    s->ack_period[s->acks & 7] = (uint16_t)((s->ack_edge_clk - s->ack_prev_clk) / 16u);
    s->ack_prev_clk = s->ack_edge_clk;
    s->acks++;
    frame_edge(s, s->ack_edge_clk);
}

SNOOP_HOT void snoop_io(snoop_t *s, unsigned port, bool read, uint8_t data) {
    s->events++;
    if (is_gfx(s)) {
        port &= 15;
        if (read) {
            (void)v9990_read_port(&s->gfx, (uint8_t)port);
            return;
        }
        if (port == V9990_PORT_INT_FLAG && (data & V9990_INT_VI)) acknowledged(s);
        if (port == V9990_PORT_PALETTE_DATA) s->palette_written = true;
        v9990_write_port(&s->gfx, (uint8_t)port, data);
        return;
    }

    v9968_t *v = &s->vdp;
    port &= s->chip == SNOOP_CHIP_V9968 ? 7 : 3;
    if (read) {
        if (s->chip == SNOOP_CHIP_V9968 && port == 1 && v->regs[15] == 0) {
            if (!s->ack_edge_valid && (data & 0x80) && s->inta_valid) {
                s->ack_edge_clk = s->inta_clk;      /* no /INT edge seen: the interrupt taken */
                s->ack_edge_valid = true;
                s->edge_late = true;
            }
            s->inta_valid = false;
            acknowledged(s);
        }
        (void)v9968_read_port(v, (uint8_t)port);
        return;
    }
    if (s->vdp_type == SNOOP_VDP_TMS9918 && s->chip == SNOOP_CHIP_MSX) {
        /* TMS9918: 3-bit register number, no palette / indirect ports */
        if (port >= 2) return;
        if (port == 1 && v->second && (data & 0x80)) data = 0x80 | (data & 0x07);
    }
    if (s->chip == SNOOP_CHIP_V9968 && port == V9968_PORT_INT && (data & V9968_INT_FRAME)) acknowledged(s);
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
        if (is_gfx(s)) v9990_video_vblank_end(&s->gfx);  /* scroll latches, EO */
        else v9968_video_vblank_end(&s->vdp);            /* field, blink, sprite shuffle */
    }
    s->line = (uint16_t)line;
    unsigned h = snoop_height(s);
    if (is_gfx(s)) {
        /* the line counter that vertical scroll writes restart from (in
         * picture lines: two per line of an interlaced field) */
        if (line < h) v9990_video_line_start(&s->gfx, v9990_display_height(&s->gfx) > h ? 2u * line : line);
        else if (line == h) v9990_video_vblank_start(&s->gfx);
    }
    if (line == h && frame_int_enabled(s)) {
        /* no /INT edge matched the vertical blanking for 3 frames (frame
         * length changed, line interrupts in the way...): take the next one */
        if (s->frames_unsynced++ >= 3) s->locked = false;
    }
    if (line <= h && s->on_line) s->on_line(s->ctx, s, line);
}

SNOOP_HOT void snoop_advance(snoop_t *s, uint32_t clk) {
    if ((int32_t)(clk - s->now) > 0) s->now = clk;
    for (;;) {
        unsigned cpl = snoop_clk_per_line(s);
        if ((int32_t)(clk - s->line_clk) < (int32_t)cpl) break;
        s->line_clk += cpl;
        enter_line(s, s->line + 1u);
    }

    /* command engine: as fast as the real one (x2), never in big bursts */
    int32_t d = (int32_t)(clk - s->cmd_clk);
    s->cmd_clk = clk;
    if (!cmd_running(s)) {
        s->cmd_credit = 0;
        return;
    }
    if (d > 0) s->cmd_credit += d * (int32_t)SNOOP_CMD_PER_CLK;
    if (s->cmd_credit > 4096) s->cmd_credit = 4096;
    if (s->cmd_credit > 0)
        s->cmd_credit -= (int32_t)cmd_run(s, (unsigned)s->cmd_credit);
}

SNOOP_HOT void snoop_int_edge(snoop_t *s, uint32_t clk) {
    if (s->chip != SNOOP_CHIP_MSX) {
        /* only the chip's own frame interrupt counts, known by its
         * acknowledge (see snoop.h) */
        if (s->ack_edge_valid) s->int_ignored++;
        s->ack_edge_clk = clk;
        s->ack_edge_valid = true;
        s->edge_late = false;
        return;
    }
    s->edge_late = false;
    frame_edge(s, clk);
}

/* A vertical blanking edge of the followed chip at `clk` (now or a little
 * earlier). */
static SNOOP_HOT void frame_edge(snoop_t *s, uint32_t clk) {
    if (!frame_int_enabled(s)) {             /* not the VDP's frame */
        s->int_ignored++;
        return;
    }
    unsigned cpl = snoop_clk_per_line(s);
    /* frame length: with line interrupts there are several edges per
     * frame, so look for one frame period to any of the last three edges */
    for (unsigned k = 0; k < 3; k++) {
        uint32_t period = clk - s->edge_clk[k];
        if (period_is(period, SNOOP_LINES_NTSC, cpl)) { s->frame_lines = SNOOP_LINES_NTSC; break; }
        if (period_is(period, SNOOP_LINES_PAL, cpl))  { s->frame_lines = SNOOP_LINES_PAL;  break; }
    }
    s->edge_clk[2] = s->edge_clk[1];
    s->edge_clk[1] = s->edge_clk[0];
    s->edge_clk[0] = clk;
    /* external chips: the edge is known at its acknowledge, a little later */
    bool past = s->chip != SNOOP_CHIP_MSX && (int32_t)(s->now - clk) > 0;
    if (!past) snoop_advance(s, clk);
    unsigned h = snoop_height(s), total = snoop_lines_per_frame(s);
    /* the line we were on at `clk` */
    int at = (int)s->line;
    int32_t back = (int32_t)(s->line_clk - clk);
    if (past && back > 0) at -= (int)(((uint32_t)back + cpl - 1u) / cpl);
    int dist = at - (int)h;                  /* where we think we are */
    while (dist > (int)total / 2) dist -= (int)total;
    while (dist < -(int)total / 2) dist += (int)total;
    bool near = dist >= -SYNC_WINDOW_LINES && dist <= SYNC_WINDOW_LINES;

    if (s->locked && s->edge_late) {
        /* An interrupt acknowledge is never earlier than the vertical
         * blanking, but a game that disables interrupts for a while makes it
         * late by several lines. Following those would move the frame (and
         * every split of the screen) from frame to frame: only an edge
         * earlier than the predicted one moves the phase. A later one is
         * dropped, but the least late of 16 of them moves the phase later by
         * half of it, so a phase that really moved (a timer that runs fast,
         * a new frame length) is found again in a few steps. */
        int dl = (int)s->line - (int)h;
        while (dl > (int)total / 2) dl -= (int)total;
        while (dl < -(int)total / 2) dl += (int)total;
        int32_t late = (int32_t)(clk - (s->line_clk - (uint32_t)(dl * (int)cpl)));
        if (late > 0) {
            if (s->late_n == 0 || late < s->late_min) s->late_min = late;
            if (++s->late_n >= 16) {
                s->line_clk += (uint32_t)(s->late_min / 2);
                s->late_n = 0;
            }
            s->cand_valid = false;
            s->frames_unsynced = 0;
            return;
        }
        if (near) s->late_n = 0;        /* taken below; a stray early one (another interrupt) is not */
    }
    if (s->locked && !near) {
        /* a line interrupt (IE1), another device on /INT, or real drift:
         * only follow it if the next edge comes exactly one frame later */
        uint32_t frame_clk = total * cpl;
        int32_t err = (int32_t)(clk - s->cand_clk - frame_clk);
        bool confirmed = s->cand_valid && !line_int_enabled(s) &&
                         err > -(int32_t)(2 * cpl) && err < (int32_t)(2 * cpl);
        s->cand_clk = clk;
        s->cand_valid = true;
        if (!confirmed) {
            s->int_ignored++;
            return;
        }
    }
    s->cand_valid = false;
    s->frames_unsynced = 0;
    if (!near) {
        s->resync_dist_sum += dist;
        s->resync_dist[s->resyncs & 7] = (int16_t)dist;
        s->resyncs++;
    }

    /* finish the picture if we are behind, then take the edge's phase */
    if (dist < 0 && s->line < h) {
        for (unsigned l = s->line + 1u; l <= h; l++) enter_line(s, l);
    }
    s->line = (uint16_t)h;
    s->line_clk = clk;
    s->locked = true;
    if (past) snoop_advance(s, s->now);
}

/* ------------------------------------------------------------------ */
/* Snapshots                                                           */
/* ------------------------------------------------------------------ */

SNOOP_HOT void snoop_capture_line(const snoop_t *s, unsigned line, snoop_line_t *out) {
    out->line = (uint16_t)line;
    out->height = (uint16_t)snoop_height(s);
    out->frame = s->frame;
    out->chip = (uint8_t)s->chip;
    if (is_gfx(s)) {
        const v9990_t *g = &s->gfx;
        memcpy(out->g.regs, g->regs, sizeof(out->g.regs));
        out->g.sys_ctrl = g->sys_ctrl;
        out->g.ay_high = g->scroll_ay_high;
        out->g.by_high = g->scroll_by_high;
        out->g.offset_a = g->line_offset_a;
        out->g.offset_b = g->line_offset_b;
        memcpy(out->g.palette, g->palette_rgb565, sizeof(out->g.palette));
        out->field = (g->status & V9990_ST_EO) ? 1 : 0;
        return;
    }
    const v9968_t *v = &s->vdp;
    memcpy(out->v.regs, v->regs, sizeof(out->v.regs));
    bool tms = s->chip == SNOOP_CHIP_MSX &&
               (s->palette_mode == SNOOP_PAL_TMS ||
                (s->palette_mode == SNOOP_PAL_AUTO && !s->palette_written));
    memcpy(out->v.palette, tms ? tms_palette : v->palette, sizeof(out->v.palette));
    out->field = v->field;
    out->blink_page = v->blink_page;
    out->shuffle_start = v->shuffle_start;
}

SNOOP_HOT void snoop_apply_line(v9968_t *shadow, const snoop_line_t *l) {
    memcpy(shadow->regs, l->v.regs, sizeof(l->v.regs));
    memcpy(shadow->palette, l->v.palette, sizeof(l->v.palette));
    shadow->field = l->field;
    shadow->blink_page = l->blink_page;
    shadow->shuffle_start = l->shuffle_start;
}

SNOOP_HOT void snoop_apply_line_gfx(v9990_t *shadow, const snoop_line_t *l) {
    memcpy(shadow->regs, l->g.regs, sizeof(l->g.regs));
    shadow->sys_ctrl = l->g.sys_ctrl;
    shadow->scroll_ay_high = l->g.ay_high;
    shadow->scroll_by_high = l->g.by_high;
    shadow->line_offset_a = l->g.offset_a;
    shadow->line_offset_b = l->g.offset_b;
    memcpy(shadow->palette_rgb565, l->g.palette, sizeof(l->g.palette));
}
