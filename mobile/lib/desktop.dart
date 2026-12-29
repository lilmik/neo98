// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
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

class _DesktopState extends State<Desktop> {
  RuntimeModel get model => widget.model;
  static const _empty = TextEditingValue(
      text: '\u200b', selection: TextSelection.collapsed(offset: 1));
  final _editor = TextEditingController.fromValue(_empty);
  String _committed = _empty.text;
  final _focus = FocusNode();
  bool _keyboard = false, _ctrl = false, _alt = false, _full = false;
  bool? _forceHalfWidth;
  Alignment _exitPosition = Alignment.centerRight;
  bool get _halfWidth => _forceHalfWidth ?? model.halfWidth;
  String _input(String text) => _halfWidth ? halfWidthInput(text) : text;

  @override
  void initState() {
    super.initState();
    _editor.addListener(_commit);
    HardwareKeyboard.instance.addHandler(_hardware);
    if (model.benchmark) {
      _full = true;
      _setChrome();
    }
  }

  @override
  void dispose() {
    if (_full) {
      _full = false;
      _setChrome();
    }
    HardwareKeyboard.instance.removeHandler(_hardware);
    _editor.dispose();
    _focus.dispose();
    super.dispose();
  }

  void _setChrome() {
    unawaited(SystemChrome.setEnabledSystemUIMode(
        _full ? SystemUiMode.immersiveSticky : SystemUiMode.edgeToEdge));
  }

  void _fullscreen(bool enabled) {
    if (_keyboard) _toggleKeyboard();
    setState(() => _full = enabled);
    _setChrome();
  }

