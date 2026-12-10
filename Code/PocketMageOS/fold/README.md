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


## 简体中文与雾凇拼音

首次启动使用简体中文。在「设置」最后一项「语言 / Language」可切换英文。界面语言和输入模式分别保存。在文本、文件名、任务名称、日程备注和支持 ABI 4 的应用中，直接用桌面键盘或 USB 串口输入全拼。主屏底部显示拼音和每页五个候选。

| 按键 | 操作 |
| --- | --- |
| Ctrl-G | 切换拼音和英文，取消当前组合 |
| 空格、1–5 | 选择当前页的首项或指定项 |
| -、= | 上一页、下一页 |
| 退格、Esc | 修改拼音、取消组合 |
| Enter | 原样提交当前拼音；组合结束后，在正文换行或确认对话框 |

输入 `nihao`、`chongqing`、`xi'an`、`zhongyao` 可选出“你好”“重庆”“西安”“重要”。撇号指定音节边界。候选也包括按词频组合的整句。选词记录保存在 FAT 上的 `/sys/ime-frequency.tsv`。PIN、时间和数字字段直接接收按键。USB 终端可直接发送 UTF-8，桌面系统输入法也可直接提交中文。TXT 保留原有 UTF-8 BOM，遇到无效编码时会提示并保留原文件。

词库来自雾凇拼音 `31ab2d1`。基础词库以明确注音和上游词频选词。索引和词条共 2,621,434 字节，收录 8,757 条单字读音、8,183 个不同单字和 85,786 个常用词。24 像素单色字库包含 8,221 个字形，Noto Sans CJK SC 提供主字形，Plangothic P1 补齐 6 个缺字，另含中文标点。固件和桌面构建都会逐条检查候选与界面字形。

在仓库根目录运行以下命令可复现词库。来源哈希与许可见 `fold/assets/rime.json`、`RIME-CREDITS.txt` 和 `RIME-LICENSE.txt`（位于 `Code/PocketMageOS` 下）。字体输入文件、栅格化工具版本和生成方法见 SDK 的 `fold/assets/sources.json` 与 `fold/README.md`。

```sh
git clone https://github.com/iDvel/rime-ice.git /tmp/fold-rime-ice
git -C /tmp/fold-rime-ice checkout --detach 31ab2d1b4d0b12e94ec7346d9994998c4b02ff25
python3 Code/PocketMageOS/fold/tools/build_lexicon.py /tmp/fold-rime-ice/cn_dicts
python3 Code/PocketMageOS/fold/tools/check_assets.py
```

## Install an external application

```sh
sdk=Code/PocketMageOS/lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target desktop \
    --output simulator/storage/flash/apps/hello.tar
```

Open App Loader, choose slot A, select **Install package** and choose hello.tar. Launch it from Home with `a` and Enter. Space exits the example. Fold ABI 3 and 4 packages include a manifest and a binary for the current host architecture. Build native desktop packages on the same OS and architecture as the simulator. Build the same source with `--target device` for the board. The ESP32-S3 loader relocates the Xtensa ELF on the board. Legacy dual-display packages require a port to the Fold SDK.

The ABI 4 example `fold/examples/chinese_note` uses system text focus and saves UTF-8 to `/应用便笺.txt` with Ctrl-S. Substitute that example directory in either packaging command. The ABI 3 hello example continues to receive individual key events.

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

Use `--headless` for newline-delimited JSON on stdin/stdout. The binary supports `state`, `key`, `text` (committed UTF-8), `serial`, `serial_bytes` (an array in `bytes`), `advance` (milliseconds for serial escape timeout), `screenshot` and `quit`. The Python scenario runner also supports `restart`, `wait` and `assert`. State includes stable English page, prompt and message identifiers, dimensions, locale, input mode, preedit, visible candidates and candidate offset. Use `serial` with JSON escapes to exercise CRLF, ANSI arrows, Backspace, Delete, Home/End and paging.

## Build the ESP32-S3 firmware

Activate ESP-IDF **5.5.4** in your shell and run from the repository root.

```sh
git submodule update --init Code/PocketMageOS/lib/{esp-iot-solution,PocketMage_SDK} Code/PocketMageOS/fold/vendor/wrench
cd Code/PocketMageOS/fold
idf.py build
```

The default build targets the GPIO46-compatible board. For the original EPDiy V7 with a PCA9535 and TPS65185, run the following from `Code/PocketMageOS/fold`. The separate SDK configuration keeps the board selection specific to this build.

