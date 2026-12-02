# ECGR-4101-5101-Project-3-USB Bootloader
# Group 7
## Bootloader Application Handoff

The handoff implementation is in `Lab3_Bootloader/Core/Src/app_handoff.c`, with
its declaration in `Lab3_Bootloader/Core/Inc/app_handoff.h`. It expects a
960-KB application image at `0x08010000` (the bootloader occupies the first
64 KB at `0x08000000`). The first two 32-bit words at the application address
are the initial stack pointer and reset-handler address.

`JumpToApplication()` rejects a stack pointer outside the STM32L496's SRAM or
not 8-byte aligned, and rejects a reset handler without the Thumb bit or outside
the application flash range. It returns `false` on invalid vectors or if called
from an interrupt handler. A successful handoff does not return: it disables
interrupts, stops SysTick, clears and disables implemented NVIC interrupts,
sets VTOR, installs the application's MSP, and branches directly to its reset
handler. The handoff does not deinitialize USB or other peripherals.

### Connect B1 in `main.c`

No changes to `main.c` are made as part of this skeleton. In its user include
section add:

```c
#include "app_handoff.h"
```

In the main loop, poll B1 and call the function when its verified pressed level
is observed:

```c
if (HAL_GPIO_ReadPin(B1_GPIO_Port, B1_Pin) == B1_PRESSED_LEVEL)
{
  if (!JumpToApplication())
  {
    Error_Handler(); /* Or report invalid application vectors as appropriate. */
  }
}
```

Define `B1_PRESSED_LEVEL` as `GPIO_PIN_SET` or `GPIO_PIN_RESET` only after
checking the board schematic or measuring PC13 in both released and pressed
states. The checked-in bootloader setup identifies B1 as PC13 and configures
`GPIO_MODE_IT_RISING` with `GPIO_NOPULL`; this establishes the configured edge,
but by itself does not prove which electrical level corresponds to a press.
The example polls the pin, so it does not depend on an EXTI callback.

Before calling the handoff in the integrated bootloader, coordinate shutdown
with the USB/peripheral owner: stop/deinitialize USB CDC/PCD and any active DMA,
UART, timers, or other peripherals as appropriate for the actual firmware.
This module intentionally does not make those project-specific cleanup calls.

### Application image configuration

The checked-in application linker script (`Lab3_Application/STM32L496xx_FLASH.ld`)
already places FLASH at `0x08010000` with a 960-KB length. Its startup vector
table begins with `_estack` and `Reset_Handler`. The checked-in application
`SystemInit()` leaves VTOR unchanged unless `USER_VECT_TAB_ADDRESS` is enabled,
so the VTOR value installed during handoff is preserved. Confirm the application
ELF/map file still reports its vector table at `0x08010000` after any linker or
CubeMX changes.

### ST-LINK handoff test (before USB updates)

1. Build the bootloader and application with the two linker scripts above.
2. Connect the NUCLEO-L496ZG-P over ST-LINK. Program and verify the bootloader
   at `0x08000000`, then program and verify the application ELF/HEX at
   `0x08010000`. Do not mass-erase between programming the two images.
3. Set a breakpoint at the `JumpToApplication()` call or in the application's
   `main()`, start the bootloader under the ST-LINK debugger, and press B1.
4. Confirm the handoff reaches the application reset handler and then its
   `main()`. If it returns `false`, inspect the two vector words at
   `0x08010000` and check that the reset address has bit 0 set, targets the
   application flash region, and the initial stack is aligned and in SRAM.
5. Repeat with the application erased or an intentionally invalid vector to
   confirm the bootloader reports/handles the false return without branching.

### Integration items to confirm

- Confirm B1's pressed electrical level against the board schematic or a
  released/pressed PC13 measurement before defining `B1_PRESSED_LEVEL`.
- Add the include and button check shown above in `Lab3_Bootloader/Core/Src/main.c`
  when the bootloader integration owner is ready.
- Agree with the USB/peripheral owner on the required device shutdown sequence
  before handoff.
- The bootloader `CMakeLists.txt` refers to `cmake/stm32cubemx`, and the
  presets refer to `cmake/gcc-arm-none-eabi.cmake`; those generated CMake files
  are absent from this checkout and must be restored/generated to build the
  complete project with its presets.
