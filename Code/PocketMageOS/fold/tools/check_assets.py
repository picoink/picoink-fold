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
magic, n, nodes, aliases, alias_bytes, names_bytes = struct.unpack_from("<4s5I", data)
if (magic != b"FPI3" or manifest["bytes"] != len(data) or nodes != manifest["trie_nodes"]
        or aliases != manifest["spelling_forms"]):
    sys.exit("Invalid syllable trie header")
names = data[24:24+names_bytes].decode("ascii").split("\0")[:-1]
if not names or names != sorted(set(names)) or len(names) >= 4096:
    sys.exit("Invalid canonical syllabary")
def u24(pos):
    return int.from_bytes(data[pos:pos+3], "little")

directory = 24 + names_bytes
alias_start = directory + 3 * (aliases + 1)
tree = alias_start + alias_bytes
words = tree + 8 * (nodes + 1)
previous = ""
for i in range(aliases):
    start = alias_start + u24(directory + 3 * i)
    end = alias_start + u24(directory + 3 * (i+1))
    split = data.index(0, start, end)
    key = data[start:split].decode("ascii")
    if not previous < key or not re.fullmatch("[a-z]+", key):
        sys.exit("Unsorted spelling alias")
    previous = key
    ids = list(struct.iter_unpack("<H", data[split+1:end]))
    canonical = [value & 4095 for value, in ids]
    if (not canonical or sorted(set(canonical)) != canonical or canonical[-1] >= len(names)
            or any(value >> 12 > 4 for value, in ids)):
        sys.exit("Invalid spelling targets")
if alias_start + u24(directory + 3 * aliases) != tree:
    sys.exit("Incorrect spelling directory extent")
paths = [""]
records = []
singles = 0
required = set()
for i in range(nodes):
    node = tree + 8*i
    first, last = u24(node+2), u24(node+10)
    if first != len(paths) or not first <= last <= nodes:
        sys.exit("Invalid child range")
    ids = [struct.unpack_from("<H", data, tree+8*j)[0] for j in range(first,last)]
    if ids != sorted(set(ids)) or (i == 0 and ids != list(range(len(names)))):
        sys.exit("Unsorted or missing children")
    reading = paths[i]
    paths.extend((reading + "'" if reading else "") + names[j] for j in ids)
    pos, end = words + u24(node+5), words + u24(node+13)
    while pos < end:
        split = data.index(0, pos+4, end)
        raw = data[pos+4:split]
        word = raw.decode()
        if not word or not reading: sys.exit("Empty dictionary word or reading")
        records.append(reading.encode() + b"\0" + raw + b"\0" + data[pos:pos+4])
        singles += len(word) == 1
        required.update(word)
        pos = split+1
if (len(paths) != nodes or len(records) != n or hashlib.sha256(b"".join(sorted(records))).hexdigest() != manifest["vocabulary_sha256"]):
    sys.exit("Invalid vocabulary extent or signature")
pages = words + u24(tree + 8*nodes + 5)
count, = struct.unpack_from("<I", data, pages)
start = pages + 4 + 3*(count+1)
if (len(data)-pages != manifest["first_page_bytes"] or count != manifest["first_pages"] or
        start + u24(pages+4+3*count) != len(data)):
    sys.exit("Invalid first-page directory")
last = ""
for i in range(count):
    pos = start + u24(pages+4+3*i)
    end = start + u24(pages+7+3*i)
    sep = data.index(0, pos, end)
    key = data[pos:sep].decode("ascii")
    if key <= last or not re.fullmatch("[a-z]+", key): sys.exit("Invalid first-page key")
    last = key
    total, = struct.unpack_from("<H", data, sep+1)
    pos = sep + 3
    head = set()
    for _ in range(min(5, total)):
        sep = data.index(0, pos+1, end)
        word = data[pos+1:sep].decode()
        if data[pos] > 1 or not word or word in head: sys.exit("Invalid first-page candidate")
        required.update(word)
        head.add(word)
        pos = sep + 1
    if pos != end: sys.exit("Invalid first-page extent")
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
