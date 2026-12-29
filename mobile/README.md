# Neo98 移动界面

这一目录包含 Flutter 界面与 [C++17 移动运行层](core)。界面、触控、输入法提交、键盘快捷键、分辨率和程序菜单在各平台共用。当前能实际运行 Windows 程序的平台为 [iOS 和 iPadOS](../ios/README.md)。Android、鸿蒙尚未接入原生运行层。

## 本地验证

在 `mobile` 目录运行下列命令。界面测试可以独立运行，无需 Windows 系统文件。

```sh
flutter pub get
flutter analyze
flutter test --reporter expanded
```

[main.dart](lib/main.dart) 负责启动和主题。[library.dart](lib/library.dart) 展示系统库和显示设置。[desktop.dart](lib/desktop.dart) 将平台纹理放入 Flutter 布局，处理鼠标、触摸、缩放与文字输入。[runtime.dart](lib/runtime.dart) 定义运行状态、程序相对路径和平台接口。`mobile/ios/Flutter/AppFrameworkInfo.plist` 是 Flutter 构建输入，运行项目位于 [ios/Neo98.xcodeproj](../ios/Neo98.xcodeproj)。

## 单独构建运行层

在仓库根目录执行下列命令。需要 CMake、C++17、POSIX 文件接口、zlib 与 minizip。下面复用 iOS 构建已解包的 zlib 源码。若目标系统已安装 minizip 开发包，可省去 `-DNEO98_MINIZIP_SOURCE`。交叉编译可用 `add_subdirectory(mobile/core)` 引入静态库 `neo98_mobile_core`。

```sh
cmake -S mobile/core -B build/mobile-core \
  -DNEO98_MINIZIP_SOURCE="$PWD/build/ios/iphonesimulator/zlib-1.3.1/contrib/minizip"
cmake --build build/mobile-core --parallel
ctest --test-dir build/mobile-core --output-on-failure
```

这四组测试无需 Xcode、Flutter、Windows 文件或 GPU。测试用可控时钟、模拟的 Windows 后端和程序生成的小 ZIP 检验调用顺序、输入与文件行为。运行完整系统还需要实现 [Runtime.h](core/Runtime.h) 的底层入口和平台纹理、音频输出。

## 平台接口与调用顺序

以下头文件使用 C ABI。iOS 直接链接同一份源码，Swift 通过 [Bridge.h](../ios/Neo98/Bridge.h) 调用。当前 Flutter 通道和画面传递方式保持不变。

| 模块 | 共用逻辑 | 平台负责 |
| --- | --- | --- |
| [Host](core/Host.h) | 挂载限制、启动与恢复、程序路径、输入参数、帧信息变更和启动代次 | 系统标识、Flutter 消息解码、前后台通知、偏好存储 |
| [Input](core/Input.h) | 按键归属、快捷键、失焦释放、锁定条件、相对移动和滚轮累积 | 提供 USB HID 码、修饰键、设备事件和系统实际授予的锁定状态 |
| [Session](core/Session.h) | 输入合并、同键分帧、文本排队、休眠唤醒、音量、刷盘、翻页和帧重试 | 提供单独的系统线程、平台纹理、主线程回调 |
| [Package](core/Package.h) | ZIP 扫描、路径与清单检查、分块解压、摘要比对、时间权限、取消清理和系统列表排序 | 授权访问、私有目录、JSON 和 Unicode 编解码、增量 SHA-256 与取消通知 |

