import serial, os

PORT = "/dev/cu.usbmodem2061396345431"
ser = serial.Serial(PORT, 115200, timeout=1)

for size in (1, 8, 63, 64, 500, 2048, 10000):
    data = os.urandom(size)
    ser.reset_input_buffer()
    ser.write(data)
    back = ser.read(size)
    print(f"{size:4d} bytes:", "OK" if back == data else f"MISMATCH (got {len(back)})")

ser.close()
