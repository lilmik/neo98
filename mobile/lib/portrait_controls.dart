// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/material.dart';

import 'runtime.dart';
import 'touch_wheel.dart';

const _ink = Color(0xff0e242b);
const _accent = Color(0xff84e5d4);
const _keyFace = Color(0xff344e56);
const _controlFace = Color(0xff223d46);

/// One tap delivers the whole chord, including releases, on the guest thread.
/// The modifier bits are Shift, Ctrl, Alt and Win, in that order.
class SystemShortcuts extends StatelessWidget {
  const SystemShortcuts({super.key, required this.onSend});
  final void Function(int key, int modifiers) onSend;

  static const double barHeight = 62;
  static const double landscapeHeight = 44;
  static const _items = [
    ('Ctrl+Alt+Del', '关闭程序', 46, 6),
    ('Alt+Tab', '切换窗口', 9, 4),
    ('Win', '开始菜单', 91, 0),
    ('Ctrl+Esc', '开始菜单', 27, 2),
    ('Win+R', '运行', 82, 8),
    ('Win+E', '资源管理器', 69, 8),
    ('Shift+F10', '右键菜单', 121, 1),
    ('Alt+F4', '关闭窗口', 115, 4),
  ];

  Widget _button(String chord, String title, int key, int flags, bool compact) {
    void send() => onSend(key, flags);
    return Expanded(
      flex: key == 46 ? 13 : 10,
      child: Padding(
        padding:
            EdgeInsets.symmetric(horizontal: 2.5, vertical: compact ? 0 : 3),
        child: Semantics(
          identifier: 'desktop.shortcut.$flags.$key',
          button: true,
          label: '$title，$chord',
          excludeSemantics: true,
          onTap: send,
          child: TextButton(
            // Commit on tap-up. A scroll past Alt+F4 must never close a window.
            onPressed: send,
            style: TextButton.styleFrom(
              shape: RoundedRectangleBorder(
                  borderRadius: BorderRadius.circular(8)),
              padding: const EdgeInsets.symmetric(horizontal: 4),
              foregroundColor: Colors.white,
              backgroundColor: _controlFace,
            ),
            child: FittedBox(
              fit: BoxFit.scaleDown,
              child: Column(mainAxisSize: MainAxisSize.min, children: [
                Text(chord,
                    style: const TextStyle(
                        fontSize: 15,
                        color: _accent,
                        fontWeight: FontWeight.w600)),
                Text(title,
                    style: const TextStyle(
                        fontSize: 12, color: Color(0xffd3e4e8))),
              ]),
            ),
          ),
        ),
      ),
    );
  }

  @override
  Widget build(BuildContext context) => SizedBox(
        height: MediaQuery.orientationOf(context) == Orientation.landscape
            ? landscapeHeight
            : barHeight,
        child: LayoutBuilder(builder: (context, box) {
          return SingleChildScrollView(
            scrollDirection: Axis.horizontal,
            child: SizedBox(
              width: math.max(790.0, box.maxWidth),
              child: Padding(
                padding: const EdgeInsets.symmetric(horizontal: 8),
                child: Row(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      for (final (chord, title, key, flags) in _items)
                        _button(chord, title, key, flags,
                            box.maxHeight <= landscapeHeight),
                    ]),
              ),
            ),
          );
        }),
      );
}

/// The PC keyboard stays available without opening the system IME. All keys
/// use the guest's US layout and normal scan codes, including DOS shortcuts.
class PortraitControls extends StatefulWidget {
  const PortraitControls(
      {super.key, required this.model, this.shortcuts = false});
  final RuntimeModel model;
  final bool shortcuts;

  @override
  State<PortraitControls> createState() => _PortraitControlsState();
}

