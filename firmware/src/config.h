/*
 * Settings from MSXCAP/CAPTURE.INI on the SD card (written with the
 * defaults when missing). Read once at boot.
 */
#ifndef CONFIG_H
#define CONFIG_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    int      chip_port;         /* chip_port=auto  external chip's base port, -1 = auto
                                   (the chip itself comes from the DIP switch) */
    uint8_t  vdp_port;          /* the MSX VDP's base port: 98h, fixed */
    uint8_t  chip;              /* chip=3  all DIP switches off: as the DIP switch of that number: 1 V9968 at 88h, 2 V9990, 3 V9968 at 98h */
    int      vdp_type;          /* vdp=auto     auto | tms9918 */
    int      palette;           /* palette=auto auto | msx2 | tms */
    unsigned width;             /* width=auto   0 (auto) | 256 | 512 */
    unsigned fps_div;           /* fps=full     full (1) | half (2) */
    unsigned key_interval;      /* keyframe=120 */
    bool     shot_double;       /* shot=native  native | double (512 x 424) */
    int      ctrl_port;         /* ctrl_port=none  hex port, -1 = none */
    int      audio;             /* audio=stereo stereo | mono | off */
} config_t;

enum { AUDIO_OFF = 0, AUDIO_MONO, AUDIO_STEREO };

extern config_t config;

void config_defaults(config_t *c);
/* Loads (or creates) the file; FatFs must be mounted. */
void config_load(const char *path);
/* Base port of an external chip (V9968 / V9990) */
uint8_t config_chip_port(const config_t *c, int chip);

#endif