1. 在界面线程创建一个 `N98Host`。用 `n98_host_start` 区分启动和恢复，启动时注册本机确实存在的程序。每次开机使用新的 `N98Session`，保留本次启动的 `generation`，忽略其他代次的异步通知。
2. 在同一条 Windows 线程调用 `n98_session_start`、`n98_session_step` 和 `n98_session_idle`。其他线程只向队列提交输入、暂停或释放请求，不直接进入来宾。移动事件合并时保留初始按键位置，后台也保留最新桌面尺寸。
3. 每个 `present` 请求都要调用一次 `n98_session_frame_done`。异步纹理在界面收到通知后确认，未变的画面直接确认，临时无可用缓冲时请求重试。等待工作线程和异步提交结束后再销毁会话。
4. 导入在后台依次执行 `scan`、读取清单、`extract`、更新暂存目录内的注册表路径与机器元数据、`commit`。始终调用 `n98_package_close` 清理未提交数据。回调上下文需要存活到关闭完成。

## Flutter 通道

宿主实现 `org.neo98/mobile` 双向 MethodChannel，采用 Flutter 默认的 StandardMethodCodec。要替换传输方式，可以把新的 `RuntimePort` 注入 `RuntimeModel`。界面不读取宿主文件，不调用 UIKit。Windows 画面由宿主注册成 Flutter 纹理，通道只传控制信息与元数据。

| Flutter 调用 | 参数 | 宿主行为和返回值 |
| --- | --- | --- |
| `state` | 无 | 返回完整状态 |
| `import` | 无 | 选择系统 ZIP，后台恢复、校验，成功返回状态，取消返回 null |
| `cancelImport` | 无 | 取消正在恢复的任务，清理未完成的副本 |
| `remove` | 系统 ID | 只允许移除未运行的副本，返回状态 |
| `resolution` | `Resolution.key` | 保存下一次启动的桌面尺寸选项 |
| `resize` | `[width, height]` | 在 Windows 线程调整活动桌面。独占模式下缓存最新尺寸，返回桌面后应用 |
| `start` | `id`、`width`、`height`、`programs` 和可选的 `program` | 启动系统或返回已有会话，返回状态。`programs` 将程序 ID 映射到 C 盘内的相对路径。宿主校验 `program` 指定的启动程序 |
| `pause` | bool | 暂停或恢复。宿主另行处理前后台切换 |
| `program` | 程序 ID | 按已验证的 ID 启动应用 |
| `pointer` | `[x, y, buttons]` | Windows 像素坐标和鼠标键掩码，左键为 1，右键为 2，释放为 0 |
| `trackpad` | `[dx, dy, buttons]` | 从 Windows 当前指针位置起算的相对位移。按键掩码同上，合并移动事件时累加位移，保留每次按下和释放 |
| `key` | `[vk, flags]` | 虚拟键按下并释放，Shift、Ctrl、Alt、Win 的掩码依次为 1、2、4、8。单独的左右 Win 使用 0x5B、0x5C。无修饰键的 0xAD、0xAE、0xAF 分别切换 Win98 主静音、减小音量、增大音量。宿主将 Ctrl+Alt+Del 和 Alt+Tab 交给 Win98 系统处理 |
| `hardware` | `[usage, down]` | USB 键盘页的按键编号，1 按下，0 释放。捕获时改由原生窗口接收 |
| `scroll` | `[vertical, horizontal]` | 垂直和水平滚轮增量 |
| `capture`、`releaseInput` | 布尔值、无 | 前者请求或取消键鼠捕获，后者释放按下的键和鼠标按钮。指针锁定状态由宿主单独报告 |
| `text` | String | 按顺序传递已提交的文字。换行由 Dart 拆为 `key(13)` |

完整状态中，`machines` 是 `id, title, language, bytes` 记录列表，`panel` 是按长、短边排列的屏幕物理像素，`resolution` 是设置键。`active` 是当前挂载的系统 ID，空字符串表示尚未挂载。`programs` 只列出当前系统中存在的程序 ID。`texture` 是平台注册的整数纹理 ID，未注册时为 −1。`width` 和 `height` 是实际画面像素。`paused`、`ready`、`halfWidth` 为布尔值，`stopped` 是结束原因字符串，`window` 供测试探针使用。

