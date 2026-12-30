// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';

/// Platform messages carry state and input. The platform texture owns each
/// frame. No Windows data, paths on the host or image bytes go through Dart.
abstract interface class RuntimePort {
  void listen(Future<void> Function(String method, Object? value)? callback);
  Future<Object?> call(String method, [Object? arguments]);
}

class ChannelPort implements RuntimePort {
  static const _channel = MethodChannel('org.neo98/mobile');

  @override
  void listen(Future<void> Function(String, Object?)? callback) {
    _channel.setMethodCallHandler(callback == null
        ? null
        : (call) => callback(call.method, call.arguments));
  }

  @override
  Future<Object?> call(String method, [Object? arguments]) =>
      _channel.invokeMethod<Object?>(method, arguments);
}

class Machine {
  Machine(Map info)
      : id = info['id'] as String,
        title = info['title'] as String,
        language = info['language'] as String,
        bytes = info['bytes'] as int,
        elementalArts = info['elementalArts'] == true;
  final bool elementalArts;
  final String id, title, language;
  final int bytes;
  String get edition =>
      const {
        'CN': '简体中文',
        'TW': '繁體中文',
        'EN': 'English',
        'DE': 'Deutsch',
        'ES': 'Español',
      }[language] ??
      'Windows 98 SE';
  String get storage => bytes < 1024 * 1024 * 1024
      ? '${(bytes / 1048576).toStringAsFixed(0)} MB'
      : '${(bytes / 1073741824).toStringAsFixed(1)} GB';
}

enum Resolution {
  classic('800 × 600'),
  standard('1024 × 768'),
  half('50%'),
  scaled('80%'),
  native('原生分辨率');

  const Resolution(this.key);
  final String key;
  Size size(Size panel, {bool portrait = false}) {
    if (this == half && portrait && panel.shortestSide >= 1280) {
      // One guest pixel covers two physical pixels. Round to a whole 4:3
      // block on panels whose short edge isn't a multiple of eight.
      final unit = (panel.shortestSide / 8).roundToDouble();
      return Size(unit * 4, unit * 3);
    }
    final factor = switch (this) { half => 0.5, scaled => 0.8, _ => 1.0 };
    return switch (this) {
      classic => const Size(800, 600),
      standard => const Size(1024, 768),
      _ => Size((panel.width * factor).roundToDouble(),
          (panel.height * factor).roundToDouble()),
    };
  }

  String label(Size panel, {bool portrait = false}) {
    final s = size(panel, portrait: portrait);
    if (this == classic || this == standard) return key;
    if (this == half && portrait && panel.shortestSide >= 1280) {
      return '${dimensions(s)}（竖屏 4∶3）';
    }
    return '${dimensions(s)}（${this == native ? '原生' : key}）';
  }

  static String dimensions(Size s) =>
      '${s.width.toInt()} × ${s.height.toInt()}';
  static List<Resolution> supported(Size panel) {
    final seen = <Size>{};
    return values.where((r) {
      final s = r.size(panel);
      return s.width >= 640 &&
          s.height >= 480 &&
          s.longestSide <= 4096 &&
          s.width <= math.max(panel.width, 800) &&
          s.height <= math.max(panel.height, 600) &&
          (r == native || (s != panel && seen.add(s)));
    }).toList();
  }
}