  void _toggleKeyboard() {
    setState(() {
      _keyboard = !_keyboard;
      _forceHalfWidth = null;
      _ctrl = false;
      _alt = false;
    });
    if (_keyboard) {
      _committed = _empty.text;
      _editor.value = _empty;
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted && _keyboard) _focus.requestFocus();
      });
    } else {
      _focus.unfocus();
    }
  }

  void _key(int vk, [int modifiers = 0]) {
    model.key(vk, modifiers | (_ctrl ? 2 : 0) | (_alt ? 4 : 0));
    if (_ctrl || _alt) {
      setState(() {
        _ctrl = false;
        _alt = false;
      });
    }
  }

  // iOS can send several successive editing snapshots before receiving a
  // Dart reply. Clearing on every callback replays earlier keystrokes. Keep
  // the committed state and forward just the changed suffix after composition.
  void _commit() {
    final state = _editor.value;
    if (!_keyboard ||
        !state.composing.isCollapsed ||
        state.text == _committed) {
      return;
    }
    final previous = _committed;
    _committed = state.text;
    var shared = 0;
    while (shared < previous.length &&
        shared < state.text.length &&
        previous.codeUnitAt(shared) == state.text.codeUnitAt(shared)) {
      shared++;
    }
    if (shared > 0 &&
        shared < previous.length &&
        (previous.codeUnitAt(shared - 1) & 0xfc00) == 0xd800) {
      shared--;
    }
    final removed =
        previous.substring(shared).replaceAll('\u200b', '').runes.length;
    for (var i = 0; i < removed; i++) {
      _key(8);
    }
    if (state.text.isEmpty && previous == _empty.text) _key(8);
    var text = _input(state.text.substring(shared).replaceAll('\u200b', ''));
    // iOS may commit the shortcut and the next menu accelerator together.
    // A latched modifier applies to one key, regardless of edit boundaries.
    if ((_ctrl || _alt) && RegExp('^[A-Za-z0-9]').hasMatch(text)) {
      _key(text[0].toUpperCase().codeUnitAt(0));
      text = text.substring(1);
    }
    if (text.isNotEmpty) model.type(text);
    if (state.text.isEmpty || state.text.length > 4096) {
      _committed = _empty.text;
      _editor.value = _empty;
    }
  }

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

  bool _hardware(KeyEvent event) {
    if (!mounted ||
        !model.ready ||
        model.paused ||
        model.stopped.isNotEmpty ||
        ModalRoute.of(context)?.isCurrent != true ||
        !_editor.value.composing.isCollapsed) {
      return false;
    }
    final k = HardwareKeyboard.instance;
    if (k.isMetaPressed) return false;
    final vk = _virtualKeys[event.logicalKey];
    final modifiers = (k.isShiftPressed ? 1 : 0) |
        (k.isControlPressed ? 2 : 0) |
        (k.isAltPressed ? 4 : 0);
    final down = event is KeyDownEvent || event is KeyRepeatEvent;
    if (vk != null) {
      if (down) _key(vk, modifiers);
      return true;
    }
    final label = event.logicalKey.keyLabel.toUpperCase();
    if ((modifiers & 6) != 0 &&
        label.length == 1 &&
        label.codeUnitAt(0) < 128) {
      if (down) _key(label.codeUnitAt(0), modifiers);
      return true;
    }
    if (!_keyboard && event.character != null && down) {
      model.type(_input(event.character!));
      return true;
    }
    return false;
  }

  Future<void> _programs([String group = '']) async {
    if (_keyboard) _toggleKeyboard();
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
                      item(app.id, app.name, _icon(app.id)),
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

  IconData _icon(String id) => switch (id) {
        'dos' => Icons.terminal,
        'calc' => Icons.calculate_outlined,
        'paint' => Icons.palette_outlined,
        '3dmark' => Icons.view_in_ar,
        'checks' => Icons.fact_check_outlined,
        'cpu' || 'memory' => Icons.memory,
        'demo3d' => Icons.view_in_ar,
        'check' || 'gameFiles' => Icons.terminal,
        'office' => Icons.business_center_outlined,
        'games' || 'elemarts' => Icons.sports_esports_outlined,
        'web' || 'ie' || 'retrozilla' => Icons.public,
        'excel' => Icons.table_chart_outlined,
        'powerpoint' => Icons.slideshow,
        'outlook' => Icons.mail_outline,
        'access' => Icons.storage,
        'mines' => Icons.flag_outlined,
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
              color: selected ? _accent : Colors.white,
              disabledColor: Colors.white38,
              icon: Icon(icon),
            ),
          ));

  Widget _toolbar() {
    final enabled = model.ready && !model.paused && model.stopped.isEmpty;
    return ColoredBox(
        color: _bar,
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 8, vertical: 3),
          child: Row(children: [
            _button('library', '系统库', Icons.arrow_back_ios_new_rounded,
                model.library),
            if (MediaQuery.sizeOf(context).width > 540)
              const Text('系统库',
                  style: TextStyle(
                      fontWeight: FontWeight.w600, color: Colors.white)),
            Expanded(
                child: Padding(
                    padding: const EdgeInsets.symmetric(horizontal: 12),
                    child: Text(
                      model.current?.title ?? 'Neo98',
                      textAlign: TextAlign.center,
                      overflow: TextOverflow.ellipsis,
                      style: const TextStyle(
                          color: Colors.white,
                          fontWeight: FontWeight.w600,
                          fontSize: 16),
                    ))),
            if (model.startupProgram.isEmpty)
              _button('programs', '打开程序', Icons.grid_view_rounded,
                  enabled ? _programs : null),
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
                        if (_keyboard) _toggleKeyboard();
                        model.pause(!model.paused);
                      }),
            _button('full', '全屏', Icons.fullscreen,
                enabled ? () => _fullscreen(true) : null),
          ]),
        ));
  }

  Widget _gameKeys(bool enabled) => Padding(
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
                  child: FilledButton(
                      style: FilledButton.styleFrom(
                          minimumSize: const Size(76, 46),
                          padding: const EdgeInsets.symmetric(horizontal: 4),
                          backgroundColor:
                              vk == 13 ? _accent : const Color(0xff30454c),
                          foregroundColor: vk == 13 ? _bar : Colors.white,
                          shape: RoundedRectangleBorder(
                              borderRadius: BorderRadius.circular(10))),
                      onPressed: enabled ? () => _key(vk) : null,
                      child: Text(label,
                          style: TextStyle(fontSize: vk >= 37 ? 22 : 15))))),
      ]));

  Widget _keys() {
    Widget key(String name, VoidCallback press, [bool? on]) => Padding(
          padding: const EdgeInsets.symmetric(horizontal: 3),
          child: Semantics(
            // Expose each key as a single named button with its latch state.
            // With a nested semantics node VoiceOver reads the label and
            // the selected trait on separate accessibility elements.
            excludeSemantics: true,
            label: name,
            button: true,
            selected: on,
            onTap: press,
            child: TextButton(
                style: TextButton.styleFrom(
                    foregroundColor: on == true ? _bar : Colors.white,
                    backgroundColor:
                        on == true ? _accent : const Color(0xff30454c),
                    minimumSize: const Size(42, 38),
                    padding: const EdgeInsets.symmetric(horizontal: 10),
                    shape: RoundedRectangleBorder(
                        borderRadius: BorderRadius.circular(8))),
                onPressed: press,
                child: Text(name)),
          ),
        );
    return Material(
        color: _bar,
        child: SingleChildScrollView(
            scrollDirection: Axis.horizontal,
            padding: const EdgeInsets.symmetric(horizontal: 7, vertical: 3),
            child: Row(children: [
              key('Ctrl', () => setState(() => _ctrl = !_ctrl), _ctrl),
              key('Alt', () => setState(() => _alt = !_alt), _alt),
              key('半角', () => setState(() => _forceHalfWidth = !_halfWidth),
                  _halfWidth),
              for (final (name, vk) in [
                ('Esc', 27),
                ('Tab', 9),
                ('↵', 13),
                ('←', 37),
                ('↑', 38),
                ('↓', 40),
                ('→', 39),
                ('Del', 46),
                ('Home', 36),
                ('End', 35),
                ('PgUp', 33),
                ('PgDn', 34),
                for (int i = 1; i <= 12; ++i) ('F$i', 111 + i),
              ])
                key(name, () => _key(vk)),
            ])));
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
    final portrait =
        !_full && MediaQuery.orientationOf(context) == Orientation.portrait;
    final picture = model.frame.isEmpty ? model.desktopSize : model.frame;
    return AnnotatedRegion<SystemUiOverlayStyle>(
        value: SystemUiOverlayStyle.light,
        child: Scaffold(
          backgroundColor: _bar,
          body: SafeArea(
              top: !_full,
              bottom: !_full,
              left: !_full,
              right: !_full,
              child: LayoutBuilder(builder: (context, box) {
                final controls = portrait && !_keyboard && box.maxHeight > 260;
                final screen = Stack(fit: StackFit.expand, children: [
                  const ColoredBox(color: Colors.black),
                  if (model.texture >= 0 && !model.frame.isEmpty)
                    IgnorePointer(
                        ignoring: blocked, child: GuestSurface(model: model)),
                  if (_keyboard)
                    Positioned(
                        left: 0,
                        top: 0,
                        width: 2,
                        height: 2,
                        child: IgnorePointer(
                          child: TextField(
                              focusNode: _focus,
                              controller: _editor,
                              maxLines: null,
                              keyboardType: TextInputType.multiline,
                              textInputAction: TextInputAction.newline,
                              enableSuggestions: false,
                              autocorrect: false,
                              enableInteractiveSelection: false,
                              smartQuotesType: SmartQuotesType.disabled,
                              smartDashesType: SmartDashesType.disabled,
                              decoration: null,
                              style: const TextStyle(
                                  color: Colors.transparent, fontSize: 1),
                              showCursor: false),
                        )),
                  if (blocked) _overlay(),
                  if (_full) _exitControl(),
                ]);
                // In portrait the picture's top edge meets the safe area.
                // Let a short split view shrink it just enough to fit the keys.
                final height = math.min(box.maxWidth / picture.aspectRatio,
                    (box.maxHeight - 54) * .69);
                return Column(children: [
                  if (!_full && !portrait) _toolbar(),
                  if (controls)
                    SizedBox(height: height, child: screen)
                  else
                    Expanded(child: screen),
                  if (portrait) _toolbar(),
                  if (_keyboard)
                    _keys()
                  else if (controls)
                    Expanded(
                        child: blocked
                            ? const SizedBox.shrink()
                            : PortraitControls(model: model))
                  else if (!_full && model.startupProgram == 'elemarts')
                    _gameKeys(!blocked)
                  else if (!_full)
                    Padding(
                        padding: const EdgeInsets.symmetric(
                            vertical: 9, horizontal: 12),
                        child: FittedBox(
                            fit: BoxFit.scaleDown,
                            child: Text(
                                '${Resolution.dimensions(picture)}    ·    轻点左键    长按右键    双指缩放与平移',
                                style: const TextStyle(
                                    color: Color(0xffbdd1d6), fontSize: 12)))),
                ]);
              })),
        ));
  }

  // Keep the Windows title-bar buttons usable. Move the control out of
  // the way of the active program without leaving the full-screen view.
  Widget _exitControl() => SafeArea(
        minimum: const EdgeInsets.all(6),
        child: LayoutBuilder(
            builder: (context, constraints) => Align(
                  alignment: _exitPosition,
                  child: GestureDetector(
                    onPanUpdate: (event) {
                      final dx = 2 *
                          event.delta.dx /
                          math.max(constraints.maxWidth - 48, 1);
                      final dy = 2 *
                          event.delta.dy /
                          math.max(constraints.maxHeight - 48, 1);
                      setState(() {
                        _exitPosition = Alignment(
                          (_exitPosition.x + dx).clamp(-1.0, 1.0).toDouble(),
                          (_exitPosition.y + dy).clamp(-1.0, 1.0).toDouble(),
                        );
                      });
                    },
                    child: Material(
                        color: Colors.black38,
                        shape: const CircleBorder(),
                        child: _button('restore', '退出全屏', Icons.fullscreen_exit,
                            () => _fullscreen(false))),
                  ),
                )),
      );
}

