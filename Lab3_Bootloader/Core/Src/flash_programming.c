

#ifndef flash_programming
#define flash_programming


#include "stm32l4xx_hal_flash.h"
#include "usb_device.h"
#include "flash_programming.h"



static FLASH_EraseInitTypeDef EraseInitStruct;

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
  return FLASH_BANK_1;
}


/*
 * POSSIBLE ERRORS:
 * 0 - no errors
 * 1 - error in erasing
 * 2 - error in writing data
 * 3 - error in verifying written data
 */
int EraseAndWriteFlashData(uint32_t start_addr, uint32_t end_addr, uint16_t new_program[]) {
    HAL_FLASH_Unlock();

    /* SET UP ERASE */
    uint32_t FirstPage = 0, NbOfPages = 0, BankNumber = 0;
    FirstPage = GetPage(start_addr);
    NbOfPages = GetPage(end_addr) - FirstPage + 1;
    BankNumber = GetBank(start_addr);

    EraseInitStruct.TypeErase   = FLASH_TYPEERASE_PAGES;
    EraseInitStruct.Banks       = BankNumber;
    EraseInitStruct.Page        = FirstPage;
    EraseInitStruct.NbPages     = NbOfPages;

    // ERASE
    uint32_t PageError = 0;
    if (HAL_FLASHEx_Erase(&EraseInitStruct, &PageError) != HAL_OK)
    {
        // if error in erasing, return 1
        return 1;
    }

    /* WRITE DATA*/
    uint32_t curr_addr = start_addr;

    while (curr_addr < end_addr)
    {
        if (HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, curr_addr, ((uint16_t)new_program)) == HAL_OK)
        {
            curr_addr = curr_addr + 8; // jump 8 bits, doubleword 
        }
        // if error in writing, return 2
        else return 2;
    }

    HAL_FLASH_Lock();

    /* verify data was written same as appears in memory */

    // reset addr and go through to verify
    curr_addr = start_addr;
    uint32_t errors = 0;

    while (curr_addr < end_addr)
    {
        for(int indx = 0; indx<4; indx++)
        {
            uint16_t data = *(uint32_t*)curr_addr;
            if(data != new_program[indx]) errors++;
            curr_addr +=4;
        }
    }

    // if error in verification, return 3
    if (errors != 0) return 3;

    // no errors, return 0
    return 0;
}



#endif