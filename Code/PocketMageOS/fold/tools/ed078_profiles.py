"""Project the ED078KC1 default waveform onto Fold's four monochrome transitions."""
import re
import sys
from pathlib import Path


def drive(phase, previous, target):
    packed = phase[4 * target + previous // 4]
    return (packed >> (6 - 2 * (previous % 4))) & 3


def generate(source):
    # epdiy ships temperature tables 5..11 from the original ED047TC2 waveform.
    intervals = re.findall(r"\.min = (\d+), \.max = (\d+)", source)
    tables = {}
    output = []
    for mode, band, count, data in re.findall(
        r"epd_wp_ED047TC2_([12])_(\d+)_data\[(\d+)\]\[16\]\[4\] = (.*?);", source
    ):
        values = bytes(int(v, 16) for v in re.findall(r"0x([0-9a-fA-F]{2})", data))
        if len(values) != int(count) * 64:
            raise ValueError("Unexpected waveform size")
        tables[int(mode), int(band)] = [values[i:i+64] for i in range(0, len(values), 64)]
    entries = []
    for band in sorted(b for mode, b in tables if mode == 1):
        low, high = intervals[band]
        du, gc = tables[1, band], tables[2, band]
        # Each upstream phase packs four previous levels per byte MSB first,
        # grouped by destination level. Fold indices are BB, BW, WB, WW, HOLD.
        for title, rows in (
            ("edit", [f"{{[7]={drive(f, 0, 15)}, [11]={drive(f, 15, 0)}}}" for f in du]),
            ("white", [f"{{[3]={drive(f, 0, 15)}}}" for f in du]),
            ("quality", [f"{{[3]={drive(f, 0, 0)}, [15]={drive(f, 15, 15)}}}" for f in gc]),
        ):
            output.append(f"static const uint8_t {title}_{band}[][64] = {{{','.join(rows)}}};")
        entries.append(f"{{{low}, {high}, {len(du)}, {len(du)}, edit_{band}, white_{band}, {len(gc)}, quality_{band}}}")
    if not entries or len(entries) * 2 != len(tables):
        raise ValueError("Incomplete DU / GC16 temperature ranges")
    return "\n".join(output + ["static const FoldProfile indoor[] = {" + ",\n".join(entries) + "};\n"])


if __name__ == "__main__":
    Path(sys.argv[2]).write_text(generate(Path(sys.argv[1]).read_text()))
