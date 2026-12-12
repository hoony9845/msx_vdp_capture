/*
 * VDP bus snooper: rebuilds the state of a VDP from the I/O cycles seen on
 * the cartridge slot, and follows its scan timing so that every display
 * line can be rendered with the register values it had on screen. No Pico
 * SDK dependencies (the host tools use it).
 *
 * One VDP is followed at a time (snoop_set_chip):
 *   SNOOP_CHIP_MSX    the MSX's own VDP (TMS9918, V9938 or V9958), ports
 *                     98h-9Bh: the V9968 core in its V9958 compatible mode,
 *                     TMS9918 machines by the TMS palette (until software
 *                     writes the palette) and the optional register masking
 *   SNOOP_CHIP_V9968  a V9968 (HRA!) with geo3d: the cartridge at 88h-8Fh, or
 *                     at 98h-9Fh as the MSX2++'s built-in VDP (or the
 *                     cartridge with its DIP switch on 98h), where it is the
 *                     MSX's VDP and snoop_promote_v9968() takes over the
 *                     state followed so far
 *   SNOOP_CHIP_V9990  a V9990 cartridge (GFX9000 / PowerGraph, 60h-6Fh)
 *
 *   I/O cycles   : snoop_io() for every access to the chip's ports
 *   time         : snoop_advance() with a free-running Z80 clock count
 *                  (the slot's CLOCK pin, 3.58MHz = 228 per display line)
 *   frame sync   : snoop_int_edge() on each falling edge of the slot /INT
 *   output       : the line callback, at the start of each display line
 *                  and once at the end of the picture (line == height)
 *
 * Frame sync of the external chips: /INT is shared with the MSX's VDP (and
 * anything else), and the external chip runs on its own crystal. An edge
 * only counts as the external chip's vertical blanking when the software
 * acknowledges that chip's frame interrupt shortly afterwards (V9990: P#6
 * write with VI; V9968: S#0 read or port 4 write with FI). Without frame
 * interrupts the chip's line count runs free at the nominal rate.
 */
#ifndef SNOOP_H
#define SNOOP_H

#include <stdbool.h>
#include <stdint.h>
#include "v9968.h"
#include "v9990.h"

#define SNOOP_CLK_PER_LINE   228u    /* 1368 VDP clocks / 6 */
#define SNOOP_LINES_NTSC     262u
#define SNOOP_LINES_PAL      313u
#define SNOOP_LINES_31K      525u    /* V9990 B5/B6 (HSCN) */
#define SNOOP_CMD_PER_CLK    48u     /* command engine clocks per Z80 clock: */
                                     /* 85.9MHz / 3.58MHz, run 2x fast so we */
                                     /* are rarely behind the real VDP */
#define SNOOP_V9990_OPS_PER_CLK 16u  /* V9990 blitter dots per Z80 clock (fast) */
#define SNOOP_ACK_WINDOW_LINES  48u  /* /INT edge -> acknowledge, at most (Chase H.Q.: 16..31) */

typedef enum { SNOOP_CHIP_MSX = 0, SNOOP_CHIP_V9968, SNOOP_CHIP_V9990 } snoop_chip_t;
typedef enum { SNOOP_VDP_AUTO = 0, SNOOP_VDP_TMS9918 } snoop_vdp_t;
typedef enum { SNOOP_PAL_AUTO = 0, SNOOP_PAL_MSX2, SNOOP_PAL_TMS } snoop_palette_t;

/* Register state of one display line, for rendering on another core. */
typedef struct {
    uint16_t line;                   /* 0 .. height-1, height = end of picture */
    uint16_t height;                 /* lines per field (192 / 212, V9990 212 .. 480) */
    uint32_t frame;
    uint8_t  chip;                   /* snoop_chip_t */
    uint8_t  field, blink_page, shuffle_start;
    union {
        struct {                     /* MSX VDP, V9968 */
            uint8_t  regs[28];
            uint16_t palette[16];    /* 15-bit colours (V9968 EPAL: entries 0-15) */
        } v;
        struct {                     /* V9990 */
            uint8_t  regs[32];
            uint8_t  sys_ctrl, ay_high, by_high, pad;
            uint16_t offset_a, offset_b;
            uint16_t palette[64];    /* RGB565 */
        } g;
    };
} snoop_line_t;

typedef struct snoop snoop_t;
typedef void (*snoop_line_fn)(void *ctx, snoop_t *s, unsigned line);

struct snoop {
    snoop_chip_t chip;
    v9968_t  vdp;                    /* MSX VDP or V9968 */
    v9990_t  gfx;                    /* V9990 */
    snoop_vdp_t     vdp_type;
    snoop_palette_t palette_mode;
    bool     palette_written;        /* software wrote the palette port since reset */
    bool     r9_written;             /* ... and R#9 (so it is a V9938/V9958) */

    /* scan timing */
    uint32_t now;                    /* latest Z80 clock count seen */
    uint32_t line_clk;               /* Z80 clock count at the start of `line` */
    uint16_t line;                   /* 0 = first display line */
    bool     locked;                 /* phase taken from a /INT edge */
    uint32_t cand_clk;               /* unconfirmed vblank edge (see .c) */
    bool     cand_valid;
    uint32_t edge_clk[3];            /* last /INT edges, newest first */
    uint16_t frame_lines;            /* measured frame length, 0 = not yet */
    uint8_t  frames_unsynced;        /* frames since an edge matched */
    uint32_t frame;
    uint32_t ack_edge_clk;           /* external chips: edge waiting for its */
    bool     ack_edge_valid;         /* acknowledge */
    uint32_t inta_clk;               /* last interrupt acknowledge cycle (M1 + IORQ): when a */
    int32_t  late_min;               /* smallest lateness of the last late_n late edges (clocks) */
    uint8_t  late_n;
    bool     edge_late;              /* the pending edge is an interrupt acknowledge: never early, often late */
    bool     inta_valid;             /* machine has no /INT on the slot, it dates the edge */

