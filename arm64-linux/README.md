# Neo98 简体中文版 · Linux ARM64

首次使用请从[源码构建](#从源码重建)，再[新建一台机器](#新建一台机器)。需要自己持有的 Windows 98 SE 简体中文完整安装光盘和产品密钥。当前支持情况见[实测记录与限制](RESULTS.md)。

按本文示例安装并激活后，在应用菜单搜索 **Neo98**，打开 **Neo98（Windows 98 SE 简体中文 · DirectX 9.0c）**。也可以从任意目录使用下面的启动器。

```bash
"$HOME/.local/share/neo98/arm64/current/neo98-arm64"
```

## 先试这几项

| 想做的事 | 操作 |
| --- | --- |
| 试原版二维程序 | 开始 → 程序 → 附件 → 游戏，里面有扫雷、纸牌、空当接龙和红心大战。第一次进红心大战时输入玩家名即可离线玩。 |
| 试图形加速 | 开始 → 程序 → Neo98 图形演示。可选 DirectDraw 星空、Direct3D 7 场景、Direct3D 9 着色器、OpenGL 金字塔或 Glide 2 网格。按 Esc 退出。 |
| 试 4K | 正常退出同一台 Windows 机器后，右键 Linux 应用图标，选择 **DirectDraw 4K 演示** 或 **Direct3D 9 4K 演示**。若桌面不显示附加操作，可用下方命令。按 Esc 退出。 |
| 输入中文 | 打开记事本，切换 Linux 输入法，用拼音组词后上屏。记事本默认按简体中文代码页保存，超出 GBK 的字符可能无法保存。 |
| 试画图和 DOS | 开始 → 运行，分别输入 `mspaint` 和 `command`。在 DOS 中输入 `ver` 查看版本，用 `exit` 返回。 |
| 运行自己的程序 | 在文件管理器里选 **打开方式 → Neo98**，也可以在 Neo98 菜单选 **File → Open program…**，或使用 **Drives** 菜单挂载本地目录、ISO、CUE 等。建议只共享游戏所需目录，使用自己信任的软件。 |
| 隔离游戏进度 | 选 **File → Open as game machine…** 创建独立的游戏机。在该窗口用 **Machine → Save state** 存档，用 **File → Game machines…** 找到游戏。保留游戏自带的存档，跨版本恢复快照可能受限。 |

**Ctrl+Shift+M** 打开机器菜单。**Ctrl+Shift+S** 在整张桌面与独立窗口之间切换。**Ctrl+Shift+P** 暂停或继续。**F11** 切换全屏。游戏抓住光标时用 **Machine → Release mouse** 释放。旧程序建议先保持 60 Hz。本机预设关闭访客网络和麦克风。

### 从终端启动

先正常退出使用同一份 C 盘的 Neo98 窗口。设置启动器路径后，任选一条命令。要试仓库里的开发版本，在仓库根目录设置 `neo=./neo98-arm64`。

```bash
neo="$HOME/.local/share/neo98/arm64/current/neo98-arm64"
"$neo" --exe 'C:\WINDOWS\NOTEPAD.EXE'
"$neo" --exe 'C:\NEODEMO\DEMO3D.EXE' --desktop 1024x768 \
  --command 'DEMO3D.EXE 1024x768 32 detail=2' --refresh-rate 60
"$neo" --exe 'C:\NEODEMO\DEMO9.EXE'
"$neo" --exe 'C:\NEODEMO\SCALE32.EXE' --desktop 3840x2160 --refresh-rate 60
"$neo" --exe 'C:\NEODEMO\PANEL9.EXE' --desktop 3840x2160 --refresh-rate 60
"$neo" --drive-c "$HOME/.local/share/neo98/Machines/Windows98-CN" --offline --no-microphone
NEO98_CPU=unicorn "$neo"
```

默认使用 FEXCore 执行 32 位 x86 指令，16 位 Windows 代码按需交给 Unicorn，DOS 程序使用 DOSBox Pure。最后一条适合遇到特定程序兼容问题时对照测试。`NEO98_TRACE_CPU=1` 可以记录实际使用的引擎。图形输出使用 Vulkan，需要可用的 Vulkan 驱动和 X11 或 XWayland。

日常桌面默认 800×600。高分辨率示例从启动参数读取访客分辨率。`SCALE8`、`SCALE16`、`SCALE32` 用不同色深将 640×480 的动画放大，`PANEL9` 在目标分辨率下绘制 3D 着色器场景和动态背景。访客画面为 3840×2160 时，本机窗口会缩放至 3712×2088 以留出桌面空间。可按 F11 全屏。若特定软件的缩放画面异常，可以用 `NEO98_VULKAN_NO_BLIT=1 "$neo"` 做对照。

本机 Direct3D 7 的 `DEMO3D` 在 1920×1080 和 2048×1152 下运行正常。再提高宽度时，旧版 Direct3D 会在创建设备时返回 `0x88760082`。玩这类游戏建议先选 1920×1080，再用 F11 全屏。

在 Explorer 桌面中反复启动程序时，FEXCore 可以复用同一宿主线程已经翻译的代码。它只接受地址和字节内容完全相同、位于同一只读可执行页的代码块。会改写的页面、共享映射、调试单步和特殊回调区域均跳过。每个执行线程最多保存 32 MiB 的代码块数据和 32,768 个条目，退出进程后清空。独立程序和游戏机默认关闭这项优化。

`NEO98_FEX_REUSE=0 ./neo98-arm64` 可以关闭复用，便于排查某款程序的问题。`NEO98_FEX_REUSE=check NEO98_FEX_STATS=1 ./neo98-arm64` 会重新翻译每个命中项，比较宿主指令与入口位置，用于开发检查。复用数据只驻留在内存中。

### 手柄和移动存储

SDL 将游戏手柄提供给 WinMM 和 DirectInput。支持震动的设备可以使用 Neo98 的力反馈驱动。新版加入了硬件管理器、摄像头组件和手柄驱动，首次进入桌面时由 Neo98 写入该机器的 Windows 目录。

ARM64 版本默认让用户在硬件管理器中手动连接移动盘。只有在信任客机程序并希望自动连接移动盘时，才用 `NEO98_AUTO_MEDIA=1` 启动。选择目录作为 D 盘和挂载光盘镜像仍可从 **Drives** 菜单完成。

## 本机文件和备份

| 位置 | 用途 |
| --- | --- |
| `~/.local/share/neo98/Machines/Windows98-CN-DX9` | 默认 C 盘，含 DirectX 9.0c、光盘自带的 Windows 游戏、五个开始菜单演示和四个高分辨率示例 |
| `~/.local/share/neo98/Machines/Windows98-CN` | 保留的原版安装，可从应用图标的附加操作打开 |
| `~/.local/share/neo98/arm64/current` | 指向当前安装版本，含主程序、状态布局表、运行库和安装工具 |
| `~/.config/neo98/machine-path` | 默认机器的绝对路径 |
| `~/.config/neo98/settings.ini` | Linux 宿主设置 |
| `~/.local/share/applications/neo98-arm64.desktop` | 本机应用菜单入口 |
| `build/check/` | 测试结果、画面和离线报告 |

**备份时先退出对应的机器，将整个 C 盘目录和同级同名的 `.registry` 文件一起复制。** 保留点号开头的 `.neo98-index` 文件和同级的 `.linux-host.ini`。两套系统启动后各自保存文件和设置。操作系统、序列号、DirectX 安装包和游戏数据均不包含在源码补丁中。已安装的启动器可以脱离源码目录运行，仍依赖本机的桌面环境和显卡驱动。

## 为什么安装时写盘慢

光盘安装阶段由 QEMU 翻译旧式 PC 环境。首次安装在 DOS 光驱、缓存和虚拟 IDE 之间产生了大量 512 字节请求。复制阶段约 36 分钟，QEMU 记录的实际块设备写入耗时合计约 12 秒。运行阶段直接访问宿主目录，日常读写不再走这段安装流程。

本移植在安装简体中文版前先离线复制并逐字节核对本地光盘的安装文件。它也检查 PRECOPY 缓存，避免安装时遇到损坏的 CAB 后反复等待。`verify-staging.py` 用临时 FAT32 卷验证这一流程，还会注入 8 KiB 错误并检查修复结果。这个测试只计复制和校验阶段，整套 Windows 安装还需要额外时间。

## 从源码重建

基于 [Neo98 9d49fe5](https://github.com/horvath456/neo98/tree/9d49fe5) 和项目锁定的 FEXCore `e2f973fe`。当前验证环境为 Deepin 25、TaiShan-v110、4 KiB 内存页和 Radeon Pro WX 3100。构建按本机 CPU 选择指令集。其他发行版、CPU 或页大小需另行验证。

在 Deepin 25 ARM64 上需有系统 GCC 12 的 C++ 头文件、Python 3、CMake、Git、patch、make、apt 和 dpkg。构建脚本从系统软件源获取 `arm64-linux/packages` 指定的软件包并解包到 `build/local`，无需替换系统编译器或显卡驱动。首次构建还需要下载上游锁定的依赖。全量重建会重新生成 `build/fex-host/source`。请把修改保存在源码和补丁里。

```bash
bash arm64-linux/rebuild.sh
./neo98-arm64 --help
```

日常修改宿主或模拟器源码后可单独编译。修改 FEXCore 的补丁或适配层后应重跑全量构建。

```bash
source arm64-linux/env
python3 arm64-linux/make.py
ninja -f build/build.ninja -j8
bash arm64-linux/build-state.sh
bash arm64-linux/build-state.sh --install
```

`build/neo98-fast` 用于开发测试。`build/neo98-state` 和对应布局表通过状态字段、回调恢复点检查后，`--install` 才发布 `build/neo98-host`。已运行的进程保留启动时的版本，正常退出再打开即可切换。不要在运行期间删除 `build/.state-layouts`。

### 新建一台机器

先检查自己持有的简体中文 Windows 98 SE 光盘，再打开安装向导。请在本机向导里输入自己的产品密钥。避免把密钥写入命令行、脚本和日志。下文以 `Windows98-CN` 为安装目录名，实际路径可按安装向导的选择调整。

```bash
./neo98-arm64 --inspect-iso "/path/to/Windows98SE.iso"
./neo98-arm64 --setup-linux
```

若要升级一份新安装，先关闭源机器，准备 2006 年 10 月版 DirectX 9.0c 离线包。下列示例要求目标目录尚不存在。脚本按上游 `tools/dx9_tree.py` 校验安装包，复制 C 盘和注册表，在副本中运行原版安装器并处理重启。`--games` 调用光盘里的 SETUPX 安装自带游戏，`--demos` 添加自编译演示。

```bash
source arm64-linux/env
M="$HOME/.local/share/neo98/Machines"
bash arm64-linux/build-graphics.sh
python3 arm64-linux/install-dx9.py "$M/Windows98-CN" "$M/Windows98-CN-DX9" \
  --redist "/path/to/directx_oct2006_redist.exe" --games --demos
python3 arm64-linux/install-local.py --iso "/path/to/Windows98SE.iso"
python3 arm64-linux/activate.py "$M/Windows98-CN-DX9" --original "$M/Windows98-CN" --installed --panels
```

日常更新只需在构建后运行 `python3 arm64-linux/install-local.py`，正常退出后再打开应用。它保留旧版本，校验新文件，最后切换 `current`。可选的 `--iso` 只测试光盘读取。`activate.py` 负责默认机器、应用菜单和“打开方式”，`--panels` 会加入四个高分辨率程序和两个启动操作。如遇同名但内容不同的程序，脚本会停止，原文件保留。

## 验收

在已有 X11 或 XWayland 会话中运行。完整测试会编译 x86 小程序、创建临时 C 盘副本，使用隐藏的 GPU 窗口或 Xvfb、私有剪贴板和静音音频设备。拼音测试使用临时 D-Bus 会话中的 Fcitx5 和拼音模块。图形统计来自宿主提交，包含预热后的全部慢帧。显示器实际扫描、物理音箱和麦克风不在这项测量范围内。

```bash
source arm64-linux/env
C="$HOME/.local/share/neo98/Machines/Windows98-CN-DX9"
python3 arm64-linux/verify-desktop.py "$C" --demos
python3 arm64-linux/verify-documents.py "$C" --cpu fex unicorn
python3 arm64-linux/verify-dos.py "$C"
python3 arm64-linux/verify-rendering.py "$C"
python3 arm64-linux/verify-sdl.py "$C"
python3 arm64-linux/verify-graphics.py "$C" --seconds 16 --min-fps 58
python3 arm64-linux/verify-installed.py "$C" --runtime "$HOME/.local/share/neo98/arm64/current"
NEO98_SOAK_SECONDS=1200 bash arm64-linux/verify-all.sh "$C" "/path/to/Windows98SE.iso"
```

最后一条可省略 ISO 路径，这时跳过光盘暂存检查。测试仍需要已安装的简体中文版、DirectX 和演示程序。上游 [性能测试方法](https://github.com/horvath456/neo98/blob/9d49fe5/docs/PERFORMANCE.md) 的日常操作数据来自 Linux x86-64。本地测试沿用其操作顺序和计时规则，调整了中文标题与资源管理器的焦点。不同处理器、语言和图形后端会影响成绩，暂时没有同场景的 Apple Silicon 实机数据。

成功完成后用浏览器打开本地生成的 `build/check/Neo98-验收报告.html`。报告包含各场景的截图、逐秒的平均和最长提交间隔、程序启动、存读档及文件读写数据。`build/check/acceptance/` 中保留每个步骤的记录，`host.sha256` 用来核对本次运行的主程序和布局表。手动运行单项检查时可指定不同的 `--output`，避免覆盖完整验收的证据。

另外两项可以单独运行。视频测试需要 FFmpeg。硬件测试使用虚拟手柄和模拟的主机设备，检测到已连接的其他手柄时会退出。SDL 测试首次运行会下载并校验上游 SDL 1.2.15 开发包。

```bash
python3 arm64-linux/verify-media.py "$C"
python3 arm64-linux/verify-devices.py "$C"
```

若系统提供 PipeWire、WirePlumber（支持 `policy` 配置）、`pipewire-pulse` 和 PulseAudio 命令行工具，完整验收会增加一轮隔离的声音检查。该检查创建临时音频服务，只加载虚拟输出和策略模块。在 44.1 kHz 送出信号，从 48 kHz 的虚拟输出端采样，核对声道、距离衰减和流式播放。不会录制桌面音频或启用麦克风。可以单独执行 `bash arm64-linux/verify-pipewire.sh "$C" --only SOUND3D SOUND STREAM`。