/// Map the current guest picture, including DOS mode switches, into a
/// letterboxed viewport. Keep coordinates relative to the zoomed picture.
class GuestSurface extends StatefulWidget {
  const GuestSurface({super.key, required this.model});
  final RuntimeModel model;
  @override
  State<GuestSurface> createState() => _GuestSurfaceState();
}

class _GuestSurfaceState extends State<GuestSurface> {
  final Map<int, Offset> _touches = {};
  Size _area = Size.zero, _picture = Size.zero;
  double _zoom = 1, _baseZoom = 1, _distance = 0;
  Offset _offset = Offset.zero, _anchor = Offset.zero, _start = Offset.zero;
  bool _drag = false, _multi = false, _right = false;
  Timer? _longPress, _release;
  Offset? _pressed;

  Rect get rect {
    final fit =
        math.min(_area.width / _picture.width, _area.height / _picture.height);
    return Rect.fromCenter(
        center: _area.center(Offset.zero) + _offset,
        width: _picture.width * fit * _zoom,
        height: _picture.height * fit * _zoom);
  }

  void _send(Offset pos, int mask) {
    if (_area.isEmpty || _picture.isEmpty) return;
    final box = rect;
    final p = pos - box.topLeft;
    widget.model.pointer((p.dx * _picture.width / box.width).floor(),
        (p.dy * _picture.height / box.height).floor(), mask);
    _pressed = mask != 0 ? pos : null;
  }

