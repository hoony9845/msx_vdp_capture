/*
 * Buttons (12mm tact switches, active low) and the three status LEDs.
 *
 *   STATUS (green) : on = ready (SD card mounted)
 *                    slow blink = no SD card / not formatted
 *                    fast blink = SD card error
 *                    short off-flash = screenshot saved
 *                    2 flashes/s while waiting for the MSX (/RESET low)
 *   REC (red)      : on = recording, blinking = recording but frames are
 *                    being dropped (SD card too slow)
 *   SD (yellow)    : SD card access
 *   MSX / 9968 / 9990 (blue, top left): the VDP being captured (chip= in
 *                    CAPTURE.INI; the MSX VDP until the card is mounted)
 */
#ifndef UI_H
#define UI_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { STAT_BOOT, STAT_READY, STAT_NO_CARD, STAT_ERROR, STAT_MSX_OFF } ui_status_t;

enum { BTN_SHOT = 1, BTN_REC = 2 };

void ui_init(void);
/* Call often: debounces the buttons, drives the LEDs. Returns BTN_* presses. */
unsigned ui_poll(void);
void ui_set_status(ui_status_t s);
void ui_set_rec(bool on, bool dropping);
void ui_flash_shot(void);
void ui_sd_activity(void);              /* may be called from anywhere */
void ui_set_chip(int chip);             /* snoop_chip_t: 0 MSX, 1 V9968, 2 V9990 */

#endif
