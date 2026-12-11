"""Generate the flash-resident Fold full-pinyin and initials index from rime-ice. Standard library only."""

import argparse
import hashlib
import json
import struct
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REV = "31ab2d1b4d0b12e94ec7346d9994998c4b02ff25"
HASHES = {
    "8105": "1f9a42b91dea6982baee2551981780271aeffd78876662b9c9f324e56b37b120",
    "base": "6b5dc3b0663526166bb11a558876b857bc5e29a3e461dd6c31907715e9428edc",
}
LIMIT = 2621440
BASE_WORDS = 85_786  # Keep the vocabulary and weights of the original Fold release.
BLOCK = 32


def rows(source, table):
    data = (source / (table + ".dict.yaml")).read_bytes()
    if hashlib.sha256(data).hexdigest() != HASHES[table]:
        raise ValueError("unexpected source revision for " + table)
    for line in data.decode().split("\n...\n", 1)[1].splitlines():
        if line and not line.startswith("#"):
            text, spelling, freq = line.split("\t")
            yield spelling.replace(" ", "'"), text, int(freq)


def record(row):
    spelling, text, weight = row
    return (
        spelling.encode("ascii")
        + b"\0"
        + text.encode()
        + b"\0"
        + struct.pack("<I", weight)
    )


def build(source, out):
    chars = list(rows(source, "8105"))
    allowed = {word for _, word, _ in chars}
    assert len(chars) == 8757 and len(allowed) == 8183
    entries = chars.copy()
    seen = {(key, text) for key, text, _ in entries}
    for row in sorted(rows(source, "base"), key=lambda r: (-r[2], r[0], r[1])):
        key, text, _ = row
        if (key, text) in seen or len(key) > 48 or not all(c in allowed for c in text):
            continue
        entries.append(row)
        seen.add((key, text))
        if len(entries) == len(chars) + BASE_WORDS:
            break
    # Store each record once. Contiguous initial groups are frequency ordered;
    # a sparse block directory locates them. Full Pinyin keeps direct random access.
    def initials(row):
        return "".join(syllable[0] for syllable in row[0].split("'"))

    entries.sort(key=lambda r: (initials(r), -r[2], r[1], r[0]))
    offsets = []
    data = bytearray()
    for row in entries:
        offsets.append(len(data))
        data.extend(record(row))
    order = sorted(range(len(entries)),
                   key=lambda i: (entries[i][0].replace("'", ""), -entries[i][2],
                                  entries[i][0], entries[i][1]))
    full = b"".join(offsets[i].to_bytes(3, "little") for i in order)
    blocks = b"".join(pos.to_bytes(3, "little") for pos in offsets[::BLOCK])
    image = b"FPI2" + struct.pack("<I", len(entries)) + full + blocks + data
    assert len(image) <= LIMIT
    out.mkdir(parents=True, exist_ok=True)
    (out / "rime.bin").write_bytes(image)
    credits_end = {"8105": "# 注音：", "base": "# 合并，去重"}
    headers = [
        (source / (name + ".dict.yaml"))
        .read_text()
        .split(credits_end[name], 1)[0]
        .rstrip()
        for name in HASHES
    ]
    (out / "RIME-CREDITS.txt").write_text("\n\n".join(headers) + "\n")
    manifest = {
        "upstream": "https://github.com/iDvel/rime-ice",
        "commit": REV,
        "source_sha256": HASHES,
        "source_directory": f"https://github.com/iDvel/rime-ice/tree/{REV}/cn_dicts",
        "license": "GPL-3.0 (see RIME-LICENSE.txt and RIME-CREDITS.txt)",
        "single_readings": len(chars),
        "distinct_characters": len(allowed),
        "supplementary_characters": sum(ord(c) > 0xFFFF for c in allowed),
        "words": len(entries) - len(chars),
        "format": "FPI2",
        "initial_groups": len({initials(r) for r in entries}),
        "bytes": len(image),
        "sha256": hashlib.sha256(image).hexdigest(),
    }
    (out / "rime.json").write_text(json.dumps(manifest, indent=2) + "\n")
    print(json.dumps(manifest))


if __name__ == "__main__":
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("source", type=Path)
    p.add_argument("--output", type=Path, default=ROOT / "assets")
    args = p.parse_args()
    build(args.source, args.output)
