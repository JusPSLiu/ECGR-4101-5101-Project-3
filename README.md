# ECGR-4101/5101 Project 3: USB Bootloader
**Group 7**

A bootloader for the **NUCLEO-L496ZG-P** that updates the application firmware over a regular USB cable, with no second ST-LINK programming step. A Python script on the PC sends the new application `.bin` over USB CDC (a virtual COM port); the bootloader erases the application's flash region, writes the new image, and jumps to it when the User button (B1) is pressed.

**Demo video:** https://youtu.be/wFIkM0EautY

**What the demo shows:** the board starts out running a slow-blink application (green LED, 500 ms). After running `firmware_sender.py` with the fast-blink build and pressing B1, the green LED blinks fast (100 ms).

## Team and features

| Feature | Branch | Owner |
|---|---|---|
| 1. USB communication and update protocol | `feature-1-usb-communication` | greg |
| 2. Flash programming and firmware installation | `feature-2-writing-flash-memory` | JusPSLiu (with mashac136) |
| 3. Python firmware sender | `feature-3-python-sender` | Marly Ashac (mashac136) |
| 4. Application handoff and integration | `Application-Handoff-and-Bootloader-Integration` | lrouse9-stack |

Each feature was developed on its own branch and merged into `main` through pull requests #1–#4.

## Flash memory layout

| Region | Address range | Size | Flash pages (2 KB) |
|---|---|---|---|
| Bootloader (`Lab3_Bootloader`) | `0x08000000` – `0x0800FFFF` | 64 KB | Bank 1, pages 0–31 |
| Application (`Lab3_Application`) | `0x08010000` – `0x080FFFFF` | 960 KB | Bank 1 pages 32–255, Bank 2 pages 0–255 |

Each project's linker script (`STM32L496xx_FLASH.ld`) sets its `FLASH` origin and length to match. The bootloader never erases or writes its own region.

## How it works

### 1. Update-mode trigger (Feature 1)
After reset, the bootloader always starts in a waiting state: it initializes USB CDC (the board enumerates as an "STM32 Virtual ComPort"), blinks the **blue LED (LD2)** every 250 ms as a heartbeat, and polls for two events:

- **A firmware header arrives over USB** → an update starts.
- **B1 is pressed** → the bootloader launches the installed application (see section 4).

Because the bootloader waits instead of launching automatically, the existing application is only started on an explicit button press, and an update can be sent at any time while the blue LED is blinking.

### 2. Receiving the firmware (Feature 1)
**Protocol** (defined in `Lab3_Bootloader/Core/Inc/usb_update.h`):

| Step | Direction | Data |
|---|---|---|
| 1 | PC → board | 4-byte image size, `uint32` little-endian (1 byte – 960 KB) |
| 2 | board → PC | `'R'` once the application region is erased (`'E'` if the size is invalid) |
| 3 | PC → board | Exactly *size* bytes of the `.bin`, in any chunk size |
| 4 | board → PC | `'D'` when every byte is written and verified, or `'E'` on any error |

**Receive path:**
- `CDC_Receive_FS()` in `USB_DEVICE/App/usbd_cdc_if.c` (USB interrupt) passes each packet to `usb_update_on_rx()` in `usb_update.c`.
- Image bytes go into a **4 KB ring buffer**. The USB endpoint is only re-armed when there is room for another 64-byte packet; otherwise the hardware NAKs the PC, which retries. This flow control means data is never dropped, however fast the PC sends.
- The main loop drains the buffer with `usb_update_read()`.
- **End of transfer** is detected by byte count (from the size header). If the PC goes silent for 3 s mid-transfer, the update is aborted with `'E'`, and the bootloader returns to waiting for a new header without needing a reset.

### 3. Writing to flash (Feature 2)
`Lab3_Bootloader/Core/Src/flash_programming.c`, driven by `flash_update_step()` in `main.c` from the main loop:

1. **Erase.** When a valid size header arrives, `Flash_EraseApplication()` unlocks flash, clears any stale error flags, and erases the application region in two parts, because the L496's 1 MB is two 512 KB banks with page numbers restarting in each: **bank 1 pages 32–255, then bank 2 pages 0–255** (480 pages, ~10 s). Flash is locked again, and the bootloader replies `'R'`.
2. **Program.** `Flash_WriteBytes()` collects incoming bytes in an 8-byte RAM buffer. Each time it fills, the aligned **double word** is programmed with `HAL_FLASH_Program(FLASH_TYPEPROGRAM_DOUBLEWORD, ...)` at the next address (starting at `0x08010000`), then read back to verify it.
3. **Leftover bytes.** If the image size is not a multiple of 8, `Flash_WriteFinish()` pads the last partial double word with `0xFF` (the erased value) and programs it.
4. **Report.** On success the bootloader sends `'D'`; any erase, program, verify, or range error sends `'E'`.

