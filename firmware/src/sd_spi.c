/*
 * SD card in SPI mode. Initialisation at 400kHz (CMD0, CMD8, ACMD41, CMD58),
 * then 24MHz; single/multiple block reads and writes, the 512-byte data
 * blocks moved by DMA so that the core0 interrupt (rendering) does not stall
 * the transfer.
 */
#include <string.h>
#include "pico/stdlib.h"
#include "hardware/dma.h"
#include "hardware/spi.h"
#include "board_pins.h"
#include "sd_spi.h"

#define SD_INIT_HZ   400000u
#define SD_FAST_HZ   24000000u
#define CMD_TIMEOUT_US   200000u
#define WRITE_TIMEOUT_US 500000u

static bool ready, block_addr;          /* block_addr: SDHC/SDXC */
static uint32_t sectors;
static int dma_tx = -1, dma_rx = -1;
static void (*activity)(void);

void sd_set_activity_cb(void (*cb)(void)) { activity = cb; }
bool sd_present(void) { return !gpio_get(PIN_SD_CD); }
bool sd_ready(void) { return ready; }
uint32_t sd_sectors(void) { return sectors; }

static inline void cs(bool active) { gpio_put(PIN_SD_CS, !active); }

static uint8_t xfer(uint8_t b) {
    uint8_t r;
    spi_write_read_blocking(SD_SPI, &b, &r, 1);
    return r;
}

