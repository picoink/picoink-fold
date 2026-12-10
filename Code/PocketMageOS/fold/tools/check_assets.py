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

data = (fold / "assets/rime.bin").read_bytes()
manifest = json.loads((fold / "assets/rime.json").read_text())
if len(data) > 2621440 or hashlib.sha256(data).hexdigest() != manifest["sha256"]:
    sys.exit("Rime index exceeds budget or differs from manifest")
(n,) = struct.unpack_from("<I", data)
offsets = struct.unpack_from(f"<{n}I", data, 4)
start = 4 + n * 4
singles = 0
required = set()
previous = ""
for i, off in enumerate(offsets):
    end = start + offsets[i + 1] if i + 1 < n else len(data)
    reading, word, tail = data[start + off : end - 4].split(b"\0")
    spelling = reading.decode("ascii").replace("'", "")
    word = word.decode()
    if tail or not word or not re.fullmatch("[a-z]+", spelling) or previous > spelling:
        sys.exit(f"Invalid Rime entry at {i}")
    previous = spelling
    singles += len(word) == 1
    required.update(word)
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
