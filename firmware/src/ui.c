/*
 * Buttons and LEDs (see ui.h).
 */
#include "pico/stdlib.h"
#include "board_pins.h"
#include "ui.h"

#define DEBOUNCE_MS 25u
#define DIP_STABLE_MS 100u

static ui_status_t status = STAT_BOOT;
static bool rec_on, rec_drop;
static volatile uint32_t sd_until, shot_until;
static int chip;

typedef struct {
    uint pin;
    bool pressed;
    uint32_t changed;
} button_t;

static button_t buttons[2] = { { PIN_BTN_SHOT, false, 0 }, { PIN_BTN_REC, false, 0 } };

static const uint dip_pins[3] = { PIN_DIP_V9968, PIN_DIP_V9990, PIN_DIP_98H };   /* DIP_* order */
static unsigned dip, dip_raw;
static uint32_t dip_changed;

static unsigned read_dip(void) {
    unsigned v = 0;
    for (unsigned i = 0; i < 3; i++)
        if (!gpio_get(dip_pins[i])) v |= 1u << i;
    return v;
}

void ui_init(void) {
    const uint leds[] = { PIN_LED_STAT, PIN_LED_REC, PIN_LED_SD, PIN_LED_MODULE,
                          PIN_LED_MSX, PIN_LED_V9968, PIN_LED_V9990 };
    for (unsigned i = 0; i < sizeof(leds) / sizeof(leds[0]); i++) {
        gpio_init(leds[i]);
        gpio_set_dir(leds[i], GPIO_OUT);
        gpio_put(leds[i], 0);
    }
    for (unsigned i = 0; i < 2; i++) {
        gpio_init(buttons[i].pin);
        gpio_set_dir(buttons[i].pin, GPIO_IN);
        gpio_pull_up(buttons[i].pin);
    }
    for (unsigned i = 0; i < 3; i++) {
        gpio_init(dip_pins[i]);
        gpio_set_dir(dip_pins[i], GPIO_IN);
        gpio_pull_up(dip_pins[i]);
    }
    sleep_us(20);                                   /* let the pull-ups settle */
    dip = dip_raw = read_dip();                     /* the setting at power-on: no wait */
}

unsigned ui_dip(void) { return dip; }

void ui_set_status(ui_status_t s) { status = s; }
void ui_set_chip(int c) { chip = c; }
void ui_set_rec(bool on, bool dropping) { rec_on = on; rec_drop = dropping; }
void ui_flash_shot(void) { shot_until = to_ms_since_boot(get_absolute_time()) + 150u; }
void ui_sd_activity(void) { sd_until = to_ms_since_boot(get_absolute_time()) + 40u; }

unsigned ui_poll(void) {
    uint32_t now = to_ms_since_boot(get_absolute_time());
    unsigned events = 0;
    for (unsigned i = 0; i < 2; i++) {
        button_t *b = &buttons[i];
        bool down = !gpio_get(b->pin);
        if (down != b->pressed && now - b->changed >= DEBOUNCE_MS) {
            b->pressed = down;
            b->changed = now;
            if (down) events |= 1u << i;
        }
    }

    unsigned d = read_dip();
    if (d != dip_raw) {
        dip_raw = d;
        dip_changed = now;
    } else if (d != dip && now - dip_changed >= DIP_STABLE_MS) {
        dip = d;
    }

    bool stat;
    switch (status) {
    case STAT_READY:    stat = true; break;
    case STAT_NO_CARD:  stat = (now / 500u) & 1; break;
    case STAT_ERROR:    stat = (now / 100u) & 1; break;
    case STAT_MSX_OFF:  stat = (now % 500u) < 60u; break;
    default:            stat = (now / 250u) & 1; break;
    }
    if ((int32_t)(shot_until - now) > 0) stat = !stat;
    gpio_put(PIN_LED_STAT, stat);
    gpio_put(PIN_LED_REC, rec_on && (!rec_drop || ((now / 125u) & 1)));
    gpio_put(PIN_LED_SD, (int32_t)(sd_until - now) > 0);
    gpio_put(PIN_LED_MODULE, (now / 1000u) & 1);                /* heartbeat */
    gpio_put(PIN_LED_MSX, chip == 0);
    gpio_put(PIN_LED_V9968, chip == 1);
    gpio_put(PIN_LED_V9990, chip == 2);
    return events;
}
