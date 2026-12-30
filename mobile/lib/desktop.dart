// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/foundation.dart' show defaultTargetPlatform;
import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/rendering.dart' show PlatformViewHitTestBehavior;
import 'package:flutter/services.dart';

import 'portrait_controls.dart';
import 'runtime.dart';

const _bar = Color(0xff0e242b);
const _accent = Color(0xff84e5d4);

// A Chinese IME can commit C：、FILE。TXT for the keys C:\FILE.TXT.
// Only normalize punctuation when requested. Leave CJK text untouched.
String halfWidthInput(String value) {
  const symbols = {
    '。': '.',
    '、': '\\',
    '《': '<',
    '》': '>',
    '【': '[',
    '】': ']',
    '‘': "'",
    '’': "'",
    '“': '"',
    '”': '"',
    '\u3000': ' ',
  };
  return String.fromCharCodes(value.runes.map((rune) {
    if (rune >= 0xff01 && rune <= 0xff5e) return rune - 0xfee0;
    return symbols[String.fromCharCode(rune)]?.codeUnitAt(0) ?? rune;
  }));
}

class Desktop extends StatefulWidget {
  const Desktop({super.key, required this.model});
  final RuntimeModel model;
  @override
  State<Desktop> createState() => _DesktopState();
}

class _DesktopState extends State<Desktop> with WidgetsBindingObserver {
  RuntimeModel get model => widget.model;
  final _surface = GlobalKey<_GuestSurfaceState>();
  final _held = <int>{};
  PhysicalKeyboardKey? _soloWin;
  bool _hostTab = false;
  bool _full = false, _shortcuts = true;
  bool _portraitKeys = true, _landscapeKeys = false, _fullscreenKeys = false;
  bool get _vertical =>
      MediaQuery.orientationOf(context) == Orientation.portrait;
  bool get _keyboard => _full
      ? _fullscreenKeys
      : _vertical
          ? _portraitKeys
          : _landscapeKeys;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    model.onOpenStartMenu = _openStartMenu;
    model.onSimulatorPointer = (phase, position, vertical, horizontal) =>
        _surface.currentState
            ?._simulatorPointer(phase, position, vertical, horizontal);
    FocusManager.instance.addEarlyKeyEventHandler(_routeKey);
    if (model.benchmark) {
      _full = true;
      _setChrome();
    }
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    model.onOpenStartMenu = null;
    model.onSimulatorPointer = null;
    _releaseHardware();
    if (_full) {
      _full = false;
      _setChrome();
    }
    FocusManager.instance.removeEarlyKeyEventHandler(_routeKey);
    super.dispose();
  }

  void _releaseHardware() {
    _surface.currentState?._cancelInput();
    _soloWin = null;
    _hostTab = false;
    if (_held.isNotEmpty) model.releaseInput();
    _held.clear();
    if (model.capturing) model.capture(false);
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state != AppLifecycleState.resumed) _releaseHardware();
  }

  void _capture() {
    _surface.currentState?._cancelInput();
    _soloWin = null;
    _hostTab = false;
    _held.clear();
    if (!model.capturing && model.hostReservedKeys) {
      setState(() => _shortcuts = true);
    }
    model.capture(!model.capturing);
  }

  String get _captureStatus {
    final status = !model.supportsPointerLock
        ? '仅捕获键盘'
        : model.pointerLocked
            ? '键鼠已捕获'
            : '键盘已捕获，鼠标未锁定';
    final release = '$status  ·  点捕获按钮释放';
    if (!model.hostReservedKeys) return release;
    return _full
        ? '$release  ·  Win/Alt+Tab 由系统保留，退出全屏后用快捷键'
        : '$release\nWin/Alt+Tab 由系统保留';
  }

  void _setChrome() {
    if (!_full && defaultTargetPlatform == TargetPlatform.android) {
      unawaited(SystemChrome.setEnabledSystemUIMode(SystemUiMode.manual,
          overlays: const [SystemUiOverlay.bottom]));
      return;
    }
    unawaited(SystemChrome.setEnabledSystemUIMode(
        _full ? SystemUiMode.immersiveSticky : SystemUiMode.edgeToEdge));
  }

  void _fullscreen(bool enabled) {
    setState(() {
      _full = enabled;
      _fullscreenKeys = false;
    });
    model.setFullscreen(enabled);
    _setChrome();
  }

  // This button only changes the PC keyboard. Do not attach a platform
  // text editor or ask Android/iPadOS to show a second keyboard.
  void _toggleKeyboard() {
    setState(() {
      if (_full) {
        _fullscreenKeys = !_fullscreenKeys;
      } else if (_vertical) {
        _portraitKeys = !_portraitKeys;
      } else {
        _landscapeKeys = !_landscapeKeys;
      }
    });
  }

  void _toggleShortcuts() => setState(() => _shortcuts = !_shortcuts);

  static final _virtualKeys = <LogicalKeyboardKey, int>{
    LogicalKeyboardKey.escape: 27,
    LogicalKeyboardKey.tab: 9,
    LogicalKeyboardKey.enter: 13,
    LogicalKeyboardKey.numpadEnter: 13,
    LogicalKeyboardKey.backspace: 8,
    LogicalKeyboardKey.delete: 46,
    LogicalKeyboardKey.home: 36,
    LogicalKeyboardKey.end: 35,
    LogicalKeyboardKey.pageUp: 33,
    LogicalKeyboardKey.pageDown: 34,
    LogicalKeyboardKey.arrowLeft: 37,
    LogicalKeyboardKey.arrowUp: 38,
    LogicalKeyboardKey.arrowRight: 39,
    LogicalKeyboardKey.arrowDown: 40,
    LogicalKeyboardKey.insert: 45,
    for (int i = 0; i < 12; ++i)
      LogicalKeyboardKey(LogicalKeyboardKey.f1.keyId + i): 112 + i,
  };

  // HardwareKeyboard calls every registered handler. A handled key could
  // still activate the last focused toolbar button or traverse the controls.
  // Consume guest keys before Flutter dispatches shortcuts to the focus tree.
  KeyEventResult _routeKey(KeyEvent event) =>
      _hardware(event) ? KeyEventResult.handled : KeyEventResult.ignored;

  bool get _acceptsHardware =>
      mounted &&
      model.ready &&
      !model.paused &&
      model.stopped.isEmpty &&
      ModalRoute.of(context)?.isCurrent == true;

  void _openStartMenu() {
    _soloWin = null;
    if (_acceptsHardware) model.key(0x5b);
  }

  bool _hardware(KeyEvent event) {
    final key = event.physicalKey;
    final hid = key.usbHidUsage;
    final usage = hid & 0xffff;
    // Leave Command chords with the host. Only a matching, isolated
    // down/up pair becomes a Windows key tap, including in capture mode.
    if (key != _soloWin || event.synthesized) _soloWin = null;
    if (event is KeyUpEvent && (hid >> 16) == 7 && _held.remove(usage)) {
      model.hardware(usage, false);
      return true;
    }
    if (!_acceptsHardware) {
      _soloWin = null;
      return false;
    }
    final k = HardwareKeyboard.instance;
    if (key == PhysicalKeyboardKey.metaLeft ||
        key == PhysicalKeyboardKey.metaRight) {
      if (model.hostReservedKeys) {
        _soloWin = null;
        return false;
      }
      if (event is KeyDownEvent &&
          !event.synthesized &&
          k.physicalKeysPressed.length == 1) {
        _soloWin = key;
      } else if (event is KeyUpEvent) {
        final tap = _soloWin == key && k.physicalKeysPressed.isEmpty;
        _soloWin = null;
        if (tap) model.key(key == PhysicalKeyboardKey.metaLeft ? 0x5b : 0x5c);
      }
      return false;
    }
    if (k.isMetaPressed) return false;
    if (model.hostReservedKeys &&
        key == PhysicalKeyboardKey.tab &&
        (k.isAltPressed || _hostTab)) {
      _hostTab = event is! KeyUpEvent;
      for (final alt in [0xe2, 0xe6]) {
        if (_held.remove(alt)) model.hardware(alt, false);
      }
      return false;
    }
    if (model.capturing) {
      // Android owns captured HID before Flutter gets a key event. Any
      // remaining system key must be left with the host.
      return !model.hostReservedKeys || (hid >> 16) == 7;
    }
    // Preserve simultaneous physical keys, including left/right modifiers.
    // The Win98 keyboard controller supplies repeats until the real key-up.
    if ((hid >> 16) == 7 &&
        ((usage >= 4 && usage <= 0x65) ||
            (usage >= 0xe0 && usage <= 0xe6 && usage != 0xe3))) {
      if (event is KeyDownEvent && !event.synthesized) {
        _held.add(usage);
        model.hardware(usage, true);
      }
      return true;
    }
    final vk = _virtualKeys[event.logicalKey];
    final modifiers = (k.isShiftPressed ? 1 : 0) |
        (k.isControlPressed ? 2 : 0) |
        (k.isAltPressed ? 4 : 0);
    final down = event is KeyDownEvent || event is KeyRepeatEvent;
    if (vk != null) {
      if (down) model.key(vk, modifiers);
      return true;
    }
    final label = event.logicalKey.keyLabel.toUpperCase();
    if ((modifiers & 6) != 0 &&
        label.length == 1 &&
        label.codeUnitAt(0) < 128) {
      if (down) model.key(label.codeUnitAt(0), modifiers);
      return true;
    }
    if (event.character != null && down) {
      model.type(model.halfWidth
          ? halfWidthInput(event.character!)
          : event.character!);
      return true;
    }
    return false;
  }

  Future<void> _programs([String group = '']) async {
    _releaseHardware();
    final result = await showModalBottomSheet<String>(
      context: context,
      showDragHandle: true,
      isScrollControlled: true,
      useSafeArea: true,
      constraints: const BoxConstraints(maxWidth: 540),
      builder: (context) {
        Widget item(String id, String name, IconData icon,
                {bool sub = false}) =>
            Semantics(
                identifier: 'desktop.$id',
                button: true,
                child: ListTile(
                  leading: Icon(icon, color: const Color(0xff006b65)),
                  title: Text(name,
                      style: const TextStyle(fontWeight: FontWeight.w500)),
                  trailing: sub ? const Icon(Icons.chevron_right) : null,
                  onTap: () => Navigator.pop(context, id),
                ));
        final apps = model.programs.where((p) => p.group == group);
        return SafeArea(
            top: false,
            child: ConstrainedBox(
              constraints: BoxConstraints(
                  maxHeight: MediaQuery.sizeOf(context).height * .8),
              child: ListView(
                  shrinkWrap: true,
                  padding: const EdgeInsets.fromLTRB(8, 0, 8, 12),
                  children: [
                    Padding(
                        padding: const EdgeInsets.fromLTRB(16, 0, 16, 10),
                        child: Text(Program.groups[group] ?? '打开程序',
                            style: Theme.of(context).textTheme.titleLarge)),
                    for (final app in apps)
                      item(app.id, app.name, _icon(app.id, app.group)),
                    if (group.isEmpty)
                      for (final entry in Program.groups.entries)
                        if (model.programs.any((p) => p.group == entry.key))
                          item(entry.key, entry.value, _icon(entry.key),
                              sub: true),
                  ]),
            ));
      },
    );
    if (!mounted || result == null) return;
    if (Program.groups.containsKey(result)) {
      await _programs(result);
    } else {
      model.open(model.programs.firstWhere((p) => p.id == result));
    }
  }

  IconData _icon(String id, [String group = '']) => switch (id) {
        'dos' => Icons.terminal,
        'calc' => Icons.calculate_outlined,
        'paint' => Icons.palette_outlined,
        '3dmark' => Icons.view_in_ar,
        'checks' => Icons.fact_check_outlined,
        'cpu' || 'cpuz' || 'memory' => Icons.memory,
        'demo3d' => Icons.view_in_ar,
        'check' || 'gameFiles' => Icons.terminal,
        'office' => Icons.business_center_outlined,
        'games' => Icons.sports_esports_outlined,
        'web' || 'ie' || 'retrozilla' => Icons.public,
        'excel' => Icons.table_chart_outlined,
        'powerpoint' => Icons.slideshow,
        'outlook' => Icons.mail_outline,
        'access' => Icons.storage,
        'mines' => Icons.flag_outlined,
        _ when group == 'games' => Icons.sports_esports_outlined,
        _ => Icons.description_outlined,
      };

  Widget _button(String id, String label, IconData icon, VoidCallback? action,
          {bool selected = false}) =>
      Semantics(
          container: true,
          identifier: 'desktop.$id',
          enabled: action != null,
          child: Tooltip(
            message: label,
            // Keep hover and accessibility labels. A slow touch near the
            // status bar must reach the button even after the long-press delay.
            triggerMode: TooltipTriggerMode.manual,
            child: IconButton(
              onPressed: action,
              color:
                  selected ? _accent : (_full ? Colors.white70 : Colors.white),
              disabledColor: Colors.white38,
              icon: Icon(icon),
            ),
          ));

  Widget _toolbar(double width) {
    final enabled = model.ready && !model.paused && model.stopped.isEmpty;
    // Leave room for all seven actions on a phone or in a narrow split view.
    final compact = width < 400;
    final actions = <Widget>[
      _button(
          'library', '系统库', Icons.arrow_back_ios_new_rounded, model.library),
      if (width > 540 && (!model.capturing || width >= 820))
        const Text('系统库',
            style: TextStyle(fontWeight: FontWeight.w600, color: Colors.white)),
      if (!compact)
        Expanded(
            child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 12),
                child: model.capturing
                    ? FittedBox(
                        fit: BoxFit.scaleDown,
                        child: Text(_captureStatus,
                            textAlign: TextAlign.center,
                            style: const TextStyle(
                                height: 1.25,
                                color: Colors.white,
                                fontWeight: FontWeight.w600,
                                fontSize: 14)))
                    : Text(model.current?.title ?? 'Neo98',
                        textAlign: TextAlign.center,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: const TextStyle(
                            color: Colors.white,
                            fontWeight: FontWeight.w600,
                            fontSize: 16)))),
      if (model.startupProgram.isEmpty)
        _button('programs', '打开程序', Icons.grid_view_rounded,
            enabled ? _programs : null),
      if (width > 540)
        Semantics(
          identifier: 'desktop.shortcuts',
          expanded: _shortcuts,
          child: Tooltip(
            message: '系统快捷键',
            triggerMode: TooltipTriggerMode.manual,
            child: TextButton.icon(
              onPressed: enabled ? _toggleShortcuts : null,
              style: TextButton.styleFrom(
                foregroundColor: _shortcuts ? _accent : Colors.white,
                disabledForegroundColor: Colors.white38,
              ),
              icon: Icon(_shortcuts ? Icons.expand_less : Icons.expand_more),
              label: const Text('快捷键'),
            ),
          ),
        )
      else
        _button('shortcuts', '系统快捷键', Icons.bolt_rounded,
            enabled ? _toggleShortcuts : null,
            selected: _shortcuts),
      _captureButton(enabled),
      _button('keyboard', '键盘', Icons.keyboard_alt_outlined,
          enabled ? _toggleKeyboard : null,
          selected: _keyboard),
      _button(
          'pause',
          model.paused ? '继续' : '暂停',
          model.paused ? Icons.play_arrow_rounded : Icons.pause_rounded,
          model.stopped.isNotEmpty
              ? null
              : () {
                  _releaseHardware();
                  model.pause(!model.paused);
                }),
      _button('full', '全屏', Icons.fullscreen,
          enabled ? () => _fullscreen(true) : null),
    ];
    return ColoredBox(
      color: _bar,
      child: Padding(
        padding: EdgeInsets.symmetric(horizontal: compact ? 3 : 8, vertical: 3),
        child: Row(
            children: compact
                ? [for (final action in actions) Expanded(child: action)]
                : actions),
      ),
    );
  }

  Widget _captureButton(bool enabled) {
    final target = model.supportsPointerLock ? '键鼠' : '外接键盘';
    final icon = !model.supportsPointerLock
        ? (model.capturing ? Icons.lock_outline : Icons.lock_open_outlined)
        : model.pointerLocked
            ? Icons.lock_outline
            : model.capturing
                ? Icons.keyboard_outlined
                : Icons.mouse_outlined;
    return _button('capture', model.capturing ? '释放$target' : '捕获$target', icon,
        enabled ? _capture : null,
        selected: model.capturing);
  }

  Widget _gameKeys(bool enabled) {
    Widget button(String label, int vk, bool pressed) => FilledButton(
          style: FilledButton.styleFrom(
              minimumSize: const Size(76, 46),
              padding: const EdgeInsets.symmetric(horizontal: 4),
              backgroundColor: pressed
                  ? const Color(0xffc4f9eb)
                  : vk == 13
                      ? _accent
                      : const Color(0xff30454c),
              foregroundColor: pressed || vk == 13 ? _bar : Colors.white,
              shape: RoundedRectangleBorder(
                  borderRadius: BorderRadius.circular(10))),
          onPressed: enabled ? () => model.key(vk) : null,
          child: Text(label, style: TextStyle(fontSize: vk >= 37 ? 22 : 15)),
        );
    return Padding(
        padding: const EdgeInsets.symmetric(vertical: 5),
        child: Row(mainAxisAlignment: MainAxisAlignment.center, children: [
          for (final (label, vk) in const [
            ('←', 37),
            ('↑', 38),
            ('↓', 40),
            ('→', 39),
            ('Esc', 27),
            ('确认', 13),
          ])
            Flexible(
                child: Padding(
                    padding: const EdgeInsets.symmetric(horizontal: 3),
                    child: vk >= 37 && vk <= 40
                        ? HeldArrowKey(
                            model: model,
                            vk: vk,
                            label: label,
                            enabled: enabled,
                            builder: (pressed) => ExcludeFocus(
                                child: IgnorePointer(
                                    child: button(label, vk, pressed))),
                          )
                        : button(label, vk, false))),
        ]));
  }

  Widget _overlay() => ColoredBox(
      color: Colors.black54,
      child: Center(
          child: SingleChildScrollView(
        child: Padding(
            padding: const EdgeInsets.all(20),
            child: Column(mainAxisSize: MainAxisSize.min, children: [
              if (model.stopped.isNotEmpty) ...[
                Text(model.stopped,
                    textAlign: TextAlign.center,
                    style: const TextStyle(color: Colors.white)),
                const SizedBox(height: 16),
                Semantics(
                  identifier: 'desktop.power',
                  child: FilledButton.icon(
                    onPressed: model.busy || model.current == null
                        ? null
                        : () => model.launch(model.current!),
                    icon: const Icon(Icons.power_settings_new),
                    label: const Text('开机'),
                  ),
                ),
                const SizedBox(height: 8),
                OutlinedButton(
                    style:
                        OutlinedButton.styleFrom(foregroundColor: Colors.white),
                    onPressed: model.library,
                    child: const Text('返回系统库')),
              ] else if (model.paused)
                FilledButton.icon(
                    onPressed: () => model.pause(false),
                    icon: const Icon(Icons.play_arrow),
                    label: const Text('继续运行'))
              else ...[
                const CircularProgressIndicator(color: _accent),
                const SizedBox(height: 18),
                const Text('正在启动 Windows 98',
                    style: TextStyle(color: Colors.white, fontSize: 16)),
              ],
            ])),
      )));

  @override
  Widget build(BuildContext context) {
    final blocked = model.paused || !model.ready || model.stopped.isNotEmpty;
    final vertical = _vertical;
    final window = MediaQuery.sizeOf(context);
    final portrait = !_full && vertical;
    // The selected desktop defines the monitor. Games may switch scanout
    // modes, but that must never resize the toolbar, keys or trackpad.
    final output = model.desktopSize;
    final gestures =
        model.touchAsMouse ? '按住左键拖动    Shift + F10 打开菜单' : '轻点左键    长按右键';
    return AnnotatedRegion<SystemUiOverlayStyle>(
        value: SystemUiOverlayStyle.light,
        child: Scaffold(
          backgroundColor: _bar,
          resizeToAvoidBottomInset: false,
          body: SafeArea(
              maintainBottomViewPadding: portrait,
              top: !_full,
              bottom: !_full,
              left: !_full,
              right: !_full,
              child: LayoutBuilder(builder: (context, box) {
                final controls = _keyboard && box.maxHeight > 180;
                final useFullSlot = _full || !vertical;
                final surface = IgnorePointer(
                  ignoring: blocked,
                  child: GuestSurface(
                      key: _surface,
                      model: model,
                      alignTop: portrait || controls),
                );
                const viewportKey = ValueKey('desktop.viewport');
                final content = Stack(fit: StackFit.expand, children: [
                  const ColoredBox(color: Colors.black),
                  if (model.texture >= 0 && !model.frame.isEmpty)
                    if (useFullSlot)
                      SizedBox.expand(key: viewportKey, child: surface)
                    else
                      Align(
                        alignment: Alignment.topCenter,
                        child: AspectRatio(
                          key: viewportKey,
                          aspectRatio: output.aspectRatio,
                          child: surface,
                        ),
                      ),
                  if (blocked) _overlay(),
                  if (_full && model.capturing)
                    IgnorePointer(
                        child: SafeArea(
                            minimum: const EdgeInsets.all(12),
                            child: Align(
                              alignment: Alignment.topCenter,
                              child: _CaptureHint(
                                  key: ValueKey(model.pointerLocked),
                                  label: _captureStatus),
                            ))),
                  if (_full) _fullscreenTools(!blocked),
                ]);
                // Keep the regular portrait monitor at its selected aspect.
                // Other modes only reserve keyboard space on explicit request.
                const toolbarHeight = kMinInteractiveDimension + 6;
                final available = box.maxHeight - (_full ? 0.0 : toolbarHeight);
                final shortcuts =
                    _shortcuts && !_full && !blocked && available > 190;
                var height = portrait
                    ? math.min(
                        box.maxWidth / output.aspectRatio, available * .69)
                    : available - math.min(380.0, available * .44);
                if (controls &&
                    !_vertical &&
                    !model.benchmark &&
                    box.maxWidth > 0) {
                  // Preserve desktop width. Where possible leave at least
                  // 480 guest lines and 230 logical pixels for the PC keys.
                  final width = model.resolution.size(model.panel).width;
                  final minimum = box.maxWidth * 480 / width;
                  height = math.max(height, math.min(minimum, available - 230));
                }
                // Measure the final flex slot, including changes to the
                // shortcut row and safe area. Never feed guest frame size
                // back into the resolution calculation.
                final screen = LayoutBuilder(builder: (context, bounds) {
                  final area = bounds.biggest;
                  WidgetsBinding.instance.addPostFrameCallback((_) {
                    if (mounted && model.desktop) {
                      model.orient(vertical, window,
                          landscapeViewport: vertical ? null : area);
                    }
                  });
                  return content;
                });
                final desktop = Column(children: [
                  if (!_full && !portrait) _toolbar(box.maxWidth),
                  if (controls)
                    SizedBox(height: height, child: screen)
                  else
                    Expanded(child: screen),
                  if (portrait) _toolbar(box.maxWidth),
                  if (controls)
                    Expanded(
                      child: blocked
                          ? const SizedBox.shrink()
                          : PortraitControls(
                              model: model,
                              shortcuts:
                                  shortcuts && available - height >= 190),
                    )
                  else if (shortcuts)
                    SystemShortcuts(onSend: model.key),
                  if (!controls && !_full && model.startupProgram == 'elemarts')
                    _gameKeys(!blocked)
                  else if (!controls && !_full && !shortcuts)
                    Padding(
                        padding: const EdgeInsets.symmetric(
                            vertical: 9, horizontal: 12),
                        child: FittedBox(
                            fit: BoxFit.scaleDown,
                            child: Text(
                                '${Resolution.dimensions(output)}    ·    $gestures    双指缩放与平移',
                                style: const TextStyle(
                                    color: Color(0xffbdd1d6), fontSize: 12)))),
                ]);
                return Listener(
                    onPointerDown: (_) => _soloWin = null,
                    onPointerSignal: (_) => _soloWin = null,
                    child: desktop);
              })),
        ));
  }

  Widget _fullscreenTools(bool enabled) => SafeArea(
        minimum: const EdgeInsets.all(10),
        child: Align(
          alignment: Alignment.centerRight,
          child: FittedBox(
            fit: BoxFit.scaleDown,
            child: Listener(
              key: const ValueKey('desktop.floatingTools'),
              behavior: HitTestBehavior.opaque,
              child: Material(
                color: const Color(0x591b353e),
                elevation: 0,
                shape: RoundedRectangleBorder(
                  borderRadius: BorderRadius.circular(20),
                  side: const BorderSide(color: Colors.white12),
                ),
                clipBehavior: Clip.antiAlias,
                child: Column(mainAxisSize: MainAxisSize.min, children: [
                  _button('keyboard', '键盘', Icons.keyboard_alt_outlined,
                      enabled ? _toggleKeyboard : null,
                      selected: _keyboard),
                  _captureButton(enabled),
                  _button('restore', '退出全屏', Icons.fullscreen_exit,
                      () => _fullscreen(false)),
                ]),
              ),
            ),
          ),
        ),
      );
}