class Program {
  const Program(this.id, this.name, this.file, [this.group = '']);
  final String id, name, file, group;
  static const _office = 'Program Files/Microsoft Office/Office10/';
  static const groups = {
    'office': 'Office XP',
    'web': '浏览器',
    'games': '游戏',
    'checks': '系统测试'
  };
  static const all = [
    Program('calc', '计算器', 'WINDOWS/CALC.EXE'),
    Program('notepad', '记事本', 'WINDOWS/NOTEPAD.EXE'),
    Program('dos', 'MS-DOS 方式', 'WINDOWS/COMMAND.COM'),
    Program('3dmark', '3DMark2000',
        'Program Files/MadOnion.com/3DMark2000/3DMark2000.exe'),
    Program('paint', '画图', 'Program Files/Accessories/MSPAINT.EXE'),
    Program('wordpad', '写字板', 'Program Files/Accessories/WORDPAD.EXE'),
    Program('word', 'Word', '${_office}WINWORD.EXE', 'office'),
    Program('excel', 'Excel', '${_office}EXCEL.EXE', 'office'),
    Program('powerpoint', 'PowerPoint', '${_office}POWERPNT.EXE', 'office'),
    Program('access', 'Access', '${_office}MSACCESS.EXE', 'office'),
    Program('frontpage', 'FrontPage', '${_office}FRONTPG.EXE', 'office'),
    Program('outlook', 'Outlook', '${_office}OUTLOOK.EXE', 'office'),
    Program('retrozilla', 'RetroZilla',
        'Program Files/RetroZilla/retrozilla.exe', 'web'),
    Program('ie', 'Internet Explorer',
        'Program Files/Internet Explorer/IEXPLORE.EXE', 'web'),
    Program('swd', '轩辕剑', 'D:/SWD/Play.bat', 'games'),
    Program('swd2', '轩辕剑贰', 'D:/SWD2/SWD2.EXE', 'games'),
    Program('swda', '轩辕剑外传·枫之舞', 'D:/SWDA/SWDA.EXE', 'games'),
    Program('elemarts', '魔法少年', 'Elemarts/FT.exe', 'games'),
    Program(
        'elemartsSetup', '魔法少年设置', 'WINDOWS/Desktop/游戏/魔法少年设置.lnk', 'games'),
    Program('ekd', '三国志英杰传（DOS）', 'D:/EKD/REKO3.COM', 'games'),
    Program('pal98', '仙剑奇侠传98', 'PAL98/PAL.EXE', 'games'),
    Program('shin', '蜡笔小新（粤语）', 'D:/CHANGOO/SHIN.exe', 'games'),
    Program('shintw', '蜡笔小新（台配国语）', 'D:/SHINTW/SHIN.exe', 'games'),
    Program('mines', '扫雷', 'WINDOWS/winmine.exe', 'games'),
    Program('sol', '纸牌', 'WINDOWS/sol.exe', 'games'),
    Program('freecell', '空当接龙', 'WINDOWS/freecell.exe', 'games'),
    Program('hearts', '红心大战', 'WINDOWS/mshearts.exe', 'games'),
    Program('check', '系统检查', 'N98TEST/CHECK.BAT', 'checks'),
    Program('memory', '内存检查', 'N98TEST/MEMORY.BAT', 'checks'),
    Program('gameFiles', '游戏检查', 'N98TEST/GAMES.BAT', 'checks'),
    Program('cpu', 'x86 检查', 'N98TEST/CPU98.EXE', 'checks'),
    Program('cpuz', 'CPU-Z', 'N98TEST/CPUZ/cpuz.exe', 'checks'),
    Program('demo3d', 'Direct3D 演示', 'N98TEST/DEMO3D.EXE', 'checks'),
    Program('guide', '使用说明', 'N98TEST/README.TXT', 'checks'),
  ];
}

// The simulator uses one-based phase numbers on the existing simulatorRight
// channel. Wheel deltas are already in Windows units (120 per notch).
enum SimulatorPointer { rightDown, rightDrag, rightUp, cancel, hover, wheel }

enum CpuMode { auto, reuse, fallback }

class RuntimeModel extends ChangeNotifier {
  RuntimeModel(this.port);
  final RuntimePort port;
  VoidCallback? onOpenStartMenu;
  void Function(SimulatorPointer, Offset, int, int)? onSimulatorPointer;
  List<Machine> machines = [];
  List<Program> programs = [];
  Size panel = const Size(800, 600), frame = Size.zero;
  Resolution resolution = Resolution.classic;
  CpuMode? cpuMode;
  int texture = -1;
  bool screenPlane = false;
  bool supportsDisplayChoice = false;
  String startupProgram = '';
  String active = '', window = '', stopped = '', error = '';
  bool halfWidth = false;
  bool supportsPointerLock = true;
  bool hostReservedKeys = false;
  bool touchAsMouse = false;
  bool _simulatorCalibration = false;
  int volume = 100;
  bool muted = false;
  // Keep the tablet key indicator across keyboard removal and rotation.
  bool tabletCaps = false;
  bool capturing = false, pointerLocked = false;
  int compatibility = 7;
  bool get continuousArrows => compatibility & 1 != 0;
  bool portrait = false;
  bool loaded = false,
      desktop = false,
      paused = false,
      ready = false,
      busy = false;
  double? progress;
  bool _disposed = false;
  List<String> _flags = [];
  bool get inspect => _flags.contains("--test-inspect");
  bool get benchmark => _flags.contains('--test-mark');
  Machine? get current => machines.where((m) => m.id == active).firstOrNull;
  bool get canSetResolution => active.isEmpty || stopped.isNotEmpty;
  bool get canSetCompatibility => canSetResolution && !busy;
  bool get supportsCpuModeSwitch =>
      cpuMode == CpuMode.auto || cpuMode == CpuMode.reuse;
  bool get canSetCpuMode => canSetResolution && !busy && supportsCpuModeSwitch;
  bool _fullscreen = false;
  Size _window = Size.zero;
  Size? _landscapeViewport;