class _PortraitControlsState extends State<PortraitControls>
    with WidgetsBindingObserver {
  static const _modifiers = {16, 161, 17, 18, 91};
  final _down = <int>{};
  final _once = <int>{};
  final _used = <int>{};
  final _timers = <int, Timer>{};
  final _long = <int>{};
  int? _lockedShift;
  bool _isShift(int vk) => vk == 16 || vk == 161;
  bool get _shift => _down.any(_isShift);

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state != AppLifecycleState.resumed && _down.isNotEmpty) {
      setState(_reset);
    }
  }

  void _reset() {
    for (final vk in _down.toList()) {
      _lift(vk);
    }
  }

  Timer? _volumeHint;

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _reset();
    _volumeHint?.cancel();
    super.dispose();
  }

  Widget _media(String label, int vk, IconData icon) => Expanded(
          child: _KeyCap(
        id: 'key.$vk',
        label: label,
        icon: icon,
        value: '${widget.model.muted ? "已静音" : "音量"} ${widget.model.volume}%',
        active: vk == 0xad && widget.model.muted,
        special: true,
        repeat: vk != 0xad,
        onPress: () {
          widget.model.key(vk);
          _volumeHint?.cancel();
          setState(() {
            _volumeHint = Timer(const Duration(milliseconds: 1350), () {
              setState(() => _volumeHint = null);
            });
          });
        },
      ));

  void _shortcut(int vk, int modifiers) {
    // A finger still holding a modifier must not latch it on release.
    _beginChord();
    _consumeOnce();
    widget.model.key(vk, modifiers);
  }

  void _lift(int vk) {
    _timers.remove(vk)?.cancel();
    _used.remove(vk);
    _long.remove(vk);
    _once.remove(vk);
    if (_lockedShift == vk) _lockedShift = null;
    if (_down.remove(vk)) widget.model.key(vk, 0x200);
  }

  void _beginChord() {
    _used
        .addAll(_down.where((vk) => vk != _lockedShift && !_once.contains(vk)));
  }

  void _consumeOnce() {
    if (_once.isEmpty) return;
    setState(() {
      for (final vk in _once.toList()) {
        _lift(vk);
      }
    });
  }

  void _press(int vk) {
    if (!_modifiers.contains(vk)) {
      _beginChord();
      if (vk == 20) {
        setState(() => widget.model.tabletCaps = !widget.model.tabletCaps);
      }
      widget.model.key(vk, 0x100);
      return;
    }
    // A second tap cancels without injecting another make. Either Shift
    // can dismiss the other side's sticky state.
    final latched = _isShift(vk)
        ? _lockedShift ?? _once.where(_isShift).firstOrNull
        : _once.contains(vk)
            ? vk
            : null;
    if (latched != null) {
      setState(() => _lift(latched));
      return;
    }
    widget.model.key(vk, 0x100);
    setState(() => _down.add(vk));
    _timers[vk] = Timer(const Duration(milliseconds: 500), () {
      if (!_used.contains(vk)) setState(() => _long.add(vk));
    });
  }

  void _release(int vk, {bool cancel = false, bool disposing = false}) {
    if (!_modifiers.contains(vk)) {
      widget.model.key(vk, 0x200);
      if (!disposing) _consumeOnce();
      return;
    }
    if (!_down.contains(vk)) return;
    _timers.remove(vk)?.cancel();
    if (disposing ||
        cancel ||
        _used.contains(vk) ||
        (_isShift(vk) && _down.any((k) => k != vk && _isShift(k)))) {
      _lift(vk);
    } else if (_isShift(vk) && _long.contains(vk)) {
      _lockedShift = vk;
    } else if (_isShift(vk) || _long.contains(vk)) {
      _once.add(vk);
    } else {
      _lift(vk);
    }
    if (!disposing) setState(() {});
  }

  Widget _key(String label, int vk,
      {int units = 10, String? shifted, bool special = false}) {
    final arrow = vk >= 37 && vk <= 40;
    return Expanded(
      flex: units,
      child: _KeyCap(
        label: _shift && shifted != null ? shifted : label,
        id: 'key.$vk',
        primary: vk == 13,
        special: special,
        active: vk == 20 ? widget.model.tabletCaps : _down.contains(vk),
        locked: _isShift(vk) && _long.contains(vk) && !_used.contains(vk),
        onPress: arrow ? _beginChord : () => _press(vk),
        onRelease: arrow ? _consumeOnce : () => _release(vk),
        onCancel: () => _release(vk, cancel: true),
        onDisposeRelease: () => _release(vk, disposing: true),
        arrowModel: arrow ? widget.model : null,
        arrowVk: vk,
      ),
    );
  }

  Widget _special(String label, int vk, [int units = 10]) =>
      _key(label, vk, units: units, special: true);

  List<Widget> _letters(String letters) =>
      [for (final vk in letters.codeUnits) _key(String.fromCharCode(vk), vk)];

  Widget _row(List<Widget> keys, {int flex = 10}) => Expanded(
      flex: flex,
      child:
          Row(crossAxisAlignment: CrossAxisAlignment.stretch, children: keys));

  @override
  Widget build(BuildContext context) {
    final narrow = MediaQuery.sizeOf(context).width < 560;
    final gap = narrow ? 3.0 : 8.0;
    // Both rows end at unit 150. The up and down keys occupy 120..135.
    const arrow = 15;
    final keyboard = Padding(
      padding: EdgeInsets.fromLTRB(gap, 2, gap, gap),
      child: Row(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        Expanded(
          flex: 76,
          child: Column(children: [
            _row([
              _special('Esc', 27, 12),
              for (int f = 1; f <= 12; f++) _special('F$f', 111 + f),
            ], flex: 8),
            _row([
              _key('`', 192, shifted: '~'),
              for (var i = 0; i < 10; i++)
                _key('1234567890'[i], 48 + ((i + 1) % 10),
                    shifted: r'!@#$%^&*()'[i]),
              _key('-', 189, shifted: '_'),
              _key('=', 187, shifted: '+'),
              _special('⌫', 8, 20),
            ]),
            _row([
              _special('Tab', 9, 15),
              ..._letters('QWERTYUIOP'),
              _key('[', 219, shifted: '{'),
              _key(']', 221, shifted: '}'),
              _key(r'\', 220, shifted: '|', units: 15),
            ]),
            _row([
              _special('Caps', 20, 18),
              ..._letters('ASDFGHJKL'),
              _key(';', 186, shifted: ':'),
              _key("'", 222, shifted: '"'),
              _special('Enter', 13, 22),
            ]),
            _row([
              _special('Shift', 16, 20),
              ..._letters('ZXCVBNM'),
              _key(',', 188, shifted: '<'),
              _key('.', 190, shifted: '>'),
              _key('/', 191, shifted: '?'),
              _special('↑', 38, arrow),
              _special('⇧', 161, arrow),
            ]),
            _row([
              _special('Ctrl', 17, 16),
              _special('Win', 91, 13),
              _special('Alt', 18, 13),
              _key('Space', 32, units: 63),
              _special('←', 37, arrow),
              _special('↓', 40, arrow),
              _special('→', 39, arrow),
            ]),
          ]),
        ),
        SizedBox(width: gap),
        Expanded(
          flex: 24,
          child: Column(children: [
            // Keep both columns at 58 units. The compact rows give the
            // trackpad the extra space, with the mouse buttons at Space level.
            _row([
              _media('静音', 0xad, Icons.volume_off_rounded),
              _media('音量减', 0xae, Icons.volume_down_rounded),
              _media('音量加', 0xaf, Icons.volume_up_rounded),
            ], flex: 7),
            _row([
              _special('Ins', 45),
              _special('Home', 36),
              _special('PgUp', 33)
            ], flex: 8),
            _row([
              _special('Del', 46),
              _special('End', 35),
              _special('PgDn', 34)
            ], flex: 8),
            Expanded(
                flex: 35,
                child: _Trackpad(
                    model: widget.model, showVolume: _volumeHint != null)),
          ]),
        ),
      ]),
    );
    return Column(children: [
      if (widget.shortcuts) SystemShortcuts(onSend: _shortcut),
      Expanded(key: const ValueKey('portrait.keyboard'), child: keyboard),
    ]);
  }
}

