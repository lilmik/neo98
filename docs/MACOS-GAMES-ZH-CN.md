# Apple Silicon 上的游戏与跑分实测

## 1080p 与 1440p

[高清测试、帧时间与复测命令](METAL-PERFORMANCE.md)记录了本分支从 `586a51a` 到 `1cec1a6` 的变化。《魔法少年》1080p 第一章战斗中，每秒不同画面从 27.93 提升到 58.68。该测试保留 60 Hz 刷新时钟。高清版 3DMark2000 和 DEMO3D 使用解除限帧的自定义设置，分数只在相同分辨率和设置下比较。

脚本接受 `--resolution 1920x1080` 和 `--resolution 2560x1440`。它会检查真实渲染尺寸。1440p 要求客体的 Direct3D 7 运行库支持宽度大于 2048 的设备。这里的 1440p 测试使用独立兼容性副本，脚本不会更改 Windows 运行库。

## 早期的 1024 × 768 默认设置对照

在同一台 M2、相同代码页上，3DMark2000 1.1 默认测试得到 **原版 4310 分、适配版 4315 分**，相差 **0.12%**。使用原生简体中文代码页时为 **4316 分**，比原版高 6 分，约 **0.14%**。三个条件均完整跑到 Overall Score 窗口。默认设置下没有看到明显的总分差距。帧率上限仍在，单次测试无法区分微小的性能变化和测量波动。

| 运行条件 | 3DMark2000 | 备注 |
| --- | ---: | --- |
| 上游 0.2.39，西文代码页 | 4310 | 中文系统副本，ACP 1252 / OEMCP 437 |
| 适配版，西文代码页 | 4315 | 同代码页对照，相比原版 +5 分（+0.12%） |
| 适配版，简体中文 | 4316 | 原生 ACP 936 / OEMCP 936 |

使用 1024 × 768、16 位色、16 位 Z 缓冲、16 位纹理、三缓冲与硬件 T&L。未运行解锁帧率的 3DMark 测试。适配版的首轮和同代码页对照之间还调整了临近刷新时的客机执行时长，不能把两轮之间的变化单独归因于代码页。

两版使用相同西文代码页运行 DEMO3D 时，应用自报 FPS 的中位数均为 **60.0**。每场 16 秒，适配版记录到 839 个有效间隔，平均每秒提交 **60.004** 次，P95 为 **19.39 ms**，最长 **22.14 ms**，未出现超过 25 ms 的间隔。截图在计时结束后保存。Linux ARM64 的同场景短测为 60.00 FPS、P95 17.40 ms，平均速率接近，Mac 的间隔波动更大。

## 游戏兼容性

| 游戏 | 实测结果 |
| --- | --- |
| WinQuake | DIB 窗口模式跑完 969 帧，游戏自报 121.5 FPS。默认 MGL 路径未能正常启动 |
| GLQuake | 使用 Metal 上的 OpenGL 实现，跑完相同 969 帧，游戏自报 59.4 FPS。双缓冲交换跟随 60 Hz 刷新 |
| BillardGL 1.75 | 可瞄准、蓄力、击球并转动镜头 |
| OpenTTD 1.7.2 | 原设置下显示问号，指定宋体文件并缩小缓存后可以查看和滚动中文地图 |
| 中文光盘自带游戏 | 扫雷可开格，纸牌可翻牌，空当接龙可移牌，中文菜单可用 |

两款 Quake 使用不同的渲染与等待方式，不能直接用两者的计数比较显卡性能。游戏记录取自适配过程中的构建。交互通过只说明所列操作成功。

## 怎么读数据