  Size get desktopSize {
    final normal = resolution.size(panel, portrait: portrait && !benchmark);
    final viewport = _landscapeViewport;
    if (!portrait && !benchmark && viewport != null && !viewport.isEmpty) {
      // Keep the selected pixel density unless a short window would put
      // Windows below its 480-line minimum. Never stretch a game frame.
      final ratio = viewport.aspectRatio;
      final width = math
          .max(normal.width, (480 * ratio).roundToDouble())
          .clamp(640.0, 4096.0)
          .toDouble();
      return Size(width,
          (width / ratio).roundToDouble().clamp(480.0, 4096.0).toDouble());
    }
    if (!_fullscreen || !portrait || benchmark || _window.isEmpty) {
      return normal;
    }
    // Fixed modes retain their width. Percentage modes follow the short
    // edge of the panel. Fit the actual app window, including split view.
    final width = switch (resolution) {
      Resolution.classic || Resolution.standard => normal.width,
      _ => resolution.size(panel).shortestSide,
    };
    final ratio = _window.aspectRatio;
    final w = math
        .min(width, (4096 * ratio).floorToDouble())
        .clamp(640.0, 4096.0)
        .toDouble();
    return Size(w, (w / ratio).roundToDouble().clamp(480.0, 4096.0).toDouble());
  }

  void setFullscreen(bool value) {
    if (_disposed || _fullscreen == value) return;
    final before = desktopSize;
    _fullscreen = value;
    _resizeFrom(before);
  }

  void orient(bool value, Size window, {Size? landscapeViewport}) {
    if (_disposed ||
        (value == portrait &&
            window == _window &&
            landscapeViewport == _landscapeViewport)) {
      return;
    }
    final before = desktopSize;
    portrait = value;
    _landscapeViewport = landscapeViewport;
    _window = window;
    _resizeFrom(before);
  }

  void _resizeFrom(Size before) {
    final after = desktopSize;
    if (!canSetResolution && after != before) {
      _send('resize', [after.width.toInt(), after.height.toInt()]);
    }
    _refresh();
  }

  @override
  void dispose() {
    _disposed = true;
    port.listen(null);
    super.dispose();
  }

  void _refresh() {
    if (!_disposed) notifyListeners();
  }

  Future<void> _event(String method, Object? value) async {
    switch (method) {
      case 'simulatorRight':
        if (!touchAsMouse) return;
        switch (value) {
          case [int phase, num x, num y] when phase >= 1 && phase <= 5:
            onSimulatorPointer?.call(SimulatorPointer.values[phase - 1],
                Offset(x.toDouble(), y.toDouble()), 0, 0);
          case [6, num x, num y, int vertical, int horizontal]
              when vertical != 0 || horizontal != 0:
            onSimulatorPointer?.call(SimulatorPointer.wheel,
                Offset(x.toDouble(), y.toDouble()), vertical, horizontal);
        }
        return;
      case 'openStartMenu':
        onOpenStartMenu?.call();
        return;
      case 'volume':
        _volume(value);
      case 'capture':
        final state = value as Map;
        capturing = state['enabled'] == true && ready && !paused;
        pointerLocked =
            supportsPointerLock && capturing && state['locked'] == true;
      case 'frame':
        _frame(value as Map);
      case 'textureFallback':
        screenPlane = false;
      case 'ready':
        ready = true;
      case 'stopped':
      case 'reboot':
        capturing = pointerLocked = false;
        stopped = value.toString();
        ready = false;
        paused = false;
        texture = -1;
        if (method == 'reboot' && current != null) {
          await launch(current!);
        }
      case 'progress':
        progress = (value as num).toDouble();
      default:
        return;
    }
    _refresh();
  }

