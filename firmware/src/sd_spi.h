/*
 * SD / SDHC / SDXC card in SPI mode (SPI0, DMA for the data blocks).
 */
#ifndef SD_SPI_H
#define SD_SPI_H

#include <stdbool.h>
#include <stdint.h>

void sd_pins_init(void);
bool sd_present(void);                  /* card detect switch */
int  sd_init(void);                     /* 0 = ok */
bool sd_ready(void);
uint32_t sd_sectors(void);
int  sd_read(uint8_t *buf, uint32_t sector, uint32_t count);
int  sd_write(const uint8_t *buf, uint32_t sector, uint32_t count);
int  sd_sync(void);
void sd_set_activity_cb(void (*cb)(void));

#endif
