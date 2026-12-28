# Apple Silicon 上的简体中文 Windows 98 SE

在 [lilmik/neo98 的 macos-arm64-zh-cn 分支](https://github.com/lilmik/neo98/tree/macos-arm64-zh-cn) 维护。这个版本使用 macOS 原生窗口和 Metal，沿用 fork 的简体中文系统支持。Windows 系统、宋体和产品密钥由用户提供。

## 构建和安装

先安装 Xcode 命令行工具和 Homebrew。在源码目录执行以下命令，首次构建需要联网下载依赖。工具包包含 QEMU、Tesseract 的中英文模型和安装所需的命令行工具。

```sh
brew install llvm lld cmake ninja pkg-config sdl2 freetype python glib pixman tesseract
python3 tools/setup_toolkit.py
python3 tools/setup_toolkit.py --check
python3 neo98.py app
open build/Neo98.app
```

在安装助手中选取简体中文 Windows 98 SE 完整版镜像并输入产品密钥。镜像只读，安装过程使用临时虚拟硬盘。首次重启后检查驱动安装包，发现同名但内容有差异的临时 CAB 时从原盘重新复制，再次核对。首次启动向导中可能出现密钥的画面会隐藏。

安装完成后，默认的 C 盘为 `~/Neo98/C`，旁边的 `C.registry` 保存注册表更改。备份前请退出应用，连同整个 `~/Neo98` 文件夹一起备份。重新启动应用时选择已有系统即可，无须重复安装。构建新版本不会更新已有系统中的 Windows 文件。

## 怎样判断安装还在继续

“虚拟盘占用”反映稀疏磁盘实际分配的空间。“本次启动已写入”取自 QEMU 的 IDE 硬盘统计，含同一批文件的重复写入，每次虚拟机重启后重新计数。探测硬件和配置注册表期间，两个数字都可能暂时不变。日志还会显示安装阶段和已用时间。

首次安装通过 QEMU TCG 运行单处理器 x86 客机。在 M2 上的一次对照中，从启动到第一次重启，直接读光驱约需 16 分 15 秒，预存安装文件后用时 12 分 10 秒。主机负载和安装介质都会影响结果。可用环境变量 `NEO98_STAGE_SETUP=0` 临时关闭预存，再对比全新安装。

## 启动速度、刷新率和中文

首次进入桌面时，Windows 仍可能运行部分初始化程序。普通启动由 [FEX](https://github.com/FEX-Emu/FEX) 翻译 32 位 x86 程序，Unicorn 处理部分 16 位代码。图形走 Metal。默认使用 60 Hz。打开“显示”→“刷新率”可跟随显示器，若游戏动画或计时变快可切回 60 Hz。

Mac 菜单依据系统首选语言切换。中文客机使用代码页 936 和安装目录中的宋体。测试覆盖记事本中文文本提交、GBK 文件内容、中文文件名、重新打开和在隔离的 Mac 剪贴板中读取 Unicode 文本。

## 本机验证

[游戏与跑分实测](MACOS-GAMES-ZH-CN.md)记录了原版与适配版的同机对照、Direct3D 帧时间，以及在隔离副本中运行 2D 和 3D 游戏的步骤。

先构建程序并安装系统，再运行以下检查。测试需要可用的磁盘空间，执行时会在 `build/` 下创建临时副本。若手动改过 C 盘路径，用实际路径替换命令中的默认值。关闭正在写入该目录的应用可获得一致的副本。

```sh
brew install mingw-w64
python3 tools/verify_macos_chinese.py --drive "$HOME/Neo98/C"
python3 tools/verify_macos_chinese.py --drive "$HOME/Neo98/C" --only graphics --show
```

使用 `--only native` 可单独检查代码页、字体、文件名和注册表。另有 `io`、`desktop`、`textures` 和 `graphics` 四组检查。文件读写测试包含系统缓存。图形测试记录 SDL 窗口提交时间、客机翻页计数与画面内容，不测显示面板的物理刷新次数。

以下结果来自一台 M2 Mac，使用相同的简体中文系统副本、FEX 和 60 Hz 的窗口设置。每场 9 秒，去掉最初 2 秒和最后 1 秒。两次构建的差别包括客机完成翻页后的立即呈现、保留短暂延迟前的下一帧时间，以及 OpenGL 双缓冲交换使用客机刷新时钟。

| Metal 前台窗口 | 调整前提交次数/秒 | 调整后提交次数/秒 | 调整后帧间隔 P95 |
| --- | ---: | ---: | ---: |
| DirectDraw 8 位 | 56.4 | 59.9 | 18.0 ms |
| DirectDraw 16 位 | 56.8 | 60.2 | 17.7 ms |
| DirectDraw 32 位 | 58.8 | 59.9 | 18.4 ms |
| OpenGL 四色贴图 | 28.0 | 60.0 | 17.2 ms |
| Glide 移动色块 | 57.2 | 60.0 | 19.0 ms |

P95 表示 95% 的相邻提交间隔不超过该值。四色贴图重复绘制同一个画面，另用旋转金字塔检查 OpenGL 动画。实际程序的运行速度还取决于其工作量。原盘自带的 Direct3D 通过了 Texture 与 Texture2 的 48 项检查和执行缓冲区像素校验。
