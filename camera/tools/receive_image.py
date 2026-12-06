"""Receive three diagnostic JPEGs from the ESP32-CAM console."""
import argparse
import base64
import binascii
import time
from pathlib import Path
import serial

def receive(port, baud, count, timeout, output):
    output.mkdir(parents=True, exist_ok=True)
    saved = 0
    data = bytearray()
    expected = None
    # Keep auto-reset lines inactive before opening the ESP32-CAM-MB.
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = baud
    ser.timeout = 1
    ser.dtr = False
    ser.rts = False
    with ser:
        print("Connected. Press RESET on the ESP32-CAM-MB.")
        deadline = time.monotonic() + timeout
        while saved < count and time.monotonic() < deadline:
            line = ser.readline().strip()
            if not line:
                continue
            if line.startswith(b"JPEG_BEGIN:"):
                data.clear()
                try:
                    expected = int(line.split(b":", 1)[1])
                    if not 0 < expected <= 262144:
                        raise ValueError("invalid length")
                except ValueError:
                    expected = None
                continue
            if line == b"JPEG_ABORT":
                expected = None
                data.clear()
                continue
            if expected is not None:
                if line == b"JPEG_END":
                    try:
                        jpeg = base64.b64decode(data, validate=True)
                        if len(jpeg) != expected or not jpeg.startswith(b"\xff\xd8") or not jpeg.endswith(b"\xff\xd9"):
                            raise ValueError("JPEG length or markers invalid")
                        filename = output / f"capture_{time.time_ns()}.jpg"
                        filename.write_bytes(jpeg)
                        saved += 1
                        print(f"Saved {filename} ({len(jpeg)} bytes)")
                    except (ValueError, binascii.Error) as exc:
                        print(f"Rejected frame: {exc}")
                    expected = None
                    data.clear()
                else:
                    data.extend(line)
                    if len(data) > 4 * ((expected + 2) // 3):
                        expected = None
                        data.clear()
                continue
            print(line.decode(errors="replace"))
    print(f"Received {saved}/{count} images")
    return 0 if saved == count else 1

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--port", default="COM8")
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--count", type=int, default=3)
    parser.add_argument("--timeout", type=int, default=90)
    parser.add_argument("--output", type=Path, default=Path(__file__).resolve().parent / "captures")
    args = parser.parse_args()
    if args.count < 1 or args.timeout < 1:
        parser.error("count and timeout must be positive")
    raise SystemExit(receive(args.port, args.baud, args.count, args.timeout, args.output))