class _CaptureHint extends StatefulWidget {
  const _CaptureHint({required super.key, required this.label});
  final String label;
  @override
  State<_CaptureHint> createState() => _CaptureHintState();
}

class _CaptureHintState extends State<_CaptureHint> {
  Timer? _hide;
  bool _visible = true;
  @override
  void initState() {
    super.initState();
    _hide = Timer(
        const Duration(seconds: 3), () => setState(() => _visible = false));
  }

  @override
  void dispose() {
    _hide?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => AnimatedOpacity(
      opacity: _visible ? 1 : 0,
      duration: const Duration(milliseconds: 160),
      child: DecoratedBox(
          decoration: BoxDecoration(
              color: Colors.black87, borderRadius: BorderRadius.circular(16)),
          child: Padding(
              padding: const EdgeInsets.symmetric(vertical: 7, horizontal: 14),
              child: Text(widget.label,
                  style: const TextStyle(color: Colors.white, fontSize: 13)))));
}

/// Map the current guest picture, including DOS mode switches, into a
/// viewport. Keep coordinates relative to the displayed picture.
class GuestSurface extends StatefulWidget {
  const GuestSurface({super.key, required this.model, this.alignTop = false});
  final RuntimeModel model;
  final bool alignTop;
  @override
  State<GuestSurface> createState() => _GuestSurfaceState();
}

class _GuestSurfaceState extends State<GuestSurface> {
  final Map<int, Offset> _touches = {};
  Size _area = Size.zero, _picture = Size.zero;
  double _zoom = 1, _baseZoom = 1, _distance = 0;
  Offset _offset = Offset.zero, _anchor = Offset.zero, _start = Offset.zero;
  bool _drag = false, _multi = false, _right = false;
  int _contactButton = kPrimaryMouseButton;
  int? _mouse;
  bool _relayedRight = false;
  late bool _wasCapturing;
  Timer? _hold, _release;
  Offset? _pressed;
  Offset? _panelTouch;

