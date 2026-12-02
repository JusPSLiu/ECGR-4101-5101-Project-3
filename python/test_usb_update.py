"""
Protocol test for the bootloader's usb_update module.

Needs the bootloader built with USB_UPDATE_SELFTEST = 1 in main.c, which
replaces the flash module with a stand-in that checks a known byte pattern
instead of writing flash.

Usage:  python3 test_usb_update.py /dev/cu.usbmodemXXXX   (Windows: COM5)
"""
import serial
import serial.tools.list_ports   # lets us list the COM ports the laptop can see - to help pick the right one
import struct
import sys
import time

def find_bootloader_port():
    for p in serial.tools.list_ports.comports():
        if p.vid == 0x0483 and p.pid == 0x5740:   # "STM32 Virtual ComPort"
            return p.device
    return None

PORT = find_bootloader_port() or "COM5"
MAGIC = b""   # set to b"BOOT" if the bootloader is built with UPD_USE_MAGIC = 1


def header(size):
    return MAGIC + struct.pack("<I", size)   # uint32, little-endian


def pattern(n):
    # Must match the check in main.c's selftest_step()
    return bytes(((i * 31 + (i >> 8)) & 0xFF) for i in range(n))


def read_reply(ser, timeout):
    ser.timeout = timeout
    b = ser.read(1)
    return b.decode(errors="replace") if b else "timeout"


def transfer(ser, size, data=None):
    """Full header -> R -> data -> D/E exchange. Returns the final reply."""
    if data is None:
        data = pattern(size)
    ser.reset_input_buffer()
    ser.write(header(size))
    r = read_reply(ser, 30)            # erase can take ~10 s on the real thing
    if r != "R":
        return f"no R (got {r})"
    for i in range(0, len(data), 1024):
        ser.write(data[i:i + 1024])
    return read_reply(ser, 10)


def run(name, expected, fn):
    t0 = time.time()
    got = fn()
    dt = time.time() - t0
    status = "PASS" if got == expected else "FAIL"
    print(f"[{status}] {name:<40} expected {expected!r}, got {got!r}  ({dt:.1f}s)")
    return got == expected


ser = serial.Serial(PORT, 115200, timeout=1)
print(f"Connected to {ser.name}\n")

corrupt = bytearray(pattern(4000))
corrupt[2345] ^= 0xFF

results = [
    run("1-byte image", "D", lambda: transfer(ser, 1)),
    run("1003-byte image (not a multiple of 8)", "D", lambda: transfer(ser, 1003)),
    run("100 KB image (exercises flow control)", "D", lambda: transfer(ser, 100_000)),
    run("bad header: size 0", "E",
        lambda: (ser.write(header(0)), read_reply(ser, 2))[1]),
    run("bad header: size > 960 KB", "E",
        lambda: (ser.write(header(960 * 1024 + 1)), read_reply(ser, 2))[1]),
    run("host stops halfway (timeout)", "E",
        lambda: transfer(ser, 5000, pattern(5000)[:2000])),
    run("corrupted byte is detected", "E",
        lambda: transfer(ser, 4000, bytes(corrupt))),
    run("extra bytes after the image are ignored", "D",
        lambda: transfer(ser, 100, pattern(164))),
    run("recovers after errors", "D", lambda: transfer(ser, 2048)),
]
if MAGIC:
    results.append(run("garbage before header is ignored", "D",
                       lambda: (ser.write(b"xxBOBOO"), transfer(ser, 500))[1]))

ser.close()
print(f"\n{sum(results)}/{len(results)} passed")
