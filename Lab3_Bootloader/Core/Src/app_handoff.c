#include "stm32l4xx_hal.h"
#include "app_handoff.h"

#define BOOTLOADER_FLASH_START_ADDRESS  0x08000000UL
#define BOOTLOADER_FLASH_SIZE           0x00010000UL
#define APPLICATION_FLASH_ADDRESS       (BOOTLOADER_FLASH_START_ADDRESS + BOOTLOADER_FLASH_SIZE)
#define APPLICATION_FLASH_SIZE          0x000F0000UL
#define APPLICATION_FLASH_END_ADDRESS  (APPLICATION_FLASH_ADDRESS + APPLICATION_FLASH_SIZE)

#define SRAM1_START_ADDRESS             SRAM1_BASE
#define SRAM1_END_ADDRESS               (SRAM1_BASE + SRAM1_SIZE_MAX)
#define SRAM2_START_ADDRESS             SRAM2_BASE
#define SRAM2_END_ADDRESS               (SRAM2_BASE + SRAM2_SIZE)

static bool IsValidStackPointer(uint32_t stack_pointer)
{
  const bool in_sram1 = (stack_pointer > SRAM1_START_ADDRESS) &&
                        (stack_pointer <= SRAM1_END_ADDRESS);
  const bool in_sram2 = (stack_pointer > SRAM2_START_ADDRESS) &&
                        (stack_pointer <= SRAM2_END_ADDRESS);

  return ((stack_pointer & 0x7U) == 0U) && (in_sram1 || in_sram2);
}

static bool IsValidResetHandler(uint32_t reset_handler)
{
  const uint32_t reset_address = reset_handler & ~1UL;

  return ((reset_handler & 1U) != 0U) &&
         (reset_address >= APPLICATION_FLASH_ADDRESS) &&
         (reset_address < APPLICATION_FLASH_END_ADDRESS);
}

bool IsApplicationValid(void)
{
    const volatile uint32_t * const application_vectors =
        (const volatile uint32_t *)APPLICATION_FLASH_ADDRESS;

    const uint32_t application_stack_pointer = application_vectors[0];
    const uint32_t application_reset_handler = application_vectors[1];

    return IsValidStackPointer(application_stack_pointer) &&
           IsValidResetHandler(application_reset_handler);
}

static __attribute__((naked, noreturn)) void BranchToApplication(uint32_t, uint32_t)
{
  __asm volatile (
    "movs r2, #0       \n"
    "msr control, r2   \n" 
    "isb               \n"
    "msr msp, r0       \n" 
    "cpsie i           \n" /* added to restore interrupts */
    "bx r1             \n" 
  );
}

bool JumpToApplication(void)
{
  const volatile uint32_t * const application_vectors =
      (const volatile uint32_t *)APPLICATION_FLASH_ADDRESS;
  const uint32_t application_stack_pointer = application_vectors[0];
  const uint32_t application_reset_handler = application_vectors[1];
  uint32_t interrupt_group;
  const uint32_t interrupt_group_count =
      (SCnSCB->ICTR & SCnSCB_ICTR_INTLINESNUM_Msk) + 1U;

  if (__get_IPSR() != 0U)
{
    return false;
}

if (!IsApplicationValid())
{
    return false;
}

  __disable_irq();

  SysTick->CTRL = 0U;
  SysTick->LOAD = 0U;
  SysTick->VAL = 0U;
  SCB->ICSR = SCB_ICSR_PENDSTCLR_Msk | SCB_ICSR_PENDSVCLR_Msk;

  for (interrupt_group = 0U; interrupt_group < interrupt_group_count; ++interrupt_group)
  {
    NVIC->ICER[interrupt_group] = 0xFFFFFFFFUL;
    NVIC->ICPR[interrupt_group] = 0xFFFFFFFFUL;
  }

  SCB->VTOR = APPLICATION_FLASH_ADDRESS;
  __DSB();
  __ISB();

  BranchToApplication(application_stack_pointer, application_reset_handler);
}