class _KeyCap extends StatefulWidget {
  const _KeyCap(
      {required this.id,
      required this.label,
      required this.onPress,
      this.icon,
      this.value,
      this.active = false,
      this.locked = false,
      this.special = false,
      this.primary = false,
      this.repeat = false,
      this.onRelease,
      this.onDisposeRelease,
      this.onCancel,
      this.arrowModel,
      this.arrowVk});
  final String id, label;
  final IconData? icon;
  final String? value;
  final bool active, locked, special, primary, repeat;
  final VoidCallback onPress;
  final VoidCallback? onRelease;
  final VoidCallback? onDisposeRelease, onCancel;
  final RuntimeModel? arrowModel;
  final int? arrowVk;

  @override
  State<_KeyCap> createState() => _KeyCapState();
}

class _KeyCapState extends State<_KeyCap> with WidgetsBindingObserver {
  int? _finger;
  Timer? _repeat;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
  }

  void _down(PointerDownEvent event) {
    if (_finger != null) return;
    setState(() => _finger = event.pointer);
    widget.onPress();
    if (widget.repeat) {
      _repeat = Timer(const Duration(milliseconds: 430), () {
        _repeat = Timer.periodic(
            const Duration(milliseconds: 85), (_) => widget.onPress());
      });
    }
  }

  void _up(PointerEvent event) {
    if (!mounted || _finger != event.pointer) return;
    _finish(cancel: event is PointerCancelEvent);
  }

  void _finish({bool cancel = false}) {
    if (_finger == null) return;
    _repeat?.cancel();
    setState(() => _finger = null);
    (cancel ? widget.onCancel : widget.onRelease)?.call();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state != AppLifecycleState.resumed) _finish(cancel: true);
  }

  @override
  void dispose() {
    _repeat?.cancel();
    if (_finger != null) widget.onDisposeRelease?.call();
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  Widget _face(BuildContext context, bool pressed) {
    final narrow = MediaQuery.sizeOf(context).width < 560;
    final light = pressed || widget.primary;
    final pad = narrow ? 1.0 : 2.5;
    return Container(
      margin: EdgeInsets.all(pad),
      decoration: BoxDecoration(
        color: pressed
            ? const Color(0xffc4f9eb)
            : widget.primary
                ? _accent
                : widget.special
                    ? _controlFace
                    : _keyFace,
        borderRadius: BorderRadius.circular(narrow ? 4 : 8),
        border: widget.locked
            ? Border.all(color: const Color(0xff00876f), width: 3)
            : Border.all(color: Colors.white.withValues(alpha: .06)),
      ),
      padding: EdgeInsets.symmetric(horizontal: narrow ? 1 : 3, vertical: 2),
      alignment: Alignment.center,
      child: FittedBox(
          fit: BoxFit.scaleDown,
          child: widget.icon != null
              ? Icon(widget.icon, size: 21, color: light ? _ink : Colors.white)
              : Text(widget.label,
                  style: TextStyle(
                      color: light ? _ink : Colors.white,
                      fontSize:
                          widget.special && widget.label.length > 1 ? 15 : 20,
                      fontWeight: FontWeight.w500))),
    );
  }

  @override
  Widget build(BuildContext context) {
    if (widget.arrowModel != null) {
      return HeldArrowKey(
        model: widget.arrowModel!,
        vk: widget.arrowVk!,
        label: widget.label,
        identifier: 'desktop.${widget.id}',
        onStart: widget.onPress,
        onEnd: widget.onRelease,
        builder: (pressed) => _face(context, pressed),
      );
    }
    return Semantics(
      identifier: 'desktop.${widget.id}',
      button: true,
      label: widget.label,
      selected: widget.active,
      value: widget.locked ? '已锁定' : widget.value,
      excludeSemantics: true,
      onTap: () {
        if (_finger != null) return;
        widget.onPress();
        widget.onRelease?.call();
      },
      child: Listener(
        behavior: HitTestBehavior.opaque,
        onPointerDown: _down,
        onPointerUp: _up,
        onPointerCancel: _up,
        child: _face(context, _finger != null || widget.active),
      ),
    );
  }
}

