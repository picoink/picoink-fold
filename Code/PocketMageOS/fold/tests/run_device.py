"""Exercise a connected board running the dedicated FOLD_DEVICE_ACCEPTANCE build."""
import argparse
import sys
import time

import serial


def check(port):
    with serial.Serial() as uart:
        uart.baudrate = 115200
        uart.timeout = 0.25
        uart.dtr = uart.rts = False
        uart.port = port
        uart.open()
        uart.rts = True
        time.sleep(0.12)
        uart.rts = False
        deadline = time.monotonic() + 100
        sent = False
        while time.monotonic() < deadline:
            line = uart.readline()
            sys.stdout.buffer.write(line)
            sys.stdout.flush()
            if not sent and b"acceptance: UART acceptance ready" in line:
                sent = True
                uart.write(b"term\redit /usb.md\rnihao chongqing xi'an ")
                for byte in "𬺓".encode():
                    time.sleep(0.45)
                    uart.write(bytes([byte]))
                uart.write(b"\x13\x1bb\rxi'an \x13\x1btasks\rnchongqing \t\t\x13\x1d")
            if b"acceptance: RESULT " in line:
                return sent and b"RESULT PASS" in line
            if b"Guru Meditation" in line:
                return False
        return False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    raise SystemExit(0 if check(parser.parse_args().port) else 1)