  @override
  void initState() {
    super.initState();
    _wasCapturing = widget.model.capturing;
    widget.model.addListener(_captureChanged);
  }

  @override
  void didUpdateWidget(GuestSurface oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (oldWidget.model != widget.model) {
      oldWidget.model.removeListener(_captureChanged);
      widget.model.addListener(_captureChanged);
      _captureChanged();
    }
  }

  void _captureChanged() {
    // Cancel pending input at the notification, before the next frame's
    // layout. A long-press timer can otherwise fire ahead of that layout.
    if (_wasCapturing != widget.model.capturing) {
      _wasCapturing = widget.model.capturing;
      _cancelInput();
    }
    if (widget.model.pointerLocked && _mouse != null) {
      _up();
      _mouse = null;
    }
  }

  Rect get _fitted {
    final fit =
        math.min(_area.width / _picture.width, _area.height / _picture.height);
    final size = _picture * (fit * _zoom);
    final align = widget.alignTop && size.height <= _area.height
        ? Alignment.topCenter
        : Alignment.center;
    return align.inscribe(size, Offset.zero & _area);
  }

  Rect get rect => _fitted.shift(_offset);

  void _send(Offset pos, int mask) {
    if (_area.isEmpty || _picture.isEmpty) return;
    final box = rect;
    final p = pos - box.topLeft;
    // Fractional viewport heights can put an exact pixel boundary a few
    // floating-point steps below its integer coordinate after a pinch.
    const epsilon = 1e-9;
    widget.model.pointer((p.dx * _picture.width / box.width + epsilon).floor(),
        (p.dy * _picture.height / box.height + epsilon).floor(), mask);
    _pressed = mask != 0 ? pos : null;
  }

