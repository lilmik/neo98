# Neo98 · Android 平板

适配目标是 ARM64 平板，清单声明最小宽度 600 dp。最低 Android 9（API 28），当前基准为 Android 15。手机界面和其他 ABI 不在本轮范围内。测试记录见[平板验证](VALIDATION.md)，跨平台进度见[项目总览](../../PROGRESS.md)。

## 使用

1. 安装本地测试 APK。系统、游戏和序列号均由用户自行准备。与已有安装同签名时可覆盖更新。卸载会同时删除应用私有目录中的系统和存档。
2. 进入系统库，点「导入系统包」，在系统文件选择器中选择 Neo98 已导出的 ZIP。预留压缩包的临时副本和解压内容所需空间。原 ZIP 保持不变。导入后可以从系统库启动 Windows。
3. 双引擎包在能使用 FEXCore 的平板上显示「FEX · 自动」。若某个程序运行异常，请在 Windows 内关机，回系统库选择「REUSE · 兼容」再启动。设置保存在本机，切换不会重装 Windows。运行或暂停期间不能修改。
4. 横屏默认按平板物理尺寸选择分辨率。2560 × 1600 平板的 50% 模式为 1280 × 800，竖屏为 800 × 600。竖屏画面下方是虚拟键盘、触控板和左右键。

## 已接入的部分

| 部分 | 实现 |
|---|---|
| 系统包 | 系统文件选择器读取 ZIP。共用 C++ 导入器校验内容，在应用私有目录安装独立 C 盘、注册表和可选 D 盘 |
| 运行时 | [GuestBridge.cpp](native/GuestBridge.cpp) 通过 JNI 调用 [Host](../core/Host.h) 和 [Session](../core/Session.h)，复用键鼠输入、会话调度、音量、关机和重启 |
| 执行引擎 | 解释模式复用 iPad 上的 REUSE。可选 FEXCore 翻译 32 位 x86 程序，同时保留解释器处理需要它的路径 |
| 显示 | [AndroidMedia.cpp](native/AndroidMedia.cpp) 把 Windows 画面写进 ANativeWindow，在目标缓冲区内交换 BGRA 与 RGBA 的红蓝通道。Flutter SurfaceProducer 合成纹理，Dart 只接收纹理 ID 和尺寸。当前 Windows 3D 仍走软件路径 |
| 音频 | AAudio 播放立体声 PCM。设备不可用时用静音时钟推进混音进度。后台暂停、前台恢复 |

FEXCore 通过 Neo98 的 CPU 接口接收来宾地址与系统调用。无需 Android 设备上另装桌面 Linux、RootFS、Wine 或 DOSBox。当前限定 ARM64、CRC32、4 KiB 系统页及允许分配所需可执行内存的进程。加载原生库时检查这些条件，任一条件不满足就使用 REUSE。16 KiB 原生库对齐和 FEXCore 可运行性是两项独立的验证。参考 [FEX 官方 FAQ](https://wiki.fex-emu.com/index.php/FAQ) 及 [Android 16 KB 页说明](https://developer.android.com/guide/practices/page-sizes)。

## 构建

本轮使用 Apple Silicon Mac、Flutter 3.35.7、JDK 17、Android SDK 36、NDK 28.2.13676358、Python 3、CMake、Ninja 和 patch。设置 `ANDROID_HOME` 与 `JAVA_HOME`。首轮准备 Gradle、Unicorn、FreeType 等依赖需要联网，FEXCore 额外复用 [FEX 固定版本清单](../../fex/dependencies.json) 和[公共补丁](../../fex/patches)，再应用 [Android 适配](fex-compat)。原生库及中间文件保存在仓库根目录的 `build/android`。

在仓库根目录执行下列命令。普通 Gradle 构建默认只链接 REUSE。第一条属性用于选择双引擎，第二条仅供本地测试，明确要求用本机 Android 调试签名签署 AOT 测试包。生产签名需由发布者另行配置。

```sh
cd mobile
flutter pub get
ORG_GRADLE_PROJECT_neo98Tci=fex \
ORG_GRADLE_PROJECT_neo98LocalTest=true \
flutter build apk --release --target-platform android-arm64
python3 android/tests/check_apk.py build/app/outputs/flutter-apk/app-release.apk --engine fex
```

`neo98Tci` 的值还可用 `reuse`、`tuned`、`default`。后三者用于解释器对照，分别代表移动版 REUSE、TUNED 和原始 TCI。两种 Android 路径都保留移动版的注册表回放、Win32 读取和空闲调度改动。FEX 不使用 TCI 的字节码优化。

## 复测

从仓库根目录执行下列命令。无需 Windows 即可验证显示格式、Flutter 布局和引擎设置。

```sh
mkdir -p build/android
clang++ -std=c++17 -Wall -Wextra -Werror mobile/android/native/tests/test_pixels.cpp -o build/android/test_pixels
build/android/test_pixels
cd mobile
flutter analyze
flutter test --reporter expanded
```

性能测试会停止并覆盖安装**专用模拟器**上的 Neo98。准备 Android 15 ARM64、4 KiB 页、2560 × 1600、320 dpi、名为 `Neo98Tablet` 的 Pixel Tablet AVD。保持横屏，使用默认 50% 分辨率，系统库只导入一套含 RetroZilla 的简体中文 Win98，保留 C 盘根目录文件名 `N98CPU.HTM` 给脚本。设 `ANDROID_SERIAL` 为该 AVD 的 adb 序号，序号必须以 `emulator-` 开头。计时包只能读取脚本在私有缓存中标记的测试副本。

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
python3 mobile/android/benchmark.py --serial "$ANDROID_SERIAL" --rounds 4 --output build/android/run-01
adb -s "$ANDROID_SERIAL" shell wm user-rotation free
adb -s "$ANDROID_SERIAL" install -r mobile/build/app/outputs/flutter-apk/app-release.apk
```

最后一条命令恢复前面构建的日常测试包。每次指定新的输出目录，保留本次的 JSONL 数据和截图在本机。[计时脚本](benchmark.py) 复用 iPad 的离线网页，交替调整顺序，清理自己创建的缓存副本。脚本遇到引擎、分辨率、首页、计算或滚动校验异常时停止。调试计时入口不应进入日常包。
