# Neo98 平板版 0.1.4（38）

[下载 GitHub Release](https://github.com/lilmik/neo98/releases/tag/tablet-0.1.4) · [本版源码](https://github.com/lilmik/neo98/tree/tablet-0.1.4) · [实机验证记录](../PROGRESS.md) · [第三方组件](THIRD_PARTY.md)

## 从 0.1.3 升级

- 横屏和竖屏全屏开关键盘时按可用区域调整 Windows 桌面分辨率。全屏工具栏固定在右侧，快捷键默认展开。
- 桌面和触控板支持双指滚轮。锁定实体鼠标时仍可双指滚动，实体滚轮保留原生路径，避免重复输入。
- 改进 DOS 按键、修饰键和任务切换。修复菜单打开时呼出任务列表卡死、结束单个文件夹影响桌面等问题。
- **在“关闭程序”对话框位于前台时再按一次 Ctrl+Alt+Del 会立即重启 Windows，未保存的内容会丢失。**

[开发交接与待测项目](HANDOFF.md) · [分阶段测试记录](../PROGRESS.md)

新版沿用 Android 的 FEX、Vulkan、iPadOS 的 REUSE、Metal 及兼容性设置。应用升级保留用户系统包。已有 Windows 缺少 DirectX 组件注册时，应用升级不会补装来宾运行库。请在独立系统中使用适配该 Windows 版本的原版安装程序，重启 Windows 后用 DxDiag 查看结果。

## 安装与升级

| 文件 | 用途 |
| --- | --- |
| `Neo98-0.1.4-Android-arm64.apk` | Android 9 及以上 ARM64 平板，最小宽度 600 dp。正式签名，可用同一签名的新版覆盖更新 |
| `Neo98-0.1.4-iPadOS-unsigned.ipa` | ARM64 iPad，最低 iPadOS 15。需要用自己的开发签名安装，可用 Sideloadly，或从源码用 Xcode 构建 |
| `Neo98-0.1.4-Source.tar.gz` | 本次标签对应的项目源码、补丁、构建脚本和说明 |
| `Neo98-0.1.4-ThirdParty-Sources.tar.gz` | 固定版本的原生依赖源码、校验清单和构建缓存目录说明 |
| `SHA256SUMS` | 上述四个文件的 SHA-256 |

下载应用后，在「系统库 → 导入系统包」选择自己准备的 Neo98 系统 ZIP。安装 ISO 不能直接作为系统包导入。发行文件不含 Windows、游戏、商业软件、存档、序列号或设备描述文件。低配设备的内存和可用存储会影响导入与运行，最低系统版本只能说明构建目标。

升级时请保留原应用，先备份自己的系统、注册表和 D 盘存档。Android 旧开发签名与正式签名不同的安装可能提示冲突，需要原签名持有者提供兼容升级。**不要靠卸载解决签名冲突**，卸载会清除应用私有数据。iPad 续签尽量保持同一开发团队和应用标识。详见 [Android 平板说明](android/README.md)和 [iPad 使用说明](../ios/README.md)。

## 兼容性设置

正常关闭 Windows 后，在「系统库」右上角点齿轮。以下选项对程序通用，保存在设备上。升级原有安装后即可使用。

| 功能 | 默认行为 | 兼容选项 |
| --- | --- | --- |
| 方向键 | 触摸按下到松手持续有效。轮询输入的程序能收到短按，换向、取消和失焦会释放 | 重复点按 |
| MIDI 音色 | 优先使用当前 Windows 的 `C:\WINDOWS\SYSTEM32\DRIVERS\GM.DLS`。缺少或无法读取时回退到内置合成 | 内置合成 |
| 全屏 Alt+F4 | 对前台全屏窗口发出一次关闭请求。应用可以正常显示自己的保存或退出对话框 | 原始按键 |

全屏程序停在退出画面时，在工具栏点「快捷键」，向左滑到 **Alt+F4**。该操作仅由用户触发。若应用已销毁窗口、读取退出消息，却仍在空转，兼容层会完成该进程的退出，按正常流程卸载其模块。静止画面和停止播放声音均不会触发自动关闭。

Android 支持前台鼠标相对移动、按键和滚轮捕获，点捕获按钮释放（第 26 版起不再拦截 Ctrl+Alt+G）。实体 Win 和 Alt+Tab 可能由 Android 先处理，使用屏幕快捷栏可把操作直接交给 Windows。原有 FEX、REUSE、Vulkan、Metal 和像素清晰模式保留。

## 可选的系统测试工具

若已有自己准备的 [CPU-Z Vintage Edition](https://www.cpuid.com/softwares/cpu-z.html) Win9x 版，可以在系统关闭后对离线副本运行 `python3 ios/add_cpuz.py /path/to/system /path/to/extracted-cpuz`。第一个目录包含 C 盘，第二个目录包含 `cpuz.exe`。脚本添加「系统测试 → CPU-Z」，保留不同内容的同名文件。Neo98 的「打开程序 → 系统测试」也会检测 `C:\N98TEST\CPUZ\cpuz.exe`。CPU-Z 读取来宾可见的处理器信息，不能用于鉴定平板芯片或比较原生 ARM 跑分。公开安装包不附带 CPU-Z 或音色库。

## 验证下载

在下载目录执行以下命令。若只下载单个安装包，直接计算其 SHA-256 并与清单中的对应行比对。

```sh
shasum -a 256 -c SHA256SUMS
apksigner verify --verbose --print-certs Neo98-0.1.4-Android-arm64.apk
```

Android 正式版签名证书的 SHA-256 为 `cdd31088a7c5a5a72d96469b639ab216df4fb1dcb2fd0768dc467c545e47ee68`。这个值标识签名证书，每一版 APK 文件的摘要另见对应的 `SHA256SUMS`。

## 从源码构建

使用 Flutter 3.35.7 和仓库锁定的依赖。Android 采用 JDK 17、SDK 36、NDK 28.2.13676358。iPad 使用带设备 SDK 的 Xcode。先阅读各平台的构建说明。第三方源码包的 `README.txt` 和 `SOURCES.json` 列出原始下载、版本和相对路径。按说明恢复构建缓存后，仍需安装 SDK 和 Flutter 工具链。

在仓库根目录构建。以下命令使用自己的签名库，密码由 apksigner 交互读取。使用前请设置 `ANDROID_KEYSTORE` 与 `ANDROID_KEY_ALIAS`。发布构建不启用 `neo98LocalTest` 或设备测试钩子。

```sh
mkdir -p build/tablet
(
  cd mobile
  flutter pub get
  flutter analyze --no-pub
  flutter test --no-pub
  ORG_GRADLE_PROJECT_neo98Tci=fex flutter build apk --release --target-platform android-arm64
)
apksigner sign --ks "$ANDROID_KEYSTORE" --ks-key-alias "$ANDROID_KEY_ALIAS" \
  --v4-signing-enabled false --out build/tablet/Neo98.apk \
  mobile/build/app/outputs/apk/release/app-release-unsigned.apk
apksigner verify --verbose --print-certs build/tablet/Neo98.apk
zipalign -c -P 16 4 build/tablet/Neo98.apk
python3 mobile/android/tests/check_apk.py build/tablet/Neo98.apk --engine fex --vulkan

xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Release \
  -destination 'generic/platform=iOS' -derivedDataPath build/tablet/Unsigned \
  NEO98_IOS15=YES NEO98_TCI_VARIANT=REUSE NEO98_DEVICE_TESTS=NO \
  CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO build
python3 mobile/tools/package_unsigned_ipa.py \
  build/tablet/Unsigned/Build/Products/Release-iphoneos/Neo98.app \
  --out build/tablet/Neo98.ipa
python3 mobile/tools/check_tablet_release.py build/tablet/Neo98.ipa build/tablet/Neo98.apk
python3 mobile/tools/package_tablet_sources.py --out build/tablet/ThirdParty-Sources.tar.gz
```

正式发布从已提交的标签导出源码，另附依赖归档与总校验清单。签名库、密码、迁移包和个人系统目录应独立保管。平板标签采用 `tablet-版本号`，避免触发桌面版的 `v*` 发布流程。
