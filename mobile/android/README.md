# Neo98 · Android 平板

适配目标是 ARM64 平板，清单声明最小宽度 600 dp。最低 Android 9（API 28），此前测试基准为 Android 15。手机界面和其他 ABI 不在本轮范围内。Android 独立发行版为 0.1.5（39），可在 [GitHub Releases](https://github.com/lilmik/neo98/releases/tag/android-0.1.5) 下载 ARM64 APK。系统库中的卡片统一启动 Windows，并保留游戏快捷方式。参见[平板版发布说明](../RELEASE.md)及[第三方组件](../THIRD_PARTY.md)。历史测试记录见[图形加速](VULKAN.md)和[执行引擎](VALIDATION.md)，跨平台进度见[项目总览](../../PROGRESS.md)。

## 使用

1. 安装正式签名的 APK。系统镜像、游戏和序列号均由用户自行准备。已有安装须满足签名和版本兼容条件方可覆盖更新。旧开发签名版可能无法直接覆盖。遇到安装冲突时请保留旧应用，先备份系统和存档。卸载会同时删除应用私有目录中的系统和存档。
2. 进入系统库，点「导入系统包」，在系统文件选择器中选择 Neo98 已导出的 ZIP。预留压缩包的临时副本和解压内容所需空间。原 ZIP 保持不变。导入后可以从系统库启动 Windows。
3. 双引擎包在能使用 FEXCore 的平板上显示「FEX · 自动」。若某个程序运行异常，请在 Windows 内关机，回系统库选择「REUSE · 兼容」再启动。设置保存在本机，切换不会重装 Windows。运行或暂停期间不能修改。
4. 横屏默认按平板物理尺寸选择分辨率。2560 × 1600 平板的 50% 模式为 1280 × 800，竖屏为 800 × 600。竖屏画面下方是虚拟键盘、触控板和左右键。
5. Neo98 会自动检查 Vulkan 能力。无需修改 Win98、另装驱动或重新导入系统。选用 REUSE 时仍可使用 Vulkan。若设备无法创建渲染器，保留原来的软件绘制和显示路径。要求 3D HAL 的程序在这种情况下可能无法运行。

### 键鼠捕获

在 Windows 工具栏点鼠标图标，检查状态是否显示「键鼠已捕获」。此时鼠标移动按相对位移送入 Windows，支持左、中、右键和横纵滚轮。第 26 版起，再点捕获按钮释放，Ctrl+Alt+G 交给 Windows。切换应用、暂停或离开前台时会释放按住的键和鼠标按钮。只显示「键盘已捕获」时，鼠标继续使用原来的坐标方式。

Android 对部分实体按键保留系统操作。要在 Win98 中开开始菜单或切换窗口，可在「快捷键」里点 **Win** 或 **Alt+Tab**。捕获后快捷栏自动展开，全屏时先退出全屏。参阅 [Android 指针捕获说明](https://developer.android.com/develop/ui/views/touch-and-input/gestures/movement#pointer-capture)和 [Android 16 的系统按键处理](https://android.googlesource.com/platform/frameworks/base/+/android16-release/services/core/java/com/android/server/policy/PhoneWindowManager.java#3933)。

在系统库的齿轮菜单里可调整[方向键、MIDI 音色和全屏关闭行为](../RELEASE.md#兼容性设置)。使用 JDK 17 可在仓库根目录执行 `sh mobile/android/tests/run_captured_keyboard.sh`，检查按下、重复、释放和宿主截获等情形。

### 重新打开《魔法少年》设置

首次确认后游戏会记住配置。0.1.1 启动 Windows 时，若已有完整的《魔法少年》和桌面「游戏」目录中目标匹配的标准「魔法少年」快捷方式，会自动补建「魔法少年设置」，保留原快捷方式及同名的自定义入口。先退出游戏，再双击桌面「游戏 → 魔法少年设置」，也可在工具栏「打开程序 → 游戏 → 魔法少年设置」进入。若没有设置入口，可在「开始 → 运行」输入 `D:\Elemarts\FT.exe setup`。旧版安装在 C 盘时把盘符换成 C。无需重新导入系统或删除存档。

「情報」页用的是多行文本框。0.1.1 按窗口所属进程重绘文字，防止切换标签后按桌面的简体编码显示繁体标签。系统的简体驱动名称和游戏文件保持原样。

## 已接入的部分

| 部分 | 实现 |
|---|---|
| 系统包 | 系统文件选择器读取 ZIP。共用 C++ 导入器校验内容，在应用私有目录安装独立 C 盘、注册表和可选 D 盘 |
| 运行时 | [GuestBridge.cpp](native/GuestBridge.cpp) 通过 JNI 调用 [Host](../core/Host.h) 和 [Session](../core/Session.h)，复用键鼠输入、会话调度、音量、关机和重启 |
| 执行引擎 | 解释模式复用 iPad 上的 REUSE。可选 FEXCore 翻译 32 位 x86 程序，同时保留解释器处理需要它的路径 |
| 3D | [Vulkan 渲染器](../../tools/host_vulkan.cpp) 处理 Windows 3D 绘制，缓存纹理和管线，合并相容的小批绘制。符合条件的顶点直接交给 GPU 做变换与光照 |
| 显示 | [AndroidMedia.cpp](native/AndroidMedia.cpp) 优先让 Vulkan 直接读取显存画面。内存画面按可见行上传，在着色器中处理调色板、颜色和指针。软件回退在写入 ANativeWindow 的同一趟完成 RGBA 转换。Flutter 只接收纹理 ID 和尺寸 |
| 音频 | AAudio 播放立体声 PCM。设备不可用时用静音时钟推进混音进度。后台暂停、前台恢复 |

Neo98 嵌入 FEXCore，将 32 位 x86 程序动态翻译为 ARM64，继续由 Neo98 提供 Windows 接口。无需在平板上另装桌面 Linux、RootFS、Wine 或 DOSBox。16 位执行路径保留解释器。参考 [FEX 官方 FAQ](https://wiki.fex-emu.com/index.php/FAQ)。

Android 允许常规应用使用部分运行时可执行内存，具体设备仍须通过启动检查。双引擎 APK 要求 ARM64。Neo98 在加载时检查 CRC32 指令、4 KiB 或 16 KiB 原生页、可执行匿名映射。任一检查失败就保留 REUSE。安装成功只能说明设备接受 APK，还需在应用中确认实际后端。参见 [AOSP 应用进程策略](https://android.googlesource.com/platform/system/sepolicy/+/android16-qpr2-release/private/app.te) 和 [Android 16 KB 页说明](https://developer.android.com/guide/practices/page-sizes)。

16 KiB 适配分两部分。首先确保 Flutter、Neo98 和 Dart AOT 库的 ELF 加载段及其 APK 条目对齐。其次，给 FEXCore 线程中断单独留出对齐空间，并让翻译缓存末尾的保护区从原生页边界开始。Windows 看到的页权限粒度仍是 4 KiB。这些改动只在构建 Android 版时应用，已有的 Windows 系统包无需修改。

## 构建

本轮使用 Apple Silicon Mac、Flutter 3.35.7、JDK 17、Android SDK 36、NDK 28.2.13676358、Python 3、CMake、Ninja 和 patch。设置 `ANDROID_HOME` 与 `JAVA_HOME`。首轮准备 Gradle、Unicorn、FreeType 等依赖需要联网，FEXCore 额外复用 [FEX 固定版本清单](../../fex/dependencies.json) 和[公共补丁](../../fex/patches)，再应用 [Android 适配](fex-compat)。原生库及中间文件保存在仓库根目录的 `build/android`。

在仓库根目录执行下列命令。普通 Gradle 构建默认只链接 REUSE。第一条属性用于选择双引擎，第二条仅供本地测试，明确要求用本机 Android 调试签名签署 AOT 测试包。生产签名需由发布者另行配置。

```sh
cd mobile
flutter pub get
ORG_GRADLE_PROJECT_neo98Tci=fex \
ORG_GRADLE_PROJECT_neo98LocalTest=true \
flutter build apk --release --target-platform android-arm64
python3 android/tests/check_apk.py build/app/outputs/flutter-apk/app-release.apk --engine fex --vulkan
```

`neo98Tci` 的值还可用 `reuse`、`tuned`、`default`。后三者用于解释器对照，分别代表移动版 REUSE、TUNED 和原始 TCI。两种 Android 路径都保留移动版的注册表回放、Win32 读取和空闲调度改动。FEX 不使用 TCI 的字节码优化。

版本名和构建号默认取自 [pubspec.yaml](../pubspec.yaml)。公开包的双引擎编译同样使用 `neo98Tci=fex`，发布时采用正式签名并提供[第三方组件](../THIRD_PARTY.md)的随包材料，详见[发布说明](../RELEASE.md)。

图形构建使用 NDK 中的 glslc 编译静态着色器，运行时编译库由 [build_glslang.py](build_glslang.py) 构建 glslang 前端和 SPIR-V 生成器。无需桌面 Vulkan SDK，后续构建复用本机缓存。第 3 版旧测试记录中的 Shaderc 构建路径是历史实现，当前用于着色器编译的运行库为 glslang 所需的静态库。

## 复测

从仓库根目录执行下列命令。无需 Windows 即可验证显示格式、Flutter 布局和引擎设置。

```sh
mkdir -p build/android
python3 -B -m unittest mobile.android.tests.test_benchmark mobile.android.tests.test_graphics
clang++ -std=c++17 -DNEO98_RUNTIME_CONTENT -Wall -Wextra -Werror \
  mobile/android/native/tests/test_pixels.cpp mobile/core/Display.cpp -o build/android/test_pixels
build/android/test_pixels
cd mobile
flutter analyze
flutter test --reporter expanded
```

### 原生 CPU 快速检查

先构建双引擎 APK，再回到仓库根目录。支持两个项目专用的 Android 15 ARM64 平板模拟器。4 KiB 系统页的名称为 `Neo98Tablet`，16 KiB 的名称为 `Neo98Tablet16K`。设 `ANDROID_SERIAL` 为相应的 adb 序号，序号必须以 `emulator-` 开头。脚本核对模拟器名称与实际页大小。下列检查无需 Win98，不替换应用。测试程序写入模拟器新建的临时目录，完成后清理。

```sh
python3 mobile/android/tests/build_cpu_checks.py
python3 mobile/android/tests/run_cpu_checks.py --serial "$ANDROID_SERIAL"
```

两条命令都可加 `--test host-pages`、`--test mixed-page` 或 `--test fallback` 等参数单独复测。仅在独立的回退测试程序中模拟缺少 CRC32 和可执行内存分配失败。16 KiB 专用的 PE 数据检查在 4 KiB 系统上返回跳过。

### 原生 Vulkan 和 Win98 图形检查

见[原生检查和成对测试](VULKAN.md#复测方法)。原生检查不需要 Windows。完整流程使用临时 C 盘副本，测试结束后应重新覆盖安装日常包。

### 成对比较 Win98 与 RetroZilla

性能测试会停止并覆盖安装**专用模拟器**上的 Neo98。使用 2560 × 1600、320 dpi 的 Pixel Tablet AVD。保持横屏，使用默认 50% 分辨率，系统库只导入一套含 RetroZilla 的简体中文 Win98，保留 C 盘根目录文件名 `N98CPU.HTM` 给脚本。计时包只能读取脚本在私有缓存中标记的测试副本。使用与本地测试包相同的调试签名和版本号，避免覆盖正式签名的公开包。

```sh
# 在仓库根目录执行
mkdir -p build/android
cd mobile
for engine in reuse fex
do
  ORG_GRADLE_PROJECT_neo98Tci="$engine" ORG_GRADLE_PROJECT_neo98Trial=true \
    flutter build apk --debug --target-platform android-arm64
  cp build/app/outputs/flutter-apk/app-debug.apk "../build/android/qa-$engine.apk"
done
cd ..
adb -s "$ANDROID_SERIAL" shell wm user-rotation lock 0
pages=$(adb -s "$ANDROID_SERIAL" shell getconf PAGE_SIZE | tr -d '\r')
python3 mobile/android/benchmark.py --serial "$ANDROID_SERIAL" --page-size "$pages" \
  --rounds 4 --output "build/android/run-$pages-01"
adb -s "$ANDROID_SERIAL" shell wm user-rotation free
adb -s "$ANDROID_SERIAL" install -r mobile/build/app/outputs/flutter-apk/app-release.apk
```

最后一条命令恢复前面构建的日常测试包。每次指定新的输出目录，保留本次的 JSONL 数据和截图在本机。[计时脚本](benchmark.py) 复用 iPad 的离线网页，交替调整顺序，清理自己创建的缓存副本。脚本遇到引擎、分辨率、首页、计算或滚动校验异常时停止。调试计时入口不应进入日常包。

输出的 `timed_total_ms` 先把每一轮的开机、首页和离线页耗时相加，再对各引擎取中位数。两段任务之间的固定等待和模拟输入不计入。CPU 时间同理。各阶段还报告 FEX 比 REUSE 耗时更短的组数。

只排查开机时，在计时命令中加 `--boot-only --rounds 1`，替换原来的 `--rounds 4`。脚本取得完整桌面帧后结束该轮，不启动浏览器。默认测试和开机测试均在 `boot_trace` 中记录会话启动、任务栏就绪前、就绪后至首个完整桌面帧三个阶段。阶段内的工作线程 CPU 时间和 JIT 翻译耗时分别与总耗时有重叠，不能直接相加。测试版的计时点在首个完整桌面帧交给 Android 之前。
