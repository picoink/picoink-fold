"""Score preassigned physical key-to-readable observations from slow-motion video."""
import argparse
import csv
import math
import sys
from pathlib import Path

GROUPS = ("insert", "commit")
FIELDS = ("group", "sample", "target", "clip", "glass_c", "fps", "exposure_ms",
          "key_frame", "readable_frame", "outcome", "board_log")


def template(path):
    with path.open("x", newline="", encoding="utf-8") as f:
        writer = csv.DictWriter(f, FIELDS)
        writer.writeheader()
        for group in GROUPS:
            for sample in range(1, 101):
                target = ("ABCD"[(sample-1) % 4] if group == "insert"
                          else ("你好", "重庆", "西安")[(sample-1) % 3])
                writer.writerow(dict(group=group, sample=sample, target=target))


def score(rows):
    observed = {group: {} for group in GROUPS}
    for row in rows:
        group, sample = row["group"], int(row["sample"])
        if group not in GROUPS or sample not in range(1, 101) or sample in observed[group]:
            raise ValueError(f"Unexpected or duplicate sample {group}/{sample}")
        if not all(row[k].strip() for k in ("target", "clip", "key_frame")):
            raise ValueError(f"Missing stimulus or video for {group}/{sample}")
        fps, exposure, glass = (float(row[k]) for k in ("fps", "exposure_ms", "glass_c"))
        key = int(row["key_frame"])
        if not all(map(math.isfinite, (fps, exposure, glass))) or fps <= 0 or key < 0:
            raise ValueError("Invalid capture metadata")
        period = 1000 / fps
        if not 0 < exposure <= period:
            raise ValueError("Invalid exposure for the capture rate")
        if row["outcome"] in ("wrong", "missing"):
            observed[group][sample] = (math.inf, math.inf, math.inf)
            continue
        if row["outcome"] != "readable":
            raise ValueError(f"Unreviewed sample {group}/{sample}")
        frames = int(row["readable_frame"]) - key
        if frames < 0:
            raise ValueError("Readability precedes key actuation")
        nominal = frames * period
        # Conservative interval: frame quantization plus exposure window.
        uncertainty = period + exposure
        observed[group][sample] = (nominal, max(0, nominal-uncertainty), nominal+uncertainty)
    results = {}
    for group, records in observed.items():
        if len(records) != 100:
            raise ValueError(f"{group} has {len(records)} of 100 samples")
        nominal = sorted(row[0] for row in records.values())
        results[group] = dict(p50=nominal[49], p95=nominal[94],
                              passed=sum(hi <= 100 for _, _, hi in records.values()),
                              uncertain=sum(lo <= 100 < hi for _, lo, hi in records.values()),
                              unreadable=sum(math.isinf(x) for x in nominal))
    return results


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=("template", "score"))
    parser.add_argument("csv", type=Path)
    args = parser.parse_args()
    if args.action == "template":
        template(args.csv)
    else:
        try:
            with args.csv.open(encoding="utf-8-sig", newline="") as f:
                results = score(csv.DictReader(f))
        except (KeyError, ValueError) as error:
            parser.exit(2, f"Incomplete evidence: {error}\n")
        for group, values in results.items():
            print(group, values)
        sys.exit(0 if all(r["passed"] >= 95 for r in results.values()) else 1)
