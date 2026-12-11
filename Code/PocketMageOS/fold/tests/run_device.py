"""Exercise a connected board running the dedicated FOLD_DEVICE_ACCEPTANCE build."""
import argparse
import sys
import time

import serial


def editing(uart):
    def key(value):
        uart.write(b"\x02K%04x\x03" % value)

    def text(value):
        frame = b"\x02T" + value.encode().hex().encode() + b"\x03"
        # Split inside the UTF-8 hex payload, including committed ASCII and Han.
        for pos in range(0, len(frame), 3):
            uart.write(frame[pos:pos+3])
            time.sleep(.002)

    enter, escape, save, undo, redo = 13, 27, 19, 26, 25
    down, left, doc_end, mark, cut, paste = 257, 258, 266, 267, 269, 271
    extend = 0x400
    text("/a.md")
    key(enter)
    key(extend | down)
    key(cut)
    key(save)
    key(escape)
    text("/b.md")
    key(enter)
    key(doc_end)
    key(paste)
    key(undo)
    key(redo)
    text("待换")
    key(mark)  # Move backwards over two Han characters.
    key(left)
    key(left)
    for char in "nihao":
        key(ord(char))
    key(escape)  # cancel preedit, retain the selected original
    for char in "zenmy ":
        key(ord(char))
    text("AI会议𬺓")
    key(save)
    uart.write(b"\x1d")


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
        deadline = time.monotonic() + 600
        burst_index = None
        next_event = 0.0
        sent = edited = False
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
                uart.write(b"zenmy zenmeyagn zenmeya shi=2\x13\x1bb\rzenmy \x13\x1btasks\rnzenmeyagn \t\t\x13\x1d")
            if not edited and b"acceptance: Keyboard acceptance ready" in line:
                editing(uart)
                edited = True
            if b"acceptance: RESULT " in line:
                return sent and edited and b"RESULT PASS" in line
            if b"Guru Meditation" in line:
                return False
        return False


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("port")
    raise SystemExit(0 if check(parser.parse_args().port) else 1)
