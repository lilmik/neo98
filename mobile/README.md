# Neo98 移动界面

[下载平板版](https://github.com/lilmik/neo98/releases/tag/tablet-0.1.4) · [安装、校验与发布](RELEASE.md) · [开发交接](HANDOFF.md) · [近期验证](../PROGRESS.md)

这一目录包含 Flutter 界面与 [C++17 移动运行层](core)。界面、触控、虚拟键盘、键盘快捷键、分辨率和程序菜单在各平台共用。[iOS 和 iPadOS](../ios/README.md) 及 [Android ARM64 平板](android/README.md) 已接入原生运行层。Android 已在两种系统页大小的模拟器和一台 ARM64 平板上验证。鸿蒙待接入。

## 本地验证

在 `mobile` 目录运行下列命令。界面测试可以独立运行，无需 Windows 系统文件。

```sh
flutter pub get
flutter analyze
flutter test --reporter expanded
```

[main.dart](lib/main.dart) 负责启动和主题。[library.dart](lib/library.dart) 展示系统库和显示设置。[desktop.dart](lib/desktop.dart) 将平台纹理放入 Flutter 布局，处理鼠标、触摸与键盘输入。[双指滚轮](lib/touch_wheel.dart) 在画面和触控板共用。两指同向垂直滑动每 9 个逻辑像素发送三分之一格 Windows 滚轮增量，上滑为 −40，下滑为 +40。只响应整格的窗口由兼容层累积到 120 单位。捏合不会缩放或平移桌面。[runtime.dart](lib/runtime.dart) 定义运行状态、程序相对路径和平台接口。`mobile/ios/Flutter/AppFrameworkInfo.plist` 是 Flutter 构建输入，运行项目位于 [ios/Neo98.xcodeproj](../ios/Neo98.xcodeproj)。

## 单独构建运行层

在仓库根目录执行下列命令。需要 CMake、C++17、POSIX 文件接口、zlib 与 minizip。下面复用 iOS 构建已解包的 zlib 源码。若目标系统已安装 minizip 开发包，可省去 `-DNEO98_MINIZIP_SOURCE`。交叉编译可用 `add_subdirectory(mobile/core)` 引入静态库 `neo98_mobile_core`。

```sh
cmake -S mobile/core -B build/mobile-core \
  -DNEO98_MINIZIP_SOURCE="$PWD/build/ios/iphonesimulator/zlib-1.3.1/contrib/minizip"
cmake --build build/mobile-core --parallel
ctest --test-dir build/mobile-core --output-on-failure
```

13 组测试可以在没有 Flutter、Windows 文件、GPU 或扬声器的环境中运行。图形测试用内存中的目标验证异步和同步交付、复用、回退与重试。音频测试将 [Win98 混音器](../src/sound_mixer.cpp) 的实际输出与平台回调逐样本对照，用合成数据检查乐器选择、循环、变速、旧时序恢复及无音色库回退。输入测试检查方向键保持、取消及关闭窗口后的消息处理。测试不会访问麦克风或播放声音。

`neo98_mobile_video` 编译 Windows 显示适配代码并依赖 `neo98_mobile_core`。运行完整系统还要链接配套的 Windows 引擎、[Runtime.h](core/Runtime.h) 其余入口和目标平台的输出后端。

## 平台接口与调用顺序

以下头文件使用 C ABI。iOS 直接链接同一份源码，Swift 通过 [Bridge.h](../ios/Neo98/Bridge.h) 调用。iPad 通过 Flutter 通道的 `supportsDisplayChoice` 声明支持显示方式切换。`screenPlane` 为真时使用视频直显，为假时使用最近邻纹理。切换复用原有纹理 ID 和来宾会话。

| 模块 | 共用逻辑 | 平台负责 |
| --- | --- | --- |
| [Host](core/Host.h) | 挂载限制、启动与恢复、程序路径、输入参数、帧信息变更和启动代次 | 系统标识、Flutter 消息解码、前后台通知、偏好存储 |
| [Input](core/Input.h) | 按键归属、快捷键、失焦释放、锁定条件、相对移动和滚轮累积 | 提供 USB HID 码、修饰键、设备事件和系统实际授予的锁定状态 |
| [Session](core/Session.h) | 输入合并、同键分帧、文本排队、休眠唤醒、音量、刷盘、翻页和帧重试 | 提供单独的系统线程、平台纹理、主线程回调 |
| [Display](core/Display.h) | 屏幕、翻页缓冲、调色板、指针、呈现状态和 CPU 回退 | 渲染器、原生目标、GPU 同步、可写映射、Flutter 纹理池 |
| [Audio](core/Audio.h) | 混音回调、互斥和静音、启动与排空、DirectSound 缓冲周期 | 打开和暂停设备、分配缓冲、拉取 PCM、关闭设备 |
| [Package](core/Package.h) | ZIP 扫描、路径与清单检查、分块解压、摘要比对、时间权限、取消清理和系统列表排序 | 授权访问、私有目录、JSON 和 Unicode 编解码、增量 SHA-256 与取消通知 |

1. 在界面线程创建一个 `N98Host`。用 `n98_host_start` 区分启动和恢复，启动时注册本机确实存在的程序。每次开机使用新的 `N98Session`，保留本次启动的 `generation`，忽略其他代次的异步通知。
2. 在同一条 Windows 线程调用 `n98_session_start`、`n98_session_step` 和 `n98_session_idle`。其他线程只向队列提交输入、暂停或释放请求，不直接进入来宾。移动事件合并时保留初始按键位置，后台也保留最新桌面尺寸。
3. 每个 `present` 请求都要调用一次 `n98_session_frame_done`。异步纹理在界面收到通知后确认，未变的画面直接确认，临时无可用缓冲时请求重试。等待工作线程和异步提交结束后再销毁会话。
4. 导入在后台依次执行 `scan`、读取清单、`extract`、更新暂存目录内的注册表路径与机器元数据、`commit`。始终调用 `n98_package_close` 清理未提交数据。回调上下文需要存活到关闭完成。

## 图形和音频后端

每个平台提供一个 [`N98Media::PlatformOutputs()`](runtime/Outputs.h)，分别选择图形和音频设备。[Apple 实现](../ios/runtime/AppleMedia.cpp)、[Android 实现](android/native/AndroidMedia.cpp) 和[无图形框架的替代实现](runtime/tests/test_outputs.cpp) 使用同一个 Windows 运行层。Flutter 接收纹理 ID，Dart 消息通道不传图像或音频数据。

### 图形

1. [Video.cpp](runtime/Video.cpp) 将 `Install()` 返回的 [`Gpu::Backend`](../src/gpu_backend.h) 交给 Direct3D HAL 与 OpenGL，连续绘制沿用原来的命令批次。翻页、来宾空闲、显示周期到期或应用读取显存时才按需提交。没有渲染器时使用软件显示。
2. 在 Windows 线程调用 `neo98_enable_display()`，之后将平台持有的原生目标交给 `neo98_present()`。[`N98Display::Backend`](core/DisplayBackend.h) 实现呈现与同步。[Frame](core/DisplayFrame.h) 提供源地址、行距、色深、系统对话框、光标和纹理驻留信息。只有标有 `screen` 的映射可缓存到 `ReleaseScreen`。可变内存、调色板和指针图像在本次调用结束后即可被改写。
3. 对于 `resident` 帧，在渲染队列有序读取 GPU 图像，或显式同步后读取。纹理查找失败要返回 `Fallback`，由共用层锁定输出、同步源画面并写入不透明像素。`Mapping::order` 默认为 BGRA，Android 的 RGBA 窗口在写入时直接完成通道转换。抓帧接口仍输出 BGRA。CPU 路径必须遵守两端行距，允许同一缓冲原位处理。输出暂不可用时保留上一帧并重试。
4. 返回 `Submitted` 时保留原生目标，完成回调恰好调用一次，可能早于提交函数返回。其他状态均不调用回调。没有回调时必须同步完成。关闭时先解除 USER 屏幕映射，再关闭来宾句柄、解除渲染器、等待 GPU 完成并清除所有来宾引用。相同设备可保留已编译管线。

Android 和 Linux 共用 [Vulkan 渲染器](../tools/host_vulkan.cpp)，各自管理[安卓窗口](../tools/vulkan_android.h)和[桌面窗口](../tools/vulkan_present.h)。Android 通过同一个图形队列向 Flutter 的 SurfaceProducer 交付帧。[Android 图形说明](android/VULKAN.md)记录了直接呈现、软件回退和画面验证。新平台保留 `NEO98_MOBILE`，以启用移动版表面管理和纹理更新优化。

支持把显示命令接在同一批渲染命令后的后端，可实现 `CanAppendToFlip()`。仅在已翻页、目标仍在 GPU 且有待提交命令时延后刷新。窗口暂时失效时，下一轮调度会排空这批命令。其他后端沿用原有的提交时序。

### 音频

`N98AudioBackend` 在安装时声明回调周期和缓冲数。平台接收 `N98AudioStream` 后，从音频线程调用 `pull`，将 44,100 Hz 双声道交错的有符号 16 位 PCM 直接混入设备缓冲。每次可请求 1 到 `period` 帧，设备需要其他采样率时在平台侧转换。竞争时输出静音，不推进来宾播放位置。回调返回 false 时丢弃该缓冲。停止或打开失败时，`stop` 要等回调退出后再释放上下文。零初始化后端使用混音器的静音时钟。

## Flutter 通道

宿主实现 `org.neo98/mobile` 双向 MethodChannel，采用 Flutter 默认的 StandardMethodCodec。要替换传输方式，可以把新的 `RuntimePort` 注入 `RuntimeModel`。界面不读取宿主文件，不调用 UIKit。Windows 画面由宿主注册成 Flutter 纹理，通道只传控制信息与元数据。

| Flutter 调用 | 参数 | 宿主行为和返回值 |
| --- | --- | --- |
| `state` | 无 | 返回完整状态 |
| `import` | 无 | 选择系统 ZIP，后台恢复、校验，成功返回状态，取消返回 null |
| `cancelImport` | 无 | 取消正在恢复的任务，清理未完成的副本 |
| `remove` | 系统 ID | 只允许移除未运行的副本，返回状态 |
| `resolution` | `Resolution.key` | 保存下一次启动的桌面尺寸选项 |
| `cpuMode` | `auto` 或 `reuse` | 仅双引擎宿主支持。关闭 Windows 后切换并返回完整状态。宿主返回 `fallback` 表示设备只能用 REUSE。缺少该字段时隐藏选项 |
| `compatibility` | 0 至 7 的位掩码 | 在关机后保存。位 0 保持方向键按下，位 1 优先加载已有 GM.DLS，位 2 处理前台全屏窗口的 Alt+F4。默认三项均开 |
| `resize` | `[width, height]` | 在 Windows 线程调整活动桌面。独占模式下缓存最新尺寸，返回桌面后应用 |
| `start` | `id`、`width`、`height`、`programs` 和可选的 `program` | 启动系统或返回已有会话，返回状态。`programs` 将程序 ID 映射到 C 盘内的相对路径。宿主校验 `program` 指定的启动程序 |
| `pause` | bool | 暂停或恢复。宿主另行处理前后台切换 |
| `program` | 程序 ID | 按已验证的 ID 启动应用 |
| `pointer` | `[x, y, buttons]` | Windows 像素坐标和鼠标键掩码，左键为 1，右键为 2，释放为 0 |
| `trackpad` | `[dx, dy, buttons]` | 从 Windows 当前指针位置起算的相对位移。按键掩码同上，合并移动事件时累加位移，保留每次按下和释放 |
| `key` | `[vk, flags]` | 虚拟键按下并释放，Shift、Ctrl、Alt、Win 的掩码依次为 1、2、4、8。单独的左右 Win 使用 0x5B、0x5C。无修饰键的 0xAD、0xAE、0xAF 分别切换 Win98 主静音、减小音量、增大音量。宿主将 Ctrl+Alt+Del 和 Alt+Tab 交给 Win98 系统处理 |
| `arrow` | `[vk, down]` | 虚拟方向键 37 至 40 的按下与释放。与实体键独立计数，丢失焦点时释放 |
| `hardware` | `[usage, down]` | USB 键盘页的按键编号，1 按下，0 释放。捕获时改由原生窗口接收 |
| `scroll`、`touchScroll` | `[vertical, horizontal]` | 实体滚轮、双指滚动。原生鼠标锁定时仅过滤前者 |
| `capture`、`releaseInput` | 布尔值、无 | 前者请求或取消键鼠捕获，后者释放按下的键和鼠标按钮。指针锁定状态由宿主单独报告 |
| `text` | String | 按顺序传递已提交的文字。换行由 Dart 拆为 `key(13)` |

完整状态中，`machines` 是 `id, title, language, bytes` 记录列表，`panel` 是按长、短边排列的屏幕物理像素，`resolution` 是设置键。`active` 是当前挂载的系统 ID，空字符串表示尚未挂载。`programs` 只列出当前系统中存在的程序 ID。`texture` 是平台注册的整数纹理 ID，未注册时为 −1。`width` 和 `height` 是实际画面像素。`paused`、`ready`、`halfWidth` 为布尔值，`stopped` 是结束原因字符串，`window` 供测试探针使用。

宿主把鼠标点击模拟为触屏事件时，完整状态可设置 `touchAsMouse: true`。单点按下时保留收到的按键掩码，缺省为左键。快点和拖动沿用同一掩码，松开或取消时释放。普通触屏宿主默认保留手指长按右键。该设置与指针锁定能力相互独立，独立的鼠标事件始终使用当前按键掩码。

50% 档在 iPad 上根据方向调整桌面。横屏使用面板长、短边的一半，竖屏宽度取短边的一半并按 4∶3 取整。普通竖屏时“系统库”工具栏贴顶，Win98 桌面紧接在下方。收起键盘时桌面位置不变，全屏时隐藏这行工具栏。触摸坐标始终取自当前已发布的图像尺寸。竖屏全屏按窗口比例切换分辨率。横屏无论键盘是否展开，都按扣除安全区、工具栏、快捷栏和键盘后的实际区域调整 Win98 分辨率，优先保留所选宽度；不足 480 行时先减小键盘高度，仍不足时增加桌面宽度。收起键盘后按腾出的空间重新计算。独占游戏保留自身模式，基准测试维持启动尺寸。

[竖屏键盘与触控板](lib/portrait_controls.dart) 和触摸屏共用同一会话。系统库按机器的 `elementalArts` 字段提供可选的游戏入口。`startupProgram` 标识当前会话直接启动的程序。显示路径由宿主统一选择。

宿主异步发送以下事件。

- `progress` 传入 0 到 1 的导入进度。
- `simulatorRight` 只用于开启鼠标转发且设置了 `touchAsMouse` 的模拟器。参数 `[phase, x, y]` 的阶段 1 至 4 分别表示右键按下、拖动、松开和取消，5 表示无按键移动。坐标相对于整个 Flutter 视图归一化。滚轮使用 `[6, x, y, vertical, horizontal]`，每格 120，向上和向右为正。客户端仅处理命中当前 Windows 画面的事件。滚动前先更新指针位置，拖动期间忽略额外的悬停和滚轮事件。
- `volume` 与完整状态中的同名字段使用 `{level, muted}`，分别为 0 至 100 的主音量百分数和静音状态。数值来自 Win98 混音器。长按音量键的重复由 Flutter 处理，静音只触发一次。
- `openStartMenu` 表示宿主已接收开始菜单快捷键。仅当前台桌面可接受硬件输入、没有打开模态菜单时执行。
- `capture` 传入 `enabled` 和 `locked`，分别表示已捕获键盘和系统已锁定指针。完整状态中 `supportsPointerLock` 为 `false` 时只允许捕获键盘，Flutter 忽略过期的锁定通知并保留鼠标绝对坐标和滚轮事件。iPad 模拟器使用此模式。旧宿主未提供该字段时沿用原有行为。
- `frame` 传入 `width`、`height`、`halfWidth` 和可选 `window`。元数据变化时才需要发送。新帧通过平台纹理的可用通知交给 Flutter。
- `ready` 表示 Windows 外壳或指定启动程序已经可以接受输入。
- `stopped` 传入可向用户显示的结束原因。关机后注销原纹理并保留系统 ID。点“开机”会为同一套系统重新发送 `start`。
- `reboot` 表示 Windows 申请重新启动。宿主完成旧会话的清理和写回后再发送，Flutter 自动启动当前系统。旧会话的异步帧应被忽略。

## 移植时需要验证的部分

1. 为目标系统准备 Flutter 宿主、文件选择器、应用私有目录、显示尺寸和生命周期处理。导入时先在临时目录校验文件，最后原子迁移。原始 ZIP 保持不变。
2. 将共用运行层和 Windows 引擎交叉编译到目标架构。对接 [Runtime.h](core/Runtime.h)，按目标平台配置 x86 执行后端和系统线程。Apple 专用入口保留在 [Mobile.h](../ios/runtime/Mobile.h)。
3. 按[图形和音频后端](#图形和音频后端)接入原生设备。宿主保证在 Flutter 读取完上一帧之前不复写那块缓冲区。
4. 用真机验证触摸坐标与画面比例、虚拟键盘、硬件键盘、后台恢复和性能。鸿蒙还需先在所选 Flutter 引擎上核对双向通道与外接纹理能力。完成这些检查前，不能据界面测试判断目标系统已经可运行。