  void _volume(Object? value) {
    if (value case {'level': int level, 'muted': bool mute}) {
      volume = level.clamp(0, 100);
      muted = mute;
    }
  }

  void _frame(Map data) {
    frame = Size(
        (data['width'] as num).toDouble(), (data['height'] as num).toDouble());
    window = data['window'] as String? ?? '';
    halfWidth = data['halfWidth'] == true;
  }

  void _state(Object? value) {
    final data = value as Map;
    _volume(data['volume']);
    final settings = data['compatibility'];
    compatibility =
        settings is int && settings >= 0 && settings <= 7 ? settings : 7;
    // Older hosts already report the actual lock in capture callbacks.
    supportsPointerLock = data['supportsPointerLock'] != false;
    hostReservedKeys = data['hostReservedKeys'] == true;
    if (!supportsPointerLock) pointerLocked = false;
    machines = (data['machines'] as List).cast<Map>().map(Machine.new).toList();
    final physical = (data['panel'] as List).cast<int>();
    panel = Size(physical.first.toDouble(), physical.last.toDouble());
    final choices = Resolution.supported(panel);
    resolution = choices.firstWhere((e) => e.key == data['resolution'],
        orElse: () => panel.shortestSide >= 1280 &&
                panel.aspectRatio < 1.8 &&
                choices.contains(Resolution.half)
            ? Resolution.half
            : choices.first);
    cpuMode = switch (data['cpuMode']) {
      'auto' => CpuMode.auto,
      'reuse' => CpuMode.reuse,
      'fallback' => CpuMode.fallback,
      _ => null,
    };
    active = data['active'] as String;
    startupProgram = data['startupProgram'] as String? ?? '';
    texture = data['texture'] as int;
    screenPlane = data['screenPlane'] == true;
    supportsDisplayChoice = data['supportsDisplayChoice'] == true;
    programs = Program.all
        .where((p) => (data['programs'] as List).contains(p.id))
        .toList();
    _frame(data);
    paused = data['paused'] == true;
    ready = data['ready'] == true;
    stopped = data['stopped'] as String? ?? '';
    _flags = (data['test'] as List? ?? []).cast<String>();
    // Touchscreen UI tests exercise the physical iPad gesture policy.
    touchAsMouse =
        data['touchAsMouse'] == true && !_flags.contains('--test-touchscreen');
    _simulatorCalibration =
        touchAsMouse && data['simulatorCalibration'] == true;
    if (_flags.contains('--test-classic')) resolution = Resolution.classic;
    if (_flags.contains('--test-default')) resolution = Resolution.standard;
    if (_flags.contains('--test-native')) resolution = Resolution.native;
    if (_flags.contains('--test-80')) resolution = Resolution.scaled;
    if (_flags.contains('--test-50')) resolution = Resolution.half;
  }

  Future<void> _operation(Future<void> Function() body) async {
    if (busy) return;
    busy = true;
    error = '';
    _refresh();
    try {
      await body();
    } on PlatformException catch (e) {
      error = e.message ?? '操作未能完成';
    } on MissingPluginException {
      error = '当前平台尚未接入 Neo98 运行层。';
    } finally {
      busy = false;
      progress = null;
      _refresh();
    }
  }

  Future<void> initialize() async {
    port.listen(_event);
    await _operation(() async {
      _state(await port.call('state'));
      desktop = active.isNotEmpty && !paused;
    });
    loaded = true;
    _refresh();
    if (_flags.contains('--test-import')) await importSystem();
    if (_flags.contains('--test-start') &&
        machines.isNotEmpty &&
        error.isEmpty) {
      if (_flags.contains('--test-elemarts')) {
        final games = machines.where((machine) => machine.elementalArts);
        if (games.isNotEmpty) await launch(games.first, program: 'elemarts');
      } else {
        await launch(machines.first);
      }
    }
  }

  Future<void> importSystem() => _operation(() async {
        final status = await port.call('import');
        if (status != null) _state(status);
      });
  Future<void> remove(Machine machine) => _operation(() async {
        if (machine.id != active) _state(await port.call('remove', machine.id));
      });
  void cancelImport() => _send('cancelImport');
  void setResolution(Resolution value) {
    if (!canSetResolution) return;
    resolution = value;
    _send('resolution', value.key);
    _refresh();
  }

