# Android 平板 Vulkan 图形验证

2026-12-30 · [构建和安装](README.md) · [第 2 版 CPU 基线](VALIDATION.md) · [跨平台进度](../../PROGRESS.md)

## 第 3 版 · 4 KiB 平板第二轮

每项四对，各列按同一场景中两条路径各自的中位数计算。帧率越高越好，耗时越低越好。CPU 降幅为两列中位数之比，用未四舍五入的值计算。最后一列是每一对中直显的每帧 CPU 时间较短的次数。

| Win98 场景 | 对照 → Vulkan 直显 | 交付帧/秒 | 进程 CPU ms/帧 | CPU 降幅 | P95 间隔 ms | CPU 更少 |
|---|---|---:|---:|---:|---:|---:|
| 多层透明，5,912 个三角形 | Windows RGB → HAL | 14.62 → 59.28 | 70.50 → 9.19 | 87.0% | 76.25 → 18.14 | 4/4 |
| 轻量网格，1,496 个三角形 | Windows RGB → HAL | 59.14 → 58.95 | 16.31 → 8.96 | 45.1% | 21.22 → 20.62 | 4/4 |
| 8 位 DirectDraw 调色板 | CPU 显示 → Vulkan | 60.00 → 59.54 | 8.17 → 6.26 | 23.4% | 17.51 → 21.21 | 4/4 |
| 16 位 RGB555 | HAL 回读 → 直显 | 58.98 → 59.92 | 8.31 → 4.51 | 45.7% | 18.91 → 17.38 | 3/4 |
| DEMO3D，32 位 | HAL 回读 → 直显 | 59.38 → 59.71 | 8.62 → 6.51 | 24.5% | 19.00 → 17.81 | 3/4 |

多层透明场景是 3 层混合覆盖底图的压力测试，四对均提速。交付量约为软件路径的 4.05 倍，不能把这个倍率套到一般游戏上。RGB555 和 DEMO3D 已接近默认 60 帧/秒。16 位对照有 2,819 次颜色回读，直显 2,877 帧没有回读，每帧提交 4.28 → 0.38 ms。

[DEMO3D](../../tools/d3d_demo.c) 沿用 iPad 的 `1024x768 32 detail=2` 参数。对照组读回 2,851 帧，直显组的 2,868 帧全部直接读取 GPU 图像。每帧提交 2.77 → 0.45 ms。直显组在计时窗口内共处理 2,872 个来宾帧，每个来宾帧有 5 批模型顶点、1 批屏幕顶点直接交给 GPU，18 次绘制合为 7 次。纹理缓存命中共 132,112 次，计时段内没有新上传纹理或新建渲染管线。另用固定场景对照 5 秒，排除文字统计后的 1,783,808 个像素全部相同。

### 每对交付帧率

各列均按对照 → 直显排列，实际运行时交替更换顺序。网格的四对中三对提速，两列独立中位数却略降。接近帧率上限时不能仅靠这种微小差异判断流畅度。8 位调色板这批的 CPU 时间下降，但 P95 帧间隔增加了 3.70 ms。

| 场景 | 第 1 对 | 第 2 对 | 第 3 对 | 第 4 对 |
|---|---:|---:|---:|---:|
| 多层透明 | 14.53 → 58.67 | 14.70 → 59.98 | 14.67 → 59.88 | 14.58 → 57.44 |
| 轻量网格 | 59.29 → 59.81 | 59.05 → 59.74 | 59.24 → 58.15 | 47.18 → 55.18 |
| 8 位调色板 | 60.00 → 59.39 | 60.00 → 59.70 | 60.00 → 59.91 | 57.96 → 58.59 |
| 16 位 RGB555 | 56.75 → 59.94 | 59.82 → 59.90 | 58.15 → 60.00 | 60.00 → 59.74 |
| DEMO3D | 59.15 → 59.57 | 58.92 → 59.92 | 59.74 → 59.63 | 59.61 → 59.79 |

