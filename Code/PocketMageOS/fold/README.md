# PocketMage Fold

The ESP32-S3 firmware and SDL2 simulator share the Home screen, built-in app pages, keyboard dispatcher, file formats, app installer and a native-resolution monochrome framebuffer. The build selects one panel for the SDK, applications and display driver. The USB connector supplies UART0 input at 115200 baud, 8N1. The desktop runtime uses a native module compiled from the same Fold app source as the device ELF.

Mac 用户可以使用原生 USB 键盘窗口操作真机，包括 Shift 扩选、标记起点、跨文稿剪切粘贴与撤销。[Fold Keyboard 使用说明及快捷键](EDITING.md)

## EPDiy V7 双屏型构建

| 固件型号 | 固定横屏 | V7 接口与刷新 |
| --- | --- | --- |
| ED078KC1 | 1872 × 1404 | 40 针 16 位，11 MHz。本文设备标签 VCOM 为 −1.68 V。输入用 DU，应用切换和达到残影阈值后的清理用 GC16。 |
| ED060KD1 | 1448 × 1072 | 8 位，沿用六寸屏 A2 差分刷新和对应温区波形。 |

使用 ESP-IDF 5.5.4，在本目录分别构建。两个构建会各自编译并打包 Xtensa 应用示例。六寸室内多温区版本需先按下方说明生成 `indoor.h`。新屏使用仓库内 ED078KC1 描述符指定的 ED047TC2 波形，按温度选择已收录的 DU 和 GC16 相位。

```sh
idf.py -B build-v7-078 -D SDKCONFIG="$PWD/build-v7-078/sdkconfig" \
    -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v7' -D FOLD_PANEL=ED078KC1 build
idf.py -B build-v7-fast -D SDKCONFIG="$PWD/build-v7-fast/sdkconfig" \
    -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v7' -D FOLD_PANEL=ED060KD1 \
    -D FOLD_INDOOR_PROFILES="$PWD/build-v7-fast/indoor.h" build
```

对应镜像为 `build-v7-078/FOLD_ED078KC1.bin` 和 `build-v7-fast/FOLD_ED060KD1.bin`。已装有 Fold 分区表的 V7，断开 Fold Keyboard 后，可在 IDF 的 Python 环境运行下列命令。工具核对所选型号与镜像内的应用描述、比对板上的分区表、写入应用分区，并在回读校验后重启。更换屏幕后，首次上电时请让板子直接进入下载模式，以免旧固件驱动新面板。

```sh
python tools/flash_panel.py --panel ED078KC1 --build build-v7-078 --port PORT
```

从仓库根目录运行 `python3 simulator/run.py --panel ED078KC1` 或 `python3 simulator/run.py --panel ED060KD1`。两种窗口都可用 F12 保存原生分辨率的截图。镜像校验值、双平台回归与新屏真机数据见[双屏验收记录](DUAL_PANEL_ACCEPTANCE.md)。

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

首次启动使用简体中文。在「设置」最后一项「语言 / Language」可切换英文。界面语言和输入模式分别保存。在文本、文件名、任务名称、日程备注和使用 Fold SDK 声明文本焦点的应用中，用桌面键盘或 USB 串口混用完整音节、首字母和音节前几位。每页最多五个候选，固定显示在底部状态栏上方。文件名、保存提示和输入模式在选字时仍然可见。拼音用 48 像素，候选序号用 32 像素。每页首项以黑色圆点中的白色 1 标示，按空格即可选中。其余四项用无边框数字。正文设为 72 像素时，常用候选也用 72 像素。当前页放不下的长词会分两行，必要时使用 48 像素。特别长的整句以省略号保留开头和结尾。确认或取消后，正文恢复写作空间。[72 像素候选](docs/ime-candidates-72.png) · [长词排版](docs/ime-candidates-sentences.png)

| 按键 | 操作 |
| --- | --- |
| Ctrl-G | 切换拼音和英文，取消当前组合 |
| 空格、1–5 | 选择当前页的首项或指定项 |
| -、= | 上一页、下一页 |
| 退格、Esc | 修改拼音、取消组合 |
| Enter | 原样提交当前拼音。组合结束后，在正文换行或确认对话框 |

输入 `nihao`、`chongqing`、`xi'an`、`zhongyao` 可选出“你好”“重庆”“西安”“重要”。撇号指定音节边界。输入单个 `h` 可选“或”“好”等单字。输入 `hh` 可用 `2` 选择“很好”，选过后它会升到首位，下次可用空格确认。[简拼选字示例](docs/ime-candidates-initials.png)