/// Send direction key-down and key-up events so games can poll independently
/// held directions. The guest keyboard supplies typematic repeat.
class HeldArrowKey extends StatefulWidget {
  const HeldArrowKey({
    super.key,
    required this.model,
    required this.vk,
    required this.label,
    required this.builder,
    this.identifier,
    this.enabled = true,
    this.onStart,
    this.onEnd,
  });

  final RuntimeModel model;
  final int vk;
  final String label;
  final String? identifier;
  final bool enabled;
  final VoidCallback? onStart, onEnd;
  final Widget Function(bool pressed) builder;

  @override
  State<HeldArrowKey> createState() => _HeldArrowKeyState();
}

class _HeldArrowKeyState extends State<HeldArrowKey>
    with WidgetsBindingObserver {
  int? _finger;
  bool _held = false;
  Timer? _repeat;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
  }

  void _press() {
    widget.onStart?.call();
    if (!widget.model.continuousArrows) {
      widget.model.key(widget.vk);
      if (_finger != null) {
        _repeat = Timer(const Duration(milliseconds: 430), () {
          _repeat = Timer.periodic(const Duration(milliseconds: 85),
              (_) => widget.model.key(widget.vk));
        });
      }
      return;
    }
    _held = true;
    widget.model.arrow(widget.vk, true);
  }

  void _release() {
    _repeat?.cancel();
    _repeat = null;
    if (!_held) return;
    _held = false;
    widget.model.arrow(widget.vk, false);
  }

  void _finish() {
    if (!mounted || _finger == null) return;
    _release();
    widget.onEnd?.call();
    setState(() => _finger = null);
  }

  void _down(PointerDownEvent event) {
    if (!mounted || _finger != null || !widget.enabled) return;
    setState(() => _finger = event.pointer);
    _press();
  }

  void _move(PointerMoveEvent event) {
    if (!mounted || _finger != event.pointer) return;
    final box = context.findRenderObject() as RenderBox;
    if (!(Offset.zero & box.size).contains(event.localPosition)) _finish();
  }

  void _up(PointerEvent event) {
    if (_finger == event.pointer) _finish();
  }

  void _tap() {
    if (!mounted || !widget.enabled || _finger != null) return;
    _press();
    _release();
    widget.onEnd?.call();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState state) {
    if (state != AppLifecycleState.resumed) _finish();
  }

  @override
  void didUpdateWidget(HeldArrowKey oldWidget) {
    super.didUpdateWidget(oldWidget);
    if (!widget.enabled) _finish();
  }

  @override
  void dispose() {
    _finger = null;
    _release();
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => Semantics(
        identifier: widget.identifier,
        label: widget.label,
        button: true,
        enabled: widget.enabled,
        excludeSemantics: true,
        onTap: widget.enabled ? _tap : null,
        child: Listener(
          behavior: HitTestBehavior.opaque,
          onPointerDown: _down,
          onPointerMove: _move,
          onPointerUp: _up,
          onPointerCancel: _up,
          child: widget.builder(_finger != null),
        ),
      );
}

