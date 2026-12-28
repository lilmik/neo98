// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#import <Foundation/Foundation.h>

namespace HostText
{
inline NSDictionary<NSString *, NSString *> *SimplifiedChineseTexts()
{
    static NSDictionary<NSString *, NSString *> *const texts = @{
        @"About Neo98" :
            @"关于 Neo98",
        @"Check for updates …" :
            @"检查更新…",
        @"Checking for updates …" :
            @"正在检查更新…",
        @"Install Neo98 %@ …" :
            @"安装 Neo98 %@…",
        @"Download Neo98 %@ …" :
            @"下载 Neo98 %@…",
        @"Install updates automatically" :
            @"自动安装更新",
        @"Neo98 asks GitHub once a day for a new version and installs it the next time it starts." :
            @"Neo98 每天向 GitHub 检查一次更新，在下次启动时安装新版本。",
        @"Settings …" :
            @"设置…",
        @"Quit Neo98" :
            @"退出 Neo98",
        @"File" :
            @"文件",
        @"Open program …" :
            @"打开程序…",
        @"DOS program settings …" :
            @"DOS 程序设置…",
        @"Configure another DOS file …" :
            @"配置其他 DOS 文件…",
        @"Edit" :
            @"编辑",
        @"Cut" :
            @"剪切",
        @"Copy" :
            @"拷贝",
        @"Paste" :
            @"粘贴",
        @"Machine" :
            @"虚拟机",
        @"Restart" :
            @"重新启动",
        @"Restart (guest not responding)" :
            @"重新启动（Windows 无响应）",
        @"Restart in safe mode" :
            @"以安全模式重新启动",
        @"Write crash report" :
            @"生成崩溃报告",
        @"Pause" :
            @"暂停",
        @"Pause when Neo98 loses focus" :
            @"Neo98 切到后台时暂停",
        @"Save state" :
            @"保存状态",
        @"Load latest state" :
            @"载入最近的状态",
        @"States …" :
            @"管理存档…",
        @"States are available only in a game machine." :
            @"仅独立游戏机支持保存状态。",
        @"A state is being loaded." :
            @"正在载入存档。",
        @"The game has exited." :
            @"游戏已退出。",
        @"Cannot save a state while DOS and Windows programs are running together." :
            @"同时运行 DOS 和 Windows 程序时无法保存状态。",
        @"Release mouse (Ctrl+Option)" :
            @"释放鼠标（Ctrl+Option）",
        @"Mouse released (click the window to capture it)" :
            @"鼠标已释放（点按窗口重新捕获）",
        @"Send Ctrl+Alt+Delete" :
            @"发送 Ctrl+Alt+Delete",
        @"Mount ISO or folder as CD-ROM …" :
            @"将 ISO 镜像或文件夹载入光驱…",
        @"Eject CD-ROM" :
            @"弹出光盘",
        @"No CD-ROM mounted" :
            @"未装入光盘",
        @"Choose drive D: …" :
            @"选取 D 盘…",
        @"D: not mounted" :
            @"未挂载 D 盘",
        @"Serial ports" :
            @"串口",
        @"disconnected" :
            @"已断开",
        @"Microphone in Windows" :
            @"在 Windows 中使用麦克风",
        @"Windows programs record through your Mac's microphone. macOS asks for permission on first use." :
            @"允许 Windows 程序使用 Mac 麦克风录音。首次使用时，macOS 会请求授权。",
        @"Network" :
            @"网络",
        @"Internet connected" :
            @"连接互联网",
        @"Allow LAN connections" :
            @"允许局域网连接",
        @"Applies to newly opened game ports. Restart running game servers." :
            @"对新打开的游戏端口生效。请重新启动正在运行的游戏服务器。",
        @"Wi-Fi in Windows" :
            @"在 Windows 中使用 Wi-Fi",
        @"Windows shows your Mac's Wi-Fi in the system tray and lets you select networks." :
            @"在 Windows 系统托盘中显示 Mac 的 Wi-Fi，并允许选择网络。",
        @"Network adapter: %@" :
            @"网络适配器 %@",
        @"View" :
            @"显示",
        @"Scale 1x" :
            @"原始大小",
        @"Scale 2x" :
            @"放大两倍",
        @"Refresh rate" :
            @"刷新率",
        @"Same as the monitor (%@ Hz)" :
            @"跟随显示器（%@ Hz）",
        @"Fullscreen" :
            @"全屏",
        @"Seamless" :
            @"无缝模式",
        @"Taskbar in seamless mode" :
            @"在无缝模式中显示任务栏",
        @"One Mac window per guest window" :
            @"每个 Windows 窗口使用独立的 Mac 窗口",
        @"Show desktop icons" :
            @"显示桌面图标",
        @"One Dock icon per program" :
            @"在程序坞中为每个程序显示图标",
        @"Mouse wheel scrolls the focused window (Windows 98 behavior)" :
            @"用滚轮滚动焦点窗口（Windows 98 的默认方式）",
        @"Window" :
            @"窗口",
        @"Minimize" :
            @"最小化",
        @"Start menu" :
            @"开始菜单",
        @"Windows 98 applications on your Apple silicon Mac." :
            @"在搭载 Apple 芯片的 Mac 上运行 Windows 98 应用程序。",
        @"Choose" :
            @"选取",
        @"Cancel" :
            @"取消",
        @"Close" :
            @"关闭",
        @"Later" :
            @"稍后",
        @"Mount an ISO image or folder as a CD-ROM" :
            @"将 ISO 镜像或文件夹载入光驱",
        @"Choose a folder for drive D:" :
            @"为 D 盘选取文件夹",
        @"Open a program or document in Windows 98" :
            @"在 Windows 98 中打开程序或文档",
        @"Choose a DOS program or PIF" :
            @"选取 DOS 程序或 PIF 文件",
        @"Serial port COM%@" :
            @"串口 COM%@",
        @"Connect to a TCP endpoint (tcp:HOST:PORT) or a Mac serial device (/dev/cu.NAME). The connection opens when a program opens the port." :
            @"连接到 TCP 地址（tcp:主机:端口）或 Mac 串口设备（/dev/cu.NAME）。程序打开端口时才会建立连接。",
        @"Apply" :
            @"应用",
        @"Disconnected" :
            @"已断开",
        @"Could not run the DOS program" :
            @"无法运行 DOS 程序",
        @"Could not mount CD-ROM" :
            @"无法装入光盘",
        @"The selected file or folder is inaccessible. The CD was not changed." :
            @"无法访问所选文件或文件夹。已保留原光盘。",
        @"Another fullscreen app is not supported" :
            @"无法同时运行多个全屏应用",
        @"Neo98 does not currently support multiple fullscreen games. Exit fullscreen in the running game, then open the other app again." :
            @"请先让正在运行的游戏退出全屏，再打开另一个应用。",
        @"Game machines" :
            @"独立游戏机",
        @"New game machine for a program …" :
            @"为程序新建独立游戏机…",
        @"New game machine for the foreground program" :
            @"为前台程序新建独立游戏机",
        @"New game machine for \"%@\" …" :
            @"为“%@”新建独立游戏机…",
        @"%@ (running)" :
            @"%@（运行中）",
        @"Program: %@" :
            @"程序 %@",
        @"1 saved state" :
            @"1 份存档",
        @"%@ saved states" :
            @"%@ 份存档",
        @"Bring to front" :
            @"置于前台",
        @"Start" :
            @"启动",
        @"Show in Finder" :
            @"在访达中显示",
        @"Create desktop launcher" :
            @"创建桌面启动器",
        @"Delete …" :
            @"删除…",
        @"Delete" :
            @"删除",
        @"Ask when opening from Finder" :
            @"从访达打开时询问",
        @"Choose a program for the game machine" :
            @"为独立游戏机选取程序",
        @"Choose the game's executable on drive C:. The game machine runs only this program and keeps its saved files separate." :
            @"选取 C 盘上的游戏程序。独立游戏机只运行这个程序，并单独保存游戏数据。",
        @"Open \"%@\"" :
            @"打开“%@”",
        @"Normally, this program runs alongside other Windows 98 programs.\n\nA game machine gives it a separate window, private saves, pause controls and saved states." :
            @"通常，此程序与其他 Windows 98 程序一起运行。\n\n使用独立游戏机，可以在单独的窗口中运行，独立保存游戏数据，并使用暂停和存档功能。",
        @"Open normally" :
            @"正常打开",
        @"Open as game machine" :
            @"在独立游戏机中打开",
        @"Do not show this dialog again" :
            @"不再显示此对话框",
        @"Multiple game machines for \"%@\"" :
            @"“%@”有多台独立游戏机",
        @"Which one should start?" :
            @"要启动哪一台？",
        @"New game machine" :
            @"新建独立游戏机",
        @"A separate machine for %@.\n\nIt runs only this program in its own window. It reads the main machine's drive C: and keeps the game's saved files in the game machine." :
            @"为 %@ 创建独立游戏机。\n\n它在单独的窗口中运行这个程序，读取主虚拟机的 C 盘，并独立保存游戏数据。",
        @"Game machine name" :
            @"独立游戏机名称",
        @"Create" :
            @"创建",
        @"Delete game machine \"%@\"?" :
            @"要删除独立游戏机“%@”吗？",
        @"This deletes its drive C: and everything the game saved there: saves, settings and high scores." :
            @"将删除它的 C 盘及所有游戏数据，包括进度、设置和最高得分。",
        @"Its saved state will also be deleted." :
            @"还将删除这台游戏机的存档。",
        @"Its %@ saved states will also be deleted." :
            @"还将删除这台游戏机的 %@ 份存档。",
        @"The main machine and the game installed there are unchanged." :
            @"主虚拟机和其中安装的游戏会保留。",
        @"Game machine \"%@\" created" :
            @"已创建独立游戏机“%@”",
        @"Game machine not created" :
            @"未能创建独立游戏机",
        @"Game machine not started" :
            @"未能启动独立游戏机",
        @"Game machine not deleted" :
            @"未能删除独立游戏机",
        @"Launcher not created" :
            @"未能创建启动器",
        @"No drive letter is available for the program's folder." :
            @"没有可分配给程序文件夹的盘符。",
        @"A game machine requires the game's executable file (.exe or .com)." :
            @"请选择游戏的可执行文件（.exe 或 .com）。",
        @"No program is in the foreground." :
            @"没有正在前台运行的程序。",
        @"The program must be on one of the machine's drives, such as drive C:." :
            @"程序必须位于虚拟机的某个驱动器上，例如 C 盘。",
        @"The game machine is still running. Close it first." :
            @"独立游戏机仍在运行，请先关闭它。",
        @"Neo98 %@ is ready" :
            @"Neo98 %@ 已准备就绪",
        @"Neo98 %@ is available" :
            @"Neo98 %@ 已可供下载",
        @"Windows closes and starts again in the new version. Save your work first." :
            @"Windows 将关闭并在新版本中重新启动。请先保存工作。",
        @"It was not installed yet." :
            @"此版本尚未安装。",
        @"Restart and install" :
            @"重新启动并安装",
        @"Install at the next start" :
            @"下次启动时安装",
        @"Open the download page" :
            @"打开下载页面",
        @"Skip this version" :
            @"跳过此版本",
        @"Another Neo98 is running" :
            @"另一个 Neo98 正在运行",
        @"Close the other game machines first. The update is installed when Neo98 next starts." :
            @"请先关闭其他独立游戏机。Neo98 将在下次启动时安装更新。",
        @"Updates" :
            @"更新",
        @"The update helper of Neo98 did not start." :
            @"Neo98 更新助手未能启动。",
        @"Another Neo98 is downloading an update right now." :
            @"另一个 Neo98 正在下载更新。",
        @"No update was installed" :
            @"未安装更新",
        @"Neo98 is up to date" :
            @"Neo98 已是最新版本",
        @"Version %@ is the newest one." :
            @"%@ 已是最新版本。",
        @"Settings" :
            @"设置",
        @"Machine folder" :
            @"虚拟机文件夹",
        @"Drive C" :
            @"C 盘",
        @"Drive %@" :
            @"%@ 盘",
        @"no media" :
            @"未装入介质",
        @"Scale" :
            @"缩放",
        @"Logs" :
            @"日志",
        @"Settings file" :
            @"设置文件",
        @"(none)" :
            @"（无）",
        @"connected" :
            @"已连接",
        @"Change drives, CD-ROM, scale and networking in the menu bar. Settings are saved here. A new machine folder takes effect after restarting the machine." :
            @"在菜单栏中更改驱动器、光盘、缩放和网络设置。设置保存在这里。更改虚拟机文件夹后，需要重新启动虚拟机。",
        @"Choose another machine folder …" :
            @"选取其他虚拟机文件夹…",
        @"Choose another machine folder" :
            @"选取其他虚拟机文件夹",
        @"Machine folder changed" :
            @"已更改虚拟机文件夹",
        @"%@ will be drive C: after the next machine restart." :
            @"下次重新启动虚拟机后，将使用 %@ 作为 C 盘。",
        @"This Windows 98 has to be imported first" :
            @"请先导入此 Windows 98 系统",
        @"After restarting, the assistant will offer to copy it into a machine of its own." :
            @"重新启动后，安装助理会将它复制到独立的虚拟机中。",
        @"This folder has no Windows 98 installation" :
            @"此文件夹中没有安装 Windows 98",
        @"After restarting, the assistant will help you set up Windows in this folder." :
            @"重新启动后，安装助理会帮助你在此文件夹中安装 Windows。",
        @"Restart now" :
            @"立即重新启动",
        @"Undo" :
            @"撤销",
        @"Redo" :
            @"重做",
        @"Select All" :
            @"全选",
        @"Set up Neo98" :
            @"设置 Neo98",
        @"Install Windows 98" :
            @"安装 Windows 98",
        @"Import Windows 98" :
            @"导入 Windows 98",
        @"Use a full Windows 98 SE ISO, ZIP or 7z in Simplified Chinese, English, German or Spanish. To import a copy of drive C:, choose “Use existing installation…”." :
            @"支持简体中文、英文、德文或西班牙文的 Windows 98 SE 完整版镜像（ISO、ZIP 或 7z）。要从旧电脑导入，请点按“使用现有系统…”，选取 C 盘副本。",
        @"Neo98 copies the installation. The original stays as it is." :
            @"Neo98 将复制此系统，原文件保持不变。",
        @"Windows Setup will restart several times." :
            @"Windows 安装期间会多次重新启动。首次安装需要模拟旧式电脑，可能需要几十分钟。",
        @"Windows 98 SE image, choose a file or drop it here:" :
            @"选取 Windows 98 SE 镜像，或将文件拖到这里",
        @"ISO, ZIP or 7z file" :
            @"ISO、ZIP 或 7z 文件",
        @"Choose…" :
            @"选取…",
        @"Product key:" :
            @"产品密钥",
        @"25-character product key" :
            @"25 位产品密钥",
        @"Install location:" :
            @"安装位置",
        @"Check again" :
            @"重新检查",
        @"Open Windows programs with Neo98" :
            @"使用 Neo98 打开 Windows 程序",
        @"Use existing installation…" :
            @"使用现有系统…",
        @"Quit" :
            @"退出",
        @"Install" :
            @"安装",
        @"Show details" :
            @"显示详细信息",
        @"Hide details" :
            @"隐藏详细信息",
        @"Ready to install." :
            @"可以开始安装。",
        @"Missing: %@" :
            @"缺少 %@",
        @"%@ will open when Windows 98 is ready." :
            @"Windows 98 就绪后将打开 %@。",
        @"Choose a Windows 98 SE image" :
            @"选取 Windows 98 SE 镜像",
        @"Choose an install location" :
            @"选取安装位置",
        @"Choose an existing installation" :
            @"选取已经安装的系统",
        @"No Windows 98 installation found in: %@. Choose the folder that contains the WINDOWS folder." :
            @"在 %@ 中找不到 Windows 98。请选择包含 WINDOWS 文件夹的目录。",
        @"Choose an install location that has no Windows yet." :
            @"请选择尚未安装 Windows 的位置。",
        @"Import this Windows 98 installation?" :
            @"要导入此 Windows 98 系统吗？",
        @"Neo98 copies %@ to %@ and starts Windows from the copy. The original stays as it is." :
            @"Neo98 将把 %@ 复制到 %@，然后从副本启动 Windows。原文件保持不变。",
        @"Import" :
            @"导入",
        @"Could not create the folder: %@" :
            @"无法创建文件夹 %@",
        @"Starting the import…" :
            @"正在开始导入…",
        @"Choose a Windows 98 SE ISO, ZIP or 7z file." :
            @"请选择 Windows 98 SE 的 ISO、ZIP 或 7z 文件。",
        @"Choose an install location." :
            @"请选择安装位置。",
        @"Some required tools are missing. Run in Terminal: %@, then click \"Check again\"." :
            @"缺少安装工具。请在终端中运行 %@，然后点按“重新检查”。",
        @"Enter the 25-character product key." :
            @"请输入 25 位产品密钥。",
        @"Starting installation…" :
            @"正在启动安装程序…",
        @"Could not create the preview folder." :
            @"无法创建预览文件夹。",
        @"Could not start Python: %@" :
            @"无法启动 Python，详情为 %@",
        @"Import cancelled." :
            @"已取消导入。",
        @"Installation cancelled." :
            @"已取消安装。",
        @"Windows Setup did not accept the product key. Check it and click Install again." :
            @"Windows 安装程序未接受产品密钥。请检查密钥，再点按“安装”。",
        @"Import failed. %@" :
            @"导入失败。%@",
        @"Installation failed. %@" :
            @"安装失败。%@",
        @"Cancelling…" :
            @"正在取消…",
        @"checking the ISO" :
            @"正在校验 ISO 镜像",
        @"staging the verified WIN98 files on the virtual hard disk" :
            @"正在将已校验的 WIN98 文件复制到虚拟硬盘",
        @"preparing the installation disk" :
            @"正在准备安装磁盘",
        @"starting headless Windows 98 installation" :
            @"正在启动 Windows 98 安装程序",
        @"DOS started" :
            @"DOS 已启动",
        @"installation CD found" :
            @"已找到安装光盘",
        @"C: made bootable" :
            @"C 盘已可启动",
        @"Windows Setup started" :
            @"Windows 安装程序已启动",
        @"Windows reached the first desktop" :
            @"Windows 已首次进入桌面",
        @"guest reboot; restarting QEMU" :
            @"Windows 正在重新启动",
        @"user information confirmed" :
            @"已确认用户信息",
        @"license accepted" :
            @"已接受许可协议",
        @"product key confirmed" :
            @"已确认产品密钥",
        @"start wizard finished" :
            @"首次启动向导已完成",
        @"date and time confirmed" :
            @"已确认日期和时间",
        @"%@ min elapsed" :
            @"已用 %@ 分钟",
        @"%@ MiB disk space used" :
            @"虚拟盘占用 %@ MiB",
        @"%@ MiB written since boot" :
            @"本次启动已写入 %@ MiB",
        @"copying the installation into %@" :
            @"正在将系统文件复制到 %@",
        @"importing the registry and generating assets" :
            @"正在导入注册表并生成资源",
        @"recording checksums" :
            @"正在记录文件校验值",
        @"copying Windows 98" :
            @"正在复制 Windows 98",
        @"preparing Windows 98" :
            @"正在准备 Windows 98",
        @"Windows 98 ready in %@" :
            @"Windows 98 已在 %@ 中安装完成",
    };
    return texts;
}
} // namespace HostText
