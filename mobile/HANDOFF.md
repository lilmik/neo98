# Neo98 平板版开发交接

交接版本 `tablet-0.1.4`（38），面向 Android ARM64 平板和 iPadOS。上一公开版为 `tablet-0.1.3`（16），本轮功能基线为 `03650d7`（37）。详细逐版证据见 [进度一览](../PROGRESS.md)。[下载与安装](RELEASE.md) · [GitHub Release](https://github.com/lilmik/neo98/releases/tag/tablet-0.1.4)

**测试前请保存工作。“关闭程序”位于前台时再次按 Ctrl+Alt+Del 会立即重启 Windows，未保存内容会丢失。**

## 已实现与阶段验收

| 项目 | 平台 | 状态及已复测证据 | 代码与复测入口 |
| --- | --- | --- | --- |
| 横竖屏适配、全屏浮栏、状态栏 | Android、iPad | 竖屏系统栏贴顶，普通模式工具栏在桌面上方。横屏快捷栏 44 逻辑像素，竖屏 62；全屏按可用区域调整分辨率，保持字体和图标大小。第 37 版模拟器验证 800 × 1280 → 800 × 900 → 800 × 1280 | [desktop.dart](lib/desktop.dart)、[main.dart](lib/main.dart)、[android_tablet_test.dart](test/android_tablet_test.dart) |
| 键盘与触控 | Android、iPad | 桌面按钮控制 Neo98 键盘和触控板，外接键盘保留，触屏捕获可释放。快捷栏默认展开。单指修饰键、Shift 一次性切换和长按锁定、DOS 按键的按下松开均实现 | [portrait_controls.dart](lib/portrait_controls.dart)、[desktop.dart](lib/desktop.dart)、[Input.cpp](core/Input.cpp)、[Session.cpp](core/Session.cpp)、[DOS 分帧](../tools/dos_key_batch.h)、[mobile_test.dart](test/mobile_test.dart) |
| 双指滚轮 | Android、iPad | 桌面和触控板双指同向滑动每 9 逻辑像素发送 ±40，整格回退 120，反向清余量。捏合不缩放、不平移；第二指落下释放拖动，滚动不移动触控板指针 | [touch_wheel.dart](lib/touch_wheel.dart)、[desktop.dart](lib/desktop.dart)、[mobile_test.dart](test/mobile_test.dart) |
| 返回保护与会话重开 | Android | 运行、暂停和系统操作时拦截根页面返回，正常关机及弹窗返回保留。旧会话关闭时新界面每 50 ms 重试状态，最多 40 次 | [main.dart](lib/main.dart)、[runtime.dart](lib/runtime.dart)、[mobile_test.dart](test/mobile_test.dart) |
| 任务管理与切换 | 共享 Windows 核心（Android、iPad、Mac） | 优先系统对话框输入、按窗口结束共享进程内的单个文件夹、保留根进程保护；按窗口类型分组任务，正常窗口关闭请求后约 10 秒复查无响应，列表约 20 秒后标记；Alt+Tab 切换，任务列表前台再次 Ctrl+Alt+Del 重启来宾。原版 Win98 对照、Android 模拟器组合回归、Mac 测试副本 18 个窗口快照和 5 个超时快照均已覆盖 | [x86_user_session.cpp](../src/x86_user_session.cpp)、[win98_task_switch.h](../src/win98_task_switch.h)、[test_task_switch.cpp](../tools/test_task_switch.cpp)、[test_close_program_folder.py](../tools/test_close_program_folder.py)、[task_timeout_fixture.c](../tools/task_timeout_fixture.c) |
| 图形与引擎 | Android、iPad | 保留 Android FEX 自动与 REUSE 兼容、Vulkan；iPad REUSE、Metal 和像素清晰/视频直显选择。两种 Android 页大小及两套驱动曾通过验证，历史性能见相关记录 | [Android 验证](android/VALIDATION.md)、[Vulkan 验证](android/VULKAN.md)、[iOS 验证](../ios/A14-VALIDATION.md) |
| Mac 桌面 | Mac | Retina 放大最近邻，非整数缩放体验仍待用户观察。静态桌面复用为独立可选优化，尚未达到性能稳定性目标 | [neo98_host.cpp](../tools/neo98_host.cpp)、[test_mac_desktop_present.py](../tools/test_mac_desktop_present.py)、[CPU-Z 对照](../docs/CPUZ-BENCH-ZH-CN.md) |
| 第 38 版输入回归 | 两端 | 锁定鼠标后，双指滚轮走 touchScroll，原生鼠标滚轮仍去重。Flutter 96 项、静态分析、核心 CTest 14 项、Android 键盘 9 个场景通过 | [runtime.dart](lib/runtime.dart)、[Host.cpp](core/Host.cpp)、[核心用例](core/tests/test_host.cpp) |
| 第 38 版发布包 | 两端 | 正式签名 APK 通过 16 KiB 对齐、FEX、Vulkan 检查，未签名 IPA 最低 iPadOS 15。两个包通过内容检查。iPad 模拟器 Debug 使用独立测试副本进入 Windows 桌面 | [发布说明](RELEASE.md) |

实机证据截至 Android 第 37 版原位更新并确认前台。iPad 模拟器启动只验证到桌面、工具栏和键盘显示。第 38 版未在两端真机安装。

## 复测安排与未完成事项

| 优先级 | 平台 | 状态与工作 | 验收条件 / 复测入口 |
| --- | --- | --- | --- |
| P0 | Android | 第 38 版真机覆盖升级待验 | 在同签名第 37 版上覆盖，核对系统库和存档。锁定外接鼠标时分别测试实体滚轮和双指滚动，确认不漏发、不重复 |
| P0 | iPad | 第 38 版升级和基本实机验收，待接入设备 | 使用原应用身份覆盖，原系统库和存档保留，正常进入 Windows，验证竖屏全屏打开及关闭键盘、横屏、显示模式和触屏控制。见 [设备说明](../ios/DEVICE.md)、[界面测试](../ios/Neo98UITests/Neo98UITests.swift) |
| P1 | Android、iPad | 用户交互体验待验证 | 普通/全屏横竖旋转、键盘展开收起及比例恢复、触点定位、实体开孔/安全区、全屏游戏等比、双指滚动反向和鼠标拖动。Android 特别检查侧滑返回与快速重开。运行 Flutter 全套和 [Android 平板用例](test/android_tablet_test.dart) |
| P1 | Android、iPad | 实体键鼠与游戏键盘待验证 | 双方同时按住同键、释放最后一方、焦点切换和取消、DOS 菜单 Ctrl/Enter/Esc/方向键表现、Alt+F4 关闭请求及原确认对话框。虚拟 Caps 指示尚未与外接键盘同步。Android 系统保留的实体 Win、Alt+Tab 可能由系统截获，屏幕快捷栏可用。见 [输入核心](core/Input.cpp)、[Android 键盘测试](android/tests/run_captured_keyboard.sh)、[iOS 键盘](../ios/runtime/HardwareKeyboard.h) |
| P1 | 共享核心 | 多个程序同时卡死、不同语言系统及全屏独占游戏中的任务管理未复核 | 在独立系统副本重复菜单捕获、Alt+F4、Ctrl+Alt+Del、取消/确认、关闭单个文件夹及 Alt+Tab；对比原版 Win98 行为。再次 Ctrl+Alt+Del 会立即重启，使用临时测试盘避免丢失工作 |
| P2 | Android、iPad | DirectX 与 MIDI 兼容待扩大覆盖 | 验证间歇性 DirectX 提示、游戏连续退出/重开、音色主观效果、旧快照恢复。应用升级不会补装来宾 DirectX 注册；在独立副本核对 DxDiag，避免覆盖存档。[历史记录](../PROGRESS.md) |
| P2 | iPad | Air 2 待真机验证 | iOS 15 兼容构建已通过，安装、开关机、输入、旋转及内存表现尚未检验。见 [设备说明](../ios/DEVICE.md) |
| P2 | Android | Mali 及更多设备驱动和音频待验证 | 同一场景逐像素检查纹理、裁剪、深度；记录帧间隔、读回、扬声器与蓝牙音频；先保证正确再测性能。见 [Vulkan 记录](android/VULKAN.md) |
| P2 | Android、iPad | 首屏两档等待、Android 16 KiB FEX 开机开销未定位 | 对照完整应用流程，拆分首帧等待、翻译、混合权限页、窗口锁定；旋转后首次实体 Esc 偶发遗漏需对照输入来源和焦点。见 [Android 性能记录](android/VALIDATION.md)、[iOS 性能记录](../ios/PERFORMANCE.md) |
| 暂停 | Android、iPad、Mac | CPU-Z 性能专项，等待用户明确恢复 | A14、OPPO、M2 各五轮已有结果；OPPO 第四轮异常未捕获线程数据。Mac 静态桌面复用 CPU/FPU 中位数 +0.22%/+4.40%，CV 6.27%/5.24%，默认保持原路径。[五轮对照](../docs/CPUZ-BENCH-ZH-CN.md) |
| 暂停 | Android、iPad、iPhone XR | 连续真机性能、耗电专项及 XR 测试，等待用户恢复 | XR 保留历史测试版 2206；A14 独立电池供电后同亮度、同负载长测。充电和 CPU 占用不能换算整机功耗。[能耗方法](../ios/ENERGY.md) |
| 暂停 | 移动端 | 游戏安装和输入法专项 | 依用户安排恢复。第 26 版起桌面键盘按钮只开关 Neo98 键盘和触控板，系统输入法中文路径已不再从该按钮访问 |

## 开发与回归命令

在 `mobile` 目录执行 UI 测试，无需 Windows 系统文件。

```sh
flutter pub get
flutter analyze --no-pub
flutter test --no-pub --reporter expanded
```

仓库根目录执行核心测试（如未安装 minizip，按 [构建说明](README.md#单独构建运行层) 指定已准备依赖的源码目录）。

```sh
cmake -S mobile/core -B build/mobile-core
cmake --build build/mobile-core --parallel
ctest --test-dir build/mobile-core --output-on-failure
bash mobile/android/tests/run_captured_keyboard.sh
c++ -std=c++17 tools/test_task_switch.cpp -o /tmp/n98-switch
/tmp/n98-switch
```

Mac 任务窗口回归使用 `python3 tools/test_close_program_folder.py <测试程序> <空闲系统目录>`，超时用例另加 `--timeout-fixture <EXE>`，用 i686 MinGW 将 [C 测试程序](../tools/task_timeout_fixture.c) 编译为 Win98 子系统 4.0、无 CRT、入口 `_mainCRTStartup`。测试前保持副本桌面空闲，末行有后台任务；可在测试应用副本隔离自动挂载助手以避免安装光盘抢前台。保留原系统，避免在用户正在使用的设备上运行自动化交互或重启测试。发布构建详细命令见 [RELEASE.md](RELEASE.md)。

## 团队工作流

1. 按 [AGENTS.md](../AGENTS.md) 由主代理确定需求、范围、基线和可复测验收标准，准备任务卡（目标、可改文件与接口、验收条件、测试方法、交付结果）。
2. 独立任务默认分派轻量模型，每次从空白上下文开始，仅提供所需接口、文件、数据和测试条件；不同实现者负责独立文件，避免覆盖。
3. 实现者报告改动、命令、可复核结果和未验证项。主代理审查差异、集成、独立复测，未通过退修。性能优化只有对照验证收益且功能和画面正确才默认启用。
4. 开始、阶段验收、暂停及交接时更新 [PROGRESS.md](../PROGRESS.md)，记录实际状态、证据、待验证事项和解除阻塞的条件。阶段性保存代码和说明。
5. 正式发布从对应已提交标签导出源码，使用常规 Release 构建，校验摘要、签名、原生依赖、架构和最低系统版本；系统包、游戏、存档、开发签名、设备标识留在本机。Android 升级坚持同签名覆盖，iPad 保留开发团队及应用身份，不通过卸载解决签名冲突。