class _Trackpad extends StatefulWidget {
  const _Trackpad({required this.model, required this.showVolume});
  final RuntimeModel model;
  final bool showVolume;
  @override
  State<_Trackpad> createState() => _TrackpadState();
}

class _TrackpadState extends State<_Trackpad> {
  int _held = 0, _pulse = 0;
  final _touches = TouchWheel();
  int? _finger;
  Offset _fraction = Offset.zero;
  Offset _start = Offset.zero;
  bool _moved = false;
  Timer? _release;
  final _clock = Stopwatch();

  void _send([int dx = 0, int dy = 0]) =>
      widget.model.trackpad(dx, dy, _held | _pulse);

  void _press(int bit) {
    _release?.cancel();
    if (_pulse != 0) {
      _pulse = 0;
      _send();
    }
    _held |= bit;
    _send();
    _clock
      ..reset()
      ..start();
    if (_finger != null) _moved = true;
  }

  void _up(int bit) {
    _held &= ~bit;
    // A fast tap must still be visible to legacy controls which poll the mouse.
    final delay = 75 - _clock.elapsedMilliseconds;
    if (delay <= 0 || _held != 0) {
      _send();
      return;
    }
    _pulse = bit;
    _release = Timer(Duration(milliseconds: delay), () {
      _pulse = 0;
      _send();
    });
  }