  void _up() {
    _release?.cancel();
    if (_pressed != null) _send(_pressed!, 0);
  }

  void _press(int mask) {
    // Match a single direct touch with the relay's hover in whole-panel
    // coordinates. Wait until this contact actually becomes a press.
    final panel = _panelTouch;
    _panelTouch = null;
    if (panel != null && mask == kPrimaryMouseButton) {
      widget.model.calibrateSimulator(panel);
    }
    _send(_start, mask);
  }

  void _click(int mask) {
    _up();
    _press(mask);
    // Tracking controls in Office and old menus sample the button state
    // inside their own loop. Give the guest a turn before the release.
    _release = Timer(const Duration(milliseconds: 75), _up);
  }

  void _cancelRight() {
    if (!_relayedRight) return;
    _relayedRight = false;
    _up();
  }

  void _cancelInput() {
    _hold?.cancel();
    _up();
    _touches.clear();
    _mouse = null;
    _relayedRight = false;
    _panelTouch = null;
    _drag = _multi = _right = false;
  }

  // Device Hub omits mouse-only input in touch mode. The relay supplies
  // normalized view coordinates. Use the actual Flutter hit target so a
  // sheet, control or letterbox can never forward input to the guest.
  void _simulatorPointer(
      SimulatorPointer phase, Offset normalized, int vertical, int horizontal) {
    if (_mouse != null || _touches.isNotEmpty) return;
    if (phase == SimulatorPointer.cancel) {
      _cancelRight();
      return;
    }
    final passive =
        phase == SimulatorPointer.hover || phase == SimulatorPointer.wheel;
    if (phase == SimulatorPointer.rightDown || passive) {
      if (_relayedRight || _pressed != null) return;
    } else if (!_relayedRight) {
      return; // No press on this surface owns this drag or release.
    }
    final model = widget.model;
    if (!normalized.isFinite ||
        !model.ready ||
        model.paused ||
        model.pointerLocked ||
        model.stopped.isNotEmpty ||
        ModalRoute.of(context)?.isCurrent != true) {
      _cancelRight();
      return;
    }
    final view = View.of(context);
    final size = view.physicalSize / view.devicePixelRatio;
    final global = normalized.scale(size.width, size.height);
    final box = context.findRenderObject() as RenderBox;
    final local = box.globalToLocal(global);
    final hit = HitTestResult();
    WidgetsBinding.instance.hitTestInView(hit, global, view.viewId);
    if (!rect.contains(local) ||
        !hit.path.any((entry) => entry.target == box)) {
      _cancelRight();
      return;
    }
    if (passive) {
      _send(local, 0);
      if (phase == SimulatorPointer.wheel) model.scroll(vertical, horizontal);
      return;
    }
    _relayedRight = phase != SimulatorPointer.rightUp;
    _send(local, _relayedRight ? kSecondaryMouseButton : 0);
  }

