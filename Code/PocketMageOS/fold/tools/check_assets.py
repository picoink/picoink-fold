"""Verify the indexed IME words and displayed text against the actual packed font."""

import hashlib
import json
import re
import struct
import zlib
import sys
from pathlib import Path

fold = Path(__file__).resolve().parents[1]
sdk = fold.parent / "lib/PocketMage_SDK/fold"
font = (sdk / "assets/han24.bin").read_bytes()
(nglyph,) = struct.unpack_from("<I", font)
codes = struct.unpack_from(f"<{nglyph}I", font, 4)
if sorted(set(codes)) != list(codes) or len(font) != 4 + nglyph * 76:
    sys.exit("Invalid han24 glyph index")
font_manifest = json.loads((sdk / "assets/sources.json").read_text())["output"]
if hashlib.sha256(font).hexdigest() != font_manifest["sha256"]:
    sys.exit("Fold bitmap differs from the pinned font")
atlas = (sdk / "assets/writing72.bin").read_bytes()
large = json.loads((sdk / "assets/sources.json").read_text())["writing72"]
if hashlib.sha256(atlas).hexdigest() != large["sha256"]:
    sys.exit("Large writing font differs from manifest")
total, pages = struct.unpack_from("<II", atlas)
if total != nglyph + 95 or pages != (total + 7) // 8:
    sys.exit("Incomplete writing font")
offsets = struct.unpack_from(f"<{pages+1}I", atlas, 8)
streams = memoryview(atlas)[8+4*(pages+1):]
if offsets[0] or offsets[-1] != len(streams):
    sys.exit("Invalid writing font offsets")
for page, (a,b) in enumerate(zip(offsets, offsets[1:])):
    raw = zlib.decompress(streams[a:b])
    count = min(8, total-page*8)
    if len(raw) != count*648:
        sys.exit("Invalid writing font page")
    for i in range(count):
        n = page*8+i
        cp = codes[n] if n<nglyph else 32+n-nglyph
        if not chr(cp).isspace() and not any(raw[i*648:(i+1)*648]):
            sys.exit(f"Blank writing glyph U+{cp:04X}")
glyphs = {chr(cp) for cp in codes}
for i, cp in enumerate(codes):
    pos = 4 + 4 * nglyph + 72 * i
    if not chr(cp).isspace() and not any(font[pos : pos + 72]):
        sys.exit(f"Blank glyph U+{cp:04X}")

# Both the native 24 px Latin cells and the selected 32 px cells are packed MSB first.
small = (sdk / "assets/small.bin").read_bytes()
spec = json.loads((sdk / "assets/sources.json").read_text())["small"]
if hashlib.sha256(small).hexdigest() != spec["sha256"] or len(small) != spec["bytes"]:
    sys.exit("Small font differs from manifest")
ui_count, = struct.unpack_from("<I", small)
start = 4 + 95 * 72
ids = struct.unpack_from(f"<{ui_count}H", small, start)
start += 2 * ui_count
if (ui_count != spec["ui32_glyphs"] or list(ids) != sorted(set(ids)) or
        ids[-95:] != tuple(range(nglyph, nglyph + 95)) or len(small) != start + ui_count * 128):
    sys.exit("Invalid small font index")
for i, index in enumerate(ids):
    cp = codes[index] if index < nglyph else 32 + index - nglyph
    if not chr(cp).isspace() and not any(small[start+i*128:start+(i+1)*128]):
        sys.exit(f"Blank native UI glyph U+{cp:04X}")
for glyph in range(1, 95):
    if not any(small[4+glyph*72:4+(glyph+1)*72]):
        sys.exit(f"Blank small Latin glyph U+{32+glyph:04X}")

data = (fold / "assets/rime.bin").read_bytes()
manifest = json.loads((fold / "assets/rime.json").read_text())
if len(data) > 2621440 or hashlib.sha256(data).hexdigest() != manifest["sha256"]:
    sys.exit("Rime index exceeds budget or differs from manifest")
if data[:4] != b"FPI2" or manifest["bytes"] != len(data):
    sys.exit("Invalid dual Pinyin index header")
(n,) = struct.unpack_from("<I", data, 4)
blocks = (n + 31) // 32
def offset(slot):
    pos = 8 + slot * 3
    return int.from_bytes(data[pos:pos+3], "little")

start = 8 + 3 * (n + blocks)
singles = 0
required = set()
records = {}
groups = set()
previous = None
pos = start
for i in range(n):
    if i % 32 == 0 and offset(n + i // 32) != pos - start:
        sys.exit(f"Wrong initials block at record {i}")
    end_reading = data.index(0, pos)
    end_word = data.index(0, end_reading + 1)
    reading = data[pos:end_reading].decode("ascii")
    word = data[end_reading+1:end_word].decode()
    weight, = struct.unpack_from("<I", data, end_word + 1)
    if not re.fullmatch("[a-z]+('[a-z]+)*", reading) or not word:
        sys.exit(f"Invalid Rime record {i}")
    initials = "".join(part[0] for part in reading.split("'"))
    key = (initials, -weight, word, reading)
    if previous is not None and previous > key:
        sys.exit(f"Unsorted initials at record {i}")
    previous = key
    groups.add(initials)
    records[pos-start] = (reading.replace("'", ""), -weight, reading, word)
    pos = end_word + 5
    singles += len(word) == 1
    required.update(word)
if pos != len(data) or len(groups) != manifest["initial_groups"]:
    sys.exit("Incorrect initials index extent")
if [offset(i) for i in range(n)] != sorted(records, key=records.__getitem__):
    sys.exit("Full Pinyin index is incomplete or unsorted")
if (singles, n - singles, len(required)) != (
    manifest["single_readings"],
    manifest["words"],
    manifest["distinct_characters"],
):
    sys.exit("Rime entry counts differ from manifest")
if sum(ord(c) > 0xFFFF for c in required) != manifest["supplementary_characters"]:
    sys.exit("Supplementary character count differs from manifest")
for path in [
    *fold.glob("ui/*.[ch]*"),
    fold / "main/main.cpp",
    sdk / "examples/chinese_note/main.cpp",
]:
    required.update(c for c in path.read_text() if ord(c) > 127)
missing = required - glyphs
if missing:
    sys.exit(f"Missing glyphs: {''.join(sorted(missing))}")
print(
    f"Verified {nglyph} glyphs, {singles} readings and {n - singles} words ({len(data)} bytes)"
)
