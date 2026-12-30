<p align="center"><img src="docs/images/icon.png" width="128" alt="Neo98 icon"></p>

<h1 align="center">Neo98</h1>

<p align="center">Windows 98 programs and games on your Apple Silicon Mac and on Linux.</p>

<p align="center"><a href="arm64-linux/README.md"><b>Linux ARM64 简体中文指南</b></a> · <a href="arm64-linux/RESULTS.md">测试与限制</a> · <a href="https://github.com/horvath456/neo98/releases/latest">Upstream releases</a></p>

## iPadOS 和 iOS · Flutter 实验版

[**进度与待验证清单**](PROGRESS.md) · [iPad 专用分支](https://github.com/lilmik/neo98/tree/ipad) · [构建与导入](ios/README.md) · [真机与无线调试](ios/DEVICE.md) · [测试记录](ios/TEST-RESULTS.md) · [Flutter 界面与平台接口](mobile/README.md)

在“系统库”导入已有的 Neo98 系统 ZIP，选择桌面分辨率后启动。iPad 上可以按屏幕原生像素运行，也可以按相同比例将宽高各缩至 80% 或 50%。系统和已安装的软件由使用者自行提供。

## macOS ARM64 · Windows 98 SE 简体中文

本分支为 Apple Silicon Mac 适配简体中文 Windows 98 第二版。请从 [lilmik/neo98 的 macos-arm64-zh-cn 分支](https://github.com/lilmik/neo98/tree/macos-arm64-zh-cn) 构建。下方上游发行版的下载链接指向原版。

1. 按 [简体中文安装与测试指南](docs/MACOS-ARM64-ZH-CN.md) 生成 `build/Neo98.app`。安装器可随应用一起打包。
2. 启动应用，选择自己持有的简体中文 Windows 98 SE 完整版镜像，输入对应的产品密钥。默认系统目录为 `~/Neo98/C`。请将镜像、密钥和安装目录保留在本机。
3. 首次安装使用 QEMU 模拟 x86 PC。安装器先把安装文件复制到临时虚拟硬盘，首次重启时对照原盘校验 CAB。“虚拟盘占用”表示已分配的空间，检测设备时可能长时间不变。QEMU 提供统计时，“本次启动已写入”会累计显示虚拟硬盘的写入量，每次重启后重新计数。
4. 安装后由 [FEXCore](https://github.com/FEX-Emu/FEX)、Unicorn、DOSBox Pure 和 Metal 运行程序。简体中文字体来自你安装的 Windows。可用 macOS 输入法提交中文。默认刷新率为 60 Hz，支持高刷的显示器可在“显示”→“刷新率”中选择“跟随显示器”。部分旧游戏会随刷新率加速，遇到这种情况可以切回 60 Hz。

新版 Metal 后端可以直接读取已完成的共享画面，并在首次清除缓冲时预热常用绘图管线。参阅 [游戏兼容性与跑分](docs/MACOS-GAMES-ZH-CN.md) 和 [1080p、1440p 同机对照与复测方法](docs/METAL-PERFORMANCE.md)。日常游玩建议先保留 60 Hz。

## Linux ARM64 · Windows 98 SE 简体中文

这个 fork 在 [上游 Neo98](https://github.com/horvath456/neo98/tree/9d49fe5) 的基础上增加了 Linux ARM64 支持，已在 Deepin 25 上运行简体中文版 Windows 98 SE。32 位 x86 程序使用 FEXCore，16 位代码按需切换到 Unicorn，DOS 程序使用 DOSBox Pure。图形加速使用 Vulkan。

- [编译、安装、中文输入和图形演示](arm64-linux/README.md)
- [当前进度、实测性能和已知限制](arm64-linux/RESULTS.md)

This fork adds an experimental Linux AArch64 port and Simplified Chinese Windows 98 SE support. Build it from source on Deepin 25 ARM64 with `bash arm64-linux/rebuild.sh`, then run `./neo98-arm64 --setup-linux`. Supply your own licensed installation media and product key. The macOS and Linux x86-64 downloads below are maintained by the upstream project.

![Paint, Explorer, Notepad and the Windows 98 taskbar on a Mac desktop in seamless mode](docs/images/seamless.png)

Neo98 brings the software of the late 90s back to your computer. You install your old Windows 98 CD once. After that, Explorer, Paint and the games you played back then start with a double-click, right next to your other apps.

## Features

- **No virtual PC.** Neo98 implements the core of Windows. On Apple Silicon and ARM64 Linux it translates x86 instructions to ARM at run time. On x86-64 Linux the code runs directly on the processor.
- **The real Windows 98.** Explorer, the Start menu, the dialogs and the system programs come from your own CD and run unchanged, so everything looks and behaves the way you remember it.
- **Seamless mode.** The Windows desktop steps aside and every program gets its own window on your Mac or Linux desktop. Or keep the whole Windows desktop in one window, or in fullscreen.
- **3D games** that use Direct3D 5 to 9, DirectDraw, OpenGL or 3dfx Glide.
- **DOS games and programs**, through DOSBox Pure, with a modem or a network card to [reach the internet](docs/DOS-NETWORK.md).
- **Save states.** Game machines give a game its own window and its own copy of its files, and let you save the game's state at any moment and continue later.
- **At home on your desktop.** Open `.exe` files and CD images from Finder or your file manager, copy and paste between Windows and your other apps, and use any folder as drive D:.
- **Sound, game controllers, the microphone and the internet** for Windows programs.
- **Easy setup.** Choose your CD image and type in your product key; Neo98 installs Windows by itself.

On Linux it looks like this, with the desktop in a window, in seamless mode and in a game:

<table>
<tr>
<td width="33%"><img src="docs/images/linux-desktop-apps.gif" alt="Neo98 on Linux: drawing in Windows 98 Paint next to Notepad on the Windows 98 desktop"></td>
<td width="33%"><img src="docs/images/linux-seamless.gif" alt="Windows 98 Notepad and Calculator as separate windows on a Linux desktop in seamless mode, adding 2 and 3"></td>
<td width="33%"><img src="docs/images/linux-wonderland.gif" alt="Playing the 3D game Wonderland in Neo98 on Linux"></td>
</tr>
</table>

The project is young. Plenty of programs already work, some don't yet. If you run into one that doesn't, please [let me know](#when-something-doesnt-work).

## Getting started

For the ARM64 Linux build, see the [ARM64 setup guide](arm64-linux/README.md#从源码重建). For the upstream packages, you need

- A Mac with Apple Silicon (M1 or newer) and macOS 15 or later, or a 64-bit x86 PC with Linux 5.11 or newer and a desktop with X11 or XWayland (tested on Ubuntu 24.04; 3D games need a Vulkan driver)
- A full Windows 98 Second Edition CD image in English, German, Spanish or, in this fork, Simplified Chinese. An `.iso` file works, and so does an `.iso` inside a `.zip` or `.7z` archive.
- The product key that came with your copy of Windows
- About 2 GB of free disk space

Neo98 contains no Microsoft software. Setup takes everything it needs from your CD image. Everything else comes with the download.

### On the Mac

**1. Install Neo98.** Download `Neo98.dmg` from the [latest release](https://github.com/horvath456/neo98/releases/latest), open it and drag Neo98 into your Applications folder.

**2. Open Neo98.** The first time, macOS asks whether you really want to open an app from the internet. Click **Open**.

**3. Install Windows 98.** The setup assistant appears. Choose your CD image, type in your product key and click **Install**.

<p align="center"><img src="docs/images/setup.png" width="560" alt="The setup assistant asks for the Windows 98 CD image, the product key and the install location"></p>

**4. Let Windows Setup run.** Setup now runs by itself, and you can watch along in the window. Windows restarts a few times on the way. The whole thing takes about 20 minutes.

<p align="center"><img src="docs/images/setup-progress.png" width="560" alt="Windows 98 Setup running inside the Neo98 setup assistant"></p>

When Setup is done, the Windows 98 desktop appears. From now on, Neo98 starts right there.

**Do you still have the Windows of an old PC?** Copy its whole drive C: into a folder on the Mac and choose that folder with **Use existing installation…** in the setup assistant. Neo98 makes its own copy and starts Windows from it, with your programs, files and desktop. The folder itself stays as it is, and you need no CD image and no product key.

### On x86-64 Linux

Download `Neo98-x86_64.AppImage` from the [latest release](https://github.com/horvath456/neo98/releases/latest), make it executable and start it:

```sh
chmod +x Neo98-x86_64.AppImage
./Neo98-x86_64.AppImage                    # opens the setup the first time
./Neo98-x86_64.AppImage --install-launcher # optional: adds Neo98 to your app menu
```

The same package is there as `Neo98-linux-x64.tar.gz`, for a system without FUSE: unpack it and start `NEO98.AppDir/AppRun`.

Setup works the same way as on the Mac: choose your CD image, type in your product key, and Windows installs itself. The package runs on Ubuntu 22.04 and anything newer (glibc 2.35 or later).

<p align="center"><img src="docs/images/linux-desktop.png" width="560" alt="Windows 98 Notepad and Paint inside the Neo98 window on Linux, with its GTK menu bar"></p>

## Using Neo98

**Starting programs.** Double-click a Windows program in Finder, or choose **File → Open program…** in Neo98. The Start menu works too, just like on a real PC.

**Your files.** Drive C: is an ordinary folder on your Mac, `Neo98/C` in your home folder. Copy programs and files into it with Finder. **Machine → Choose drive D:…** turns any folder into drive D:.

**CDs.** Many games want their CD in the drive. Choose **Machine → Mount ISO or folder as CD-ROM…**, or double-click the CD image in Finder.

**Seamless mode.** **View → Seamless** hides the Windows desktop and puts every program in its own window.

**Full screen.** **View → Fullscreen** (Control-Command-F) fills the whole screen, up to the camera housing of a MacBook. The menu bar and the Dock stay hidden there, so the top and the bottom of the Windows desktop can be clicked; Control-Shift-M shows the menu bar and hides it again.

**Refresh rate.** Windows runs at 60 Hz, as games of the time expect. If your monitor shows more, **View → Refresh rate** lets games use it. Set it back to 60 for a game that then runs too fast.

**Game machines.** When you open a game from Finder, Neo98 asks whether to run it normally or in a game machine. A game machine has its own window and keeps the game's files, settings and saves apart from your other programs. **Machine → Save state** (Shift-Command-S) freezes the game exactly where it is, and you can continue from there later.

**The mouse.** Some games capture the mouse pointer. Press Control-Option to get it back.

**On Linux** the commands are in the menu bar of the Neo98 window. Drive D: and CDs are in the **Drives** menu, and **Machine → Release mouse** gets the mouse back. Ctrl+Shift+M opens the machine menu, Ctrl+Shift+S switches seamless mode and F11 fullscreen.

**If Windows no longer starts properly,** for example because of a program that starts with it, choose **Machine → Restart in safe mode**. As in Windows 98 it leaves out the programs that start by themselves and the network, so you can remove the cause; the next restart is a normal one. [docs/SAFE-MODE.md](docs/SAFE-MODE.md) has the details.

**Updates.** Neo98 asks GitHub once a day whether there is a new version, downloads it and installs it the next time you start Neo98. **Check for updates…** in the Neo98 menu (on Linux in the **Help** menu) does it right away, and **Install updates automatically** below it turns it off. Nothing about you or your computer is sent. A new version sometimes cannot load saved states of game machines from the old one; Neo98 asks you first when that would happen to yours. [docs/UPDATES.md](docs/UPDATES.md) has the details.

## Games

Neo98 is tested with a collection of game demos and shareware releases from the late 90s and early 2000s. Here are a few of them:

![Star Wars: Rogue Squadron 3D, Midtown Madness, Max Payne, StarCraft, Age of Empires and Hexen II running in Neo98](docs/images/games.jpg)

## Questions

**How is this different from a virtual machine like 86Box, PCem or UTM?** Those emulate a whole PC and boot Windows on it. Neo98 runs Windows programs directly, as apps on your Mac or Linux desktop, without a virtual PC in between. That makes it fast and lets Windows programs share your desktop, clipboard and files.

**And from Wine?** Wine reimplements all of Windows from scratch and focuses on newer programs. Neo98 uses your own Windows 98, so everything from Explorer to the dialogs is the real thing from 1999, and it is made for the programs and games of that time.

**Do I need my own Windows?** Yes. Neo98 contains no Microsoft software. You need a Windows 98 SE CD image and the product key that came with it.

**Which games run?** Many, including 3D games through Direct3D, OpenGL and 3dfx Glide, and DOS games. See [Games](#games) for a few examples, and please [tell me](https://github.com/horvath456/neo98/issues) about the ones that don't work.

## When something doesn't work

Not every program runs yet, and some run with glitches. If you find one, please [open an issue](https://github.com/horvath456/neo98/issues). Say which program it is, where it came from and what happened. If Neo98 wrote a crash report, attach it; you'll find them in `~/Library/Logs/Neo98/crash-reports` on the Mac and in `~/.local/state/neo98/crash-reports` on Linux. Please don't attach Windows files or your product key.

Some limits you should know about:

- Simplified Chinese requires matching Windows 98 SE installation files. Other editions, upgrade discs and Traditional Chinese have not been validated by this branch.
- Saving a game's state doesn't work in every situation yet.
- The Linux version is newer than the Mac version and has seen fewer programs so far.
- [docs/KNOWN-GAPS.md](docs/KNOWN-GAPS.md) lists what Windows 98 SE does and Neo98 does not do yet, one line each.

## Building from source

### macOS

You need the Xcode Command Line Tools (`xcode-select --install`) and a few packages from [Homebrew](https://brew.sh):

```sh
brew install llvm lld cmake ninja pkg-config sdl2 qemu mtools cabextract tesseract
git clone https://github.com/horvath456/neo98.git
cd neo98
python3 neo98.py app
```

This builds `build/Neo98.app`. The first build fetches and compiles a few dependencies, so give it some time.

### Linux ARM64

The [ARM64 guide](arm64-linux/README.md#从源码重建) lists the build tools, supported hardware and setup steps. The launcher is `./neo98-arm64`.

### Linux x86-64

On Ubuntu 24.04:

```sh
sudo apt install git make clang-18 llvm-18 lld-18 libsdl2-dev libgtk-3-dev \
    cmake python3-venv pkg-config zlib1g-dev xwayland \
    qemu-system-x86 mtools cabextract tesseract-ocr \
    libvulkan-dev libshaderc-dev glslang-tools mesa-vulkan-drivers
git clone https://github.com/horvath456/neo98.git
cd neo98
export NEO98_LLVM_BIN=/usr/lib/llvm-18/bin
python3 neo98.py app --target linux-x64
build/Neo98.AppDir/AppRun
```

This builds the same package as the release, in `build/Neo98.AppDir`.

[docs/BUILDING.md](docs/BUILDING.md) has the details, including running Neo98 from the command line. [ARCHITECTURE.md](ARCHITECTURE.md) explains how Neo98 works inside, and [docs/ARM64-APPS.md](docs/ARM64-APPS.md) shows how to write native ARM64 programs for it.

## License

Neo98 is free software under the GNU General Public License, version 2 or (at your option) any later version. See [COPYING](COPYING).

Neo98 builds on the work of other open source projects; [THIRD_PARTY.md](THIRD_PARTY.md) lists them. Every release links to the source code of the GPL components inside the app.

Neo98 is an independent project and isn't affiliated with Microsoft, which owns the Windows trademark.