static void dma_block(const uint8_t *tx, uint8_t *rx, uint32_t n) {
    static uint8_t ff = 0xFF, sink;
    dma_channel_config c = dma_channel_get_default_config(dma_tx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_dreq(&c, spi_get_dreq(SD_SPI, true));
    channel_config_set_read_increment(&c, tx != NULL);
    channel_config_set_write_increment(&c, false);
    dma_channel_configure(dma_tx, &c, &spi_get_hw(SD_SPI)->dr, tx ? tx : &ff, n, false);

    c = dma_channel_get_default_config(dma_rx);
    channel_config_set_transfer_data_size(&c, DMA_SIZE_8);
    channel_config_set_dreq(&c, spi_get_dreq(SD_SPI, false));
    channel_config_set_read_increment(&c, false);
    channel_config_set_write_increment(&c, rx != NULL);
    dma_channel_configure(dma_rx, &c, rx ? rx : &sink, &spi_get_hw(SD_SPI)->dr, n, false);

    dma_start_channel_mask((1u << dma_tx) | (1u << dma_rx));
    dma_channel_wait_for_finish_blocking(dma_rx);
}

static bool wait_ready(uint32_t timeout_us) {
    absolute_time_t end = make_timeout_time_us(timeout_us);
    do {
        if (xfer(0xFF) == 0xFF) return true;
    } while (!time_reached(end));
    return false;
}

static void deselect(void) {
    cs(false);
    xfer(0xFF);                         /* release DO */
}

static bool select_card(void) {
    cs(true);
    xfer(0xFF);
    if (wait_ready(WRITE_TIMEOUT_US)) return true;
    deselect();
    return false;
}

/* Sends a command (ACMDs with bit 7 set in cmd), returns R1 (0xFF: timeout).
 * The card stays selected; the caller deselects. */
static uint8_t command(uint8_t cmd, uint32_t arg) {
    if (cmd & 0x80) {
        cmd &= 0x7F;
        uint8_t r = command(55, 0);
        if (r > 1) return r;
    }
    if (cmd != 12) {
        deselect();
        if (!select_card()) return 0xFF;
    }
    uint8_t crc = cmd == 0 ? 0x95 : cmd == 8 ? 0x87 : 0x01;
    uint8_t f[6] = { (uint8_t)(0x40 | cmd), (uint8_t)(arg >> 24), (uint8_t)(arg >> 16),
                     (uint8_t)(arg >> 8), (uint8_t)arg, crc };
    spi_write_blocking(SD_SPI, f, 6);
    if (cmd == 12) xfer(0xFF);          /* stuff byte */
    uint8_t r;
    int n = 10;
    do r = xfer(0xFF); while ((r & 0x80) && --n);
    return r;
}

static bool read_data(uint8_t *buf, uint32_t n) {
    absolute_time_t end = make_timeout_time_us(CMD_TIMEOUT_US);
    uint8_t t;
    do t = xfer(0xFF); while (t == 0xFF && !time_reached(end));
    if (t != 0xFE) return false;
    dma_block(NULL, buf, n);
    xfer(0xFF);                         /* CRC */
    xfer(0xFF);
    return true;
}

static bool write_data(const uint8_t *buf, uint8_t token) {
    if (!wait_ready(WRITE_TIMEOUT_US)) return false;
    xfer(token);
    if (token == 0xFD) return true;     /* stop transmission */
    dma_block(buf, NULL, 512);
    xfer(0xFF);                         /* dummy CRC */
    xfer(0xFF);
    return (xfer(0xFF) & 0x1F) == 0x05; /* data accepted */
}

void sd_pins_init(void) {
    if (dma_tx >= 0) return;
    dma_tx = dma_claim_unused_channel(true);
    dma_rx = dma_claim_unused_channel(true);
    gpio_init(PIN_SD_CS);
    gpio_put(PIN_SD_CS, 1);
    gpio_set_dir(PIN_SD_CS, GPIO_OUT);
    gpio_init(PIN_SD_CD);
    gpio_set_dir(PIN_SD_CD, GPIO_IN);
    gpio_pull_up(PIN_SD_CD);
    gpio_set_function(PIN_SD_SCK, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SD_MOSI, GPIO_FUNC_SPI);
    gpio_set_function(PIN_SD_MISO, GPIO_FUNC_SPI);
    gpio_pull_up(PIN_SD_MISO);
}

int sd_init(void) {
    ready = false;
    sd_pins_init();
    cs(false);
    if (!sd_present()) return -1;
    spi_init(SD_SPI, SD_INIT_HZ);
    spi_set_format(SD_SPI, 8, SPI_CPOL_0, SPI_CPHA_0, SPI_MSB_FIRST);
    sleep_ms(2);
    for (int i = 0; i < 10; i++) xfer(0xFF);    /* >= 74 clocks with CS high */

    int err = -2;
    if (command(0, 0) == 1) {
        bool v2 = false;
        uint8_t r7[4] = { 0 };
        if (command(8, 0x1AA) == 1) {
            for (int i = 0; i < 4; i++) r7[i] = xfer(0xFF);
            v2 = r7[2] == 0x01 && r7[3] == 0xAA;
        }
        absolute_time_t end = make_timeout_time_ms(1000);
        uint8_t r;
        do r = command(0x80 | 41, v2 ? 0x40000000u : 0); while (r && !time_reached(end));
        if (r == 0) {
            block_addr = false;
            if (v2 && command(58, 0) == 0) {
                uint8_t ocr[4];
                for (int i = 0; i < 4; i++) ocr[i] = xfer(0xFF);
                block_addr = ocr[0] & 0x40;
            }
            if (!block_addr) command(16, 512);
            /* capacity from the CSD */
            uint8_t csd[16];
            if (command(9, 0) == 0 && read_data(csd, 16)) {
                if ((csd[0] >> 6) == 1) {
                    uint32_t c_size = ((uint32_t)(csd[7] & 0x3F) << 16) | (csd[8] << 8) | csd[9];
                    sectors = (c_size + 1) << 10;
                } else {
                    uint32_t c_size = ((uint32_t)(csd[6] & 3) << 10) | (csd[7] << 2) | (csd[8] >> 6);
                    uint32_t mult = ((csd[9] & 3) << 1) | (csd[10] >> 7);
                    uint32_t bl = csd[5] & 15;
                    sectors = (c_size + 1) << (mult + 2 + bl - 9);
                }
                err = 0;
            }
        }
    }
    deselect();
    if (err) return err;
    spi_set_baudrate(SD_SPI, SD_FAST_HZ);
    ready = true;
    return 0;
}

int sd_read(uint8_t *buf, uint32_t sector, uint32_t count) {
    if (!ready) return -1;
    if (activity) activity();
    uint32_t addr = block_addr ? sector : sector * 512u;
    bool ok;
    if (count == 1) {
        ok = command(17, addr) == 0 && read_data(buf, 512);
    } else {
        ok = command(18, addr) == 0;
        while (ok && count) {
            ok = read_data(buf, 512);
            buf += 512;
            count--;
        }
        command(12, 0);
    }
    deselect();
    return ok ? 0 : -1;
}

int sd_write(const uint8_t *buf, uint32_t sector, uint32_t count) {
    if (!ready) return -1;
    if (activity) activity();
    uint32_t addr = block_addr ? sector : sector * 512u;
    bool ok;
    if (count == 1) {
        ok = command(24, addr) == 0 && write_data(buf, 0xFE);
    } else {
        command(0x80 | 23, count);              /* pre-erase hint */
        ok = command(25, addr) == 0;
        while (ok && count) {
            ok = write_data(buf, 0xFC);
            buf += 512;
            count--;
        }
        if (!write_data(NULL, 0xFD)) ok = false;
    }
    if (ok) ok = wait_ready(WRITE_TIMEOUT_US);
    deselect();
    return ok ? 0 : -1;
}

int sd_sync(void) {
    if (!ready) return -1;
    bool ok = select_card();
    deselect();
    return ok ? 0 : -1;
}
