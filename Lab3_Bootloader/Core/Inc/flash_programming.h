#ifndef FLASH_PROGRAMMING_H
#define FLASH_PROGRAMMING_H

#include <stdint.h>

/* Application region: 960 KB starting right after the 64 KB bootloader */
#define APP_FLASH_START_ADDR    0x08010000UL   /* first byte of the application */
#define APP_FLASH_END_ADDR      0x08100000UL   /* one past the last byte (end of the 1 MB flash) */

/*
 * POSSIBLE ERRORS (return values):
 * 0 - no errors
 * 1 - error in erasing
 * 2 - error in writing data
 * 3 - error in verifying written data
 * 4 - image too big for the application region
 */
#define FLASH_PROG_OK           0
#define FLASH_PROG_ERASE_ERROR  1
#define FLASH_PROG_WRITE_ERROR  2
#define FLASH_PROG_VERIFY_ERROR 3
#define FLASH_PROG_RANGE_ERROR  4

int  Flash_EraseApplication(void);                           /* erase every application page (never the bootloader) */
void Flash_WriteBegin(void);                                 /* start writing again at APP_FLASH_START_ADDR */
int  Flash_WriteBytes(const uint8_t *data, uint32_t len);    /* buffer bytes, program each full 8-byte double word */
int  Flash_WriteFinish(void);                                /* pad + program any leftover bytes (< 8) */

#endif