所有测试使用同一台 M2 Mac、ARM64 主程序、FEXCore、Metal 和离线的简体中文 Windows 98 SE 副本。显示刷新率设为 60 Hz，禁用麦克风，音频输出到空设备。每场单独克隆 C 盘和注册表，保持原安装状态。下文用“原版”指从 [horvath456/neo98 0.2.39](https://github.com/horvath456/neo98/tree/9d49fe5) 构建的 Mac 主程序，用“适配版”指本分支。

- 上游的 [3DMark2000 回归测试](https://github.com/horvath456/neo98/blob/9d49fe5/tools/test_3dmark2000_host.py) 启动场景后按 Esc 返回，检查图像和正常退出，未报告完整总分。这里的分差来自同机重跑。不同的 3DMark 版本分别计分，不能跨版本比较数值。
- 原版在中文代码页上会在 NLS 初始化时退出。使用 `--western-control` 时，脚本只在临时副本中将 ACP 和 OEMCP 设为 1252 和 437，两版使用同样的 Windows 文件。客机 API 确认两版对照代码页一致，系统语言 ID 仍有差异，原版为 0x0409，适配版为 0x0804。独立的 CP936 测试保留了原盘语言配置。
- [上游默认帧率限制](https://github.com/horvath456/neo98/releases/tag/v0.2.7)会影响跑分。`--uncapped` 同时关闭客机帧等待与 SDL 垂直同步，适合比较吞吐。按帧推进的老游戏在这个模式下可能跑得太快。
- 游戏内 FPS 取自程序自身的计数。SDL FPS 等于提交间隔数除以实际时长。P95 表示 95% 的提交间隔不超过该值，计算采用线性插值并保留长帧。`--content` 额外比较相邻提交的客机像素，统计有变化的画面。这个选项会增加内存带宽开销。显示器真正扫描出的帧数没有测量。
- DEMO3D 使用与 [Linux ARM64 对照记录](../arm64-linux/results/88ace45/README.md) 相同的 1024 × 768、32 位色、`detail=2`、T&L HAL 和 18,288 个三角形，检查 DXT1、立方体贴图、凹凸贴图，剔除最初 2 秒。Linux 使用另一台机器、Vulkan 和不同的呈现路径，适合比较 60 Hz 的稳定性。

## 本地复测

从仓库根目录运行，先按[中文部署说明](MACOS-ARM64-ZH-CN.md)准备好主程序和中文 C 盘。脚本根据本地文件运行，不下载或分发 Windows、游戏、DirectX 或注册表。使用自己有权使用的文件。原始日志和截图应只留在本地。

### 准备图形测试副本

已装 DirectX 9.0c 的简体中文系统可以直接作为 `--drive`。也可以使用上游固定版本的 2006 年 10 月 DirectX 可再发行包。以下命令需要 `cabextract`，会用项目中的 `build/dx9-tree` 缓存目录创建副本。若切换源系统，使用新的测试目录，避免旧缓存混入。

```sh
export NEO98_WIN98_ROOT="$HOME/Neo98/C"
export NEO98_DX9_REDIST="/path/to/directx_oct2006_redist.exe"
python3 tools/dx9_tree.py
C="$PWD/build/dx9-tree/win98-c"
cp -n "$NEO98_WIN98_ROOT.registry" "$C.registry"
python3 tools/d3d_demo.py --build
python3 tools/benchmark_macos_games.py demo3d --drive "$C" --out build/test-demo
```

### 准备应用

`--games` 接受一个本地目录，每个应用单独放在下列子目录中。仅放入选定测试需要的程序。如果测试盘中已经按同一路径装好，省略 `--games`。测试脚本不执行安装程序。

| 用例 | 本地目录和主要文件 | 来源和设置 |
| --- | --- | --- |
| `demo3d` | `NEODEMO/DEMO3D.EXE`，可直接使用上一步的编译输出 | [仓库示例](../tools/d3d_demo.py) |
| `mark2000` | `MARK2000/3DMark2000.exe`，含原程序的 DLL、e2driver 和场景文件 | [UL 旧版基准](https://benchmarks.ul.com/legacy-benchmarks) 1.1，运行默认完整测试，客机路径为 `C:\Program Files\MadOnion.com\3DMark2000` |
| `winquake` | `QUAKE/WINQUAKE.EXE` 和 `QUAKE/ID1/PAK0.PAK` | [WinQuake 1.00 与 Quake 1.06 共享版](https://www.gamers.org/pub/idgames/idstuff/quake/)，使用上游推荐的 `-dibonly` |
| `glquake` | `GLQ/GLQUAKE.EXE` 和 `GLQ/ID1/PAK0.PAK` | [GLQuake](https://www.gamers.org/pub/idgames/idstuff/unsup/) 与相同的共享版数据 |
| `billardgl` | `POOL/BillardGL.exe`，含配套文件和 GLUT | [BillardGL 1.75](https://sourceforge.net/projects/billardgl/files/billardgl/BillardGL%201.75/)，选择语言、蓄力、开球和转动镜头 |
| `openttd` | `OTTD/openttd.exe`，含语言包与 `baseset` | [OpenTTD 1.7.2 Win9x](https://cdn.openttd.org/openttd-releases/1.7.2/) 与 [OpenGFX 0.5.5](https://cdn.openttd.org/opengfx-releases/0.5.5/)，种子 1827，滚动 128 × 128 地图 |

两个 Quake 客户端均用 640 × 480 的 `timedemo demo1`。以控制台报告完成 969 帧为准。相邻画面统计只抽取开头一段动画，不能用整场窗口停留时间推算游戏帧率。OpenTTD 启动时用独立的 `NEO98.CFG` 指定原盘宋体，设置 `sprite_cache_size_px = 32`，避免启动时申请超过客机堆上限的缓存。未修改游戏的常用配置。

### 运行同机对照

```sh
G="/path/to/local-games"
REF="/path/to/upstream/Neo98.app/Contents/MacOS/Neo98"
B=tools/benchmark_macos_games.py
python3 "$B" mark2000 --drive "$C" --games "$G" --compare "$REF" --western-control --out build/mark-default
python3 "$B" mark2000 --drive "$C" --games "$G" --out build/mark-zh
python3 "$B" demo3d --drive "$C" --compare "$REF" --western-control --out build/demo-pair
python3 "$B" winquake glquake --drive "$C" --games "$G" --content --out build/quake-zh
python3 "$B" billardgl openttd --drive "$C" --games "$G" --content --out build/games-zh
python3 tools/test_benchmark_macos_games.py
```

使用新的输出目录。默认使用可见窗口，在跑分中避免手动改变焦点或分辨率。`--rounds` 会在多轮对照中交替运行顺序。每场输出 `host.log`、`results.json` 和截图。原版没有逐次提交日志，脚本保留空值。跑分以程序结果窗口为准，进场和退出成功只能说明相应步骤通过。
