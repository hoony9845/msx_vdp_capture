/*
 * CAPTURE.INI: "key=value" lines, ';' starts a comment.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ff.h"
#include "config.h"
#include "snoop.h"

config_t config;

static const char default_ini[] =
    "; MSX VDP capture cartridge settings (read at power-on)\r\n"
    "\r\n"
    "; The VDP to capture is set with the DIP switch on the cartridge:\r\n"
    ";   1 = V9968 cartridge (88h), 2 = V9990, 3 = V9968 at 98h (MSX2++).\r\n"
    "; With all switches OFF, chip= decides, with the number of the switch\r\n"
    "; (anything else, or no line: 3):\r\n"
    ";   chip=1  V9968 cartridge (external), at 88h\r\n"
    ";   chip=2  V9990 cartridge\r\n"
    ";   chip=3  V9968 built into the MSX (MSX2++), at 98h\r\n"
    "chip=3\r\n"
    "; I/O port of the external chip (hex), for chip=1 / 2 or switch 1 / 2:\r\n"
    "; auto = 60 (V9990) / 88 (V9968)\r\n"
    "chip_port=auto\r\n"
    "; auto (V9938/V9958, also right for most MSX1 software) or tms9918\r\n"
    "vdp=auto\r\n"
    "; auto: TMS9918 colours until software sets the palette (MSX1), else the\r\n"
    ";       palette registers; msx2: always the palette; tms: always TMS9918\r\n"
    "palette=auto\r\n"
    "; video width: auto (follows the screen mode: 512 dots in a 512-dot mode,\r\n"
    "; else 256; when the mode changes for good the file ends and the next one\r\n"
    "; has the new width; V9990: its width, halved above 512), 256 or 512 (fixed)\r\n"
    "width=auto\r\n"
    "; full = every frame (60/50 fps), half = every second frame\r\n"
    "fps=full\r\n"
    "; frames between key frames (seeking in players)\r\n"
    "keyframe=120\r\n"
    "; screenshots: native (256/512 x 192/212) or double (512 x 384/424)\r\n"
    "shot=native\r\n"
    "; MSX software control: OUT (port),1 = screenshot, OUT (port),2 = start/stop\r\n"
    "; recording. none or a free port in hex, e.g. 2E\r\n"
    "ctrl_port=none\r\n"
    "; sound from the AUDIO IN jack: stereo, mono (left/tip channel only, for\r\n"
    "; a mono cable) or off\r\n"
    "audio=stereo\r\n";

void config_defaults(config_t *c) {
    c->chip_port = -1;
    c->vdp_port = 0x98;
    c->chip = 3;
    c->vdp_type = SNOOP_VDP_AUTO;
    c->palette = SNOOP_PAL_AUTO;
    c->width = 0;
    c->fps_div = 1;
    c->key_interval = 120;
    c->shot_double = false;
    c->ctrl_port = -1;
    c->audio = AUDIO_STEREO;
}

static char *trim(char *s) {
    while (*s == ' ' || *s == '\t') s++;
    char *e = s + strlen(s);
    while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
    return s;
}

static void set(config_t *c, const char *k, const char *v) {
    if (!strcmp(k, "chip_port")) {
        c->chip_port = !strcmp(v, "auto") || !*v ? -1 : (int)(strtoul(v, NULL, 16) & 0xFF);
    } else if (!strcmp(k, "chip")) {
        unsigned n = (unsigned)strtoul(v, NULL, 10);
        c->chip = (n == 1 || n == 2) ? (uint8_t)n : 3;
    } else if (!strcmp(k, "vdp")) {
        c->vdp_type = !strcmp(v, "tms9918") ? SNOOP_VDP_TMS9918 : SNOOP_VDP_AUTO;
    } else if (!strcmp(k, "palette")) {
        c->palette = !strcmp(v, "msx2") ? SNOOP_PAL_MSX2 : !strcmp(v, "tms") ? SNOOP_PAL_TMS : SNOOP_PAL_AUTO;
    } else if (!strcmp(k, "width")) {
        unsigned w = (unsigned)atoi(v);
        c->width = (w == 256 || w == 512) ? w : 0;
    } else if (!strcmp(k, "fps")) {
        c->fps_div = !strcmp(v, "half") ? 2 : 1;
    } else if (!strcmp(k, "keyframe")) {
        int n = atoi(v);
        c->key_interval = n < 1 ? 1 : n > 3000 ? 3000 : (unsigned)n;
    } else if (!strcmp(k, "shot")) {
        c->shot_double = !strcmp(v, "double");
    } else if (!strcmp(k, "audio")) {
        c->audio = !strcmp(v, "off") ? AUDIO_OFF : !strcmp(v, "mono") ? AUDIO_MONO : AUDIO_STEREO;
    } else if (!strcmp(k, "ctrl_port")) {
        c->ctrl_port = !strcmp(v, "none") || !*v ? -1 : (int)strtoul(v, NULL, 16);
    }
}

uint8_t config_chip_port(const config_t *c, int chip) {
    return c->chip_port >= 0 ? (uint8_t)c->chip_port : snoop_default_port((snoop_chip_t)chip);
}

void config_load(const char *path) {
    config_defaults(&config);
    FIL f;
    if (f_open(&f, path, FA_READ) != FR_OK) {
        if (f_open(&f, path, FA_WRITE | FA_CREATE_NEW) == FR_OK) {
            UINT bw;
            f_write(&f, default_ini, sizeof(default_ini) - 1, &bw);
            f_close(&f);
        }
        return;
    }
    char buf[1024];
    UINT n = 0;
    f_read(&f, buf, sizeof(buf) - 1, &n);
    f_close(&f);
    buf[n] = 0;
    for (char *line = strtok(buf, "\n"); line; line = strtok(NULL, "\n")) {
        char *semi = strchr(line, ';');
        if (semi) *semi = 0;
        char *eq = strchr(line, '=');
        if (!eq) continue;
        *eq = 0;
        char *k = trim(line), *v = trim(eq + 1);
        for (char *p = v; *p; p++) if (*p >= 'A' && *p <= 'Z') *p += 32;     /* hex digits too */
        set(&config, k, v);
    }
}