  Future<void> setScreenPlane(bool direct) async {
    if (!supportsDisplayChoice || direct == screenPlane || busy) return;
    await _operation(() async {
      screenPlane = await port.call('screenPlane', direct) == true;
    });
  }

  Future<void> setCompatibility(int value) async {
    if (!canSetCompatibility ||
        value == compatibility ||
        value < 0 ||
        value > 7) {
      return;
    }
    await _operation(() async {
      _state(await port.call('compatibility', value));
    });
  }

  Future<void> setCpuMode(CpuMode value) async {
    if (!canSetCpuMode || value == CpuMode.fallback || value == cpuMode) return;
    await _operation(() async {
      _state(await port.call('cpuMode', value.name));
    });
  }

  Future<void> launch(Machine machine, {String? program}) =>
      _operation(() async {
        final size = desktopSize;
        _state(await port.call('start', {
          'id': machine.id,
          if (program != null) 'program': program,
          'width': size.width.toInt(),
          'height': size.height.toInt(),
          'programs': {for (final p in Program.all) p.id: p.file},
        }));
        desktop = true;
        if (desktopSize != size) {
          _send('resize',
              [desktopSize.width.toInt(), desktopSize.height.toInt()]);
        }
      });
  void library() {
    orient(portrait, _window);
    setFullscreen(false);
    desktop = false;
    if (stopped.isEmpty) {
      pause(true);
    } else {
      _refresh();
    }
  }

  void pause(bool on) {
    if (on) capturing = pointerLocked = false;
    paused = on;
    _send('pause', on);
    _refresh();
  }

  void _send(String method, [Object? args]) {
    if (!_disposed) unawaited(port.call(method, args));
  }

  void open(Program program) {
    if (ready && !paused && programs.contains(program)) {
      _send('program', program.id);
    }
  }

  void pointer(int x, int y, int mask) {
    if (paused || stopped.isNotEmpty || frame.isEmpty) return;
    _send('pointer', [
      x.clamp(0, frame.width.toInt() - 1),
      y.clamp(0, frame.height.toInt() - 1),
      mask
    ]);
  }

  void calibrateSimulator(Offset point) {
    if (!_simulatorCalibration ||
        !ready ||
        paused ||
        pointerLocked ||
        stopped.isNotEmpty ||
        !point.isFinite) {
      return;
    }
    _send('simulatorCalibration', [point.dx, point.dy]);
  }

  void capture(bool enabled) {
    if (enabled && (!ready || paused || stopped.isNotEmpty)) return;
    // The host reports the actual pointer lock independently of our request.
    _send('capture', enabled);
  }

  void releaseInput() => _send('releaseInput');

  void hardware(int usage, bool down) {
    if (!ready || paused || capturing || stopped.isNotEmpty) return;
    _send('hardware', [usage, down ? 1 : 0]);
  }

  void arrow(int vk, bool down) {
    if (vk < 37 || vk > 40) return;
    if (down && (!ready || paused || stopped.isNotEmpty)) return;
    _send('arrow', [vk, down ? 1 : 0]);
  }

  void scroll(int vertical, int horizontal, {bool fromTouch = false}) {
    // Under pointer lock the native host already forwards physical wheels.
    // Direct two-finger gestures are produced only by Flutter.
    if (!ready ||
        paused ||
        (pointerLocked && !fromTouch) ||
        stopped.isNotEmpty) {
      return;
    }
    _send('scroll', [vertical, horizontal]);
  }

  // Resolve relative movement on the Windows thread, where the cursor may
  // also have moved via a screen tap, ClipCursor or SetCursorPos.
  void trackpad(int dx, int dy, int mask) {
    if (!ready || paused || stopped.isNotEmpty || frame.isEmpty) return;
    _send('trackpad', [dx, dy, mask]);
  }

  void key(int vk, [int flags = 0]) {
    if (flags == 0x200 || (!paused && stopped.isEmpty)) {
      _send('key', [vk, flags]);
    }
  }

  void type(String text) {
    if (paused || stopped.isNotEmpty) return;
    final lines =
        text.replaceAll('\r\n', '\n').replaceAll('\r', '\n').split('\n');
    for (int i = 0; i < lines.length; ++i) {
      if (i > 0) key(13);
      if (lines[i].isNotEmpty) _send('text', lines[i]);
    }
  }
}
