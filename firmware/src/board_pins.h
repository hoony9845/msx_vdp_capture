/*
 * GPIO assignment of the capture cartridge (Waveshare Core2350B). The
 * schematic source is hardware/gen/design.py (GPIO_NETS); keep both in sync.
 *
 * The cartridge only listens to the MSX bus: every slot signal comes in
 * through a 74LVC245 (A -> B, always enabled), nothing is ever driven back.
 */
#ifndef BOARD_PINS_H
#define BOARD_PINS_H

/* ---- MSX bus (inputs, through U1-U3) ----
 * The PIO samples GPIO 0-17 in one go: A0-A7, D0-D7, /RD, /WR. */
#define PIN_A0        0     /* A0-A7  : GPIO 0-7   */
#define PIN_D0        8     /* D0-D7  : GPIO 8-15  */
#define PIN_RD       16
#define PIN_WR       17
#define PIN_IORQ     18     /* PIO trigger (bus.pio hard-codes it) */
#define PIN_M1       19     /* buffered for future use; INTA has neither /RD nor /WR */
#define PIN_INT      20     /* /INT (input only: frame sync) */
#define PIN_RESET    21     /* /RESET */
#define PIN_CLOCK    23     /* CLOCK 3.58MHz: PWM slice 3 channel B counts it */
#define BUS_PINS     18     /* A0..D7, /RD, /WR */

/* ---- micro SD card, SPI0 ---- */
#define PIN_SD_MISO  32     /* card DAT0 */
#define PIN_SD_CS    33     /* card DAT3 */
#define PIN_SD_SCK   34
#define PIN_SD_MOSI  35     /* card CMD */
#define PIN_SD_CD    36     /* card detect switch, low = card present */
#define SD_SPI       spi0

/* ---- audio ADC (PCM1808, master mode) ----
 * BCK, LRCK, DOUT must stay consecutive (audio.pio hard-codes BCK/LRCK). */
#define PIN_ADC_SCKI 24     /* GPOUT2: clk_sys / 20 = 12MHz system clock */
#define PIN_ADC_BCK  26
#define PIN_ADC_LRCK 27
#define PIN_ADC_DOUT 28

/* ---- user interface ---- */
#define PIN_BTN_SHOT 37     /* right-angle tact switch (top edge) to GND */
#define PIN_BTN_REC  38
#define PIN_LED_STAT 40     /* green  */
#define PIN_LED_REC  41     /* red    */
#define PIN_LED_SD   42     /* yellow */
#define PIN_LED_MODULE 39   /* red LED on the Core2350B itself */
/* which VDP is followed (top left, blue): one of them is on. GP44-46 sit
 * at the module's corner nearest these LEDs. */
#define PIN_LED_MSX  45
#define PIN_LED_V9968 46
#define PIN_LED_V9990 44
/* VDP select DIP switch SW3 (top left, piano type, to GND, ON = low):
 * 1 = V9968, 2 = V9990, 3 = 98h (V9968 at the MSX VDP's ports). The numbers are
 * the ones printed on the real part: its switch 1 is on GP30, 3 on GP43. */
#define PIN_DIP_V9968 30
#define PIN_DIP_V9990 31
#define PIN_DIP_98H   43

/* ---- PSRAM on the module (Core2350B B1/B2) ---- */
#if defined(WAVESHARE_CORE2350B)
#define PIN_PSRAM_CS WAVESHARE_CORE2350B_PSRAM_CS_PIN   /* GPIO 47 */
#elif defined(CAPTURE_PSRAM_CS_PIN)
#define PIN_PSRAM_CS CAPTURE_PSRAM_CS_PIN
#else
#error "No PSRAM CS pin: build for waveshare_core2350b or set CAPTURE_PSRAM_CS_PIN"
#endif

#endif
