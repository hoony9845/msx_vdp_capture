/*
 * geo3d stub: the capture cartridge never sees the V9968 cartridge's geo3d
 * ports, so only the interface that v9968*.c uses is kept (and no RAM).
 */
#ifndef GEO3D_H
#define GEO3D_H

#include <stdbool.h>
#include <stdint.h>

#define GEO3D_CMD_MAX 19

typedef struct {
    bool running;
} geo3d_t;

static inline void geo3d_reset(geo3d_t *g) { g->running = false; }
static inline void geo3d_write(geo3d_t *g, int sel, uint8_t data) { (void)g; (void)sel; (void)data; }
static inline uint8_t geo3d_status(const geo3d_t *g) { (void)g; return 0xFF; }
static inline uint8_t geo3d_peek_data(const geo3d_t *g) { (void)g; return 0xFF; }
static inline void geo3d_read_data(geo3d_t *g) { (void)g; }
static inline unsigned geo3d_next_command(geo3d_t *g, uint8_t bytes[GEO3D_CMD_MAX]) {
    (void)g; (void)bytes; return 0;
}
static inline unsigned geo3d_command_reg(unsigned len, unsigned k) {
    return len != GEO3D_CMD_MAX ? 36 + k : k < 14 ? 32 + k : k < 18 ? 33 + k : 46;
}

#endif
