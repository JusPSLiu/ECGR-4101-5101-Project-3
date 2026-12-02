/*
 * flash_programming.c - Feature 2: erase and program the application flash region
 *
 * The bootloader receives the new firmware over USB a few bytes at a time
 * (usb_update.c), so this module programs it as it arrives instead of
 * needing the whole image in RAM:
 *
 *   Flash_EraseApplication()  - erase pages for 0x08010000 .. 0x080FFFFF
 *   Flash_WriteBegin()        - reset the write address to 0x08010000
 *   Flash_WriteBytes()        - collect bytes into 8-byte double words and program each one
 *   Flash_WriteFinish()       - pad the last partial double word with 0xFF and program it
 */

#include "stm32l4xx_hal.h"          /* pulls in the HAL flash driver (stm32l4xx_hal_flash.h / _ex.h) */
#include "flash_programming.h"
#include <string.h>                 /* memcpy */

static uint32_t s_write_addr;       /* next flash address to program (always 8-byte aligned) */
static uint8_t  s_dword[8];         /* bytes waiting to become one complete double word */
static uint32_t s_dword_len;        /* how many bytes are in s_dword (0..7) */

// took parts of code from an official example project i saw online
// github.com/STMicroelectronics/STM32CubeU5/blob/main/Projects/NUCLEO-U575ZI-Q/Examples/FLASH/FLASH_EraseProgram/Src/main.c
static uint32_t GetPage(uint32_t Addr)
{
  uint32_t page = 0;

  if (Addr < (FLASH_BASE + FLASH_BANK_SIZE))
  {
    /* Bank 1 */
    page = (Addr - FLASH_BASE) / FLASH_PAGE_SIZE;
  }
  else
  {
    /* Bank 2 */
    page = (Addr - (FLASH_BASE + FLASH_BANK_SIZE)) / FLASH_PAGE_SIZE;
  }

  return page;
}

static uint32_t GetBank(uint32_t Addr)
{
  /* The L496's 1 MB flash is two 512 KB banks: bank 1 = 0x08000000..0x0807FFFF,
     bank 2 = 0x08080000..0x080FFFFF. Page numbers restart at 0 in each bank. */
  return (Addr < (FLASH_BASE + FLASH_BANK_SIZE)) ? FLASH_BANK_1 : FLASH_BANK_2;
}

/* Erase every page from start_addr up to (not including) end_addr. Both must be in the same bank. */
static int ErasePages(uint32_t start_addr, uint32_t end_addr)
{
    FLASH_EraseInitTypeDef EraseInitStruct;
    uint32_t PageError = 0;

    EraseInitStruct.TypeErase   = FLASH_TYPEERASE_PAGES;
    EraseInitStruct.Banks       = GetBank(start_addr);
    EraseInitStruct.Page        = GetPage(start_addr);
    EraseInitStruct.NbPages     = GetPage(end_addr - 1U) - EraseInitStruct.Page + 1U;

    return (HAL_FLASHEx_Erase(&EraseInitStruct, &PageError) == HAL_OK) ? FLASH_PROG_OK : FLASH_PROG_ERASE_ERROR;
}

int Flash_EraseApplication(void)
{
    const uint32_t bank2_start = FLASH_BASE + FLASH_BANK_SIZE;   /* 0x08080000 */
    int result = FLASH_PROG_OK;

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);              /* clear old error flags (e.g. left by the debugger) or erase fails */

    /* The application region spans both banks, so erase it in two parts:
       bank 1 pages 32..255 (0x08010000..0x0807FFFF), then bank 2 pages 0..255 (0x08080000..0x080FFFFF).
       The bootloader's pages 0..31 are never touched. */
    result = ErasePages(APP_FLASH_START_ADDR, bank2_start);
    if (result == FLASH_PROG_OK)
    {
        result = ErasePages(bank2_start, APP_FLASH_END_ADDR);
    }

    HAL_FLASH_Lock();                                           /* always lock again, even after an error */
    return result;
}

void Flash_WriteBegin(void)
{
    s_write_addr = APP_FLASH_START_ADDR;                        /* the new image always starts at 0x08010000 */
    s_dword_len  = 0U;
}

/* Program the 8 bytes in s_dword at s_write_addr, check them, and move to the next double word. */
static int ProgramDoubleWord(void)
{
    uint64_t data;
    HAL_StatusTypeDef status;

    if (s_write_addr + 8U > APP_FLASH_END_ADDR)
    {
        return FLASH_PROG_RANGE_ERROR;                          /* would run past the end of flash */
    }

    memcpy(&data, s_dword, 8U);                                 /* bytes in file order -> little-endian 64-bit value */

    HAL_FLASH_Unlock();
    __HAL_FLASH_CLEAR_FLAG(FLASH_FLAG_ALL_ERRORS);
    status = HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, s_write_addr, data);
    HAL_FLASH_Lock();

    if (status != HAL_OK)
    {
        return FLASH_PROG_WRITE_ERROR;
    }

    /* verify data was written same as appears in memory */
    if (*(volatile uint64_t *)s_write_addr != data)
    {
        return FLASH_PROG_VERIFY_ERROR;
    }

    s_write_addr += 8U;                                         /* jump 8 bytes, one double word */
    s_dword_len = 0U;
    return FLASH_PROG_OK;
}

int Flash_WriteBytes(const uint8_t *data, uint32_t len)
{
    for (uint32_t i = 0U; i < len; i++)
    {
        s_dword[s_dword_len++] = data[i];                       /* collect bytes until we have a full double word */

        if (s_dword_len == 8U)
        {
            int result = ProgramDoubleWord();
            if (result != FLASH_PROG_OK)
            {
                return result;
            }
        }
    }
    return FLASH_PROG_OK;
}

int Flash_WriteFinish(void)
{
    if (s_dword_len == 0U)
    {
        return FLASH_PROG_OK;                                   /* image size was a multiple of 8 - nothing left over */
    }

    /* Leftover 1..7 bytes: pad with 0xFF (the erased value) to make a full double word */
    while (s_dword_len < 8U)
    {
        s_dword[s_dword_len++] = 0xFFU;
    }
    return ProgramDoubleWord();
}
