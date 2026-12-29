// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';
import 'dart:math' as math;

import 'package:flutter/material.dart';

import 'runtime.dart';

const _ink = Color(0xff0e242b);
const _accent = Color(0xff84e5d4);
const _keyFace = Color(0xff344e56);
const _controlFace = Color(0xff223d46);

/// The PC keyboard stays available without opening the system IME. All keys
/// use the guest's US layout and normal scan codes, including DOS shortcuts.
class PortraitControls extends StatefulWidget {
  const PortraitControls({super.key, required this.model});
  final RuntimeModel model;

  @override
  State<PortraitControls> createState() => _PortraitControlsState();
}

class _PortraitControlsState extends State<PortraitControls> {
  int _modifiers = 0;
  bool _caps = false;
  bool get _shift => _modifiers & 1 != 0;

  void _press(int vk) {
    if (vk == 20) {
      setState(() => _caps = !_caps);
      return;
    }
    final modifier = switch (vk) { 16 => 1, 17 => 2, 18 => 4, _ => 0 };
    if (modifier != 0) {
      setState(() => _modifiers ^= modifier);
      return;
    }
    final upper = _caps && vk >= 65 && vk <= 90;
    widget.model.key(vk, _modifiers ^ (upper ? 1 : 0));
    if (_modifiers != 0) setState(() => _modifiers = 0);
  }

  Widget _key(String label, int vk,
      {int units = 10, String? shifted, bool special = false}) {
    final active = switch (vk) {
      16 => _shift,
      17 => _modifiers & 2 != 0,
      18 => _modifiers & 4 != 0,
      20 => _caps,
      _ => false,
    };
    return Expanded(
      flex: units,
      child: _KeyCap(
        label: _shift && shifted != null ? shifted : label,
        id: 'key.$vk',
        primary: vk == 13,
        active: active,
        special: special,
        repeat: vk == 8 || vk == 46 || (vk >= 33 && vk <= 40),
        onPress: () => _press(vk),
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
    return Padding(
      padding: EdgeInsets.fromLTRB(gap, 2, gap, gap),
      child: Row(crossAxisAlignment: CrossAxisAlignment.stretch, children: [
        Expanded(
          flex: 76,
          child: Column(children: [
            _row([
              _special('Esc', 27, 12),
              for (int f = 1; f <= 12; f++) _special('F$f', 111 + f),
              _special('Ins', 45),
              _special('Del', 46),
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
              _special('⇧', 16, arrow),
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
            _row([_special('Home', 36), _special('PgUp', 33)], flex: 8),
            _row([_special('End', 35), _special('PgDn', 34)], flex: 8),
            Expanded(flex: 42, child: _Trackpad(model: widget.model)),
          ]),
        ),
      ]),
    );
  }
}

class _KeyCap extends StatefulWidget {
  const _KeyCap(
      {required this.id,
      required this.label,
      required this.onPress,
      this.active = false,
      this.special = false,
      this.primary = false,
      this.repeat = false,
      this.onRelease});
  final String id, label;
  final bool active, special, primary, repeat;
  final VoidCallback onPress;
  final VoidCallback? onRelease;

  @override
  State<_KeyCap> createState() => _KeyCapState();
}

class _KeyCapState extends State<_KeyCap> {
  int? _finger;
  Timer? _repeat;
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
    _repeat?.cancel();
    setState(() => _finger = null);
    widget.onRelease?.call();
  }

  @override
  void dispose() {
    _repeat?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final narrow = MediaQuery.sizeOf(context).width < 560;
    final pressed = _finger != null || widget.active;
    final light = pressed || widget.primary;
    final pad = narrow ? 1.0 : 2.5;
    return Semantics(
      identifier: 'desktop.${widget.id}',
      button: true,
      label: widget.label,
      excludeSemantics: true,
      onTap: () {
        widget.onPress();
        widget.onRelease?.call();
      },
      child: Listener(
        behavior: HitTestBehavior.opaque,
        onPointerDown: _down,
        onPointerUp: _up,
        onPointerCancel: _up,
        child: Container(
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
            border: Border.all(color: Colors.white.withValues(alpha: .06)),
          ),
          padding:
              EdgeInsets.symmetric(horizontal: narrow ? 1 : 3, vertical: 2),
          alignment: Alignment.center,
          child: FittedBox(
              fit: BoxFit.scaleDown,
              child: Text(widget.label,
                  style: TextStyle(
                      color: light ? _ink : Colors.white,
                      fontSize:
                          widget.special && widget.label.length > 1 ? 15 : 20,
                      fontWeight: FontWeight.w500))),
        ),
      ),
    );
  }
}

class _Trackpad extends StatefulWidget {
  const _Trackpad({required this.model});
  final RuntimeModel model;
  @override
  State<_Trackpad> createState() => _TrackpadState();
}

class _TrackpadState extends State<_Trackpad> {
  int _held = 0, _pulse = 0;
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
    if (_finger != null) return;
    _finger = event.pointer;
    _start = event.localPosition;
    _moved = _held != 0;
  }

  void _move(PointerMoveEvent event) {
    if (!mounted || _finger != event.pointer) return;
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
    if (!mounted || _finger != event.pointer) return;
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
          flex: 32,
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
                child: const Icon(Icons.touch_app_outlined,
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
