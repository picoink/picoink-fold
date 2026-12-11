# 在 Mac 上编辑 Fold 文稿

用 USB 连接 V7，打开 **Fold Keyboard.app**，在下拉框选择 Fold 的串口并点「连接」。这块 V7 使用 `/dev/cu.usbserial-10`，端口名称可能随电脑变化。如果端口已经由 GNU screen 打开，先保存文稿，在 screen 中依次按 Ctrl-A、K、Y。回到小工具点「刷新」即可重新选择。

在 Fold 首页输入 `txt` 并回车可以新建文稿，输入已有文件的完整路径并回车可以打开它。连接后在小工具的输入区打字，正文、光标和 Fold 的拼音候选显示在墨水屏。切换到其他 Mac 应用即暂停转发。拔掉设备后重新连接，需要再次点「连接」。

## 保存文稿

写完按 **Esc**，用方向键选择「保存并退出」「继续编辑」或「放弃更改」，按回车确认。默认选中「保存并退出」。如果正在选拼音或选文字，Esc 会先取消当前选区或拼音。

首次保存时，文件名已选中。直接回车可使用建议的空闲文件名，也可以输入自己的名字，按 Tab 选中「保存」再回车。例如输入「会议记录」会保存为 `/会议记录.md`。同名时默认选中「修改文件名」，需要覆盖时选「覆盖」并确认。保存失败时可以修改文件名重试，正文仍在编辑器中。

继续写作时，按 **⌘S** 可就地保存。Fold 拼音还在组合时，保存会先提交当前页第一候选；没有候选时保留输入的字母。

## 快捷键

| 操作 | Fold Keyboard 和 macOS 模拟器 |
| --- | --- |
| 按字、按屏幕行移动 | ← →、↑ ↓ |
| 屏幕行首、行尾 | ⌘←、⌘→，或 Home、End |
| 文首、文末 | ⌘↑、⌘↓ |
| 上一屏、下一屏 | Page Up、Page Down，Mac 笔记本可用 Fn-↑、Fn-↓ |
| 从光标扩选、缩选 | 按住 Shift 再按上述导航键，允许反向越过起点 |
| 标记起点 | ⌘⇧B，之后用普通导航键扩选；再按一次固定选区 |
| 全选、剪切、复制、粘贴 | ⌘A、⌘X、⌘C、⌘V |
| 撤销、重做 | ⌘Z、⌘⇧Z |
| 保存、查找 | ⌘S、⌘F |
| 切换 Fold 拼音和英文 | Ctrl-G |
| 大纲、勾选当前待办、循环切换字号 | Ctrl-O、Ctrl-T、Ctrl-L |

Linux 模拟器用 Ctrl 组合调用全选、剪切、复制、粘贴、保存、查找和撤销。Ctrl-Shift-Z 或 Ctrl-Y 重做，Ctrl-Shift-B 标记起点，Ctrl-Home / End 到文首或文末。普通串口终端继续支持原有按键；修饰键的可用程度取决于终端自身的映射。

选区以黑底白字显示。选中后输入文字、粘贴、按 Delete 或退格即可替换或删除。Fold 拼音选中候选时才替换原文，Esc 依次取消拼音、取消选区，然后执行文档原有的退出操作。Mac 系统输入法可以直接提交一整段文字；想用 Fold 的雾凇拼音时，Mac 选择 ABC 输入源。

剪贴板保存在 Fold 的 RAM 中，可以在保存 A、回到首页、打开 B 后粘贴。整条选择 Markdown 待办时，选择到下一行开头可连同真实换行一起复制。`- [x] `、四字节汉字和 CRLF 随选区保留，排版产生的软折行不会增加换行符。重启设备会清空剪贴板。

每篇文稿最多保留 128 次编辑，撤销记录的文本合计最多 64 KiB。单次替换按移除与新增字节之和计入；剪贴板最多 64 KiB。遇到“选区过大”可分段编辑，原文、剪贴板和已有历史仍可使用。打开另一篇文稿会开始新的撤销历史。

## 本地构建

在仓库根目录执行。Apple Silicon 和 Intel 使用同一个应用包，最低系统版本为 macOS 12。

```sh
git submodule update --init Code/PocketMageOS/lib/PocketMage_SDK
cmake -S macos/FoldKeyboard -B macos/FoldKeyboard/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 \
  '-DCMAKE_OSX_ARCHITECTURES=arm64;x86_64'
cmake --build macos/FoldKeyboard/build
codesign --force --sign - 'macos/FoldKeyboard/build/Fold Keyboard.app'
open 'macos/FoldKeyboard/build/Fold Keyboard.app'
```

在已登录的 Mac 图形会话运行 `ctest --test-dir macos/FoldKeyboard/build --output-on-failure`。它使用临时伪终端验证窗口快捷键、系统输入法的预编辑与提交、切换焦点、忙端口和断线重连，并会短暂切换到 Finder。