宿主把鼠标点击模拟为触屏事件时，完整状态可设置 `touchAsMouse: true`。单点按下时保留收到的按键掩码，缺省为左键。快点和拖动沿用同一掩码，松开或取消时释放。普通触屏宿主默认保留手指长按右键。该设置与指针锁定能力相互独立，独立的鼠标事件始终使用当前按键掩码。

50% 档在 iPad 上根据方向调整桌面。横屏使用面板长、短边的一半，竖屏宽度取短边的一半并按 4∶3 取整。画面贴在状态栏下方，占满可用宽度。触摸坐标始终取自当前已发布的图像尺寸。固定档和基准测试维持启动尺寸。

[竖屏键盘与触控板](lib/portrait_controls.dart) 和触摸屏共用同一会话。系统库按机器的 `elementalArts` 字段提供可选的游戏入口。`startupProgram` 标识当前会话直接启动的程序。显示路径由宿主统一选择。

宿主异步发送以下事件。

- `progress` 传入 0 到 1 的导入进度。
- `simulatorRight` 只用于开启鼠标转发且设置了 `touchAsMouse` 的模拟器。参数 `[phase, x, y]` 的阶段 1 至 4 分别表示右键按下、拖动、松开和取消，5 表示无按键移动。坐标相对于整个 Flutter 视图归一化。滚轮使用 `[6, x, y, vertical, horizontal]`，每格 120，向上和向右为正。客户端仅处理命中当前 Windows 画面的事件。滚动前先更新指针位置，拖动期间忽略额外的悬停和滚轮事件。
- `volume` 与完整状态中的同名字段使用 `{level, muted}`，分别为 0 至 100 的主音量百分数和静音状态。数值来自 Win98 混音器。长按音量键的重复由 Flutter 处理，静音只触发一次。
- `openStartMenu` 表示宿主已接收开始菜单快捷键。仅当前台桌面可接受硬件输入、没有打开输入法或模态菜单时执行。
- `capture` 传入 `enabled` 和 `locked`，分别表示已捕获键盘和系统已锁定指针。完整状态中 `supportsPointerLock` 为 `false` 时只允许捕获键盘，Flutter 忽略过期的锁定通知并保留鼠标绝对坐标和滚轮事件。iPad 模拟器使用此模式。旧宿主未提供该字段时沿用原有行为。
- `frame` 传入 `width`、`height`、`halfWidth` 和可选 `window`。元数据变化时才需要发送。新帧通过平台纹理的可用通知交给 Flutter。
- `ready` 表示 Windows 外壳或指定启动程序已经可以接受输入。
- `stopped` 传入可向用户显示的结束原因。关机后注销原纹理并保留系统 ID。点“开机”会为同一套系统重新发送 `start`。
- `reboot` 表示 Windows 申请重新启动。宿主完成旧会话的清理和写回后再发送，Flutter 自动启动当前系统。旧会话的异步帧应被忽略。

## 移植时需要验证的部分

1. 为目标系统准备 Flutter 宿主、文件选择器、应用私有目录、显示尺寸和生命周期处理。导入时先在临时目录校验文件，最后原子迁移。原始 ZIP 保持不变。
2. 将共用运行层和 Windows 引擎交叉编译到目标架构。对接 [Runtime.h](core/Runtime.h)，按目标平台配置 x86 执行后端和系统线程。Apple 专用入口保留在 [Mobile.h](../ios/runtime/Mobile.h)。
3. 实现目标图形、纹理和音频输出。可评估复用仓库 Linux 端的 Vulkan 后端。iOS 的 Metal、CVPixelBuffer 和 AudioQueue 由 Apple 宿主提供。宿主保证在 Flutter 读取完上一帧之前不复写那块缓冲区。
4. 用真机验证触摸坐标与画面比例、软键盘和中文输入法、硬件键盘、后台恢复和性能。鸿蒙还需先在所选 Flutter 引擎上核对双向通道与外接纹理能力。完成这些检查前，不能据界面测试判断目标系统已经可运行。
