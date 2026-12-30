# Neo98 · iPadOS 平板版

[平板版发布说明](../mobile/RELEASE.md) · [第三方组件](../mobile/THIRD_PARTY.md) · [**进度与待验证清单**](../PROGRESS.md) · [真机安装与无线调试](DEVICE.md) · [历史测试记录](TEST-RESULTS.md) · [性能排查](PERFORMANCE.md) · [Flutter 平台接口](../mobile/README.md) · [系统包工具](../tools/win98_import.py)

## 安装公开版

0.1.4 公开版适用于 ARM64、iPadOS 15.0 及以上的 iPad。可从 [GitHub Releases](https://github.com/lilmik/neo98/releases/tag/tablet-0.1.4) 下载未签名的 IPA。下载后须使用自己的签名证书和设备适用的描述文件签名安装，也可以从源码使用 Xcode 和自己的开发团队构建安装。若设备已安装开发测试版，请尽量沿用原开发团队及 Bundle ID。签名不兼容时请先备份使用中的系统和存档，保留原应用。卸载会删除应用数据。公开包不附带 Windows 系统镜像或游戏。

0.1.4 同步全屏键盘分辨率切换、任务列表和 DOS 输入改进，修复锁定鼠标时双指滚动被过滤的问题。详见[交接表](../mobile/HANDOFF.md)。系统库保留[兼容性设置](../mobile/RELEASE.md#兼容性设置)。方向键、MIDI 音色与全屏关闭共用平板核心。iPad 保留像素清晰模式、Metal 和 REUSE。

## 从已有的 Windows 98 启动

1. 可以直接使用已有的 Neo98 系统包。若需从桌面导出，请正常退出 Windows，在本分支根目录运行 `python3 tools/win98_import.py /path/to/system/C --export /path/to/Win98.zip`。输出路径应位于 C 盘外且尚不存在。镜像、密钥、系统文件和软件请留在自己的设备上。
2. 在 Neo98 的“系统库”点“导入系统包”，从“文件”选择 ZIP。导入器读取 `Neo98.json` 里的 `neo98-system` 第 1 版清单，检查路径、必需文件、文件大小和 SHA-256，恢复 C 盘和注册表。包含 `D/` 目录的系统包会同时恢复游戏和存档，各条目同样需要列入清单并通过校验。导入会创建独立的系统，失败时清理暂存副本。上面的桌面导出命令默认只包含 C 盘和注册表。
3. 选择“桌面分辨率”，在系统卡片点“启动 Windows”。同一系统只需要导入一次。导入后应用使用自己的可写副本，独立于原始 ZIP 和桌面端的 C 盘。
4. 在工具栏的程序菜单选择 MS-DOS、附件、已安装的 Office 应用或游戏。菜单依据已知安装路径筛选，其他软件也可以通过 Windows 开始菜单或资源管理器打开。识别到已安装的《魔法少年》及其数据文件时，系统卡片还会显示“启动魔法少年”。

可以直接复用之前由 QEMU 安装后提取的系统。ZIP 内需要完整的 C 盘和 Neo98 元数据，安装 ISO、原始虚拟硬盘和随手压缩的目录无法作为系统包导入。应用包中没有 Windows、Office、DirectX、3DMark 或产品密钥。

### 游戏和存档放在 D 盘

每套系统可以在 `C` 和 `C.registry` 旁边放一个可写的 `D` 目录。完全退出 Neo98 后复制游戏，再重新打开应用。资源管理器和 MS-DOS 会看到同一个 D 盘，使用相同的短文件名和存档。只有 C 盘的旧系统可以照常使用。

| 打开程序 → 游戏 | 程序路径 | 说明 |
| --- | --- | --- |
| 三国志英杰传（DOS） | `D:\EKD\REKO3.COM` | 复制完整的 EKD 目录，保留 `.R3S` 存档。可在同目录的 `REKO3.PIF` 中设置全屏，工作目录为 `D:\EKD`。 |
| 轩辕剑 | `D:\SWD\Play.bat` | 使用原版批处理，先加载 ASMDRV，再启动 RPG。标题出现选项后按空格确认。 |
| 轩辕剑贰 | `D:\SWD2\SWD2.EXE` | 复制完整的 SWD2 目录，保留音乐、设置和存档。 |
| 轩辕剑外传·枫之舞 | `D:\SWDA\SWDA.EXE` | 复制完整的 SWDA 目录。标题用方向键选择，回车确认，空格推进对白。 |
| 魔法少年 | `D:\Elemarts\FT.exe` | 保留游戏数据、影片、音乐和存档。系统卡片还提供单独启动按钮。优先使用 D 盘的完整安装，兼容旧版 `C:\Elemarts`。 |
| 仙剑奇侠传98 | `C:\PAL98\PAL.EXE` | 兼容原先已装在 C 盘的版本。 |
| 蜡笔小新（粤语） | `D:\CHANGOO\SHIN.exe` | 保留资源文件和音频组件。使用带 `_inmm.dll` 的版本时，按游戏说明在这套 Win98 内注册音频组件。 |
| 蜡笔小新（台配国语） | `D:\SHINTW\SHIN.exe` | 单独存放 RESOURCE 语音文件和游戏进度。两个版本可共用相同的音频组件注册配置。 |

在离线系统目录运行 `python3 ios/game_shortcuts.py /path/to/machine` 可以把上表中的游戏入口整理到 Win98 桌面“游戏”文件夹。参数指向包含 C 和 D 的父目录。脚本移动目标匹配的旧快捷方式，保留 DOS 的 PIF 设置，补建缺少的入口，并保留同名但目标不同的自定义链接。这个命令不会迁移游戏本体和存档。

《轩辕剑黄金纪念版》可直接复制数据轨中的三个游戏目录，取消文件的只读属性，保留目录结构。测试时没有挂载光盘或导入 CD 音轨。需要全屏时，在游戏目录分别准备 PLAY.PIF、SWD2.PIF、SWDA.PIF，程序和工作目录都填写 D 盘绝对路径。整理脚本优先复用目标和工作目录匹配的 PIF，避免首次双击只转换快捷方式。已有桌面设置优先保留。

《魔法少年》首次确认设置后会跳过该对话框。0.1.1 启动 Windows 时，若已有完整的游戏和桌面「游戏」目录中目标匹配的标准「魔法少年」快捷方式，会自动补建「魔法少年设置」，保留原快捷方式及同名的自定义入口。退出游戏后，打开桌面「游戏 → 魔法少年设置」，也可在工具栏「打开程序 → 游戏 → 魔法少年设置」重新配置。若没有设置入口，可从「开始 → 运行」执行 `D:\Elemarts\FT.exe setup`。旧版装在 C 盘时把盘符换成 C。离线整理脚本也能补建缺少的设置快捷方式。

《魔法少年》按进程处理 Big5、Shift-JIS 和简中设备名称，使用这套系统已有的 950、932 和 936 码表。0.1.1 重绘编辑框时沿用窗口所属进程的显示编码，解决从其他标签切回「情報」后设备栏变成乱码的问题。系统码表、区域设置和游戏资源保持原样。尚未逐字检查全部剧情。

**备份时单独保留 D 目录。** 桌面端默认导出的第 1 版系统 ZIP 只包含 C 盘和相关元数据。移除一套系统会同时删除它的本地 D 盘及存档。

### 操作方式

- **实体 iPad 手指触屏**时，轻点为左键，长按为右键，单指拖动可画线或移动窗口。在 Windows 画面或触控板上双指上下滑动可模拟滚轮。上滑查看下方内容，下滑查看上方内容。触控板滚动保持指针位置，捏合不会缩放画面。旋转设备会保留正在运行的程序。
- **外接鼠标**在 Windows 画面内直接使用左右键。按住左键可拖动，保持按下不会变成右键。单击 Windows 画面不会启动键鼠捕获。
- **iPad 模拟器**只允许 Neo98 捕获外接键盘。通过 UU 远程操作 Mac 时，建议保持 Device Hub 的 **Simulate Trackpad or Mouse** 关闭。开启该选项后曾出现 Mac 指针无法移动的情况。Neo98 的指针锁定开关无法解除 Device Hub 自身的捕获。
- 只连接模拟触屏时，本机测试中 Device Hub 会将左击转成触摸，右击没有到达 iPad 应用。对带按键信息的输入，Neo98 从按下到拖动保留原始键值，松开时释放。需要鼠标跟随、滚轮或实体右键时，可启用下文的菜单栏转发，仍在原来的模拟器画面操作。竖屏触控板下方的**右键**作用于 Windows 当前指针位置。
- iPad 横竖屏下，系统库和 Windows 画面都隐藏顶部系统状态栏，保留底部手势条。竖屏时“系统库”工具栏贴顶，Windows 画面紧接在下方。左侧 PC 键盘可直接输入英文、数字和符号。点 Shift、Ctrl 或 Alt 后再点目标键，Caps 切换字母大小写。右侧触控板相对移动当前指针，轻点可单击，按住下方的左键或右键再用另一指滑动即可拖动。点键盘图标可收起或展开 PC 键盘和触控板。
- 右上区从上到下为**静音、减小音量、增大音量**，**Ins、Home、PgUp** 和 **Del、End、PgDn**。音量键控制 Win98 主音量，保留 iPad 系统音量和 Win98 的左右声道平衡。点一次调 5 个百分点，按住连续调节。在静音时也可以调整音量，再点静音恢复播放。触控板短暂显示当前读数。
- 工具栏的键盘按钮提供 Ctrl、Alt、Esc、方向键和功能键。先点修饰键再按目标键。Win98 画面不调用 iPadOS 输入法，无法通过它输入中文。
- 点工具栏的**快捷键**展开或收起一行组合键。窄屏使用闪电图标，左右滑动可查看其余按钮。点按一次发送一组，滑动不会执行。Ctrl+Alt+Del 打开 Win98 的“关闭程序”，Esc 取消。Alt+Tab 直接切换到下一个应用窗口，Ctrl+Esc 打开开始菜单，Win+R 打开“运行”，Win+E 打开资源管理器，Shift+F10 请求当前控件的快捷菜单，Alt+F4 关闭当前窗口。
- 外接键盘会把按下和松开分别交给 Windows。长按时，游戏可以持续读取按键状态，记事本等程序按 Win98 的键盘设置连续输入。多个键可以同时按住。外接键盘上的 Ctrl+Alt+Delete 使用向前删除键，只有退格键的键盘可点上面的快捷键。
- 单按外接键盘的 Win 或 Command 键，在松开时打开开始菜单。Command 组合键留给宿主。如果远程客户端或模拟器未传递按键，可以点竖屏键盘的 **Win** 或工具栏的 **快捷键 → Ctrl+Esc**。模拟器里的 Neo98 也接受 **Ctrl+Alt+W**，该组合键只在模拟器里使用。
- **实体 iPad** 上点工具栏或全屏悬浮条上的鼠标图标捕获键鼠，再移动一下外接鼠标。显示“键鼠已捕获”后，Neo98 直接把相对移动、左中右键和滚轮送入 Windows，屏幕触摸仍可用。如果显示“键盘已捕获 · 鼠标未锁定”，鼠标仍按画面上的实际位置点击。未收到有效移动量或 [iPadOS 没有锁定指针](https://developer.apple.com/videos/play/wwdc2020/10094/?time=505) 时会保留这种操作方式。
- 用手指轻点同一按钮释放键鼠。Ctrl+Alt+G 传给 Windows。暂停、回系统库或切到后台也会释放。Command 组合键保留给 iPadOS。捕获只在 Neo98 前台窗口内生效。
- 如果 Mac 指针也无法移动，Neo98 的释放键只能解除应用内捕获。可先断开并重连远程会话。键盘能控制 Mac 时，用 ⌘Tab 选中 Device Hub，按 ⌘Q 退出。若无响应，再用 [⌥⌘Esc 强制退出](https://support.apple.com/zh-cn/102586) Device Hub。退出前尽可能保存进度。
- 暂停、回系统库或切到后台都会暂停 Windows 线程。“返回桌面”恢复同一会话。在全屏内拖动悬浮按钮可以让开需要点击的位置，轻点可退出全屏。
- 在 Windows 里关机后，点画面中央的“开机”即可再次启动。同一套系统也可以从系统库开机。选择 Windows 的“重新启动”会自动回到这套系统。关机后可以改分辨率再开机。
- 在简体中文 Win98 SE 的关机对话框选第三项“重新启动计算机并切换到 MS-DOS 方式”，会结束 Windows，按系统 PIF 进入独立的 DOS。输入 `ver` 可查看版本，输入 `exit` 返回 Windows。工具栏的 MS-DOS 项在当前桌面内开一个命令窗口。
- **DOS 窗口铺满桌面**可按 **Alt + Enter**，或点 DOS 工具栏字号框右侧第 4 个按钮（四向箭头）。再按 **Alt + Enter** 回到窗口。标题栏的最大化遵循 [Win98 的字符网格尺寸](../docs/DOS-WINDOW-START.md)，选“自动”时选择能容纳全部行列的最大可用字号，边缘可能留出桌面。Neo98 外层的全屏按钮控制整个 Windows 画面。
- **DOS 中文文件名**使用已安装系统的码表。简体标准文本模式默认使用 Win98 自带的黑体，英文和数字占一格，汉字占两格。测试时可通过 `NEO98_DOS_FONT` 指定应用容器内的等宽字体路径，`~/` 代表应用数据目录。该选项无需把字体安装到 Windows。在 DOS 窗口或重启到 DOS 后，输入 `dir C:\WINDOWS\*.PIF` 可以检查中文短名及长文件名。普通 `DIR` 会按 Windows 属性隐藏系统项和隐藏项，`DIR /A` 列出全部。此功能处理标准文本模式，不改变命令本身的语言，也不提供中文输入法。
- 每次打开 Neo98 只挂载一套系统。切换到另一套系统前请保存工作、关闭 Windows，再退出并重新打开应用。系统库的“移除”会删除这个副本及其中的新文件。请另保留原始系统包。当前移动版尚未提供运行内存快照或将变更导出到新 ZIP 的功能。

### 通过远程桌面测试模拟器的鼠标

[Neo98Mouse](sim-window/main.mm) 只在 Mac 菜单栏显示 **Neo98**。让 Device Hub 位于前台，指向原 iPad 窗口内的 Win98 画面即可移动指针、滚动和右击。左击和左键拖动沿用模拟触屏。移出画面或切换应用时 Mac 指针可自由移动。点 **Neo98 → 退出鼠标转发** 可单独关闭转发。退出不会关闭 Windows。

- [Xcode 的默认触屏模式](https://developer.apple.com/documentation/xcode-release-notes/xcode-27-release-notes)把普通点击作为手指触摸传递。本次测试中未收到右键。使用转发时请保持 Device Hub 的 **Simulate Trackpad or Mouse** 关闭。
- 模拟器 Debug 版显式启用连接后，菜单栏程序只在 Device Hub 位于前台且 Neo98 桌面可用时订阅 [AppKit 的只读鼠标事件](https://developer.apple.com/documentation/appkit/nsevent/addglobalmonitorforevents%28matching%3Ahandler%3A%29)。事件掩码只包含无按键移动、滚轮及右键按下、拖动和松开。它核对 Device Hub 进程、窗口和 iPad 区域，Flutter 再检查当前控件和 Windows 画面范围。切出时取消转发。不会锁定指针、修改输入、监听键盘、截屏或复制桌面。
- **首次连接或更改 Device Hub 缩放后**，把鼠标移到 Win98 桌面靠边的空白处，正常左击一次即可校准。请保持 iPad 画面居中、侧栏收起。手动平移后先将画面恢复居中。窗口可在 Mac 上移动，调整窗口大小后可再次左击校准。转发器只匹配一个可见的设备窗口。
- 第十代 iPad 竖屏为 820 × 1180 点，横屏为 1180 × 820 点。[两个已知窗口尺寸](sim-window/Canvas.h)有初始估计值。其他窗口尺寸等待有效校准。模拟器将最近的鼠标悬停位置与 Windows 画面内的单指主键触点比对，只将缩放比例传回 Mac。靠近中心、已过期及方向不符的样本会被丢弃。旋转会重算显示范围，若 Device Hub 同时改变缩放，需再点一下。切换 Windows 分辨率不需要校准。
- 滚轮先更新 Windows 指针落点，再按每格 120 单位发送。连续的空闲移动只取最新坐标，按键和滚轮保留顺序。若 iPad 已连接原生鼠标，自动停用转发以免重复输入。
- 连接只使用 16 KiB 本机共享内存。匹配的模拟器接入后，立即取消共享名称。没有网络端口，普通启动和真机不使用这条路径。

先按下文构建并安装模拟器 Debug 版。只保留目标 iPad 的 Device Hub 窗口。从仓库根目录运行下列命令，目标模拟器的 Neo98 会重启并使用已安装的系统。

```sh
ios/sim-window/build.sh
RELAY=build/ios/Neo98Mouse.app
SIMCTL_CHILD_NEO98_SIM_RIGHT="$(cat "$RELAY/Contents/Resources/Session.txt")" \
  xcrun simctl launch --terminate-running-process "$UDID" org.neo98.Neo98Mobile --test-start --test-50
open "$RELAY"
```

请保留 `--terminate-running-process`。从 iPad 主屏直接打开的 Neo98 没有转发参数，复用这个进程会导致左击可用、移动和右击均无响应。连接后在 Win98 靠边处左击，再移到另一个图标上右击，确认指针跟随并弹出相应菜单。只验证左击无法确认转发器已经连接。

同一会话中可以重新打开 `Neo98Mouse.app`。每次重新构建菜单栏程序会生成新的连接名，需要用新名称启动模拟器中的 Neo98。若转发器等待 60 秒仍未连上会退出。

### 选择分辨率

首次使用 iPad 默认选择 50%。以 2360 × 1640 面板为例，横屏全屏且键盘收起时是 1180 × 820，普通横屏扣除工具栏、快捷栏和安全区后动态计算高度。竖屏普通模式是 820 × 615。竖屏宽度取面板短边的一半，按整数 4∶3 取整，画面在工具栏下方铺满可用宽度。Windows 收到分辨率变化通知并重绘。独占全屏的游戏保留自己的模式，退出后再应用最新方向的桌面尺寸。

在系统库标题右侧选择显示方式。默认的「像素清晰」用最近邻缩放，适合桌面和点阵文字。「视频直显」将同一份画面交给系统视频层，边缘可能更柔和。返回系统库暂停后也可以切换，再点「返回桌面」继续原来的会话。选择会保存到本机。两种方式都保留 Metal，切换不会更改 Windows 分辨率。

桌面分辨率决定 Neo98 显示区的比例。DOS 或游戏在动画、菜单和实际游玩之间切分辨率时，画面会在同一显示区内等比缩放，比例不符处留黑边，工具栏、键盘和触控板保持原位。竖屏带键盘时画面靠上。触摸和未锁定的鼠标按实际画面换算坐标。

已经选择的固定分辨率会保留。800 × 600、1024 × 768、80%（1888 × 1312）和原生分辨率只随旋转调整布局。

### 系统测试

给简体中文系统[添加自检程序](DEVICE.md)后，打开桌面“系统测试”文件夹或工具栏“打开程序 → 系统测试”。在 DOS 检查结果上按任意键结束脚本，再点窗口右上角的关闭按钮。报告在 `C:\N98TEST` 下。

| 项目 | 结果 |
| --- | --- |
| 系统检查 | `CHECK.TXT` 记录系统版本和关键 DirectX 文件 |
| 内存检查 | `MEMORY.TXT` 记录 DOS 内存信息 |
| 游戏检查 | `GAMES.TXT` 检查扫雷、纸牌、空当接龙、红心大战的程序文件 |
| x86 检查 | `CPU.TXT` 记录整数、内存读写、寻址和浮点计算的结果及耗时 |
| Direct3D 演示 | 画面上显示当前模式和帧率，按 Esc 退出 |

已安装 3DMark2000 时，可以从“打开程序”或桌面“系统测试”文件夹单独启动。

旧版 Direct3D 7 组件可能拒绝超过 2048 像素宽的模式。此时可以先选不超过该限制的等比尺寸。针对 3DMark2000 的单独兼容测试见[测试记录](TEST-RESULTS.md)，应用不会替换用户系统的 DirectX 文件。

## 构建

源码保存在 [lilmik/neo98 的 ipad 分支](https://github.com/lilmik/neo98/tree/ipad)。独立检出可运行 `git clone --branch ipad --single-branch https://github.com/lilmik/neo98.git neo98-ipad`。仓库包含 Flutter 界面、Xcode 项目、运行层、测试脚本和项目图标。开发签名由本机 Xcode 提供。请另行备份系统包和使用后的应用数据。

已在 Apple Silicon Mac 上使用 Xcode 27.3、Flutter 3.35.7、Dart 3.9.2、Python 3 和 Ninja 构建。Xcode 项目默认应用目标为 arm64 的 iOS 和 iPadOS 16.0 及以上版本，公开版选用[最低系统为 15.0 的兼容构建](#ipad-air-兼容构建)。XCUITest 目标最低为 17.0。首次构建需预取 Flutter 引擎、Dart 包以及 [dependencies.py](dependencies.py) 与 [unicorn/dependencies.json](../unicorn/dependencies.json) 指定的源码。首次完成后 Xcode 会复用缓存。版本名和构建号取自 [Config.xcconfig](Config.xcconfig)。

在仓库根目录运行下列命令。Xcode 找不到 Flutter 时，请在构建设置中将 `FLUTTER_ROOT` 指向 Flutter SDK 根目录。

```sh
flutter precache --ios
(cd mobile && flutter pub get && flutter analyze && flutter test)
xcrun simctl list devices available
```

在 Xcode 打开 `ios/Neo98.xcodeproj`，选 Neo98 方案和 iPad 模拟器运行。也可在命令行指定**已启动的 iPad 模拟器**的 UDID。

```sh
UDID='<已启动的 iPad UDID>'
xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Debug \
  -destination "platform=iOS Simulator,id=$UDID" -derivedDataPath build/ios/DerivedData build
APP=build/ios/DerivedData/Build/Products/Debug-iphonesimulator/Neo98.app
xcrun simctl install "$UDID" "$APP"
xcrun simctl launch "$UDID" org.neo98.Neo98Mobile
```

若没有看到界面，在 Device Hub 左栏选择与 UDID 对应的 iPad。模拟器使用 arm64 模拟器版 Flutter 引擎。以下命令另行编译未签名的设备版，安装到实体设备需要通过 Xcode 配置开发团队和签名。

```sh
xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Release \
  -destination 'generic/platform=iOS' -derivedDataPath build/ios/DeviceBuild \
  CODE_SIGNING_ALLOWED=NO build
```

## 运行层

Windows 应用通过 Neo98 的 Win32、USER、GDI、文件系统和注册表接口运行。移动端启动时无需运行 Windows 安装器，也无需启动整台 QEMU PC。Windows 程序中的 x86 指令仍需执行。此版本使用静态链接的 Unicorn 配合 TCG 解释器处理 x86 代码，MS-DOS 使用关闭动态重编译的 DOSBox Pure。没有启用桌面版的 FEX 动态翻译。Flutter 在设备 Release 包使用 AOT，模拟器的 Flutter 调试引擎与 Windows 指令执行层彼此独立。

[移动端共用运行层](../mobile/README.md) 使用 C++17 和 C ABI。[Session.swift](Neo98/Session.swift) 创建独立的系统线程，调用 [Session.cpp](../mobile/core/Session.cpp) 调度 Windows、处理输入、暂停和帧节奏。Swift 负责把纹理交给 Flutter，在主线程通知界面，并适配 UIKit、GameController 和系统文件服务。音频通过 AudioQueue 输出，应用使用环境音频类别，不录音。

Windows 程序通过 Winsock 和 WSOCK2.VXD 使用与 Mac 版共用的 [POSIX 网络后端](../tools/host_net.h)。域名解析和出站连接使用宿主网络，监听默认限于回环地址。访问局域网服务时，iPadOS 可能要求授权。RetroZilla 的内置首页可以离线显示，检查联网时应输入一个可访问的 HTTP 地址。旧浏览器能否打开 HTTPS 网站还取决于它自身的协议和证书支持。

[移动端构建脚本](dependencies.py)复用[桌面端的 Unicorn 补丁](../tools/build_unicorn_host.py)，包括映射缓存、代码页和写脏跟踪、块预算、退出检查、寄存器访问、临时寄存器、异常处理和暂停计时。TCI 执行数据字节码，跳过原生 JIT 的可执行内存写保护补丁。内存操作后的退出检查用专门的字节码执行。遇到内存钩子、权限变化、跨页或需要退出时保留原有检查与异常恢复。

Xcode 的 iPhone、iPad、模拟器和 iPadOS 15 兼容构建默认使用 **REUSE**，链接 `tci-lab/libNeo98-reuse.a`。A14 同路径四组实测中，REUSE 的 RetroZilla 首页耗时降低 7.94%，离线页耗时降低 4.59%，因此选作移动应用默认。它保留 TCI 的访存、异常和指令预算语义，并在 TUNED 的预编译 ARM64 分派、寄存器常驻、静态融合、批量复制和填充、间接跳转、页映射复用及常用访存预解码基础上，保留 COMPACT 的紧凑布局，把每块重复的预算检查慢路径集中到解释器中。运行时不生成可执行代码。可在 Xcode 指定 `NEO98_TCI_VARIANT=TUNED` 显式选择 TUNED，或指定 `NEO98_TCI_VARIANT=DEFAULT` 显式选择原版 TCI。

### iPad Air 兼容构建

Xcode 设置 `NEO98_IOS15=YES` 会把应用与运行核心的部署目标一起降至 15.0。对应的 C/C++ 对象存放在 `build/ios/iphoneos-15/` 或 `build/ios/iphonesimulator-15/`，与默认构建分开。保留 Flutter、Metal、音频和输入接口。系统版本与解释器可以分别选择。

| `NEO98_TCI_VARIANT` | 运行核心 |
| --- | --- |
| `DEFAULT` | 原版 Unicorn TCI，保留这个选项名以兼容旧构建命令 |
| `COMBINED` | 静态融合和直接线程化 |
| `ASM` | 在 COMBINED 上增加 ARM64 汇编分派和部分宿主读写 |
| `REGS` | 在 COMBINED 上增加寄存器常驻与操作数特化 |
| `ASM_REGS` | 同时试用上述两项优化 |
| `REP` | 在 ASM_REGS 上加速连续的 x86 复制和填充 |
| `INDIRECT` | 在 ASM_REGS 上加速返回、间接调用与跳转 |
| `PATHS` | 在 ASM_REGS 上同时启用 REP 和 INDIRECT |
| `RAM` | 在 PATHS 上复用权限变更时的页映射并预解码常用访存 |
| `FUSION` | 在 PATHS 上加入按桌面执行频率选择的融合操作 |
| `TUNED` | 在 PATHS 上同时启用 RAM 和 FUSION，可用 `NEO98_TCI_VARIANT=TUNED` 显式选择 |
| `COMPACT` | 实验版，在 TUNED 上减少解释器翻译块的对齐填充 |
| `REUSE` | 当前默认，链接 `tci-lab/libNeo98-reuse.a`，沿用 COMPACT 的紧凑布局，统一处理翻译块的预算慢路径 |

在仓库根目录运行以下命令可以构建与公开版部署目标相同的无签名设备包，并打包为未签名的 IPA。若要直接从 Xcode 构建签名后的应用并安装，按[真机说明](DEVICE.md)选择设备和签名团队，并移除 `CODE_SIGNING_ALLOWED=NO`。安装前先核对系统版本。

```sh
xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Release \
  -destination 'generic/platform=iOS' -derivedDataPath build/ios/Air15Build \
  NEO98_IOS15=YES CODE_SIGNING_ALLOWED=NO build
python3 mobile/tools/package_unsigned_ipa.py \
  build/ios/Air15Build/Build/Products/Release-iphoneos/Neo98.app \
  --out build/ios/Neo98-0.1.4-unsigned.ipa
```

[初代 Air 的型号](https://support.apple.com/zh-cn/108043)为 A1474、A1475 和 A1476。[Apple 的系统发布记录](https://support.apple.com/zh-cn/100100)中，初代 Air 属于 iOS 12 系列，Air 2 属于 iPadOS 15 系列。初代无法使用此构建。现有 Flutter 引擎最低要求 iOS 13，Xcode 27.3 提供的 iPhoneOS SDK 最低部署目标是 15.0。iOS 12 还需要处理单窗口生命周期、旧输入接口、异步任务、文件系统以及 Metal 的差异。

### TCI 快速验证

在 Apple 芯片 Mac 的仓库根目录运行。首次会构建移动核心和测试程序，后续由 Ninja 增量编译。日常检查只需要第一条命令，不需要 Windows、游戏、模拟器或真机。

```sh
python3 ios/benchmark_tci.py --quick
python3 ios/benchmark_tci.py --rounds 12 --scale 3 --verify --profile
python3 ios/benchmark_tci.py --drive /path/to/system/C
```

- `--quick` 对四个版本分别运行九项 CPU 回归和十三个短程序，含减法借位和只读导入表写入测试。校验失败会返回非零状态。单轮计时受调频影响，只用于发现明显异常。
- 第二条命令用于决定是否保留优化。四轮为一组轮换运行次序，比较同轮相同工作量的线程 CPU 时间。计数器在单独的程序中运行，固定使用一倍工作量。详见[实验方法](PERFORMANCE.md#tci-执行实验)和[测量记录](TEST-RESULTS.md#tci-对照结果)。
- `--drive` 额外在每个版本的临时系统副本中执行下节的桌面与附件流程，需要可用的 Metal 设备。加 `--profile` 可单独统计桌面字节码。两者都不会更改原 C 盘。

输出在 `build/ios/tci-lab/`。快速检查写入 `smoke.json`，正式对照写入 `results.json`，包含每轮 CPU 时间、墙钟时间、校验值和汇总。计数文件为 `profile.json` 和 `fusion-profile.json`。可选的系统测试写入 `system.json` 和 `system-profile.json`。再次执行同种测试会更新相应文件。

在需要交叉编译时运行 `python3 ios/build_core.py iphoneos --tci-lab` 或 `python3 ios/build_core.py iphonesimulator --tci-lab`。实验库单独放在 `build/ios/<SDK>/tci-lab/`，文件名为 `libNeo98-super.a`、`libNeo98-tcti.a` 和 `libNeo98-combined.a`。原版 TCI 对照库仍叫 `libNeo98Core.a`，Xcode 默认构建并链接 `tci-lab/libNeo98-reuse.a`。

### ARM64 寄存器与汇编对照

```sh
python3 ios/benchmark_tci.py --arm64 --quick
python3 ios/benchmark_tci.py --arm64 --verify --rounds 12 --scale 3
```

`--arm64` 使用 `combined` 为基线，比较 `asm`、`regs` 和 `asm-regs`。输出文件名增加 `arm64-` 前缀。可追加 `--drive` 验证桌面，原始字节码的 `--profile` 模式继续用上一节的命令。只交叉编译静态库时可用 `python3 ios/build_core.py iphoneos --tci-arm64`。

### 批量复制、填充与间接跳转对照

```sh
python3 ios/benchmark_tci.py --paths --quick --profile
python3 ios/benchmark_tci.py --paths --rounds 12 --scale 3 --verify
python3 ios/benchmark_tci.py --paths --quick --profile --drive /path/to/system/C
```

前两条不需要系统盘。基线为上轮的 `asm-regs`，比较单独启用的 `rep`、`indirect` 及同时启用的 `paths`。表格中的 `geomean` 仅统计原五项，`rep-mean` 和 `jump-mean` 分别统计四项字符串指令和两项跳转程序。完整数据位于 `build/ios/tci-lab/paths-results.json`，单轮检查另存为 `paths-smoke.json`。

`--profile` 额外运行独立计数版，将批量处理的字节数、省去的代码块入口次数、间接跳转查找及命中次数写入 `paths-profile.json`。第三条会在临时副本里运行桌面与附件流程，需要 Metal。该流程的时间及计数分别写入 `paths-system.json`、`paths-system-profile.json`。参见[实现与限制](PERFORMANCE.md#批量内存操作与间接跳转)及[测试记录](TEST-RESULTS.md#批量内存操作与间接跳转)。

单独编译 iPad 运行库可使用 `python3 ios/build_core.py iphoneos --tci-paths`，或将 `iphoneos` 换成 `iphonesimulator`。Xcode 中指定 `NEO98_TCI_VARIANT=PATHS` 可直接构建组合测试版。默认应用和原有各对照版本保持独立。

### TUNED 与 COMPACT 对照

```sh
python3 ios/benchmark_tci.py --compact --quick
python3 ios/benchmark_tci.py --compact --rounds 4 --verify
```

第一条检查两版的 CPU 结果。第二条交替执行 AB、BA，将报告写入 `build/ios/tci-lab/compact-results.json`。真机对照使用 Xcode 参数 `NEO98_TCI_VARIANT=TUNED` 和 `NEO98_TCI_VARIANT=COMPACT`。两版共用相同的访存、分支和融合指令实现，使用相同的翻译缓存容量。COMPACT 仅在固定版本的 Unicorn 解释器中把翻译块对齐限制在 16 字节以内。更新 Unicorn 时要重新检查 `qemu_icache_linesize` 的用途以及重复块回退的对齐要求。不要把这个设置用于生成本机指令的后端。

### PATHS 与 TUNED 实测

```sh
python3 ios/benchmark_tci.py --tuned --quick --profile
python3 ios/benchmark_tci.py --tuned --rounds 12 --scale 3 --verify
python3 ios/benchmark_tci.py --tuned --quick --profile --drive /path/to/system/C
python3 ios/benchmark_tci_desktop.py --drive /path/to/system/C --rounds 4 --all
```

第一条用于日常检查。第二条将四版交替测速的原始结果存为 `build/ios/tci-lab/tuned-results.json`。第三条额外启动 Win98，分别在独立的 PATHS 和 TUNED 计数版上记录实际执行的处理程序与访存情况。文件名为 `paths-hot-system.json` 和 `tuned-hot-system.json`，去掉 `-system` 为对应的短程序记录。短程序计数包含预热，系统计数覆盖完整的两次启动，均与正式计时分开。

最后一条只测 Win98，默认交替比较 PATHS 和 TUNED。加 `--all` 会把 RAM、FUSION 纳入四种轮换顺序。每个进程都使用新的临时系统副本，包含同级注册表日志。每轮启动两次，来回切换桌面方向并依次打开附件。报告写入打印出的新目录，或用 `--out` 指定尚不存在的目录。报告中 `time_saved_pct` 的正值表示耗时减少，短程序表里的正值表示吞吐提高。

跑完桌面对比后，可用以下命令分别对两个已构建的测试程序采样。每条命令只采样自己启动的测试进程，写入 `build/ios/tci-lab/sample-<版本>.json`。采样与计时应分开运行。参见[实现与限制](PERFORMANCE.md#桌面负载与访存)和[测量结果](TEST-RESULTS.md#paths-与-tuned)。

```sh
python3 ios/sample_tci_desktop.py --drive /path/to/system/C --variant paths
python3 ios/sample_tci_desktop.py --drive /path/to/system/C --variant tuned
```

交叉编译用 `python3 ios/build_core.py iphoneos --tci-tuned`，或将 `iphoneos` 换成 `iphonesimulator`。详见[实现与限制](PERFORMANCE.md#桌面负载与访存)和[测试记录](TEST-RESULTS.md#paths-与-tuned)。

### iPad 模拟器上的 RetroZilla 对照

使用一台已启动、已安装 Neo98 的 iPad 模拟器，其中只导入了一套带 RetroZilla 的 Win98。请保持竖屏，确保 `C:\N98CPU.HTM` 未被占用。应用更新会重启 Neo98。每次计时使用同一台模拟器中的临时磁盘副本，计时从复制完成后开始。仅模拟器的测试构建会写入本地网页，原系统与浏览器配置保持不变。

```sh
UDID='<已启动的 iPad UDID>'
build_browser_trial() {
  core=$1
  shift
  xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Debug \
    -destination 'generic/platform=iOS Simulator' -derivedDataPath "build/ios/${core}SimBuild" \
    NEO98_DEVICE_TESTS=YES "$@" CODE_SIGNING_ALLOWED=NO build
}
build_browser_trial Paths NEO98_TCI_VARIANT=PATHS &&
build_browser_trial Tuned &&
python3 ios/benchmark_tci_simulator.py --udid "$UDID" --rounds 4 --out build/ios/tci-lab/browser-run
```

构建后只需 `python3 ios/benchmark_tci_simulator.py --udid "$UDID" --rounds 1` 即可快速比较，输出写入自动创建的新目录。也可用 `--out` 指定尚不存在的目录。每轮在同一分辨率下各测一次，下一轮交换顺序。测试进程通过 `NEO98_NET_OFFLINE=1` 断开客体外网，避免首页后台联网影响计时。脚本检查二进制符号、运行编号、会话恢复提示、计算校验值、最后的滚动位置与截图。用 `python3 ios/benchmark_tci_simulator.py --analyze build/ios/tci-lab/browser-run` 可直接复算。测试结束后按[构建](#构建)一节覆盖安装普通版。详见[模拟器结果](TEST-RESULTS.md#模拟器上的-retrozilla)。

比较同一个 TUNED 核心优化前后的变化时，先把旧的模拟器测试版 `Neo98.app` 复制到独立目录，再构建新版。用 `--prior` 指定旧版，脚本会拒绝两个完全相同的二进制。两版都须带有同一套离线测试页和计时逻辑。详见[首开分析](TEST-RESULTS.md#retrozilla-首开分析)。

```sh
python3 ios/benchmark_tci_simulator.py --udid "$UDID" \
  --prior /path/to/previous/Neo98.app --rounds 4
```

### 系统级性能测试

可在 Apple 芯片 Mac 上分别测量移动版核心的运行耗时和字节码生成耗时。请使用已关机、已安装附件的 C 盘，指定尚不存在的输出目录。每次测试都复制 C 盘及同级注册表，依次启动两次 Windows。第一轮包含首次挂载，第二轮在本进程重新创建会话。每轮启动记事本两次，检查两次横竖屏往返，再启动计算器、画图和写字板。

```sh
python3 ios/benchmark_system.py --drive /path/to/system/C --out build/ios/results/system --repeat 3
python3 ios/benchmark_system.py --drive /path/to/system/C --out build/ios/results/system-trace --trace
```

`summary.json` 的 `desktop_ms` 统计从挂载开始到出现 Progman 和任务栏。`run-*.json` 分阶段保存前台窗口出现时间和 CPU 时间。固定等待窗口稳定的时间计入 `wall_ms`，未计入 `foreground_ms`。测试不经过 Flutter 显示层。

`--trace` 单独编译带统计的 macOS 库。它记录字节码生成用时、指令块入口检查次数，以及按当前进程已加载的 PE 映像和相对偏移估算的重复入口。无对应映像的块单列。相同入口可能遇到不同的指令字节、重定位、权限和处理器状态。统计只用于找热点，不能直接作为复用许可。普通构建中不包含这些探针。

### 图形性能测试

在 Apple Silicon Mac 上使用同一套移动版核心。纯 Metal 测试不需要 Windows。加入 `--drive` 后还需要 `i686-w64-mingw32-gcc`，脚本在 C 盘与注册表日志的临时副本中启动 32 位 DirectDraw 程序。输出目录须位于输入目录以外且尚未创建。

```sh
python3 ios/benchmark_graphics.py --out build/ios/results/metal-draws
python3 ios/benchmark_graphics.py --drive /path/to/system/C --out build/ios/results/graphics --repeat 3 --verify-locks
```

- 可选的 `--verify-locks` 在计时结束后另外构建带计数器的运行层。它用 [Direct3D 纹理用例](tests/test_texture_locks.c) 检查不访问、只读锁、可写锁和写入不同颜色四种情况下的贴图与上传次数。每项使用独立副本，C 盘根目录需留出 `N98LCK.EXE` 和 `N98LCK.OK` 这两个文件名。
- [Metal 小批量绘制](tests/benchmark_metal_draws.mm)每组绘制 1,024 个 8 × 8 的矩形，在一个通道内分别测试固定状态、逐次换纹理与管线、逐次换视口与颜色。预热 4 次，取之后 31 次的中位数。输出提交线程 CPU 耗时、提交经过时间和包含回读的总时间，单位为微秒。每次都检查完整图像。还会在 0、64、512、2,048 张纹理下单独计时 1,024 次无关的 CPU 写入通知。
- [DirectDraw](tests/benchmark_ddraw.c)在原系统内通过 `BltFast` 复制 32 × 32 和 255 × 191 的图像，对照普通复制和源色键复制。每组预热 3 次，统计 128 次调用的平均微秒数，含客体代码和驱动调用。Surface 创建、锁定、像素校验和屏幕呈现均在这段计时之外。
- 运行结果在 `summary.json`，带每次样本和中位数。计时请关闭 Metal API 验证并避开编译与并行的界面测试。诊断版采样和指标解释见[性能排查](PERFORMANCE.md)。单项数据不能直接换算成游戏 FPS。

### 平台输出

[AppleMedia.cpp](runtime/AppleMedia.cpp) 实现[移动端输出接口](../mobile/README.md#图形和音频后端)，将 Metal、CoreVideo 和 AudioQueue 接到共用运行层。GPU 绘制继续通过原有的 [Metal 后端](../tools/host_metal.mm)。[ScreenTexture.swift](Neo98/ScreenTexture.swift) 负责分配和发布纹理，调用共用的 `neo98_present`，由 C++ 决定是否需要回退。

[Audio.mm](runtime/Audio.mm) 保留 Ambient 音频类别，预分配 3 个 512 帧的缓冲区。[Audio.cpp](../mobile/core/Audio.cpp) 使用原有混音器，直接填充设备缓冲。遇到锁竞争时回调输出静音，暂停和恢复沿用已打开的设备。静音与音量键只影响 Win98 混音器。

### 显示和内存

[MetalDisplay.mm](runtime/MetalDisplay.mm) 为桌面、DOS、应用和游戏提供同一条显示路径。已经在 Metal 中的图像直接取自渲染纹理。软件绘制的图像通过共享的内存页读取，支持调色板和 8、16、24、32 位色。Metal 处理颜色转换、鼠标的 AND/XOR 掩码以及不透明输出，写入 Flutter 使用的 IOSurface。

- 由会话管理、地址和行距满足设备对齐要求的 32 位 DirectDraw 前后缓冲，可直接作为 Metal 渲染目标。临时内存和格式不兼容的表面继续使用独立纹理。
- 已提交的 GPU 画面完成后才通知 Flutter。读取 Windows 的可变内存时，工作线程会等待 GPU 读完再继续执行。[ScreenTexture.swift](Neo98/ScreenTexture.swift) 对同一尺寸的输出池限制为 3 张，Flutter 持有的画面不会被提前覆写。
- USER 自己管理的屏幕内存可复用同一份 Metal 缓冲映射。更换显示模式、更换显示后端或关闭 Windows 时，在释放像素前解除映射。临时画面和程序自行翻页的缓冲不会进入这个缓存。
- 自定义 gamma、鼠标轨迹等仍可由 USER 合成。无法安全共享内存或 Metal 不可用时保留 CPU 复制。程序主动锁定、读取显存时也仍需同步。
- 支持 BC 采样的 GPU 直接使用压缩纹理。其他设备尝试[用 Metal 解码 DXT1 至 DXT5](../tools/host_metal_dxt.h)，包括立方体贴图和多级纹理。解码后的 RGBA 纹理占用额外显存，着色器初始化失败时不会向程序声明支持。

在 Mac 上用 `sh ios/test-core.sh` 默认测试 REUSE，可设置 `NEO98_TCI_VARIANT=TUNED`、`NEO98_TCI_VARIANT=PATHS` 或 `NEO98_TCI_VARIANT=DEFAULT` 选择其他核心。该脚本回归测试共用 C++ 模块、Swift 鼠标适配、移动版 CPU 后端及画面转换。要独立验证共用模块，见 [CMake 测试](../mobile/README.md#单独构建运行层)。iPad 的触控、图形测试和测量限制见[测试记录](TEST-RESULTS.md)。

如果有包含计算器、记事本、画图、写字板和 MS-DOS 的已安装系统，还可以从仓库根目录运行跨程序的逐像素对照。把 `NEO98_TEST_DRIVE` 指向已退出的系统的 C 盘目录。脚本会复制该目录和同级的 `C.registry` 到临时目录，结束后清理测试副本。

```sh
NEO98_TEST_DRIVE="/path/to/system/C" sh ios/test-core.sh
```

设置 `NEO98_TEST_CYCLES=12` 可加测同一进程内的连续开关机，需要 `i686-w64-mingw32-gcc`。每轮使用独立 Windows 线程，交替调整横竖屏、打开附件或 DOS，在关机前后校验注册表和资源释放。

另加 `NEO98_TEST_DEMO_CYCLES=1` 可让每次开机运行 Direct3D 示例，检查旋转时独占画面的分辨率和退出后桌面的工作区。需要包含 `C:\N98TEST\DEMO3D.EXE` 的测试系统。

如果系统已添加“系统测试”工具，可在 Apple 芯片 Mac 上用相同的移动版解释器和 Direct3D 程序测量性能。每次运行创建独立的临时系统副本，保留计数器、末帧和汇总结果。第二次运行强制使用缺少原生 BC 采样时的 Metal 解码路径。两次均不经过 Flutter，也不代表真机帧率。

```sh
python3 ios/benchmark_demo.py --drive /path/to/system/C --out build/ios/results/demo-mac
python3 ios/benchmark_demo.py --drive /path/to/system/C --out build/ios/results/demo-mac-decode --decode-dxt
```
