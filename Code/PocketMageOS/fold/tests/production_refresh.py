"""Exercise the unmodified V7 firmware through its USB keyboard and scan log.

Start with onboarding complete, PIN lock off and the current document saved.
This test reboots the board, writes an untitled Markdown sample, then discards it.
"""
import argparse
from pathlib import Path
import re
import time
import uuid

import serial


def check(port, log, text_size=None, mixed_document=False, panel="ED060KD1"):
    mode, rows, pixels = ("DU", 1408, 1872 * 1404) if panel == "ED078KC1" else ("A2", 1072, 1448 * 1072)
    started = time.monotonic()
    current_page = None
    full_scans = 0
    boots = 0
    cleanups = 0
    entry_scans = 0
    expect_entry = False
    entry_pending = False
    permit_cleanup = False

    with serial.Serial() as uart:
        uart.baudrate = 115200
        uart.timeout = 0.06
        uart.dtr = uart.rts = False
        uart.port = port
        uart.open()

        def record(text):
            log.write(f'{time.monotonic() - started:.3f} {text}\n')
            log.flush()

        def receive():
            nonlocal full_scans, cleanups, entry_scans, entry_pending, current_page
            line = uart.readline().decode(errors='replace').strip()
            if line:
                record(line)
            if any(tag in line for tag in ('Panel unverified', ' err=', 'Guru Meditation',
                                           'abort() was called', f'{mode} pass=2 ', f'{mode} pass=3 ')):
                raise RuntimeError(line)
            if match := re.search(r'fold: Page ([^,]+),', line):
                current_page = match[1]
            if f'{mode} pass=1 ' in line:
                full_scans += 1
                if full_scans > boots:
                    raise RuntimeError('Unexpected second full initialization')
            if 'full cleanup transitions=' in line:
                cleanups += 1
                if not permit_cleanup or cleanups != 1:
                    raise RuntimeError('Unexpected automatic cleanup: ' + line)
            if 'app entry cleanup transitions=' in line:
                if not expect_entry or entry_pending or 'mode=GC16' not in line:
                    raise RuntimeError('Unexpected app-entry cleanup: ' + line)
                entry_pending = True
            if f'{mode} pass=4 ' in line:
                if entry_pending:
                    entry_pending = False
                    entry_scans += 1
                elif not permit_cleanup:
                    raise RuntimeError('Unexpected GC16 waveform: ' + line)
            return line

        def until(pattern, timeout=12):
            deadline = time.monotonic() + timeout
            while time.monotonic() < deadline:
                line = receive()
                if re.search(pattern, line):
                    return line
            raise RuntimeError('Missing ' + pattern)

        def observe(deadline):
            while time.monotonic() < deadline:
                receive()

        def edit(keys):
            sent = time.monotonic()
            uart.write(keys)
            until(rf'{mode} pass=0 frames=\d+ rows={rows} ')
            return sent

        def enter_app(command, page):
            nonlocal expect_entry
            before = entry_scans
            expect_entry = True
            uart.write((command + "\r").encode())
            until("Page " + page + ",")
            until(rf'{mode} pass=4 frames=\d+ rows={rows} ')
            if entry_scans != before + 1:
                raise RuntimeError(f'Missing verified cleanup entering {page}')
            expect_entry = False

        def boot():
            nonlocal boots
            boots += 1
            uart.rts = True
            time.sleep(.12)
            uart.rts = False
            until(r'Board: original EPDiy V7')
            until(f'Panel {panel} ')
            home = until(r'Page Home, writing size (?:24|48|72) px')
            size = int(re.search(r'writing size (\d+)', home)[1])
            if text_size and text_size != size:
                raise RuntimeError(f'Expected {text_size} px, device uses {size} px')
            until(rf'{mode} pass=1 frames=\d+ rows={rows} ')
            return size

        size = boot()
        enter_app("txt", "TXT")
        baseline = time.monotonic()
        # Probe the saved input mode using two Esc presses. With composition,
        # the second Esc leaves the blank document. With Latin input it closes
        # the unsaved prompt, leaving just the test's single "h" in TXT.
        edit(b'h')
        edit(b'\x1b')
        edit(b'\x1b')
        was_latin = current_page == 'TXT'
        if was_latin:
            edit(b'\x7f')
            edit(b'\x07')
        elif current_page == 'Home':
            enter_app("txt", "TXT")
            baseline = time.monotonic()
        else:
            raise RuntimeError('Unexpected page after probing input mode: ' + str(current_page))
        record(f'TEST saved input mode {"Latin" if was_latin else "Pinyin"}')
        # Exercise open, page and cancel through the production USB input handler.
        for keys in (b'h', b'h', b'=', b'-', b'\x1b'):
            edit(keys)
        if was_latin:
            edit(b'\x07')
        record('TEST hh opened, paged and cancelled; original input mode restored')
        body = '会议记录重庆阅读编辑简体中文标点和清晰笔画'
        # Fill each visible row regardless of panel width or saved writing size.
        width, height = (1872, 1404) if panel == 'ED078KC1' else (1448, 1072)
        columns = (width - 72) // size
        line = (body * (1 + columns // len(body)))[:columns]
        sample = '# 会议记录\r' + '\r'.join([line] * (height // size))
        edit(sample.encode())
        observe(time.monotonic() + 1)

        for _ in range(2):
            edit(b'\x02K0502\x03')  # Fold Keyboard Shift-Left
        edit(b'\x1b')
        record('TEST extended and cancelled a selection using differential scans')

        # Each Ctrl-O switches between the full document and its one-line outline.
        # Await a physical scan per key so the presenter cannot coalesce the toggles.
        for _ in range(32):
            edit(b'\x0f')
        record('TEST 32 document/outline toggles complete')
        if time.monotonic() - baseline > 49:
            raise RuntimeError('Too little time left to test the initial cooldown')
        observe(baseline + 54)
        record('TEST no cleanup during initial cooldown')
        moves = 0
        while time.monotonic() < baseline + 64:
            last_key = edit(b'\x1b[D' if moves % 2 == 0 else b'\x1b[C')
            moves += 1
            observe(last_key + .8)
        record('TEST input continued beyond initial cooldown')
        permit_cleanup = True
        until(rf'full cleanup transitions={pixels * 3} mode=GC16 phases=\d+', timeout=4)
        idle = time.monotonic() - last_key
        if not 2.9 <= idle <= 3.5:
            raise RuntimeError(f'Unexpected idle interval: {idle:.3f}s')
        record(f'TEST automatic cleanup after {idle:.3f}s idle; sending text during GC16')
        uart.write('验'.encode())
        until(rf'{mode} pass=4 frames=\d+ rows={rows} ')
        permit_cleanup = False
        after = time.monotonic()
        until(rf'{mode} pass=0 frames=\d+ rows={rows} ')
        observe(after + 65)
        record('TEST next edit displayed; 65s without repeated cleanup')
        edit(b'\x1b')
        uart.write(b'\x1b[D\r')  # Wrap from Save and close to Discard.
        until(r'Page Home,')
        until(rf'{mode} pass=0 ')
        observe(time.monotonic() + 3.5)
        for command, page in (("file", "FileWiz"), ("settings", "Settings"), ("tasks", "Tasks"),
                              ("cal", "Calendar"), ("journal", "Journal"), ("dict", "Lexicon"),
                              ("term", "Terminal"), ("loader", "App Loader")):
            enter_app(command, page)
            if page == "Lexicon":
                edit(b'\x1b')  # Dismiss the lookup prompt.
            uart.write(b'\x1b')
            until(r'Page Home,')
            until(rf'{mode} pass=0 ')
        observe(time.monotonic() + 1)
        if mixed_document:
            # A unique visible file lets the owner reopen the verified sample.
            # The firmware's Wrench terminal can compare the actual FAT bytes.
            path = f"/混拼验收-{uuid.uuid4().hex[:8]}.md"
            enter_app("txt", "TXT")
            if was_latin:
                edit(b'\x07')
            for code in (b'zenmy', b'zenmeyagn', b'zenmeya'):
                edit(code)
                edit(b' ')
            edit(b'hh')
            edit(b'=')
            edit(b'\x1b')
            edit(b"xi'an ")
            if was_latin:
                edit(b'\x07')
            edit(b'\x1b')  # choose Save and close
            edit(b'\r')    # selected filename field
            edit(b'\x02T' + path.encode().hex().encode() + b'\x03')
            edit(b'\t')    # move to Save
            uart.write(b'\r')
            until(r'Page Home,')
            until(rf'{mode} pass=0 ')
            boot()
            enter_app(path, "TXT")
            uart.write(b'\x1b')
            until(r'Page Home,')
            until(rf'{mode} pass=0 ')
            enter_app("term", "Terminal")
            expected = "怎么样怎么样怎么呀西安"
            test = f'brew if(readFile("{path}")=="{expected}"){{inkBackground(0);updateInk();}}'
            # An exact match opens the script canvas. Only the first Esc is
            # consumed by the canvas. A failed comparison returns straight home.
            edit(test.encode() + b'\r')
            edit(b'\x1b')
            if current_page != 'Terminal':
                raise RuntimeError('Production document did not match expected UTF-8 bytes')
            uart.write(b'\x1b')
            until(r'Page Home,')
            until(rf'{mode} pass=0 ')
            record(f'TEST saved, reopened and verified {path} = {expected}')
        record(f'PASS initial_full={full_scans} app_entry={entry_scans} automatic_full={cleanups} page=Home')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('port')
    parser.add_argument('--text-size', type=int, choices=(24, 48, 72))
    parser.add_argument('--panel', choices=('ED060KD1', 'ED078KC1'), default='ED060KD1')
    parser.add_argument('--mixed-document', action='store_true', help='save and verify a unique mixed-Pinyin Markdown document')
    parser.add_argument('--log', type=Path, required=True)
    args = parser.parse_args()
    with args.log.open('x', encoding='utf-8') as output:
        check(args.port, output, args.text_size, args.mixed_document, args.panel)