  void _down(PointerDownEvent e) {
    _cancelRight();
    if (e.kind == PointerDeviceKind.mouse) {
      if (widget.model.pointerLocked ||
          !rect.contains(e.localPosition) ||
          (e.buttons & 7) == 0 ||
          _touches.isNotEmpty) {
        return;
      }
      _up();
      _mouse = e.pointer;
      _send(e.localPosition, e.buttons & 7);
      return;
    }
    if (_mouse != null) return;
    _up();
    _touches[e.pointer] = e.localPosition;
    _hold?.cancel();
    if (_touches.length == 1) {
      _start = e.localPosition;
      _panelTouch = e.kind == PointerDeviceKind.touch ? e.position : null;
      // A simulated contact may carry a button. Keep it from down to up,
      // even if the final event no longer includes the button mask.
      final buttons = e.buttons & 7;
      _contactButton = widget.model.touchAsMouse && buttons != 0
          ? buttons
          : kPrimaryMouseButton;
      _drag = _right = _multi = false;
      if (!rect.contains(_start)) return;
      _send(_start, 0);
      if (widget.model.touchAsMouse) {
        // Defer only until this touch packet is complete. A simulated
        // two-finger pinch can then cancel the press before Windows sees it.
        _hold = Timer(Duration.zero, () {
          _drag = true;
          _press(_contactButton);
        });
      } else {
        _hold = Timer(const Duration(milliseconds: 500), () {
          _right = true;
          _click(kSecondaryMouseButton);
        });
      }
    } else if (_touches.length == 2) {
      _multi = true;
      final p = _touches.values.toList();
      _distance = math.max(1.0, (p.first - p.last).distance);
      _baseZoom = _zoom;
      _anchor = ((p.first + p.last) / 2 - rect.center) / _zoom;
    }
  }

