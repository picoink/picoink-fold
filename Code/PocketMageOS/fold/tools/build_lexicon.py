"""Generate the Fold syllable trie and spelling index from pinned rime-ice inputs."""

import argparse
from collections import defaultdict
import re
import hashlib
import json
import struct
import os
import subprocess
import tempfile
import string
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
REV = "31ab2d1b4d0b12e94ec7346d9994998c4b02ff25"
HASHES = {
    "8105": "1f9a42b91dea6982baee2551981780271aeffd78876662b9c9f324e56b37b120",
    "schema": "ec4b0dd02ac287f53fe401f315cde648913eb60bb8cf8d9a8a613d1eb4f9698b",
    "base": "6b5dc3b0663526166bb11a558876b857bc5e29a3e461dd6c31907715e9428edc",
}
LIMIT = 2621440
BASE_WORDS = 85_786  # Keep the vocabulary and weights of the original Fold release.
VOCABULARY_SHA256 = "60561075c072acee16a9f7874287f9958b63aadee16402baba295728c125ef09"  # Canonical records from the FPI2 release.


def rows(source, table):
    data = (source / (table + ".dict.yaml")).read_bytes()
    if hashlib.sha256(data).hexdigest() != HASHES[table]:
        raise ValueError("unexpected source revision for " + table)
    for line in data.decode().split("\n...\n", 1)[1].splitlines():
        if line and not line.startswith("#"):
            text, spelling, freq = line.split("\t")
            yield spelling.replace(" ", "'"), text, int(freq)


# These values are also the on-disk spelling kinds, in increasing cost order.
EXACT, ABBREV, PREFIX, TYPO, NEIGHBOR = range(5)


def spelling_rules():
    data = (Path(__file__).parent / "upstream/rime_ice.schema.yaml").read_bytes()
    if hashlib.sha256(data).hexdigest() != HASHES["schema"]:
        raise ValueError("unexpected rime_ice.schema.yaml revision")
    rules = []
    typo = False
    for line in data.decode().split("  algebra:\n", 1)[1].splitlines():
        if line and not line[0].isspace() and not line.startswith("#"):
            break
        if "### 自动纠错" in line:
            typo = True
        active = line.partition("#")[0].strip()
        if not active:
            continue
        expression = active.removeprefix("- ").split("/")
        op, pattern = expression[:2]
        if op not in ("abbrev", "derive", "erase"):
            raise ValueError(active)
        replacement = expression[2].replace("$1", r"\g<1>").replace("$2", r"\g<2>")
        kind = ABBREV if op == "abbrev" else TYPO if typo else EXACT
        rules.append((op, re.compile(pattern), replacement, kind))
    return rules


def aliases_for(syllable, rules):
    forms = {syllable: EXACT}
    for op, pattern, replacement, kind in rules:
        for spelling, old_kind in list(forms.items()):
            if not pattern.search(spelling):
                continue
            if op == "erase":
                del forms[spelling]
            else:
                alias = pattern.sub(replacement, spelling, count=1)
                forms[alias] = min(forms.get(alias, NEIGHBOR), max(old_kind, kind))
    if not forms:
        return {}
    # Fold accepts a prefix on any syllable. Neighbour substitutions use the
    # horizontal QWERTY mapping shared by librime and libime.
    for length in range(1, len(syllable)):
        forms.setdefault(syllable[:length], PREFIX)
    # With correction enabled the isolated librime translator accepts yaang,
    # yangg and chaang. Generate one duplicated letter in a full syllable.
    if len(syllable) > 1:
        for i, ch in enumerate(syllable):
            forms.setdefault(syllable[:i] + ch + syllable[i:], TYPO)
    for spelling, kind in list(forms.items()):
        if kind not in (EXACT, ABBREV):
            continue
        for i, ch in enumerate(spelling):
            for row in ("qwertyuiop", "asdfghjkl", "zxcvbnm"):
                j = row.find(ch)
                if j < 0:
                    continue
                for k in (j - 1, j + 1):
                    if 0 <= k < len(row):
                        forms.setdefault(spelling[:i] + row[k] + spelling[i+1:], NEIGHBOR)
    return forms


def u24(value):
    return value.to_bytes(3, "little")


