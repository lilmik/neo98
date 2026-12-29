# 在实体 iPad 上测试 Neo98

[应用和构建说明](README.md) · [本机测试记录](TEST-RESULTS.md)

## 日常调试

1. 在 Mac 的 Xcode 中打开 [Neo98.xcodeproj](Neo98.xcodeproj)，从运行目标菜单进入 `Manage Devices…`。在 Device Hub 选择实体 iPad。实际设备与同名模拟器可能同时存在，要核对设备类型和系统版本。
2. 首次连接时解锁 iPad，用 USB 数据线连接，按 iPad 上的提示确认信任。使用 Xcode 27 与 iPadOS 27 或更新系统，也可以在同一 Wi-Fi 下使用 Device Hub 工具栏的加号，选择 `Pair Nearby Device…`。已完成配对的设备可以通过支持 IPv6 的同一局域网继续调试。若无线连接不稳定，接回 USB。参阅 [Apple 的设备配对说明](https://developer.apple.com/documentation/xcode/managing-your-simulated-and-physical-devices-in-device-hub/)。
3. 在 iPad 的“设置 → 隐私与安全性 → 开发者模式”中开启开关，重启后在设备上确认启用。该选项在发起配对后出现。这会允许设备运行开发签名的程序，测试完成后可按需关闭。[Apple 的开发者模式说明](https://developer.apple.com/documentation/xcode/enabling-developer-mode-on-a-device)
4. 在 Xcode 中选择 Neo98 目标，打开 `Signing & Capabilities`，选自己的开发团队并使用自动签名。以实体 iPad 为运行目标，按 ⌘R。为了测试性能和独立启动，可以将方案中 Run 的 Build Configuration 改为 Release。[Xcode 的设备运行与签名说明](https://developer.apple.com/documentation/xcode/running-your-app-on-simulated-or-physical-devices)
5. 首次在“系统库”导入已有的 Neo98 系统 ZIP。以后直接从卡片进入 Windows。个人团队签发的开发描述文件需要定期更新，保留原应用、原团队和原 Bundle ID 进行覆盖安装，避免卸载时丢失本地修改。[Apple 的个人开发账号说明](https://developer.apple.com/help/account/basics/about-your-developer-account/)

## USB 导入系统包

用 USB 连接已信任这台 Mac 的 iPad，解锁后在 Finder 侧栏选择 iPad，打开「文件」并将 Neo98 系统 ZIP 拖到 Neo98。传输完成后，在 Neo98 系统库点「导入系统包」，从「浏览」→「我的 iPad」→「Neo98」选择原 ZIP，无需解压。

导入时要同时容纳压缩包和解压后的文件。确认新系统能启动后，可从「文件」App 移除不再需要的 ZIP。Finder 只共享应用的 Documents 目录，系统库、运行中的磁盘和存档仍位于独立的 Application Support 目录。

## 可复现的开发签名测试

以下命令适合新建的专用测试副本，使用本机 Xcode、原有的系统包和自己准备的离线测试程序。实际安装和传输前必须核对目标。`NEO98_DEVICE_TESTS=YES` 只供显式选择的测试构建使用。常规设备包不编入这些自动测试入口。

在仓库根目录执行以下命令。把设备标识和开发团队填写在当前终端中即可，项目不保存个人开发团队或设备标识。

```sh
xcrun devicectl list devices --filter "Fidelity == 'physical'"
PAD='<实体 iPad 的 UDID>'
TEAM='<你的开发团队 ID>'
BUNDLE=org.neo98.Neo98Mobile
APP=build/ios/PhysicalBuild/Build/Products/Release-iphoneos/Neo98.app
xcodebuild -project ios/Neo98.xcodeproj -scheme Neo98 -configuration Release \
  -destination "platform=iOS,id=$PAD" -derivedDataPath build/ios/PhysicalBuild \
  DEVELOPMENT_TEAM="$TEAM" NEO98_DEVICE_TESTS=YES \
  -allowProvisioningUpdates -allowProvisioningDeviceRegistration build
codesign --verify --deep --strict "$APP"
xcrun devicectl device install app --device "$PAD" "$APP"
```

如需还原桌面版的测试环境，可以制作一个只用于本地设备的独立 ZIP。对已有的测试副本可跳过这一步。不要将 ZIP、软件、日志、描述文件或签名证书上传到仓库。

```sh
PACKAGE="$HOME/Win98SE-zh-CN.zip"
TESTZIP=build/ios/private/ipad/Win98SE-zh-CN.zip
python3 ios/prepare_ipad.py "$PACKAGE" --mark build/game-lab/guest/MARK2000 \
  --dx build/dx9-tree/win98-c --out "$TESTZIP"
xcrun devicectl device copy to --device "$PAD" --domain-type appDataContainer \
  --domain-identifier "$BUNDLE" --source "$TESTZIP" --destination tmp/Win98SE-zh-CN.zip \
  --remove-existing-content false --timeout 320
RUN=$(uuidgen)
DEVICECTL_CHILD_NEO98_TEST_RUN="$RUN" xcrun devicectl device process launch \
  --device "$PAD" --terminate-existing "$BUNDLE" -- --test-import --test-start --test-80 --test-audio
```

导入器在应用私有目录中校验并恢复一套新系统。只在首次恢复时传 `--test-import`，重复执行会创建多份副本。启动成功后，应用在临时目录中写入 `Neo98Device.json`、测试会话对应的 Windows 画面和 `Neo98Audio.txt`。后者为回调次数，未录制声音。调试文件只用于本次测试，临时目录可能被系统清理。

**传输时保留 `--remove-existing-content false`。** 在本机 Xcode 27.3 上，指定临时子目录并开启清理曾导致整个 Neo98 数据容器被清空，所有系统和偏好设置均受影响。使用新的文件名或从系统库移除指定副本。每次变更前在设备外保留系统包和需要保留的数据。

简体中文系统可附上自检工具。先运行 `python3 tools/d3d_demo.py --build` 生成演示程序，在上面的打包命令中加入 `--checks build/direct3d/DEMO3D.EXE`。此选项使用 `i686-w64-mingw32-gcc` 编译 [Win32 校验程序](tests/cpu98.c)。桌面的“系统测试”文件夹包含 DOS 脚本、x86 校验程序、Direct3D 演示、3DMark2000 和使用说明。直接启动脚本会在 `C:\N98TEST` 更新同名报告，不修改 Windows 配置。

## 真机 3DMark

请先保存正在编辑的文件。以下每轮测试会结束当前 Neo98 进程，使用同一个 C 盘重新启动。请保持应用在前台。测试期间程序阻止自动休眠，得到成绩或错误后恢复。脚本只读取 Windows 纹理画面、测试状态和基准程序所需的文件信息，结果中不保存 iPad 的设备标识。三档使用同一个应用构建。若修改了上面的构建目录，为每条测试命令传入 `--app "$APP"`，让脚本读取实际安装包的摘要。

```sh
OUT="build/ios/results/device-$(date +%s)"
python3 ios/ipad_mark.py --device "$PAD" --scale 80 --out "$OUT/mark-80"
python3 ios/ipad_mark.py --device "$PAD" --scale 50 --out "$OUT/mark-50"
```

原生宽度超过 2048 的测试请先确认所用 Direct3D 7 运行库能够创建设备。这里在专用测试系统的 `C:\Program Files\MadOnion.com\3DMark2000` 目录放入单独的 `D3DIM700.DLL` 兼容副本，保留 `WINDOWS\SYSTEM` 中的原文件。兼容组件不随代码和应用分发。只有专用测试系统已经具备所需组件后再执行下面的原生档。程序目录中的 DLL 对同一目录内的后续 3DMark 启动也会生效。复测两档低分辨率时，脚本要求使用原版环境。

```sh
python3 ios/ipad_mark.py --device "$PAD" --scale native --out "$OUT/mark-native"
python3 ios/compare_mark.py "$OUT/mark-native" "$OUT/mark-80" "$OUT/mark-50"
```

USB 或无线连接暂时中断时，只要 iPad 上的应用仍在运行，即可用 `--collect "$(cat "$OUT/mark-80/run.txt")"` 与原来的设备、档位和输出目录继续读取同一轮结果。改用其他档位时要同时更换目录和运行标识。

## 真机 RetroZilla 首开

在已配对的测试 iPad 上使用上面的开发签名测试构建，打开系统库并让屏幕保持解锁。按下面的命令查找需要测量的系统目录名，选择含有 RetroZilla 的 Windows 98 安装。即使设备上有多套系统，也只会从指定的系统启动临时副本。每次计时重启 Neo98，请先保存当前工作。

```sh
xcrun devicectl device info files --device "$PAD" --domain-type appDataContainer \
  --domain-identifier "$BUNDLE" --subdirectory 'Library/Application Support/Systems' --no-recurse
MACHINE='<系统目录 UUID>'
OUT="build/ios/private/retro-$(date +%s)"
python3 ios/ipad_browser.py --device "$PAD" --machine "$MACHINE" --app "$APP" --out "$OUT"
```

保留同一套测量代码、签名与应用标识，为优化前后两个构建分配不同的构建号。逐次覆盖安装并让 `APP` 指向当前安装包。使用同一方向和 50% 分辨率，按先旧后新、先新后旧交替测量。脚本检查安装构建号、运行和系统编号、标题时间及首页画面尺寸。结果保存在 `result.json` 和 `home.png`，仅用于本地对照。无线连接中断时可以给原命令加 `--collect` 读取本轮结果，避免重启浏览器。详见[实测数据](TEST-RESULTS.md#第十代-ipad-真机-retrozilla-首开)。

给上述命令加 `--local-page` 可在首页显示后继续测试离线脚本、排版和滚动，结果另含 `browser.png`。使用新的输出目录。恢复这类报告时也需同时指定 `--local-page --collect`。测试页只写入临时系统，校验计算结果 58887、宽度总和 7400 和最终纵向偏移 768。页面耗时包括定时器等待，滚动耗时不能换算成 GPU 帧率。

计时从发出启动命令开始，直到 Flutter 收到包含首页标题和标志的画面。断网开关只对子进程内的 Win98 有效。复制系统、启动 Win98、桌面稳定等待和回传报告均在计时区外。本测试没有清空 iPadOS 文件缓存。测试后先正常打开一次测试版，让它回收标记过的临时副本，再覆盖安装未启用 `NEO98_DEVICE_TESTS` 的同签名普通版。

## 真机 DOS 与附件

使用简体中文版、标准型计算器和仅有一个 Windows 系统的专用 Neo98 容器。请先保存工作。脚本会重启 Neo98，使用 `--test-copy` 在应用临时目录复制 C 盘和同级的注册表，再以 800 × 600 进入 Windows。标题含“测试副本”时，临时启动的 Windows 所作更改不会写回系统库。重启 Windows 会继续使用同一份测试副本，退出并正常打开 Neo98 即可返回原系统。测试构建在下次启动时只回收旧进程在 `tmp/Neo98-Checks` 下留下的、目录名与专用标记一致的测试副本。

脚本等待本轮副本就绪，核对会话标识和已安装的程序。它将鼠标和键盘事件送入日常使用的 Windows 输入队列。Flutter 触摸手势和屏幕键盘另由模拟器上的 XCUITest 验证。

```sh
CHECKS="build/ios/results/programs-$(date +%s)"
python3 ios/ipad_programs.py --device "$PAD" --app "$APP" --out "$CHECKS"
```

`checks.json` 记录步骤，七张 PNG 分别对应 DOS 版本、目录与回显、内存报告、计算器、记事本、写字板和画图。脚本校验每个步骤的窗口、计算器读数、记事本文本和图像尺寸。请查看图片核对实际排版、命令输出和画线结果。若读取中断，保持测试进程运行，对原命令加 `--collect`。

## 真机 Direct3D 演示

使用加入了 `--checks` 的系统和启用真机测试的 Release 构建。脚本会结束当前 Neo98 进程，在测试副本上启动 `DEMO3D.EXE 1024x768 32 detail=2 novsync`。应用在运行约 35 秒后结束演示，脚本会等待演示停止并读取数据。无线连接中断后可在同一条命令上加 `--collect` 重试读取。

```sh
DEMO="build/ios/results/demo-$(date +%s)"
python3 ios/ipad_demo.py --device "$PAD" --app "$APP" --out "$DEMO"
```

加入 `--paced` 会保持客体同步和正常的显示节奏。`frames.json` 记录送达 Flutter 纹理的时间点，可用来检查帧间隔。它没有测量面板实际显示的每一帧。也可用 `--simulator --device "$UDID" --paced` 运行同一项测试，需事先在专用测试模拟器安装带诊断开关的应用和初始系统。

`profile.csv` 记录累积计数，`summary.json` 跳过启动和第一个有画面的区间。`presents_per_second` 表示取消限帧后的程序提交速率。屏幕实际刷新率、3DMark 分数要单独测量。`engine_us_per_present` 包括指令执行和同步的宿主回调，GPU 可以与这部分工作重叠。`resident` 是直接取用渲染纹理的次数，`shared` 是直接读取共享内存的次数，`copies` 是使用 CPU 复制完整输出图像的次数。

完成后可按下列方式退出未保存的测试窗口，回到 50% 桌面。此命令只适用于尚未开始其他工作的测试会话。日常打开图标仍然进入系统库。

```sh
xcrun devicectl device process launch --device "$PAD" --terminate-existing \
  "$BUNDLE" -- --test-start --test-50
```
