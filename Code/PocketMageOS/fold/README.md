# PocketMage Fold

The ESP32-S3 firmware and SDL2 simulator share the Home screen, built-in app pages, keyboard dispatcher, file formats, app installer and 1448 × 1072 monochrome framebuffer. Keyboard input, prompts, selection and text editing appear on the ED060KD1. The USB connector supplies UART0 input at 115200 baud, 8N1. The desktop runtime uses a native module compiled from the same Fold app source as the device ELF.

## Run the simulator

From the repository root, initialize the two simulator dependencies.

```sh
git submodule update --init Code/PocketMageOS/lib/PocketMage_SDK Code/PocketMageOS/fold/vendor/wrench
```

Install Python 3.9 or later, a C++17 compiler and the build dependencies for your host.

```sh
# macOS with Homebrew
brew install cmake ninja pkg-config sdl2 libpng

# Ubuntu or Debian
sudo apt-get install g++ cmake ninja-build pkg-config libsdl2-dev libpng-dev libssl-dev python3
```

```sh
python3 simulator/run.py
```

Press Enter through the first-time setup. Choose an icon with the arrows and Enter, or type a Home command such as `txt`, `file`, `tasks`, `cal`, `journal`, `dict`, `term` or `loader`. Esc returns to the previous screen. In TXT, Ctrl-S saves and Ctrl-R requests a full refresh. The desktop also accepts Command-S and Command-R. F12 saves a native-resolution screenshot to `simulator/results/fold.png`.

`--sd-root DIR` selects a simulator profile. Its `flash/` directory backs the onboard FAT volume and `nvs/` stores preferences. The default profile is `simulator/storage/`. Tasks and events use the PocketMage pipe-delimited files in `/sys`. Journal entries live in `/journal`. Lexicon reads OPTED files from `/dict/A.txt` through `/dict/Z.txt`. The Terminal supports `ls`, `cat`, `edit`, `run` and inline Wrench via `brew`. SSH, mesh and USB mass storage have explicit unavailable states.

## Install an external application

```sh
sdk=Code/PocketMageOS/lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target desktop \
    --output simulator/storage/flash/apps/hello.tar
```

Open App Loader, choose slot A, select **Install package** and choose hello.tar. Launch it from Home with `a` and Enter. Space exits the example. Fold ABI 3 packages include a manifest and a binary for the current host architecture. Build native desktop packages on the same OS and architecture as the simulator. Build the same source with `--target device` for the board. The ESP32-S3 loader relocates the Xtensa ELF on the board. Legacy dual-display packages require a port to the Fold SDK.

## Run scenarios

```sh
python3 simulator/run.py --build-only
ctest --test-dir simulator/.build --output-on-failure
python3 simulator/run.py --scenario scenario.json --sd-root /tmp/fold-profile --output /tmp/fold-results
```

For a fresh profile, the following scenario opens Home and saves a PNG.

```json
[
  {"op":"key","key":"enter"}, {"op":"key","key":"enter"}, {"op":"key","key":"enter"},
  {"op":"assert","path":"page","equals":"Home"},
  {"op":"screenshot","path":"home.png"}
]
```

Use `--headless` for newline-delimited JSON on stdin/stdout. The binary supports `state`, `key`, `text`, `serial`, `advance` (milliseconds for serial escape timeout), `screenshot` and `quit`. The Python scenario runner also supports `restart`, `wait` and `assert`. State includes page, prompt, message, width and height. Use `serial` with JSON escapes to exercise CRLF, ANSI arrows, Backspace, Delete, Home/End and paging.

## Build the ESP32-S3 firmware

Activate ESP-IDF **5.5.4** in your shell and run from the repository root.

```sh
git submodule update --init Code/PocketMageOS/lib/{esp-iot-solution,PocketMage_SDK} Code/PocketMageOS/fold/vendor/wrench
cd Code/PocketMageOS/fold
idf.py build
```

The project uses 16 MiB flash, 8 MiB octal PSRAM at 80 MHz, a 64-byte cache line and the in-tree EPDiy V7 GPIO46 driver. The serial decoder accepts printable ASCII. Disable software flow control to receive Ctrl-S in a serial terminal. The GPIO19 ladder maps left/right to navigation and the center key to full refresh. The panel uses 20 MHz split-frame DU with five full-height DMA scans, a 10 MHz cleaning pass and an idle clean after 30 successful partial updates.

`partitions.csv` places the 6 MiB factory app at 0x10000, the wear-levelled FAT volume at 0x610000 and the 64 KiB coredump at 0xff0000. A blank volume is formatted on first boot. To prepopulate an image, put the device package under `apps/` in a seed directory and rebuild.

```sh
sdk=../lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target device --output /tmp/fold-seed/apps/hello.tar
idf.py -D FOLD_STORAGE_SOURCE=/tmp/fold-seed build
```

`build/flash_args` describes the bootloader, partition table and app image. `build/storage.bin` is the optional FAT image. On a dedicated Fold board, back up the full flash before first provisioning. `idf.py -p PORT flash` writes the firmware and partition table. `idf.py -p PORT storage-flash` replaces the entire user volume with the seed image. For routine upgrades on an existing Fold layout use `idf.py -p PORT app-flash` to preserve files and preferences. Connect a serial terminal at 115200 baud for typing. The refresh log reports the frame count, DMA lines and missing lines.

## Development branches

Both Fold and the SDK use `picoink` as the integration branch. Create feature branches from `picoink` and target it in pull requests. When the SDK changes, integrate the SDK first and pin the Fold submodule to that commit.
