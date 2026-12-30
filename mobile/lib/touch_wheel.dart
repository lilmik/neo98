// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:math' as math;

import 'package:flutter/gestures.dart';

/// Track an entire contact sequence. Once another finger joins, no remaining
/// finger may turn back into a tap or drag until the surface is clear.
class TouchWheel {
  final _contacts = <int>{};
  bool _single = false, _eligible = false;
  Offset _first = Offset.zero, _second = Offset.zero;

  bool get isEmpty => _contacts.isEmpty;
  bool get isNotEmpty => _contacts.isNotEmpty;
  bool isSingle(int pointer) => _single && _contacts.contains(pointer);

  void clear() {
    _contacts.clear();
    _single = _eligible = false;
  }

  bool down(PointerDownEvent event, {bool inside = true}) {
    final touch = inside && event.kind == PointerDeviceKind.touch;
    if (_contacts.isEmpty) {
      _single = true;
      _eligible = touch;
      _first = _second = Offset.zero;
    } else {
      _eligible = _eligible && _single && touch;
      _single = false;
    }
    _contacts.add(event.pointer);
    return _single;
  }

  bool up(int pointer) {
    if (!_contacts.remove(pointer)) return false;
    _eligible = false;
    return _single;
  }

  // Flutter reports each finger separately. Count only the distance both
  // have travelled in the same direction, not the sum of the two samples.
  int move(PointerMoveEvent event) {
    if (!_eligible ||
        _contacts.length != 2 ||
        !_contacts.contains(event.pointer)) {
      return 0;
    }
    final delta = event.localDelta;
    // A reversal should not have to undo the previous partial step.
    // Only clear shared motion, not an unpaired sample of a pinch.
    if (_first.dy * _second.dy > 0 &&
        delta.dy * _first.dy < 0 &&
        delta.dy.abs() > delta.dx.abs()) {
      _first = _second = Offset.zero;
    }
    if (_contacts.first == event.pointer) {
      _first += delta;
    } else {
      _second += delta;
    }
    if (_first == Offset.zero || _second == Offset.zero) return 0;
    if (_first.dy * _second.dy <= 0 ||
        _first.dx.abs() > _first.dy.abs() ||
        _second.dx.abs() > _second.dy.abs()) {
      _first = _second = Offset.zero;
      return 0;
    }
    // USER's ScrollFine path accepts 40 units per line. It accumulates
    // three lines for windows that only respond to whole wheel notches.
    const step = 9.0;
    const unitsPerStep = 40;
    final common = math.min(_first.dy.abs(), _second.dy.abs());
    final ticks = (common ~/ step) * _first.dy.sign.toInt();
    if (ticks == 0) return 0;
    final spent = Offset(0, ticks * step);
    _first = Offset(0, _first.dy) - spent;
    _second = Offset(0, _second.dy) - spent;
    // A swipe up moves content up (wheel down in Windows).
    return ticks * unitsPerStep;
  }
}
