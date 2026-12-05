/*
 * Buttons (right-angle tact switches at the top edge, active low), the VDP
 * select DIP switch and the LEDs.
 *
 *   STATUS (green) : on = ready (SD card mounted)
 *                    slow blink = no SD card / not formatted
 *                    fast blink = SD card error
 *                    short off-flash = screenshot saved
 *                    2 flashes/s while waiting for the MSX (/RESET low)
 *   REC (red)      : on = recording, blinking = recording but frames are
 *                    being dropped (SD card too slow)
 *   SD (yellow)    : SD card access
 *   MSX / 9968 / 9990 (blue, top left): the VDP being captured, the same as the
 *                    switch's silkscreen: 3 (98h) lights MSX, 1 (88h) 9968, 2 9990
 *
 * VDP select DIP switch (SW3, top left, ON = closed):
 *   all OFF      : chip= of CAPTURE.INI, the number of the switch above
 *                  (1, 2 or 3); anything else or no line: 3 (main.c wanted_chip)
 *   1 (9968)     : V9968 cartridge (88h, or chip_port= in CAPTURE.INI)
 *   3 (98h)      : V9968 at the MSX VDP's ports (MSX2++ built-in, or the
 *                  cartridge set to 98h), with or without 1
 *   2 (9990)     : V9990 cartridge (60h, or chip_port=); wins over 1 and 3
 */
#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { STAT_BOOT, STAT_READY, STAT_NO_CARD, STAT_ERROR, STAT_MSX_OFF } ui_status_t;

enum { BTN_SHOT = 1, BTN_REC = 2 };
enum { DIP_V9968 = 1, DIP_V9990 = 2, DIP_98H = 4 };

void ui_init(void);
/* Call often: debounces the buttons, drives the LEDs. Returns BTN_* presses. */
unsigned ui_poll(void);
void ui_set_status(ui_status_t s);
void ui_set_rec(bool on, bool dropping);
void ui_flash_shot(void);
void ui_sd_activity(void);              /* may be called from anywhere */
void ui_set_chip(int chip);             /* snoop_chip_t: 0 MSX, 1 V9968, 2 V9990 */
unsigned ui_dip(void);                  /* DIP_* switches that are ON (debounced) */

#endif
