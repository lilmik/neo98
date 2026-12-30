# Neo98 平板版 0.1.1（12）

[下载 GitHub Release](https://github.com/lilmik/neo98/releases/tag/tablet-0.1.1) · [本版源码](https://github.com/lilmik/neo98/tree/tablet-0.1.1) · [实机验证记录](../PROGRESS.md) · [第三方组件](THIRD_PARTY.md)

## 安装与升级

| 文件 | 用途 |
| --- | --- |
| `Neo98-0.1.1-Android-arm64.apk` | Android 9 及以上 ARM64 平板，最小宽度 600 dp。正式签名，可用同一签名的新版覆盖更新 |
| `Neo98-0.1.1-iPadOS-unsigned.ipa` | ARM64 iPad，最低 iPadOS 15。需要用自己的开发签名安装，可用 Sideloadly，或从源码用 Xcode 构建 |
| `Neo98-0.1.1-Source.tar.gz` | 本次标签对应的项目源码、补丁、构建脚本和说明 |
| `Neo98-0.1.1-ThirdParty-Sources.tar.gz` | 固定版本的原生依赖源码、校验清单和构建缓存目录说明 |
| `SHA256SUMS` | 上述四个文件的 SHA-256 |

下载应用后，在「系统库 → 导入系统包」选择自己准备的 Neo98 系统 ZIP。安装 ISO 不能直接作为系统包导入。发行文件不含 Windows、游戏、商业软件、存档、序列号或设备描述文件。低配设备的内存和可用存储会影响导入与运行，最低系统版本只能说明构建目标。

升级时请保留原应用，先备份自己的系统、注册表和 D 盘存档。Android 旧开发签名与正式签名不同的安装可能提示冲突，需要原签名持有者提供兼容升级。**不要靠卸载解决签名冲突**，卸载会清除应用私有数据。iPad 续签尽量保持同一开发团队和应用标识。详见 [Android 平板说明](android/README.md)和 [iPad 使用说明](../ios/README.md)。

## 本版变化

- iPad 默认「像素清晰」。返回系统库，在标题右侧可改为「视频直显」，再返回原桌面。两种呈现方式复用同一帧，分辨率和 Windows 会话保持不变。Metal、REUSE 和原有调度优化保留。
- Android 保留 FEX 自动选择、REUSE 回退、Vulkan 与软件输出。可编程着色器在设备端用 glslang 生成 SPIR-V。静态模块仍由构建工具 glslc 生成。
- 系统中已有完整游戏和标准快捷方式时，启动 Windows 会补上「游戏 → 魔法少年设置」。常规入口仍直接打开游戏。设置入口也可从工具栏「打开程序 → 游戏」进入。自定义同名入口保持原样。
- 修正切换标签后多行文本框使用其他进程编码的问题。重绘时按窗口所属进程选择显示编码，保留 Win98 的系统代码页和原游戏资源。其他尚未验证的混合编码文本可能仍有个别字形问题。

## 验证下载

在下载目录执行以下命令。若只下载单个安装包，直接计算其 SHA-256 并与清单中的对应行比对。

```sh
shasum -a 256 -c SHA256SUMS
apksigner verify --verbose --print-certs Neo98-0.1.1-Android-arm64.apk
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