  void _up() {
    _release?.cancel();
    if (_pressed != null) _send(_pressed!, 0);
  }

  void _click(Offset pos, int mask) {
    _up();
    _send(pos, mask);
    // Tracking controls in Office and old menus sample the button state
    // inside their own loop. Give the guest a turn before the release.
    _release = Timer(const Duration(milliseconds: 75), _up);
  }

  void _down(PointerDownEvent e) {
    _up();
    _touches[e.pointer] = e.localPosition;
    _longPress?.cancel();
    if (_touches.length == 1) {
      _start = e.localPosition;
      _drag = _right = _multi = false;
      if (!rect.contains(_start)) return;
      _send(_start, 0);
      if (e.kind == PointerDeviceKind.mouse) {
        _drag = true;
        _send(_start, e.buttons & kSecondaryMouseButton != 0 ? 2 : 1);
      } else {
        _longPress = Timer(const Duration(milliseconds: 500), () {
          if (_touches.length == 1 && !_drag && !_multi) {
            _right = true;
            _click(_start, 2);
          }
        });
      }
    } else if (_touches.length == 2) {
      _multi = true;
      final p = _touches.values.toList();
      _distance = math.max(1.0, (p.first - p.last).distance);
      _baseZoom = _zoom;
      _anchor = ((p.first + p.last) / 2 - _area.center(Offset.zero) - _offset) /
          _zoom;
    }
  }

