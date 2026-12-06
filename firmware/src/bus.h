/*
 * MSX bus side (core1): I/O cycle snooping, Z80 clock timebase, /INT frame
 * sync, VDP state (snoop.c) and the line snapshot queue to core0.
 */
#ifndef BUS_H
#define BUS_H

#include <stdbool.h>
#include <stdint.h>
#include "snoop.h"

#define LINE_QUEUE_SIZE 256u         /* power of two */

typedef struct {
    snoop_line_t q[LINE_QUEUE_SIZE];
    volatile uint32_t head;          /* written by core1 */
    volatile uint32_t tail;          /* written by core0 */
    volatile uint32_t dropped;
} line_queue_t;

extern line_queue_t line_queue;
extern snoop_t snoop;

typedef struct {
    uint8_t vdp_port;                /* 98h */
    int     ctrl_port;               /* -1 = none */
    snoop_vdp_t vdp_type;
    snoop_palette_t palette;
} bus_config_t;

void bus_init(const bus_config_t *cfg, uint8_t *vram);
void bus_core1_main(void);

/* Ports from the settings file (may change after boot): the followed
 * chip's base port and the control port */
void bus_set_ports(uint8_t vdp_port, int ctrl_port);
/* Follows another chip from now on (snoop_set_chip on core1, or with
 * `keep` snoop_promote_v9968): returns once core1 has switched. vram/geo
 * as for snoop_set_chip. */
void bus_set_chip(snoop_chip_t chip, uint8_t port, uint8_t *vram, geo3d_t *geo, bool keep);
/* Command written by the MSX to the control port (0 = none); read-and-clear */
uint8_t bus_take_ctrl_command(void);
bool bus_clock_from_slot(void);      /* timebase is the slot CLOCK pin */
void bus_int_late_stats(uint32_t *max_clk, uint32_t *over_line); /* age of /INT edges when the loop saw them */
uint32_t bus_ring_peak(void);        /* highest ring fill seen (events) */
/* events held back for a running VDP command: how often, total and longest wait (us) */
void bus_cmd_wait_stats(uint32_t *n, uint32_t *sum_us, uint32_t *max_us);
bool bus_in_reset(void);

#endif