    /* command engine pacing */
    uint32_t cmd_clk;
    int32_t  cmd_credit;

    snoop_line_fn on_line;
    void    *ctx;

    /* statistics */
    uint32_t resyncs, events, int_ignored, acks;
    int32_t resync_dist_sum;         /* diagnostics: lines we were off at each resync */
    int16_t resync_dist[8];          /* the last few (ring) */
    uint32_t ack_prev_clk;
    uint16_t ack_period[8];          /* diagnostics: clocks between acks, /16 */
};

/* Starts with the MSX's own VDP; vram: V9968_VRAM_SIZE_V58 bytes. */
void snoop_init(snoop_t *s, uint8_t *vram, snoop_line_fn on_line, void *ctx);
/* Follows another chip from now on (its state starts from power-on).
 * vram: V9968_VRAM_SIZE_V58 (MSX), V9968_VRAM_SIZE (V9968) or
 * V9990_VRAM_SIZE bytes; geo: the V9968's geo3d unit (V9968 only). */
void snoop_set_chip(snoop_t *s, snoop_chip_t chip, uint8_t *vram, geo3d_t *geo);
/* MSX VDP -> V9968 at the same ports, keeping the state: the MSX VDP is
 * followed as the V9968 core in its power-on (V9958 compatible) mode, so a
 * built-in V9968 continues seamlessly from the BIOS's start-up. The 128KB
 * VRAM is copied into `vram` (V9968_VRAM_SIZE bytes, the rest cleared)
 * before `geo` is cleared, so geo may reuse the old VRAM's memory. */
void snoop_promote_v9968(snoop_t *s, uint8_t *vram, geo3d_t *geo);
void snoop_reset(snoop_t *s);                    /* MSX /RESET */

/* Ports of a chip: base and the mask of the decoded address bits */
static inline uint8_t snoop_port_mask(snoop_chip_t c) {
    return c == SNOOP_CHIP_V9990 ? 0xF0 : c == SNOOP_CHIP_V9968 ? 0xF8 : 0xFC;
}
static inline uint8_t snoop_default_port(snoop_chip_t c) {
    return c == SNOOP_CHIP_V9990 ? 0x60 : c == SNOOP_CHIP_V9968 ? 0x88 : 0x98;
}

/* One I/O cycle on the chip's ports: port = offset from the base
 * (0-3 MSX VDP, 0-7 V9968, 0-15 V9990). */
void snoop_io(snoop_t *s, unsigned port, bool read, uint8_t data);
/* True if this cycle must wait until the command engine has caught up:
 * it rewrites a command register (or feeds geo3d, or reads S#7) while a
 * command that the real chip has (by the software's own CE polling)
 * finished is still running here. Run snoop_cmd_catch_up() and ask again. */
bool snoop_io_must_wait(const snoop_t *s, unsigned port, bool read, uint8_t data);
/* Runs the command engine for up to `budget` engine clocks regardless of
 * the time; returns false once it is idle or waiting for the CPU. */
bool snoop_cmd_catch_up(snoop_t *s, unsigned budget);

/* Time: emits the line callbacks up to `clk` and paces the command engine. */
void snoop_advance(snoop_t *s, uint32_t clk);
/* Falling edge of /INT at `clk` (the VDP's vertical blanking interrupt
 * starts at the end of the last display line). */
void snoop_int_edge(snoop_t *s, uint32_t clk);
/* An interrupt acknowledge cycle (IORQ with neither /RD nor /WR) now. Where
 * the VDP's /INT does not reach the slot (the built-in VDP of some MSX2),
 * this stands in for the edge: the S#0 read that follows with the frame
 * flag set (bit 7) is the acknowledge of the frame interrupt taken just
 * before. */
static inline void snoop_inta(snoop_t *s) { s->inta_clk = s->now; s->inta_valid = true; }

unsigned snoop_lines_per_frame(const snoop_t *s);
unsigned snoop_clk_per_line(const snoop_t *s);
unsigned snoop_height(const snoop_t *s);
/* Frame period in 21.47727MHz master clocks (1368 x 262 on an NTSC MSX) */
static inline uint32_t snoop_frame_master_clocks(const snoop_t *s) {
    return 6u * snoop_clk_per_line(s) * snoop_lines_per_frame(s);
}
static inline bool snoop_pal_timing(const snoop_t *s) { return snoop_lines_per_frame(s) == SNOOP_LINES_PAL; }
/* Native width of the picture now on screen (256/512, V9990 256 .. 1024) */
unsigned snoop_display_width(const snoop_t *s);
/* ... of a line's snapshot: 256 or 512 dots (MSX VDP, V9968) */
unsigned snoop_line_width(const snoop_line_t *l);
static inline const char *snoop_chip_name(snoop_chip_t c) {
    return c == SNOOP_CHIP_V9990 ? "V9990" : c == SNOOP_CHIP_V9968 ? "V9968" : "MSX VDP";
}

/* Line snapshots (taken in the line callback, applied on the render side) */
void snoop_capture_line(const snoop_t *s, unsigned line, snoop_line_t *out);
/* Loads a snapshot into `shadow`, a v9968_t whose vram points at the live
 * VRAM; render it with v9968_render_line_c15(). */
void snoop_apply_line(v9968_t *shadow, const snoop_line_t *l);
/* The same for the V9990: render with v9990_render_line(). */
void snoop_apply_line_gfx(v9990_t *shadow, const snoop_line_t *l);

#endif
