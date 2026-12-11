"""Summarize each V7 candidate benchmark from its verified driver scan log."""
import argparse
import csv
import math
import re
import statistics
from pathlib import Path

CODES = ("nihao", "hh", "zenmy", "zenmeyagn")


def samples(log):
    rows = []
    code = ready = count = None
    for line in log.splitlines():
        case = re.search(r"bench: case=(\S+)", line)
        if case:
            if ready is not None:
                raise ValueError(f"Missing panel scan after {code}")
            code = case[1]
            continue
        lookup = re.search(r"ime_bench: (\S+) ready=(\d+) us count=(\d+)", line)
        if lookup:
            if code != lookup[1] or code not in CODES or ready is not None:
                raise ValueError("Candidate event does not match benchmark case")
            ready, count = int(lookup[2]), int(lookup[3])
        scan = re.search(r"(?:A2|DU) pass=0 frames=(\d+).*?first=(\d+) us", line)
        if ready is not None and scan:
            first = int(scan[2])
            if first < ready:
                raise ValueError("First scan preceded candidate resolution")
            rows.append((code, count, int(scan[1]), ready, first-ready, first))
            ready = None
    if ready is not None or any(sum(r[0] == c for r in rows) != 12 for c in CODES):
        raise ValueError("Expected 12 complete scans for each spelling")
    return rows


def stats(values):
    ordered = sorted(values)
    return f"{statistics.median(ordered)/1000:.3f}/{ordered[math.ceil(.95*len(ordered))-1]/1000:.3f}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--csv", type=Path)
    args = parser.parse_args()
    rows = samples(args.log.read_text(errors="replace"))
    if args.csv:
        with args.csv.open("w", newline="") as out:
            w = csv.writer(out)
            w.writerow(("spelling", "candidates", "frames", "ready_us", "ready_to_frame_us", "first_frame_us"))
            w.writerows(rows)
    print("spelling  count  scan frames  ready / post-ready / total (P50/P95 ms)  3 block medians (ready ms)")
    for code in CODES:
        group = [r for r in rows if r[0] == code]
        medians = [round(statistics.median(r[3] for r in group[i:i+4])/1000, 3) for i in (0,4,8)]
        print(code, sorted({r[1] for r in group}), sorted({r[2] for r in group}),
              *(stats([r[k] for r in group]) for k in (3,4,5)), medians)