四组网格和多层透明的静态区域各比较 1,943,552 个像素。Windows RGB 软件光栅化与 Vulkan 的每通道最大偏差分别为 1 和 4（0 至 255），平均绝对偏差为 0.335 和 1.888。8 位、16 位各四对均逐像素相同。8 位动态标记和变色带另由设备端测试验证调色板、指针与边界，不把变化区域计入静态比较。

浏览器四对使用同一离线页，静态区域 1,737,000 个像素逐一相同。开机、RetroZilla 首页、离线页的中位耗时分别为 1,642 → 1,531 ms、3,037 → 3,117 ms、1,306 → 1,454 ms。先按每轮相加再取中位数为 6,002 → 6,095 ms，三对缩短、一对延长。进程 CPU 时间 8,663 → 8,327 ms。浏览器启动没有稳定加速。

## 测量范围

Android 15 ARM64 Pixel Tablet 模拟器，2560 × 1600、320 dpi、横屏。使用 [Android 模拟器的宿主 GPU 模式](https://developer.android.com/studio/run/emulator-acceleration)，启动参数为 `-gpu host -no-window -no-audio`。Vulkan 枚举到 Apple M2，驱动为 KosmicKrisp。Neo98 走 Android 的 Vulkan 和原生窗口接口。模拟器转发、主机调度和图形驱动均会影响结果。不能据此估计 Adreno 或 Mali 的性能、功耗及持续负载下的温度。

- 各对使用同一份测试 APK，Flutter 为调试构建，原生 C++ 和 FEX 为优化构建。测试开关只存在于专用包。保持默认帧率控制，成对交换先后顺序。每轮重启进程，使用同一系统的临时 C 盘及注册表副本。
- **软件基线**在同一构建中关闭 Neo98 的 Vulkan 渲染器，保留第 2 版 `5fc8270` 的软件显示路径。D3D7 由 Windows 的 RGB 设备绘制，另一侧为 HAL 设备。两个设备的应用代码、画面、显示模式和翻页链请求相同。CPU 引擎、输入、系统包、显示尺寸和本次的内存映射修复都固定。此组衡量图形路径的差异。
- **回读基线**两侧均用 Vulkan 处理 3D。对照组同步 GPU，读回画面后由 CPU 输出。直显组在原队列采样驻留纹理。DEMO3D 要求 3D HAL，这个对照不能解释成 Windows 软件 3D 与硬件 3D 的差距。
- **帧率**按成功交付到 Android 窗口的帧数除以测量时长计算。Win98 的翻页计数另列，交付不等于面板实际显示。识别首帧、窗口标题和分辨率后预热 3 秒，正式图形样本每轮 12 秒，截图在计时之后。每帧 CPU 时间涵盖应用进程内各线程。提交耗时包含等待窗口和队列的时间，不能当作 GPU 执行耗时。P95 为交付间隔的第 95 百分位。
- 浏览器用 1280 × 800 桌面，沿用 iPad 的离线页。只计 Win98 到可见桌面、RetroZilla 到首页和离线页面完成三段，剔除固定等待。要求计算校验值为 58887、滚动位置为 768。
- 每个场景的 `summary.json` 给出两侧各自的中位数。另一个字段 `paired_change_percent` 先计算每一对的相对变化再取中位数，两者含义不同。两种原生页大小使用不同系统镜像，只在各自内部比较。

## 优化过程

### 为什么只接通 Vulkan 还不够

最初把 Vulkan 接入多层透明测试时，Windows 的 D3D7 运行库把应用的 5 次绘制拆成了 392 次小绘制。单独测 8 秒，关闭小批合并和顶点前缀复用时每秒交付 10.55 帧，只复用前缀为 11.69 帧，只合并为 55.12 帧，两者都开为 57.98 帧，重复一次为 59.28 帧。这些是定位问题的单轮数据。合并后每帧实际送给 Vulkan 的绘制回到 5 次，省去 387 次。前缀复用每帧少读取 2,653,560 字节。两种 Vulkan 配置的 1,943,552 个静态区域像素全部相同。

首版还发生过 3D 应用在首帧前退出的问题。64 MiB DirectDraw 堆在 FEX 中需要两个地址视图，逐页建立共享映射曾让进程的映射条目从约 4,600 个增至约 66,000 个。改为同一分配内连续的空闲页一起映射，保留局部重映射和逐页权限。独立测试同时检查映射数量、读写一致性、相邻独立分配和释放。

### 8 位调色板与第二个上传缓冲

为追查帧间隔波动，测试包把一次提交分成等待前次提交、上传、获取窗口图像、编码和排队呈现五段。两轮里超过 20 ms 的帧，等待前次提交平均占 5.38 和 8.62 ms，上传仅为 0.08 和 0.15 ms。这里测的是 CPU 在各调用上的停留时间。

只让来自系统内存的帧尝试交替上传，独立的命令缓冲、提交栅栏、指针和调色板随第二份像素缓冲一起使用。第一批四对每帧 CPU 时间 14.02 → 13.52 ms，P95 为 23.92 → 22.25 ms，但其中一轮交付率降到每秒 36.7 帧。第二批加入了上传容量和宿主一分钟负载的记录，保留所有样本。

| 第二批 6 对，每轮 12 秒 | 单缓冲 | 双缓冲 |
|---|---:|---:|
| 交付帧/秒 | 59.46 | 59.08 |
| CPU ms/帧 | 10.29 | 13.55 |
| 提交 ms/帧 | 2.56 | 5.69 |
| 其中等前次提交 ms/帧 | 1.37 | 4.35 |
| P95 间隔 ms | 21.34 | 23.85 |
| 间隔超过 20 ms 的比例 | 6.35% | 13.32% |
| 第二块像素缓冲保留容量 | 0 | 4,096,000 字节 |

六对中双缓冲的每帧 CPU 时间全部上升。它在 1280 × 800 的 32 位桌面就分配了 3.91 MiB，切到 1024 × 768 的 8 位场景后仍保留该容量，不包括少量元数据和驱动分配。**日常版默认使用一块上传缓冲**。此试验和交换链的图像数是两件事，驻留纹理的直接呈现不经过这条上传路径。

这版原型另与 CPU 显示比较四对，调色板帧率 59.29 → 58.86，CPU 14.82 → 14.86 ms/帧，P95 为 20.23 → 25.60 ms。RetroZilla 三段合计 5.132 → 4.776 秒。两项均通过静态区域像素校验。上述波动涵盖宿主负载变化，只用同一批的两侧比较。

### 省略重复绑定

沿用 Metal 的状态复用原则，每个渲染通道的第一次绘制完整绑定。每次切换通道、重新上传纹理或由独立的贴图复制操作改写状态后，重新建立缓存。此后逐项比较管线、描述符集合、顶点与索引缓冲、视口、裁剪、深度偏移和模板引用。命令计数只统计 3D 绘制绑定。

- 原生回归用四种组合交叉检查绘制合并与状态复用。255 次原始绘制，未合并时实际绑定 1,786 → 307 次，合并后 119 → 65 次，四组图像完全一致。另测清屏、强制提交及新通道首批状态。
- Win98 固定 DEMO3D 单对每侧 5 秒，交付率 59.70 → 59.76 帧/秒，平均每个来宾帧从完整绑定 55 次降到 31.21 次，省去 43.2%。1,783,808 个比较像素一致。多层透明单对每侧 8 秒，两边都复用绑定，同时开启小批合并和顶点前缀复用后 28.10 → 60.01 帧/秒，1,943,552 个比较像素一致。两组单对数据用于确认改动生效。

### 设备能力与回归

4 KiB 平板通过 7 组原生检查。强制停用硬件裁剪后重跑 Vulkan 综合检查，另强制启用 llvmpipe 的三角形裁剪修复。六个用户裁剪平面组成的透视六边形按 128 × 128 全图检查保留和丢弃的像素。四个场景交叉使用 CPU 转换、GPU 顶点、硬件裁剪和片元裁剪，最大通道差值为 0。25 个内置 SPIR-V 模块通过 Vulkan 1.0 校验，兼容变体均不声明 ClipDistance 能力。Linux 桌面 12 个固定着色器重新生成的 SPIR-V 与改动前逐字节一致。

REUSE 与 FEX 使用同一套图形后端。4 KiB 平板各执行一轮开机和浏览器离线页，分别交付 265 帧和 163 帧，均由 Vulkan 处理内存画面，CPU 显示回退和颜色回读均为 0。两侧校验值、滚动位置及网页区域 1,737,000 个像素均相同。

### 第一轮 4 KiB 平板对照

以下 40 次启动在补齐 16 位直接呈现和渲染目标采样优化之前完成。每项四对，同一项两侧各取中位数，保留在这里便于观察不同时间段的波动。

| 场景 | 对照方式 | 交付帧/秒 | 进程 CPU ms/帧 | P95 间隔 ms |
|---|---|---:|---:|---:|
| 多层透明 | 软件 → Vulkan | 11.86 → 55.50 | 87.93 → 20.18 | 100.53 → 36.22 |
| 轻量网格 | 软件 → Vulkan | 58.75 → 59.29 | 15.99 → 4.65 | 18.81 → 17.68 |
| 8 位调色板 | CPU 显示 → Vulkan | 54.82 → 58.74 | 23.00 → 11.07 | 27.75 → 23.89 |
| DEMO3D | Vulkan 回读 → 直显 | 51.81 → 52.02 | 21.52 → 19.93 | 42.41 → 41.53 |

DEMO3D 的 2,461 帧对照全部有颜色回读，直显的 2,525 帧没有颜色回读，每帧提交中位数从 8.23 降到 1.50 ms。帧率两对提高、两对降低。RetroZilla 三段合计 4.553 → 4.089 秒，其中离线页 1.080 → 1.174 秒。各轮网页静态区域 1,737,000 像素及调色板静态区域 1,943,552 像素完全一致。

## 与 Metal 实现的对应关系

| 项目 | Android 路径与保护措施 |
|---|---|
| 共用接口 | [Video.cpp](../runtime/Video.cpp) 和 [AndroidMedia.cpp](native/AndroidMedia.cpp) 沿用 iPad 的会话、帧描述、扫描输出、指针和重试协议。苹果继续使用 Metal。FEX 自动和 REUSE 兼容共用图形后端 |
| 3D 绘制 | [Vulkan 渲染器](../../tools/host_vulkan.cpp) 复用已有的固定功能、着色器、Glide、深度与模板、裁剪、雾化和纹理逻辑。Android 编译固定着色器到 SPIR-V，用 NDK Shaderc 处理运行中遇到的着色器，设备能力不足时保留软件路径 |
| 设备能力 | 对支持硬件裁剪的设备沿用原始着色器。对缺少 [shaderClipDistance](https://docs.vulkan.org/refpages/latest/refpages/source/VkPhysicalDeviceFeatures.html) 的设备，六个裁剪距离经透视插值传给片元，丢弃任一距离为负的片元。兼容处理也覆盖运行时编译的着色器。优先使用 D32S8，其次 D24S8，两者均检查深度附件、上传和回读能力。按照 [Vulkan 的深度和模板复制格式](https://docs.vulkan.org/spec/latest/chapters/copies.html#copies-buffers-images-addressing)，D24 复制使用低 24 位，模板单独传输 |
| 翻页和显示 | [Android 窗口](../../tools/vulkan_android.h) 在同一图形队列中把驻留的前后缓冲直接画到 Flutter SurfaceProducer。可在原渲染批次末尾追加显示命令，未送达时在后续调度提交。相同纹理版本、几何、指针位置及内容可跳过。来宾锁显存或使用 CPU 访问时才按需同步 |
| 内存画面 | [显示着色器](../../tools/shaders/android_present.frag) 在一趟内处理 8 位调色板、系统对话框、16/24/32 位颜色及指针 AND/XOR。普通 RAM 画面仍会把可见行复制一次到可复用的上传缓冲。测试驱动未提供 `VK_EXT_external_memory_host`，不能直接套用苹果的共享内存页 |
| 窗口生命周期 | [GuestBridge.cpp](native/GuestBridge.cpp) 区分同一生产者的尺寸变化与窗口替换。每个交换链图像保留自己的[显示完成信号量](https://docs.vulkan.org/guide/latest/swapchain_semaphore_reuse.html)。窗口替换时排空旧工作，复用同格式的显示管线。已交给 CPU 锁定的窗口只在新生产者接入后重试 Vulkan |
| 纹理 | [原生上传](../../tools/vulkan_upload.h) 支持 BGRA 和设备具备相应能力时的 BC1/2/3，覆盖 DXT1 至 DXT5。其他格式保留解码路径。[缓存索引](../../tools/vulkan_inputs.h) 跟踪各级 mip 和立方体的各面。相容的相邻渲染目标可直接采样，反馈绘制先在 GPU 上留快照 |
| 顶点及短绘制 | [顶点布局](../../tools/vulkan_vertex.h) 和[顶点着色器](../../tools/shaders/android_vertex.vert) 让 GPU 处理符合条件的 FVF 变换、光照与雾化。其余路径保留原顶点转换。[小批绘制](../../tools/vulkan_batch.h) 要求管线、纹理、常量、视口、裁剪、深度偏移及模板状态相容。清屏、纹理内容改动和状态变化均保留原有顺序 |
| 传输和缓存 | [Direct3D HAL](../../src/x86_ddhal.cpp) 在同一 DP2 命令流内复用已读取的顶点前缀，可能改写数据的命令会使其失效。仅在同一进程、同一设备和相同管线缓存标识之间保留不超过 16 MiB 的驱动数据，关闭会话后不持有旧系统的内存地址 |
| FEX 与兼容路径 | [共享内存映射](../../tools/host_fex_cpu.cpp) 把同一 DirectDraw 堆中连续、未占用的原生页成段映射，避免大显存触发映射数上限。保留独立分配、混合页、局部解除映射、只读保护、REUSE 回退及已有的注册表回放、Win32 读取和空闲调度优化 |

## 复测方法

日常包可以在 Win98 正常关机后运行 `adb -s "$ANDROID_SERIAL" logcat -d -s Neo98GPU:I`。启动行显示选中的渲染器，关机行只统计次数。`draws` 为绘制数，`resident` 和 `ram` 分别为驻留画面和内存画面的 Vulkan 提交次数，`readbacks` 为颜色回读次数。关机、截屏、切换模式和来宾锁显存都可能发生同步。日常包的累计计数与下面只覆盖计时窗口的数字应分开看。

先按[平板说明](README.md#构建)构建本地日常包。在仓库根目录运行。原生检查只操作名为 `Neo98Tablet` 或 `Neo98Tablet16K` 的项目专用模拟器，不需要 Windows。下方以第一台为例，另一台改用实际的 adb 序号。

```sh
export ANDROID_SERIAL=emulator-5578
python3 -B -m unittest mobile.android.tests.test_benchmark mobile.android.tests.test_graphics
python3 -B mobile/android/tests/build_gpu_checks.py
python3 -B mobile/android/tests/run_gpu_checks.py --serial "$ANDROID_SERIAL"
python3 -B mobile/android/tests/build_cpu_checks.py
python3 -B mobile/android/tests/run_cpu_checks.py --serial "$ANDROID_SERIAL"
```

已确认支持 BC1/2/3 的驱动可给 GPU 检查加 `--require-bc`。复测单项可加 `--test test-android-present` 等参数。用 `--test test-vulkan --fragment-clip` 强制停用硬件裁剪，用 `--test test-vulkan --clip-lists` 检查软件驱动的三角形裁剪。仅在支持 D24S8 的驱动上加 `--d24` 强制验证深度附件。原生检查会用 NDK 中的 spirv-val 校验内置着色器，并检查兼容变体没有声明硬件裁剪能力。

### Win98 成对测试

此步骤会停止专用模拟器中的 Neo98 并覆盖安装同签名测试包。系统库应只有一套已导入的简体中文 Win98，含 RetroZilla 和 `C:\N98TEST\DEMO3D.EXE`。保留 C 盘根目录的 `N98GFX.EXE` 和 `N98CPU.HTM` 文件名给测试。需要 MinGW-w64 的 i686 工具链、pkg-config 和 libpng。测试程序、截图与原始计时文件留在本机，使用新的输出目录。

```sh
set -e
out=$(mktemp -d "$PWD/build/android/vk-run.XXXXXXXX")
cp mobile/build/app/outputs/flutter-apk/app-release.apk "$out/daily.apk"
python3 -B mobile/android/tests/build_scene.py
cc -std=c11 -O2 -Wall -Wextra mobile/android/tests/compare_graphics.c \
  $(pkg-config --cflags --libs libpng) -o "$out/compare"
(
  cd mobile
  ORG_GRADLE_PROJECT_neo98Tci=fex ORG_GRADLE_PROJECT_neo98Trial=true \
    flutter build apk --debug --build-number 3 --target-platform android-arm64
)
cp mobile/build/app/outputs/flutter-apk/app-debug.apk "$out/qa.apk"
pages=$(adb -s "$ANDROID_SERIAL" shell getconf PAGE_SIZE | tr -d '\r')
adb -s "$ANDROID_SERIAL" shell wm user-rotation lock 0
run_scene() {
  scene=$1
  shift
  python3 -Bu mobile/android/benchmark_graphics.py --serial "$ANDROID_SERIAL" \
    --page-size "$pages" --apk "$out/qa.apk" --scene "$scene" \
    --out "$out/$scene" --rounds 4 --seconds 12 "$@"
}
for scene in layers grid palette rgb555
do
  run_scene "$scene" --fixture build/android/vk/N98GFX.EXE --compare "$out/compare"
done
run_scene demo --first direct
run_scene still --rounds 1 --seconds 5 --compare "$out/compare"
run_scene browser --compare "$out/compare"
adb -s "$ANDROID_SERIAL" install -r "$out/daily.apk"
adb -s "$ANDROID_SERIAL" shell wm user-rotation free
```

测试中断时，保留已生成的原始记录，用最后两条命令恢复日常包和自动旋转。脚本会检查设备、版本标记、后端、成功提交的帧、回退、回读和截图，失败时停止。静态区域验证排除 Android 系统栏、Flutter 控件、变化的帧号和帧率文字。动态演示不直接比较两个不同时间点的图像，另用 `still` 固定场景。颜色阈值见[像素检查](tests/compare_graphics.c)。

快速筛查可把图形测试改为 `--rounds 1 --seconds 5`。每次用新的输出目录，独立选择下面的对照。正式测试不使用 `--uncapped`。

| 参数 | 保持 Vulkan 开启时比较的内容 |
|---|---|
| `--scene layers --control both-off` | 同时关闭绘制合并与 DP2 前缀复用。单项分别选 `unmerged` 或 `full` |
| `--scene demo --control converted` | CPU 顶点展开与 GPU 顶点路径 |
| `--scene still --control rebind` | 每次绘制全量绑定与同一渲染通道内省略相同状态 |
| `--scene palette --control serial` | 默认单上传缓冲与实验性双上传缓冲。两侧都使用 Vulkan |
