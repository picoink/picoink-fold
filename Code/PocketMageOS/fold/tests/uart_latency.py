"""Join the 200 isolated QA UART inputs to the first scan containing each target."""
import argparse
import csv
import math
import re
import statistics
from pathlib import Path


def observations(log):
    events = {}
    frames = []
    frame = None
    active = False
    for line in log.splitlines():
        if "acceptance: Burst ready" in line:
            active = True
        if not active:
            continue
        if "burst: events=" in line:
            break
        if m := re.search(r"burst: event=(\d+) received=(\d+)", line):
            number, received = map(int, m.groups())
            if number in events:
                raise ValueError("Duplicate UART event")
            events[number] = received
        if m := re.search(r"submit oldest=(\d+) latest=\d+ paint_end=(\d+)", line):
            frame = dict(zip(("origin", "painted"), map(int, m.groups())))
            frames.append(frame)
        if m := re.search(r"burst: frame_upto=(\d+)", line):
            frame["upto"] = int(m[1])
        if m := re.search(r"(?:A2|DU) pass=0 frames=\d+ .*?first=(\d+) us end=(\d+) us", line):
            frame["first"] = frame["origin"] + int(m[1])
            frame["end"] = frame["origin"] + int(m[2])
    if set(events) != set(range(1,201)):
        raise ValueError("Expected 200 consecutive UART events")
    rows = []
    for frame in frames:
        if "first" not in frame:
            continue  # A coalesced target can produce a no-op publish.
        for number in range(len(rows)+1, frame["upto"]+1):
            received = events[number]
            if received > frame["painted"] or frame["painted"] > frame["first"]:
                raise ValueError("Timestamp order does not match presentation")
            rows.append(dict(group="insert" if number<=100 else "commit", event=number,
                             rx_us=received, painted_us=frame["painted"],
                             first_scan_us=frame["first"], end_scan_us=frame["end"]))
    if len(rows) != 200:
        raise ValueError("Some inputs have no verified scan")
    return rows


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("log", type=Path)
    parser.add_argument("--csv", type=Path)
    args = parser.parse_args()
    rows = observations(args.log.read_text(errors="replace"))
    if args.csv:
        with args.csv.open("w", newline="") as f:
            writer = csv.DictWriter(f, rows[0].keys())
            writer.writeheader()
            writer.writerows(rows)
    for group in ("insert", "commit"):
        times = sorted((r["first_scan_us"] - r["rx_us"])/1000 for r in rows if r["group"]==group)
        print(f"{group}: {len(times)} UART events, RX-to-first-scan P50 {statistics.median(times):.1f} ms, "
              f"P95 {times[math.ceil(.95*len(times))-1]:.1f} ms, {sum(t<=100 for t in times)}/100 within 100 ms")
