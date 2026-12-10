"""Exercise a connected board running the dedicated FOLD_DEVICE_ACCEPTANCE build."""
import argparse
import sys
import time

import serial


def check(port):
    with serial.Serial() as uart:
        uart.baudrate = 115200
        uart.timeout = 0.02
        uart.dtr = uart.rts = False
        uart.port = port
        uart.open()
        uart.rts = True
        time.sleep(0.12)
        uart.rts = False
        deadline = time.monotonic() + 180
        burst_index = None
        next_event = 0.0
        sent = False
        while time.monotonic() < deadline:
            if burst_index is not None and time.monotonic() >= next_event:
                if burst_index == 200:
                    uart.write(b"\x1d")
                    burst_index = None
                else:
                    target = (bytes([65 + burst_index % 4]) if burst_index < 100 else
                              (b"nihao ", b"chongqing1", b"xi'an1")[(burst_index-100)%3])
                    uart.write(target + b"\x1e")
                    burst_index += 1
                    next_event += .09 if burst_index <= 100 else .12
            line = uart.readline()
            sys.stdout.buffer.write(line)
            sys.stdout.flush()
            if b"acceptance: Burst ready" in line:
                burst_index = 0
                next_event = time.monotonic()
            if not sent and b"acceptance: UART acceptance ready" in line:
                sent = True
                uart.write(b"term\redit /usb.md\rnihao chongqing xi'an ")
                for byte in "𬺓".encode():
                    time.sleep(0.45)
                    uart.write(bytes([byte]))
                uart.write(b"shi=2\x13\x1bb\rxi'an \x13\x1btasks\rnchongqing \t\t\x13\x1d")
            if b"acceptance: RESULT " in line:
                return sent and b"RESULT PASS" in line
            if b"Guru Meditation" in line:
                return False
        return False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    raise SystemExit(0 if check(parser.parse_args().port) else 1)
