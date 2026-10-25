/*
 * VDP bus snooper: rebuilds the state of the MSX's own VDP (TMS9918, V9938
 * or V9958) from the I/O cycles seen on the cartridge slot, and follows its
 * scan timing so that every display line can be rendered with the register
 * values it had on screen. No Pico SDK dependencies (the host tools use it).
 *
 *   I/O cycles   : snoop_io() for every access to the VDP ports (98h-9Bh)
 *   time         : snoop_advance() with a free-running Z80 clock count
 *                  (the slot's CLOCK pin, 3.58MHz = 228 per display line)
 *   frame sync   : snoop_int_edge() on each falling edge of the slot /INT
 *   output       : the line callback, at the start of each display line
 *                  and once at the end of the picture (line == height)
 *
 * The emulated VDP is the V9968 core in its V9958 compatible mode, which is
 * a superset of the V9938. TMS9918 machines are handled by the TMS palette
 * (until software writes the palette) and the optional register masking.
 */
#ifndef SNOOP_H
#define SNOOP_H

#include <stdbool.h>
#include <stdint.h>
#include "v9968.h"

#define SNOOP_CLK_PER_LINE   228u    /* 1368 VDP clocks / 6 */
#define SNOOP_LINES_NTSC     262u
#define SNOOP_LINES_PAL      313u
#define SNOOP_CMD_PER_CLK    48u     /* command engine clocks per Z80 clock: */
                                     /* 85.9MHz / 3.58MHz, run 2x fast so we */
                                     /* are rarely behind the real VDP */

typedef enum { SNOOP_VDP_AUTO = 0, SNOOP_VDP_TMS9918 } snoop_vdp_t;
typedef enum { SNOOP_PAL_AUTO = 0, SNOOP_PAL_MSX2, SNOOP_PAL_TMS } snoop_palette_t;

/* Register state of one display line, for rendering on another core. */
typedef struct {
    uint8_t  regs[28];
    uint16_t palette[16];            /* 15-bit colours */
    uint8_t  field, blink_page, shuffle_start;
    uint8_t  pad;
    uint16_t line;                   /* 0 .. height-1, height = end of picture */
    uint16_t height;                 /* lines per field (192 / 212) */
    uint32_t frame;
} snoop_line_t;

typedef struct snoop snoop_t;
typedef void (*snoop_line_fn)(void *ctx, snoop_t *s, unsigned line);

struct snoop {
    v9968_t  vdp;
    snoop_vdp_t     vdp_type;
    snoop_palette_t palette_mode;
    bool     palette_written;        /* software wrote port 9Ah since reset */
    bool     r9_written;             /* ... and R#9 (so it is a V9938/V9958) */

    /* scan timing */
    uint32_t line_clk;               /* Z80 clock count at the start of `line` */
    uint16_t line;                   /* 0 = first display line */
    bool     locked;                 /* phase taken from a /INT edge */
    uint32_t cand_clk;               /* unconfirmed vblank edge (see .c) */
    bool     cand_valid;
    uint32_t edge_clk[3];            /* last /INT edges, newest first */
    uint16_t frame_lines;            /* measured frame length, 0 = not yet */
    uint8_t  frames_unsynced;        /* frames since an edge matched */
    uint32_t frame;

    /* command engine pacing */
    uint32_t cmd_clk;
    int32_t  cmd_credit;

    snoop_line_fn on_line;
    void    *ctx;

    /* statistics */
    uint32_t resyncs, events, int_ignored;
};

void snoop_init(snoop_t *s, uint8_t *vram, snoop_line_fn on_line, void *ctx);
void snoop_reset(snoop_t *s);                    /* MSX /RESET */

/* One I/O cycle on the VDP ports: port = 0..3 (offset from 98h). */
void snoop_io(snoop_t *s, unsigned port, bool read, uint8_t data);
/* True if this cycle must wait until the command engine has caught up:
 * it rewrites a command register or reads S#7 while a command that the
 * real VDP has (by the software's own CE polling) finished is still
 * running here. Run snoop_cmd_catch_up() and ask again. */
bool snoop_io_must_wait(const snoop_t *s, unsigned port, bool read, uint8_t data);
/* Runs the command engine for up to `budget` engine clocks regardless of
 * the time; returns false once it is idle or waiting for the CPU. */
bool snoop_cmd_catch_up(snoop_t *s, unsigned budget);

/* Time: emits the line callbacks up to `clk` and paces the command engine. */
void snoop_advance(snoop_t *s, uint32_t clk);
/* Falling edge of /INT at `clk` (the VDP's vertical blanking interrupt
 * starts at the end of the last display line). */
void snoop_int_edge(snoop_t *s, uint32_t clk);

unsigned snoop_lines_per_frame(const snoop_t *s);
static inline unsigned snoop_height(const snoop_t *s) { return v9968_lines_per_field(&s->vdp); }
static inline bool snoop_pal_timing(const snoop_t *s) { return snoop_lines_per_frame(s) == SNOOP_LINES_PAL; }

/* Line snapshots (taken in the line callback, applied on the render side) */
void snoop_capture_line(const snoop_t *s, unsigned line, snoop_line_t *out);
/* Loads a snapshot into `shadow`, a v9968_t whose vram points at the live
 * VRAM; render it with v9968_render_line_c15(). */
void snoop_apply_line(v9968_t *shadow, const snoop_line_t *l);

#endif
