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
    'Android back is allowed in the library before and after shutdown',
    (t) async {
      final port = TabletPort();
      await t.pumpWidget(Neo98App(model: RuntimeModel(port)));
      await t.pumpAndSettle();
      ModalRoute<dynamic> currentRoute() =>
          ModalRoute.of(t.element(find.byType(Scaffold).first))!;
      expect(currentRoute().popDisposition, RoutePopDisposition.bubble);
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();
      await port.callback!('stopped', 'Windows 已关闭');
      await t.pumpAndSettle();
      expect(currentRoute().popDisposition, RoutePopDisposition.bubble);
      await t.tap(find.byTooltip('系统库'));
      await t.pumpAndSettle();
      expect(find.text('已关机'), findsOneWidget);
      expect(currentRoute().popDisposition, RoutePopDisposition.bubble);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

  testWidgets(
    'Android back stays in a running or paused session without changing it',
    (t) async {
      final port = TabletPort();
      final model = RuntimeModel(port);
      await t.pumpWidget(Neo98App(model: model));
      await t.pumpAndSettle();
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();

      ModalRoute<dynamic> currentRoute() =>
          ModalRoute.of(t.element(find.byType(Scaffold).first))!;

      expect(currentRoute().popDisposition, RoutePopDisposition.doNotPop);
      // Android cancels the pointer stream when it claims an edge swipe.
      final drag = await t.startGesture(t.getCenter(find.byType(Texture)));
      await drag.moveBy(const Offset(-65, 0));
      await drag.cancel();
      await t.pump();
      expect((port.args('pointer').last as List).last, 0);
      await WidgetsBinding.instance.handlePopRoute();
      await t.pumpAndSettle();
      expect(find.byType(Texture), findsOneWidget);
      expect(model.desktop, isTrue);
      expect(model.paused, isFalse);
      expect(port.args('start'), hasLength(1));
      expect(port.args('pause'), isEmpty);

      await t.tap(find.byTooltip('系统库'));
      await t.pumpAndSettle();
      expect(model.desktop, isFalse);
      expect(model.paused, isTrue);
      expect(find.text('已暂停'), findsOneWidget);
      expect(currentRoute().popDisposition, RoutePopDisposition.doNotPop);
      await WidgetsBinding.instance.handlePopRoute();
      await t.pumpAndSettle();
      expect(find.text('已暂停'), findsOneWidget);
      expect(model.desktop, isFalse);
      expect(model.paused, isTrue);
      expect(port.args('start'), hasLength(1));
      expect(port.args('pause'), [true]);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

  testWidgets(
    'Android back still dismisses a dialog over the library',
    (t) async {
      await t.pumpWidget(Neo98App(model: RuntimeModel(TabletPort())));
      await t.pumpAndSettle();
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();
      await t.tap(find.byTooltip('系统库'));
      await t.pumpAndSettle();
      await t.tap(find.byTooltip('兼容性设置'));
      await t.pumpAndSettle();
      expect(find.text('兼容性设置'), findsOneWidget);
      expect(
        ModalRoute.of(t.element(find.text('兼容性设置').last))!.popDisposition,
        RoutePopDisposition.pop,
      );
      await WidgetsBinding.instance.handlePopRoute();
      await t.pumpAndSettle();
      expect(find.text('兼容性设置'), findsNothing);
      expect(find.text('系统库'), findsOneWidget);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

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

  testWidgets(
    'Android portrait native keyboard preserves desktop layout and restores controls',
    (t) async {
      t.view.devicePixelRatio = 1;
      t.view.physicalSize = const Size(800, 1280);
      t.view.viewPadding = const FakeViewPadding(bottom: 16);
      addTearDown(t.view.resetViewPadding);
      addTearDown(t.view.resetPhysicalSize);
      addTearDown(t.view.resetDevicePixelRatio);
      addTearDown(t.view.resetViewInsets);

      final port = TabletPort();
      await t.pumpWidget(Neo98App(model: RuntimeModel(port)));
      await t.pumpAndSettle();
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();
      await port.callback!('frame', {'width': 1280, 'height': 800});
      await t.pumpAndSettle();

      final toolbar = find.byTooltip('键盘');
      final viewport = find.byKey(const ValueKey('desktop.viewport'));
      final texture = find.byType(Texture);
      final pad = find.byKey(const ValueKey('trackpad'));
      expect(pad, findsOneWidget);
      final toolbarRect = t.getRect(toolbar);
      final viewportRect = t.getRect(viewport);
      final textureRect = t.getRect(texture);

      await t.tap(toolbar);
      await t.pumpAndSettle();
      expect(find.byType(TextField), findsOneWidget);
      expect(pad, findsNothing);
      expect(find.text('Esc'), findsOneWidget);

      // An actual IME can report changing inset values while animating. These
      // must not move or resize the guest viewport or the persistent toolbar.
      for (final inset in <double>[0, 150, 360, 0]) {
        t.view.viewInsets = FakeViewPadding(bottom: inset);
        await t.pumpAndSettle();
        expect(t.getRect(toolbar), toolbarRect);
        expect(t.getRect(find.text('Esc')).bottom,
            lessThanOrEqualTo(1280 - inset));
        expect(find.text('Ctrl+Alt+Del'), findsOneWidget);
        expect(t.getRect(viewport), viewportRect);
        expect(t.getRect(texture), textureRect);
        expect(t.takeException(), isNull);
      }

      final escKey = find.text('Esc');
      final keyboardRect = t.getRect(escKey);
      expect(keyboardRect.width, greaterThan(0));
      await t.tap(escKey);
      await t.pump();
      expect(port.args('key').last, [27, 0]);

      // A tall IME leaves the toolbar reachable and hides the auxiliary rows.
      t.view.viewInsets = const FakeViewPadding(bottom: 620);
      await t.pumpAndSettle();
      expect(t.getRect(toolbar), toolbarRect);
      expect(t.getRect(toolbar).bottom, lessThanOrEqualTo(1280 - 620));
      expect(t.getRect(texture), textureRect);
      expect(find.text('Ctrl+Alt+Del'), findsNothing);
      expect(escKey, findsNothing);
      expect(t.takeException(), isNull);
      await t.tap(toolbar);
      await t.pumpAndSettle();
      expect(find.byType(TextField), findsNothing);
      expect(pad, findsOneWidget);

      t.view.viewInsets = FakeViewPadding.zero;
      await t.pumpAndSettle();
      expect(t.getRect(toolbar), toolbarRect);
      expect(t.getRect(viewport), viewportRect);
      expect(t.getRect(texture), textureRect);
      expect(find.byType(Texture), findsOneWidget);
      expect(find.byKey(const ValueKey('trackpad')), findsOneWidget);
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );
}