def encode(entries, rules):
    syllables = sorted({s for reading, _, _ in entries for s in reading.split("'")})
    ids = {s: i for i, s in enumerate(syllables)}
    aliases = defaultdict(list)
    for i, s in enumerate(syllables):
        for form, kind in aliases_for(s, rules).items():
            aliases[form].append((kind << 12) | i)
    alias_offsets = bytearray()
    alias_data = bytearray()
    for form, matches in sorted(aliases.items()):
        alias_offsets.extend(u24(len(alias_data)))
        alias_data.extend(form.encode() + b"\0")
        alias_data.extend(struct.pack(f"<{len(matches)}H", *matches))
    alias_offsets.extend(u24(len(alias_data)))

    children = defaultdict(set)
    children[()].update(range(len(syllables)))
    homophones = defaultdict(list)
    for reading, word, weight in entries:
        path = ()
        for s in reading.split("'"):
            child = ids[s]
            children[path].add(child)
            path += (child,)
        homophones[path].append((word, weight))
    # Breadth-first order puts all children together. The next node supplies
    # both end offsets, including when the current node has no children/words.
    paths = [()]
    nodes = bytearray()
    words = bytearray()
    for path in paths:
        nodes.extend(struct.pack("<H", path[-1] if path else 65535))
        nodes.extend(u24(len(paths)) + u24(len(words)))
        paths.extend(path + (child,) for child in sorted(children.get(path, ())))
        for word, weight in sorted(homophones.get(path, ()), key=lambda w: (-w[1], w[0])):
            words.extend(struct.pack("<I", weight) + word.encode() + b"\0")
    nodes.extend(b"\0\0" + u24(len(paths)) + u24(len(words)))
    names = b"".join(s.encode() + b"\0" for s in syllables)
    header = struct.pack("<4s5I", b"FPI3", len(entries), len(paths), len(aliases),
                         len(alias_data), len(names))
    # Empty page directory is also a valid standalone image for fixture tests.
    return header + names + alias_offsets + alias_data + nodes + words + bytes(7), len(aliases), len(paths)


def first_pages(image, entries):
    # Cover brief keystrokes and frequent complete words. All other spellings,
    # subsequent pages and personal ordering still use the full trie.
    letters = string.ascii_lowercase
    keys = set(letters) | {a+b for a in letters for b in letters}
    keys.update(s for reading, _, _ in entries for s in reading.split("'"))
    common = [r.replace("'", "") for r, _, _ in entries if "'" in r][:4096]
    keys.update(common)
    sdk = ROOT.parent / "lib/PocketMage_SDK/fold"
    with tempfile.TemporaryDirectory() as temp:
        tmp = Path(temp)
        base = tmp / "dictionary.bin"
        base.write_bytes(image)
        asset = (sdk / "tools/asset.S.in").read_text()
        asm = tmp / "dictionary.S"
        asm.write_text(asset.replace("@input@", str(base)).replace("@symbol@", "fold_rime"))
        exe = tmp / "pages"
        subprocess.run([os.environ.get("CXX", "c++"), "-std=c++17", "-O2", "-pthread",
                        "-I", ROOT / "ui", "-I", sdk / "include", ROOT / "tools/build_first_pages.cpp",
                        ROOT / "ui/pinyin.cpp", ROOT / "ui/pinyin_dictionary.cpp",
                        sdk / "src/store.cpp", asm, "-o", exe], check=True)
        result = subprocess.run([exe, tmp], input="".join(k+"\n" for k in sorted(keys)),
                                capture_output=True, text=True, check=True)
    directory, pages = bytearray(), bytearray()
    for line in result.stdout.splitlines():
        code, total, *words = line.split("\t")
        directory.extend(u24(len(pages)))
        pages.extend(code.encode() + b"\0" + struct.pack("<H", int(total)))
        for word in words:
            pages.extend(bytes([int(word[0])]) + word[1:].encode() + b"\0")
    if len(directory) != 3 * len(keys):
        raise ValueError("Incomplete first-page generator output")
    return struct.pack("<I", len(keys)) + directory + u24(len(pages)) + pages, len(keys)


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
    canonical = sorted(r.encode() + b"\0" + w.encode() + b"\0" + struct.pack("<I", weight)
                       for r, w, weight in entries)
    if hashlib.sha256(b"".join(canonical)).hexdigest() != VOCABULARY_SHA256:
        raise ValueError("Vocabulary differs from the pinned words, readings or weights")
    image, alias_count, node_count = encode(entries, spelling_rules())
    pages, page_count = first_pages(image, entries)
    image = image[:-7] + pages
    if len(image) > LIMIT:
        raise ValueError("Dictionary plus first-page index exceeds 2.5 MiB")
    out.mkdir(parents=True, exist_ok=True)
    (out / "rime.bin").write_bytes(image)
    credits_end = {"8105": "# 注音：", "base": "# 合并，去重"}
    headers = [
        (source / (name + ".dict.yaml"))
        .read_text()
        .split(credits_end[name], 1)[0]
        .rstrip()
        for name in credits_end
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
        "format": "FPI3",
        "vocabulary_sha256": VOCABULARY_SHA256,
        "spelling_forms": alias_count,
        "trie_nodes": node_count,
        "first_pages": page_count,
        "first_page_bytes": len(pages),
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
