/*
 * Where the main loop was when the board stopped answering.
 *
 * The watchdog restarts the board when the main loop does not come round for
 * a while (a hang or a crash); the watchdog's scratch registers survive that
 * restart. The main loop and the SD card code write what they are about to do
 * into them, so after the restart `stat` can say where it got stuck.
 *   scratch[0]  DIAG_MAGIC | where
 *   scratch[1]  argument of that step (a sector number), or the PC of a fault
 *   scratch[2]  time_us_32() of the line interrupt's last line
 *   scratch[3]  time_us_32() of the main loop's last watchdog feed
 */
#ifndef DIAG_H
#define DIAG_H

#include <stdint.h>
#include "hardware/structs/watchdog.h"
#include "hardware/watchdog.h"
#include "hardware/timer.h"

#define DIAG_MAGIC      0xD1A60000u
#define DIAG_TIMEOUT_MS 8000u

enum {
    DIAG_UI = 1, DIAG_STORAGE = 2, DIAG_USB = 3, DIAG_WRITE_SLOT = 4, DIAG_CLOSE = 5,
    DIAG_SD_WRITE = 10, DIAG_SD_READ = 11, DIAG_SD_BUSY = 12, DIAG_SD_DMA = 14,
    DIAG_FAULT = 0xFFFF,
};

static inline void diag_at(uint32_t where, uint32_t arg) {
    watchdog_hw->scratch[0] = DIAG_MAGIC | where;
    watchdog_hw->scratch[1] = arg;
}
static inline void diag_feed(void) {
    watchdog_update();
    watchdog_hw->scratch[3] = timer_hw->timerawl;
}
static inline void diag_irq(void) { watchdog_hw->scratch[2] = timer_hw->timerawl; }

#endif