  void _tap(int mask) {
    _press(mask);
    _up(mask);
  }

  void _begin(PointerDownEvent event) {
    if (!_touches.down(event)) {
      _finger = null;
      _fraction = Offset.zero;
      return;
    }
    _finger = event.pointer;
    _start = event.localPosition;
    _moved = _held != 0;
  }

  void _move(PointerMoveEvent event) {
    if (!mounted) return;
    if (_finger != event.pointer) {
      final units = _touches.move(event);
      if (units != 0) widget.model.scroll(units, 0, fromTouch: true);
      return;
    }
    if (!_moved && (event.localPosition - _start).distance > 3) _moved = true;
    final delta = event.localDelta;
    final gain = (1.0 + math.min(2.5, delta.distance * .18)) *
        math.max(1.0, widget.model.frame.width / 800);
    final movement = delta * gain + _fraction;
    final dx = movement.dx.round(), dy = movement.dy.round();
    _fraction = movement - Offset(dx.toDouble(), dy.toDouble());
    if (dx != 0 || dy != 0) _send(dx, dy);
  }

  void _end(PointerEvent event) {
    if (!mounted || !_touches.up(event.pointer) || _finger != event.pointer) {
      return;
    }
    _finger = null;
    if (!_moved && event is PointerUpEvent && _held == 0) _tap(1);
  }

  @override
  void dispose() {
    _release?.cancel();
    if (_held != 0 || _pulse != 0) widget.model.trackpad(0, 0, 0);
    super.dispose();
  }

  Widget _button(String name, int bit) => Expanded(
        child: _KeyCap(
            id: 'mouse$bit',
            label: name,
            special: true,
            onPress: () => _press(bit),
            onRelease: () => _up(bit)),
      );

  @override
  Widget build(BuildContext context) => Column(children: [
        Expanded(
          flex: 25,
          child: Semantics(
            identifier: 'desktop.trackpad',
            label: '触控板',
            onTap: () => _tap(1),
            onLongPress: () => _tap(2),
            child: Listener(
              key: const ValueKey('trackpad'),
              behavior: HitTestBehavior.opaque,
              onPointerDown: _begin,
              onPointerMove: _move,
              onPointerUp: _end,
              onPointerCancel: _end,
              child: Container(
                margin: const EdgeInsets.all(2.5),
                alignment: Alignment.center,
                decoration: BoxDecoration(
                    color: const Color(0xff162f38),
                    border: Border.all(color: const Color(0xff46626a)),
                    borderRadius: BorderRadius.circular(12)),
                child: widget.showVolume
                    ? FittedBox(
                        fit: BoxFit.scaleDown,
                        child:
                            Column(mainAxisSize: MainAxisSize.min, children: [
                          Icon(
                              widget.model.muted
                                  ? Icons.volume_off_rounded
                                  : Icons.volume_up_rounded,
                              color: _accent,
                              size: 26),
                          Text(
                              '${widget.model.muted ? "静音 " : ""}${widget.model.volume}%',
                              style: const TextStyle(
                                  color: Colors.white,
                                  fontSize: 17,
                                  fontWeight: FontWeight.w600)),
                        ]))
                    : const Icon(Icons.touch_app_outlined,
                        size: 26, color: Color(0xff739299)),
              ),
            ),
          ),
        ),
        Expanded(
            flex: 10,
            child: Row(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [_button('左键', 1), _button('右键', 2)])),
      ]);
}
