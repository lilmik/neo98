// SPDX-License-Identifier: GPL-2.0-or-later
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:neo98_mobile/main.dart';
import 'package:neo98_mobile/runtime.dart';

class TabletPort implements RuntimePort {
  final calls = <MethodCall>[];
  final state = <String, Object>{
    'machines': [
      {
        'id': 'tablet',
        'title': 'Win98 平板测试',
        'language': 'CN',
        'bytes': 1 << 30
      }
    ],
    'panel': [2560, 1600],
    'resolution': '',
    'active': '',
    'programs': ['notepad'],
    'texture': -1,
    'width': 0,
    'height': 0,
    'ready': false,
    'paused': false,
    'stopped': '',
  };
  Future<void> Function(String, Object?)? callback;

  @override
  void listen(Future<void> Function(String, Object?)? listener) {
    callback = listener;
  }

  @override
  Future<Object?> call(String method, [Object? arguments]) async {
    calls.add(MethodCall(method, arguments));
    if (method == 'start') {
      final params = arguments as Map;
      state.addAll({
        'active': params['id'],
        'width': params['width'],
        'height': params['height'],
        'texture': 7,
        'ready': true,
      });
    }
    return state;
  }

  List<Object?> args(String method) => [
        for (final call in calls)
          if (call.method == method) call.arguments
      ];
}

void main() {
  testWidgets(
    'Android large tablet starts at half, rotates to portrait 4:3, and accepts input',
    (t) async {
      t.view.devicePixelRatio = 2;
      t.view.physicalSize = const Size(2560, 1600);
      addTearDown(t.view.resetPhysicalSize);
      addTearDown(t.view.resetDevicePixelRatio);
      final port = TabletPort();
      await t.pumpWidget(Neo98App(model: RuntimeModel(port)));
      await t.pumpAndSettle();
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();

      expect(port.args('start'), hasLength(1));
      final start = port.args('start').single as Map;
      expect([start['width'], start['height']], [1280, 800]);
      expect(t.getSize(find.byType(Texture)).aspectRatio, closeTo(1.6, .001));
      final pad = find.byKey(const ValueKey('trackpad'));
      expect(pad, findsNothing); // Landscape uses a mouse-style touch surface.
      expect(find.byTooltip('键盘'), findsOneWidget);

      t.view.physicalSize = const Size(1600, 2560);
      await t.pumpAndSettle();
      expect(port.args('resize').last, [800, 600]);
      await port.callback!('frame', {'width': 800, 'height': 600});
      await t.pumpAndSettle();
      expect(t.getSize(find.byType(Texture)).aspectRatio, closeTo(4 / 3, .001));
      expect(pad, findsOneWidget);
      expect(find.text('Enter'), findsOneWidget);

      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(pad, findsNothing);
      expect(find.byType(TextField), findsOneWidget);
      t.testTextInput.updateEditingValue(const TextEditingValue(
        text: '\u200b平板输入',
        selection: TextSelection.collapsed(offset: 5),
      ));
      await t.pump();
      expect(port.args('text'), ['平板输入']);

      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(pad, findsOneWidget);
      t.view.physicalSize = const Size(2560, 1600);
      await t.pumpAndSettle();
      expect(port.args('resize').last, [1280, 800]);
      await port.callback!('frame', {'width': 1280, 'height': 800});
      await t.pumpAndSettle();
      expect(t.getSize(find.byType(Texture)).aspectRatio, closeTo(1.6, .001));
      expect(port.args('start'), hasLength(1));
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );
}
