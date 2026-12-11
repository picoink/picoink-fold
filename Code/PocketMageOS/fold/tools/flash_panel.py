"""Verify the installed partition table and flash only the selected V7 application."""
import argparse
import json
from pathlib import Path
import subprocess
import sys

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("--panel", required=True, choices=("ED060KD1", "ED078KC1"))
parser.add_argument("--port", required=True)
parser.add_argument("--build", required=True, type=Path)
parser.add_argument("--mac", help="require this board MAC before writing")
parser.add_argument("--stay-in-loader", action="store_true")
args = parser.parse_args()
model = "FOLD_" + args.panel
manifest = json.loads((args.build / "flasher_args.json").read_text())
app = manifest["app"]
partition = manifest["partition-table"]
image = args.build / app["file"]
# ESP-IDF esp_app_desc_t follows the image and first segment headers.
with image.open("rb") as firmware:
    firmware.seek(32)
    desc = firmware.read(80)
if (image.name != model + ".bin" or desc[:4] != bytes.fromhex("3254cdab")
        or desc[48:80].split(b"\0")[0] != model.encode()
        or int(app["offset"], 0) != 0x10000 or int(partition["offset"], 0) != 0x8000
        or manifest["extra_esptool_args"]["chip"] != "esp32s3"
        or image.stat().st_size > 6 * 1024 * 1024):
    parser.error("Image model, target or partition layout differs from the selected Fold firmware")
base = [sys.executable, "-m", "esptool", "--chip", "esp32s3", "-p", args.port, "-b", "460800"]

def run(command, after="no_reset"):
    result = subprocess.run([*base, "--after", after, *command], stdout=subprocess.PIPE,
                            stderr=subprocess.STDOUT, text=True)
    print(result.stdout, flush=True)
    result.check_returncode()
    return result.stdout

identity = run(["verify_flash", partition["offset"], str(args.build / partition["file"])])
if args.mac and ("mac: " + args.mac.lower()) not in identity.lower():
    parser.error("Unexpected board MAC")
run(["write_flash", app["offset"], str(image)])
run(["verify_flash", app["offset"], str(image)],
    "no_reset" if args.stay_in_loader else "hard_reset")