  void _move(PointerMoveEvent e) {
    if (_mouse == e.pointer) {
      if (!widget.model.pointerLocked) _send(e.localPosition, e.buttons & 7);
      return;
    }
    if (!_touches.containsKey(e.pointer)) return;
    _touches[e.pointer] = e.localPosition;
    if (_multi) {
      if (_touches.length != 2) return;
      final p = _touches.values.toList();
      setState(() {
        _zoom = (_baseZoom * (p.first - p.last).distance / _distance)
            .clamp(1, 5)
            .toDouble();
        final delta = (p.first + p.last) / 2 - _fitted.center - _anchor * _zoom;
        final dx = math.max(0.0, (rect.width - _area.width) / 2);
        final dy = math.max(0.0, (rect.height - _area.height) / 2);
        _offset = Offset(delta.dx.clamp(-dx, dx), delta.dy.clamp(-dy, dy));
      });
      return;
    }
    if (_right || !rect.contains(_start)) return;
    if (!_drag && (e.localPosition - _start).distance > 5) {
      _hold?.cancel();
      _drag = true;
      _press(_contactButton);
    }
    if (_drag) _send(e.localPosition, _contactButton);
  }

  void _end(PointerEvent e) {
    if (e.pointer == _mouse) {
      _mouse = null;
      if (!widget.model.pointerLocked) _send(e.localPosition, 0);
      _pressed = null;
      return;
    }
    if (_touches.remove(e.pointer) == null) return;
    _hold?.cancel();
    if (_multi || _right) return;
    if (_drag) {
      _send(e.localPosition, 0);
    } else if (e is PointerUpEvent && rect.contains(_start)) {
      _click(_contactButton);
    }
  }