  void _move(PointerMoveEvent e) {
    if (!_touches.containsKey(e.pointer)) return;
    _touches[e.pointer] = e.localPosition;
    if (_multi) {
      if (_touches.length != 2) return;
      final p = _touches.values.toList();
      setState(() {
        _zoom = (_baseZoom * (p.first - p.last).distance / _distance)
            .clamp(1, 5)
            .toDouble();
        final delta = (p.first + p.last) / 2 -
            _area.center(Offset.zero) -
            _anchor * _zoom;
        final dx = math.max(0.0, (rect.width - _area.width) / 2);
        final dy = math.max(0.0, (rect.height - _area.height) / 2);
        _offset = Offset(delta.dx.clamp(-dx, dx), delta.dy.clamp(-dy, dy));
      });
      return;
    }
    if (_right || !rect.contains(_start)) return;
    if (!_drag && (e.localPosition - _start).distance > 5) {
      _longPress?.cancel();
      _drag = true;
      _send(_start, 1);
    }
    if (_drag) {
      _send(e.localPosition, e.buttons & kSecondaryMouseButton != 0 ? 2 : 1);
    }
  }

  void _end(PointerEvent e) {
    _longPress?.cancel();
    _touches.remove(e.pointer);
    if (_multi || _right) return;
    if (_drag) {
      _send(e.localPosition, 0);
    } else if (e is PointerUpEvent && rect.contains(_start)) {
      _click(_start, 1);
    }
  }

  @override
  void dispose() {
    _longPress?.cancel();
    _up();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) =>
      LayoutBuilder(builder: (context, constraints) {
        if (_area != constraints.biggest || _picture != widget.model.frame) {
          _area = constraints.biggest;
          _picture = widget.model.frame;
          _zoom = 1;
          _offset = Offset.zero;
        }
        if (_area.isEmpty) return const SizedBox.shrink();
        return Listener(
          behavior: HitTestBehavior.opaque,
          onPointerDown: _down,
          onPointerMove: _move,
          onPointerCancel: _end,
          onPointerUp: _end,
          onPointerHover: (e) {
            if (rect.contains(e.localPosition) && _pressed == null) {
              _send(e.localPosition, 0);
            }
          },
          child: Stack(clipBehavior: Clip.hardEdge, children: [
            Positioned.fromRect(
                rect: rect,
                child: Semantics(
                  identifier: 'desktop.screen',
                  image: true,
                  label: 'Windows 98 桌面，${Resolution.dimensions(_picture)}',
                  value: widget.model.window,
                  child: Texture(
                      textureId: widget.model.texture,
                      filterQuality: FilterQuality.none),
                )),
          ]),
        );
      });
}