```sh
idf.py -B build-v7 -D SDKCONFIG="$PWD/build-v7/sdkconfig" \
    -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v7' build
idf.py -B build-v7 -p PORT flash
```

Both boards use 16 MiB flash, 8 MiB octal PSRAM at 80 MHz, a 64-byte cache line and the ED060KD1C2 A2 profile. UART0 decodes UTF-8 incrementally across reads. Existing IDF configurations must select FatFs UTF-8 API encoding and heap-based long filenames in menuconfig. Disable software flow control to receive Ctrl-S in a serial terminal. Use Ctrl-R for a full refresh. The GPIO46 board also has a GPIO19 ladder for left/right navigation and center-key refresh. The original V7 checks the power-good and fault registers before driving the panel and after each scan. A failed check powers down the panel and leaves the document available for a manual redraw.

`partitions.csv` places the 6 MiB factory app at 0x10000, the wear-levelled FAT volume at 0x610000 and the 64 KiB coredump at 0xff0000. A blank volume is formatted on first boot. To prepopulate an image, put the device package under `apps/` in a seed directory and rebuild.

```sh
sdk=../lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target device --output /tmp/fold-seed/apps/hello.tar
idf.py -D FOLD_STORAGE_SOURCE=/tmp/fold-seed build
```

`build/flash_args` describes the bootloader, partition table and app image. `build/storage.bin` is the optional FAT image. On a dedicated Fold board, back up the full flash before first provisioning. `idf.py -p PORT flash` writes the firmware and partition table. `idf.py -p PORT storage-flash` replaces the entire user volume with the seed image. For routine upgrades on an existing Fold layout use `idf.py -p PORT app-flash` to preserve files and preferences. Connect a serial terminal at 115200 baud for typing. The refresh log records frame count, verified DMA lines, late callbacks, and times from the input batch to the first and final scan.

## 打字刷新

正文保留上次显示的文字行和光标位置，标准字号下单行编辑只重绘 40 行像素。拼音候选栏占底部 136 行。切换页面或关闭遮住正文的对话框会重建画面。USB 串口在面板扫描期间继续接收字节，下一批输入合并显示。停打后保持当前画面，编辑页时钟随下一次操作更新。

原版 V7 和 GPIO46 兼容板都沿用 `ed060kd1_serial` 的 ED060KD1C2 校准。默认温区为 9°C 至低于 12°C，40 MHz 下一帧分两段各扫描 536 行。每批变化使用 23 帧差分驱动加 1 帧保持，原色像素保持中性。启动或 Ctrl-R 执行 10 MHz 清屏和 A2 重绘。GPIO46 兼容板也支持按中键重绘。其他环境温度可在构建时传入该温度对应的 A2/INIT 校准头文件，例如 `idf.py -D FOLD_A2_PROFILE=/absolute/path/kd1_a2.h build`。

驱动核对帧周期、两次 VSYNC 和最终 DMA 描述符。可定位的供数缺行只对本次驱动过的行回白并重绘一次。扫描状态无法确认时，固件保留文稿并等待手动重绘。

## 中文版本本地验收

macOS 和 Linux 容器均通过 SDL 键盘事件、模拟 UART 字节流、像素转换及 11 项工作流测试。覆盖整句、撇号分音、翻页选词、重启学习、四字节 UTF-8 分片、混排光标编辑、UTF-8 BOM 和无效文件保护，以及 ABI 3 和 ABI 4 示例。字体与词库分别复现后逐字节一致。

本地测试遍历了 65,536 种新旧像素字节组合，并覆盖帧尾迟到、缺行恢复失败和手动重绘。增量绘制的画面与逐帧全量绘制逐字节一致。以 `f82a338` 为基线，macOS Release 无窗口模拟器在同一份 36 行中英混排文档上交替输入与退格，180 次操作的中位往返耗时从 0.322 ms 降至 0.024 ms。输入 `nihao` 后取消组合，540 次按键的中位耗时从 0.440 ms 降至 0.037 ms。此项测量包含本机进程通信、输入处理和帧缓冲绘制，面板扫描耗时须在真机测量。

ESP-IDF 5.5.4 的默认配置生成了 4,065,856 字节固件，6 MiB 应用分区剩余 2,225,600 字节。两个示例均构建为 Xtensa ELF。真机刷写和物理串口验收暂缓。

## Development branches

Both Fold and the SDK use `picoink` as the integration branch. Create feature branches from `picoink` and target it in pull requests. When the SDK changes, integrate the SDK first and pin the Fold submodule to that commit.
