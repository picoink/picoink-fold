#!/usr/bin/env python3
"""Generate private ED060KD1C2 A2, GC16 and masked INIT tables from verified local inputs."""
import argparse
import hashlib
import importlib.util
from pathlib import Path

WBF = "fe72b4ba1721e85dacb35c052e02f82d26cdd95b6df7f856df3dcb5e2bbc8ca8"
DECODER = "d61310cd380575fb5cb77252e6ee29356e1cfed2eab95e1e202d1d60e4090833"


def checked(path, digest):
    data = path.read_bytes()
    if hashlib.sha256(data).hexdigest() != digest:
        raise ValueError(f"Unexpected SHA-256 for {path}")
    return data


def validate(condition, label):
    if not condition:
        raise ValueError(label)


def profiles(w):
    validate(w.frame_rate_hz() == 85 and w.mode_name(6) == "A2" and
             w.mode_name(0) == "INIT" and w.mode_name(2) == "GC16" and all(ok for _, ok in w.checks()), "WBF metadata")
    lines = ["// Locally generated ED060KD1C2 profiles. WBF SHA-256 " + WBF]
    entries = []
    for idx, (low, high) in enumerate(zip(w.temps, w.temps[1:])):
        if not 9 <= low < 30:
            continue
        for mode in (0, 2, 6):
            vc = w.vc(mode, idx)
            validate(vc["cs_ok"] and [vc[k] for k in ("vpos", "vneg", "vgh", "vgl", "vcom_offset")]
                     == [15, -15, 25, -20, 0], "Unexpected rail settings")
        edit, reset = w.table16(6, idx), w.table16(0, idx)
        validate(1 < len(edit) < 256 and 1 < len(reset) < 256, "Invalid phase count")
        black, white = [f[15][0] for f in edit], [f[0][15] for f in edit]
        validate(all(f[0][0] == f[15][15] == 0 for f in edit) and
                 set(black) == {0, 1} and set(white) == {0, 2} and black[-1] == white[-1] == 0,
                 "Invalid A2 transition")
        init = [f[0][0] for f in reset]
        validate(next((v for v in reversed(init) if v), None) == 2 and
                 all(v in (0, 1, 2) and all(x == v for row in f for x in row)
                     for f, v in zip(reset, init)), "INIT does not uniformly end white")
        lines.append(f"static const uint8_t edit_{idx}[][64] = {{")
        lines.extend(f"  {{ [7]={a}, [11]={b} }}," for a, b in zip(white, black))
        lines.extend(["};", f"static const uint8_t init_{idx}[][64] = {{"])
        lines.extend(f"  {{ [3]={v} }}," for v in init)
        lines.append("};")
        quality = w.table16(2, idx)
        validate(1 < len(quality) < 256 and
                 all(v in (0,1,2) for f in quality for row in f for v in row),
                 "Invalid GC16 phase")
        black_hold = [f[0][0] for f in quality]
        white_hold = [f[15][15] for f in quality]
        validate(next(v for v in reversed(black_hold) if v) == 1 and
                 next(v for v in reversed(white_hold) if v) == 2, "GC16 endpoint polarity")
        lines.append(f"static const uint8_t quality_{idx}[][64] = {{")
        lines.extend(f"  {{ [3]={b}, [15]={w} }}," for b,w in zip(black_hold,white_hold))
        lines.append("};")
        entries.append(f"  {{ {low}, {high}, {len(edit)}, {len(init)}, edit_{idx}, init_{idx}, {len(quality)}, quality_{idx} }},")
        print(f"[{low},{high}) C   A2 {len(edit):2}   INIT {len(init):3}   GC16 {len(quality):2}")
    validate(entries, "No indoor ranges")
    return "\n".join(lines + ["static const FoldProfile indoor[] = {", *entries, "};", ""])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    for key in ("wbf", "decoder", "output"):
        parser.add_argument(key, type=Path)
    args = parser.parse_args()
    data = checked(args.wbf, WBF)
    checked(args.decoder, DECODER)
    spec = importlib.util.spec_from_file_location("rc2", args.decoder)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    args.output.write_text(profiles(module.Wbf(data)))