输入“怎么样”时，可以打 `zenmy`、`zmeyang`、`zenmya` 或 `zen'm'y`。常见错序 `zenmeyagn` 也能选出“怎么样”。初次输入 `zenmeya`，空格提交“怎么呀”，按 `2` 提交“怎么样”。在这一拼写下手选两次“怎么样”，它就会升为首选。1–3 个字母的短码先列正常候选，再列纠错候选，可按 `=` 继续查找。[混拼候选预览](docs/mixed-pinyin.png)

拼写规则取自固定版本雾凇的 47 条启用规则，并支持 QWERTY 同一行的左右邻键。每个音节允许一处邻键替换，词中不同音节可以分别纠错。键位来自 librime 的近键测试与 Fcitx 的 libime 映射。漏键和倒序按雾凇已收录的拼写处理。一个完整音节也可多敲一次同一字母，例如 `yaang` 或 `yangg`。[雾凇规则](https://github.com/iDvel/rime-ice/blob/31ab2d1/rime_ice.schema.yaml#L351-L448) · [librime 用例](https://github.com/rime/librime/blob/7dc0efbcd7b920affda3f922822dd46cdbdc6b03/test/corrector_test.cc#L76-L101) · [libime 键位](https://github.com/fcitx/libime/blob/53df6a248793f9a00c1769e658630de313f3e419/src/libime/pinyin/pinyincorrectionprofile.cpp#L20-L49)

候选也包括按词频组合的整句。选词记录保存在 FAT 上的 `/sys/ime-frequency.tsv`。PIN、时间和数字字段直接接收按键。USB 终端可直接发送 UTF-8，桌面系统输入法也可直接提交中文。TXT 保留原有 UTF-8 BOM，遇到无效编码时会提示并保留原文件。

词库来自雾凇拼音 `31ab2d1`。基础词库以明确注音和上游词频选词。索引和词条共 2,313,194 字节，收录 8,757 条单字读音、8,183 个不同单字和 85,786 个常用词。24 像素单色字库包含 8,221 个字形，Noto Sans CJK SC 提供主字形，Plangothic P1 补齐 6 个缺字，另含中文标点。固件和桌面构建都会逐条检查候选与界面字形。

首页和终端命令栏默认英文，Ctrl-G 可在命令内拼出中文路径。返回正文会恢复写作输入模式。

在装有 Python 3.9+ 和原生 C++17 编译器的 macOS 或 Linux 上，从仓库根目录运行以下命令可复现词库。生成器用固件的候选算法预排 4,930 个常用拼写的首页。翻页和个性化排序均可查询完整词库。来源哈希与许可见 `fold/assets/rime.json`、`RIME-CREDITS.txt` 和 `RIME-LICENSE.txt`（位于 `Code/PocketMageOS` 下）。字体输入文件、栅格化工具版本和生成方法见 SDK 的 `fold/assets/sources.json` 与 `fold/README.md`。

```sh
git clone https://github.com/iDvel/rime-ice.git /tmp/fold-rime-ice
git -C /tmp/fold-rime-ice checkout --detach 31ab2d1b4d0b12e94ec7346d9994998c4b02ff25
python3 Code/PocketMageOS/fold/tools/build_lexicon.py /tmp/fold-rime-ice/cn_dicts
python3 Code/PocketMageOS/fold/tools/check_assets.py
```

## 六寸屏写作

从首页打开 Markdown，或在终端输入 `edit /会议记录.md`。书写区域左右各留 36 像素，正文左对齐。默认 48 像素中文字号、64 像素行距，可以显示 12 行正文。Ctrl-L 在 24、48、72 像素间循环，设置中的「字号」也能调整。重启保留选择。

按住 Shift 移动光标，或先设标记再移动，可以选中文字。选区以黑底白字显示，跨行和空行也会标出。按 Esc 取消选区。页首日期、底部快捷键和输入模式使用 32 像素字形。[选区与工具栏](docs/reverse-selection.png)

24 像素字库和常用的 32 像素界面字形按目标字号生成。生成时用四倍分辨率采样轮廓，稍微加厚细笔画，再转成墨水屏使用的黑白像素。32 像素的生僻字从大字库取样。输入时继续使用 A2 差分刷新。

当前段显示可编辑的 Markdown 标记。移动到另一段后，标题、列表、待办及引用就地排版，围栏代码与表格保留原文。新文稿及新日记使用 `.md`，已有 TXT 和当日的旧日记在原路径读写。UTF-8 文件上限为 1 MiB。

| 按键 | 编辑操作 |
| --- | --- |
| Enter | 换行并续写列表、待办或编号。空列表项再按一次结束列表 |
| Ctrl-T | 勾选或取消当前待办 |
| Ctrl-Z / Ctrl-Y | 撤销 / 重做 |
| Ctrl-O | 打开标题大纲，选择标题后按 Enter 跳转 |
| Ctrl-F | 输入查找文字，从光标处向后查找并支持绕回 |
| Ctrl-S / Esc | 保存 / 退出。退出时可选择保存或放弃修改 |

实时排版参考了 YanReader-pico 的源文与光标映射、MarkText 的段内编辑，以及 ghostwriter 的标题导航。[YanReader-pico](https://github.com/autumnc/YanReader-pico/blob/a24ed24e5d624c3d8edbf65d1439d1fa06247d20/main/markdown_render.h) · [MarkText](https://github.com/marktext/marktext) · [ghostwriter](https://ghostwriter.kde.org/)

任务的名称、日期和优先级显示在同一页。Tab 或上下键切换，Ctrl-S 保存。名称支持系统拼音，日期、优先级、PIN 和 Wi-Fi 密码直接输入。旧版 USB 与 Mesh 说明位于「设置 → 设备信息」。

## Wi-Fi

进入「设置 → Wi-Fi」或在首页输入 `wifi`，扫描并选择 2.4 GHz 网络。获取 IP 地址后保存网络配置。掉线后自动重试，重启优先连接最近成功的网络。选择已记住的网络可以重新连接、更改密码或忘记。离开设置后仍可写作。

模拟器提供受保护的 `Fold Lab`、开放的「访客网络」和地址分配超时的测试网络。自动化场景可用 `wifi_drop` 模拟掉线、`advance` 推进超时，启动前设置 `FOLD_SIM_EMPTY_SCAN=1` 可验证空扫描结果。

## Install an external application

```sh
sdk=Code/PocketMageOS/lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target desktop \
    --output simulator/storage/flash/apps/hello.tar
```

Open App Loader, select a slot, then **Install package**. Both `hello` and `chinese_note` are bundled. A package in `/apps` can also be selected. Launch the chosen slot from Home with `a`, `b`, `c` or `d` and Enter. Space exits Hello. The Chinese note example uses system composition and saves to `/应用便笺.txt` with Ctrl-S.

Fold ABI 5 delivers control keys and committed UTF-8 separately. An app calls `set_text_focus` to receive committed text and share the system candidate bar. Build desktop modules on the simulator’s OS and architecture. Build the same source with `--target device` in the ESP-IDF environment for Xtensa. The current SDK checks the manifest and resolves all required symbols when linking the device package.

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

The V7 configurations use 16 MiB flash, 8 MiB octal PSRAM at 80 MHz and a 64-byte cache line. The six-inch build uses the ED060KD1C2 A2 profile. UART0 decodes UTF-8 incrementally across reads. Existing IDF configurations must select FatFs UTF-8 API encoding and heap-based long filenames in menuconfig. Disable software flow control to receive Ctrl-S in a serial terminal. Use Ctrl-R for a full refresh. The GPIO46 board also has a GPIO19 ladder for left/right navigation and center-key refresh. The original V7 checks the power-good and fault registers before driving the panel and after each scan. A failed check powers down the panel and leaves the document available for a manual redraw.

`partitions.csv` places the 6 MiB factory app at 0x10000, the wear-levelled FAT volume at 0x610000 and the 64 KiB coredump at 0xff0000. A blank volume is formatted on first boot. To prepopulate an image, put the device package under `apps/` in a seed directory and rebuild.

```sh
sdk=../lib/PocketMage_SDK/fold
python3 "$sdk/build_app.py" "$sdk/examples/hello" --target device --output /tmp/fold-seed/apps/hello.tar
idf.py -D FOLD_STORAGE_SOURCE=/tmp/fold-seed build
```

`build/flash_args` describes the bootloader, partition table and app image. `build/storage.bin` is the optional FAT image. On a dedicated Fold board, back up the full flash before first provisioning. `idf.py -p PORT flash` writes the firmware and partition table. `idf.py -p PORT storage-flash` replaces the entire user volume with the seed image. For routine upgrades on an existing Fold layout use `idf.py -p PORT app-flash` to preserve files and preferences. Connect a serial terminal at 115200 baud for typing. The refresh log records frame count, verified DMA lines, late callbacks, and times from the input batch to the first and final scan.

## 打字刷新

正文保留上次显示的文字行和光标位置，默认字号下单行编辑只重绘 64 行像素。底部 74 行固定用于状态栏。候选栏在其上方按字号展开一至两行，正文同步调整以保持光标可见。光标两侧按 24、48、72 像素字号分别预留 2、4、6 像素，行末和中英文混排处都能看清插入点。[行中光标示例](docs/writing-caret.png)

切换页面或关闭遮住正文的对话框会重建画面。USB 串口在面板扫描期间继续接收字节，下一批输入合并显示。停打后保持当前画面，编辑页时钟随下一次操作更新。

进入内置应用或启动 ELF 时，ED060KD1C2 先以 A2 显示新画面，再对整屏做一次清理。室内温区使用 GC16，单温区配置使用 INIT 和 A2。应用内打字、退格、移动光标、翻候选页和打开对话框只对变化像素做 A2 更新。驱动累计实际发生的黑白像素变化，达到三屏等效变化量（4,656,768 次）后，等待输入空闲 3 秒，且距离上次整屏恢复至少 60 秒，再对当前画面执行一次全屏清理。在室内温区使用一次配套 GC16 驱动，成功后重新计数。重复提交同一画面不计数。原版 V7 室内固件从 TPS65185 读取温度并选择配套 A2、GC16 与 INIT。屏幕使用 40 MHz 像素时钟和每段 536 行的双段扫描。Ctrl-R 会清屏并重绘，GPIO46 板也可按中键重绘。单温区构建支持通过 `FOLD_A2_PROFILE` 选择 A2/INIT，仓库附带的基础档位为 9°C 至低于 12°C。

室内固件从本地 ED060KD1C2 校准文件生成温区表。生成器校验面板文件和解码器 SHA-256、85 Hz 帧率、供电参数、极性及终态。使用 [固定版本的 WBF 解码器](https://github.com/hsw/onyx-rc2-waveform/blob/d9a0e42f7fd7fed4014f9170e49b20a29b9e3046/wbf.py)和自己的 WBF，从本目录运行以下命令。单温区构建达到同一清理阈值后，使用配对的 INIT 回白和 A2 重写。

```sh
mkdir -p build-v7-fast
python3 tools/indoor_profiles.py /path/to/ebc_waveform.bin /path/to/wbf.py build-v7-fast/indoor.h
idf.py -B build-v7-fast -D SDKCONFIG="$PWD/build-v7-fast/sdkconfig" \
    -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v7' \
    -D FOLD_INDOOR_PROFILES="$PWD/build-v7-fast/indoor.h" build
```

驱动核对帧周期、两次 VSYNC 和最终 DMA 描述符。可定位的供数缺行只对本次可能收到驱动的像素回白并重绘一次。扫描状态无法确认时，固件保留文稿并等待手动重绘。

## 真机与模拟器验收

六寸界面和应用测试见[六寸屏验收记录](ACCEPTANCE.md)。连续输入、字形和整屏清理见[输入与画质验收](INPUT_QUALITY.md)。日常升级已有 Fold 分区的 V7 使用 `idf.py -B build-v7 -p PORT app-flash`。

专用验收固件在板载 FAT 临时目录和独立的 `FoldTest` NVS 中测试输入、显示、文件与两个应用槽。它等待主机实际发送 USB 字节，并在结束时删除本次测试数据。复测命令从 Fold 固件目录运行。

```sh
idf.py -B build-v7-accept -D SDKCONFIG="$PWD/build-v7-accept/sdkconfig" \
    -D 'SDKCONFIG_DEFAULTS=sdkconfig.defaults;sdkconfig.v7' -D FOLD_DEVICE_ACCEPTANCE=ON build
idf.py -B build-v7-accept -p PORT app-flash
python tests/run_device.py PORT
idf.py -B build-v7 -p PORT app-flash
```

## Development branches

Both Fold and the SDK use `picoink` as the integration branch. Create feature branches from `picoink` and target it in pull requests. When the SDK changes, integrate the SDK first and pin the Fold submodule to that commit.
