#!/usr/bin/env python3
"""Build and run the single-screen PocketMage Fold simulator."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import sys
import time

HERE = Path(__file__).resolve().parent
BUILD = HERE / ".build"


class Client:
    def __init__(self, binary, root, output):
        self.process = subprocess.Popen(
            [binary, "--headless", "--sd-root", root, "--output", output],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True, encoding="utf-8",
        )

    def command(self, action):
        self.process.stdin.write(json.dumps(action) + "\n")
        self.process.stdin.flush()
        line = self.process.stdout.readline()
        if not line:
            raise RuntimeError(f"Simulator exited with status {self.process.poll()}")
        reply = json.loads(line)
        if not reply["ok"]:
            raise RuntimeError(reply["error"])
        return reply["state"]

    def close(self):
        try:
            if self.process.poll() is None:
                self.command({"op": "quit"})
        finally:
            self.process.stdin.close()
            self.process.stdout.close()
            if self.process.wait(timeout=10):
                raise RuntimeError("Simulator process failed")


def scenario(binary, root, output, path):
    actions = json.loads(path.read_text(encoding="utf-8"))
    if isinstance(actions, dict):
        actions = actions["actions"]
    if not isinstance(actions, list):
        raise ValueError("Expected a JSON array of actions")
    client = Client(binary, root, output)
    try:
        for index, action in enumerate(actions):
            if action["op"] in ("wait", "assert"):
                deadline = time.monotonic() + (action.get("timeout_ms", 5000) / 1000 if action["op"] == "wait" else 0)
                while True:
                    state = client.command({"op": "state"})
                    key = action["path"].removeprefix("state.")
                    if state[key] == action["equals"]:
                        break
                    if time.monotonic() >= deadline:
                        raise ValueError(f"Step {index + 1}: expected {key}={action['equals']!r}, got {state[key]!r}")
                    time.sleep(0.02)
            elif action["op"] == "restart":
                client.close()
                client = Client(binary, root, output)
            else:
                client.command(action)
    finally:
        client.close()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sd-root", type=Path, default=HERE / "storage")
    parser.add_argument("--output", type=Path, default=HERE / "results")
    parser.add_argument("--panel", choices=("ED060KD1", "ED078KC1"), default="ED060KD1")
    parser.add_argument("--binary", type=Path)
    parser.add_argument("--build-only", action="store_true")
    parser.add_argument("--headless", action="store_true")
    parser.add_argument("--scenario", type=Path)
    args = parser.parse_args()
    build = BUILD if args.panel == "ED060KD1" else BUILD.with_name(".build-" + args.panel)
    if not args.binary:
        subprocess.run(["cmake", "-S", HERE, "-B", build, "-G", "Ninja", "-DFOLD_PANEL=" + args.panel], check=True, stdout=sys.stderr)
        subprocess.run(["cmake", "--build", build], check=True, stdout=sys.stderr)
    if args.build_only:
        return
    binary = (args.binary or build / "fold_simulator").resolve()
    root, output = args.sd_root.resolve(), args.output.resolve()
    if args.scenario:
        scenario(binary, root, output, args.scenario)
    else:
        cmd = [binary, "--sd-root", root, "--output", output]
        if args.headless:
            cmd.append("--headless")
        os.execv(binary, cmd)


if __name__ == "__main__":
    main()