  @override
  void dispose() {
    widget.model.removeListener(_captureChanged);
    _hold?.cancel();
    _up();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) =>
      LayoutBuilder(builder: (context, constraints) {
        if (_area != constraints.biggest || _picture != widget.model.frame) {
          // Never complete a tap at an unrelated location after a mode switch.
          _hold?.cancel();
          _release?.cancel();
          _touches.clear();
          _mouse = null;
          _relayedRight = false;
          if (_pressed != null) widget.model.trackpad(0, 0, 0);
          _pressed = null;
          _area = constraints.biggest;
          _picture = widget.model.frame;
          _zoom = 1;
          _offset = Offset.zero;
        }
        if (_area.isEmpty) return const SizedBox.shrink();
        final zoomPercent = (_zoom * 100).round();
        return Listener(
          behavior: HitTestBehavior.opaque,
          onPointerDown: _down,
          onPointerMove: _move,
          onPointerCancel: _end,
          onPointerUp: _end,
          onPointerHover: (e) {
            if (!widget.model.pointerLocked &&
                rect.contains(e.localPosition) &&
                _pressed == null &&
                _touches.isEmpty) {
              _send(e.localPosition, 0);
            }
          },
          onPointerSignal: (event) {
            if (event is PointerScrollEvent &&
                !widget.model.pointerLocked &&
                rect.contains(event.localPosition)) {
              if (_pressed == null) _send(event.localPosition, 0);
              widget.model.scroll((-event.scrollDelta.dy * 6).round(),
                  (event.scrollDelta.dx * 6).round());
            }
          },
          child: Stack(clipBehavior: Clip.hardEdge, children: [
            Positioned.fromRect(
                rect: rect,
                child: Semantics(
                  identifier: 'desktop.screen',
                  image: true,
                  label: 'Windows 98 桌面，${Resolution.dimensions(_picture)}'
                      '${zoomPercent > 100 ? '，缩放 $zoomPercent%' : ''}',
                  value: widget.model.window,
                  child: widget.model.screenPlane
                      ? UiKitView(
                          key: ValueKey(widget.model.texture),
                          viewType: 'org.neo98/screen',
                          hitTestBehavior:
                              PlatformViewHitTestBehavior.transparent)
                      : Texture(
                          textureId: widget.model.texture,
                          filterQuality: FilterQuality.none),
                )),
          ]),
        );
      });
}