### 4. Jumping to the application (Feature 4)
`CheckB1ForApplicationLaunch()` in `main.c` polls **B1 (PC13)** with a 30 ms software debounce. Presses are ignored while an update is in progress. On a press:

1. `IsApplicationValid()` (`app_handoff.c`) checks the application's first two vector-table words: the **initial stack pointer** must be 8-byte aligned and inside SRAM, and the **reset handler** must have the Thumb bit set and point inside the application region. An erased or corrupt image is never launched.
2. `Bootloader_USB_DeInit()` shuts down the USB device stack.
3. `JumpToApplication()` disables interrupts, stops SysTick, disables and clears all NVIC interrupts, sets **`SCB->VTOR = 0x08010000`**, loads the application's **MSP**, and branches to its **reset handler**.

The application then runs with its own vector table, blinking the **green LED (LD1)**.

### 5. Python firmware sender (Feature 3)
`python/firmware_sender.py` (requires Python 3 and `pyserial`):

1. **Reads** `Lab3_Application/build/Debug/Lab3_Application.bin` (path relative to the script, so it can be run from any folder). Stops with a clear message if the file is missing, empty, or larger than 960 KB.
2. **Opens the port.** Finds the bootloader automatically by its USB ID (VID `0x0483`, PID `0x5740`), falling back to `COM5`. If the port can't be opened, it lists the available ports.
3. **Sends the 4-byte size** (`struct.pack("<I", size)`) and **waits up to 30 s for `'R'`** while the board erases.
4. **Sends the image in 64-byte chunks** with a 10 ms pause between chunks, showing a live progress line (`Sent 4096/9680 bytes (42%)`).
5. **Waits up to 10 s for `'D'`**, then prints `Firmware update complete! Press the User button...`, or reports `'E'`/timeout as a failure.

**Error handling:** board unplugged mid-transfer, write timeouts (5 s), and Ctrl+C all print a one-line explanation and close the port instead of showing a traceback. All protocol values (chunk size, timeouts, reply bytes) are in one settings block at the top of the script.

**Testing without a board:** with `DRY_RUN = True` (the default), the script prints what it would send instead of opening a port. **Set `DRY_RUN = False` for a real update.**

Other scripts: `test_usb_update.py` is a 9-case protocol test (bad sizes, timeouts, corruption, recovery) used with the bootloader's self-test mode (`USB_UPDATE_SELFTEST` in `main.c`), and `serial_test.py` is a basic port check.

## How to run it

**Hardware:** NUCLEO-L496ZG-P and two micro-USB cables: one in the **ST-LINK** port (top, for flashing and power) and one in the **User USB** (USB OTG FS) port (bottom, for the update). After flashing, the ST-LINK cable can be moved to any USB power source.

1. **Build and flash the bootloader:** build `Lab3_Bootloader` and program `build/Debug/Lab3_Bootloader.elf` with the ST-LINK. The blue LED blinks.
2. **Build and flash the slow-blink application:** with `#define FAST_BLINK 0` in `Lab3_Application/Core/Src/main.c`, build and program `build/Debug/Lab3_Application.elf` (it is linked at `0x08010000`, so it does not overwrite the bootloader). Press **B1**: the green LED blinks slowly.
3. **Build the fast-blink update:** set `FAST_BLINK 1` and rebuild. **Do not flash it.** The build produces `Lab3_Application.bin`.
4. **Send the update:** press **RESET** (blue LED blinks), connect the User USB cable, set `DRY_RUN = False`, and run from the repository root:
```
   python python/firmware_sender.py
```
5. **Launch it:** press **B1**. The green LED now blinks fast, with no second ST-LINK flash.

Example command-line build and flash (STM32Cube tools on `PATH`):
```
cd Lab3_Bootloader
cmake --preset Debug
cmake --build --preset Debug
STM32_Programmer_CLI -c port=SWD -w build/Debug/Lab3_Bootloader.elf -v -rst
```

**Build note:** both projects use the CubeMX CMake presets. The files they need (`cmake/gcc-arm-none-eabi.cmake` in each project, plus `cmake/stm32cubemx/CMakeLists.txt`) are committed in each project's `cmake/` folder, so the projects build straight from a fresh clone. The application's build also generates `Lab3_Application.bin` automatically after every build.
