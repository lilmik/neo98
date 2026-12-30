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
    'Android floating desktop tools drag, clamp, rotate, and survive fullscreen',
    (t) async {
      t.view.devicePixelRatio = 1;
      t.view.physicalSize = const Size(800, 1280);
      addTearDown(t.view.resetPhysicalSize);
      addTearDown(t.view.resetDevicePixelRatio);
      final port = TabletPort();
      await t.pumpWidget(Neo98App(model: RuntimeModel(port)));
      await t.pumpAndSettle();
      await t.tap(find.text('启动 Windows'));
      await t.pumpAndSettle();

      final tools = find.byKey(const ValueKey('desktop.floatingTools'));
      final grip = find.byKey(const ValueKey('desktop.toolsGrip'));
      expect(tools, findsOneWidget);
      expect(grip, findsOneWidget);
      expect(find.byTooltip('键盘'), findsOneWidget);
      final captureButton = find.byTooltip('捕获键鼠');
      expect(captureButton, findsOneWidget);
      expect(find.byTooltip('全屏'), findsOneWidget);
      expect(800 - t.getRect(tools).right, lessThan(24));
      final keyboardRect = t.getRect(find.byTooltip('键盘'));
      final captureRect = t.getRect(captureButton);
      final fullRect = t.getRect(find.byTooltip('全屏'));
      expect(keyboardRect.center.dy, lessThan(captureRect.center.dy));
      expect(captureRect.center.dy, lessThan(fullRect.center.dy));
      final initial = t.getRect(tools);

      final pointerCallsBeforeDrag = port.args('pointer').length;
      final drag = await t.startGesture(t.getCenter(grip));
      await drag.moveBy(const Offset(-240, 170));
      await drag.up();
      await t.pumpAndSettle();
      final moved = t.getRect(tools);
      expect(moved.left, lessThan(initial.left - 100));
      expect(moved.top, greaterThan(initial.top + 80));
      expect(port.args('pointer'), hasLength(pointerCallsBeforeDrag));

      // A far edge drag is clamped to the screen, without depending on the
      // floating column's exact width or height.
      final edgeDrag = await t.startGesture(t.getCenter(grip));
      await edgeDrag.moveBy(const Offset(-2000, -2000));
      await edgeDrag.up();
      await t.pumpAndSettle();
      final clamped = t.getRect(tools);
      expect(clamped.left, greaterThanOrEqualTo(0));
      expect(clamped.top, greaterThanOrEqualTo(0));
      expect(clamped.right, lessThanOrEqualTo(800));
      expect(clamped.bottom, lessThanOrEqualTo(1280));

      t.view.physicalSize = const Size(1280, 800);
      await t.pumpAndSettle();
      final landscape = t.getRect(tools);
      expect(landscape.left, greaterThanOrEqualTo(0));
      expect(landscape.top, greaterThanOrEqualTo(0));
      expect(landscape.right, lessThanOrEqualTo(1280));
      expect(landscape.bottom, lessThanOrEqualTo(800));
      expect(find.byTooltip('全屏'), findsOneWidget);

      await t.tap(find.byTooltip('全屏'));
      await t.pumpAndSettle();
      expect(find.byKey(const ValueKey('desktop.floatingTools')), findsNothing);
      expect(find.byTooltip('退出全屏'), findsOneWidget);
      await t.tap(find.byTooltip('退出全屏'));
      await t.pumpAndSettle();
      expect(
          find.byKey(const ValueKey('desktop.floatingTools')), findsOneWidget);
      expect(t.getRect(tools), landscape);
      expect(find.byTooltip('全屏'), findsOneWidget);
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

      // The pause control measures the persistent original toolbar while the
      // keyboard button remains the entry point for text mode.
      final toolbar = find.byTooltip('暂停');
      final keyboardButton = find.byTooltip('键盘');
      final viewport = find.byKey(const ValueKey('desktop.viewport'));
      final texture = find.byType(Texture);
      final pad = find.byKey(const ValueKey('trackpad'));
      expect(pad, findsOneWidget);
      final toolbarRect = t.getRect(toolbar);
      final viewportRect = t.getRect(viewport);
      final textureRect = t.getRect(texture);

      await t.tap(keyboardButton);
      await t.pumpAndSettle();
      expect(find.byType(TextField), findsOneWidget);
      expect(pad, findsNothing);
      expect(find.text('Esc'), findsOneWidget);
      // A zero inset before the IME opens must not cancel text-entry mode.
      expect(t.getRect(toolbar), toolbarRect);
      expect(t.takeException(), isNull);

      // An actual IME can report changing inset values while animating. These
      // must not move or resize the guest viewport or the persistent toolbar.
      for (final inset in <double>[0, 150, 360]) {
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

      // A visible system IME closing returns directly to virtual controls.
      t.view.viewInsets = const FakeViewPadding(bottom: 620);
      await t.pumpAndSettle();
      expect(t.getRect(toolbar), toolbarRect);
      expect(t.getRect(toolbar).bottom, lessThanOrEqualTo(1280 - 620));
      expect(t.getRect(texture), textureRect);
      expect(find.text('Ctrl+Alt+Del'), findsNothing);
      expect(escKey, findsNothing);
      expect(t.takeException(), isNull);
      t.view.viewInsets = FakeViewPadding.zero;
      await t.pumpAndSettle();
      expect(t.getRect(toolbar), toolbarRect);
      expect(t.getRect(viewport), viewportRect);
      expect(t.getRect(texture), textureRect);
      expect(find.byType(Texture), findsOneWidget);
      expect(find.byType(TextField), findsNothing);
      expect(pad, findsOneWidget);
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

  testWidgets(
    'OPPO portrait IME fits the desktop and restores controls after dismissal',
    (t) async {
      const dpr = 2.625;
      const physicalHeight = 2520.0;
      // FlutterView reports physical pixels, widget bounds are logical.
      const topInset = 105.0;
      const bottomInset = 18.0;
      const imeInset = 1082.0;
      t.view.padding =
          const FakeViewPadding(top: topInset, bottom: bottomInset);
      addTearDown(t.view.resetPadding);
      t.view.devicePixelRatio = dpr;
      t.view.physicalSize = const Size(1680, physicalHeight);
      t.view.viewPadding = const FakeViewPadding(
        top: topInset,
        bottom: bottomInset,
      );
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

      final toolbar = find.byTooltip('暂停');
      final keyboardButton = find.byTooltip('键盘');
      final viewport = find.byKey(const ValueKey('desktop.viewport'));
      final texture = find.byType(Texture);
      final pad = find.byKey(const ValueKey('trackpad'));
      final originalToolbarRect = t.getRect(toolbar);
      final originalViewportRect = t.getRect(viewport);
      final originalTextureRect = t.getRect(texture);
      expect(pad, findsOneWidget);

      await t.tap(keyboardButton);
      await t.pumpAndSettle();
      // Before the platform reports an IME inset, input mode remains active.
      expect(find.byType(TextField), findsOneWidget);
      expect(pad, findsNothing);
      expect(find.text('Esc'), findsOneWidget);

      t.view.viewInsets = const FakeViewPadding(bottom: imeInset);
      await t.pumpAndSettle();
      const keyboardTop = (physicalHeight - imeInset) / dpr;
      final imeToolbarRect = t.getRect(toolbar);
      final imeViewportRect = t.getRect(viewport);
      final imeTextureRect = t.getRect(texture);
      expect(imeToolbarRect.top, greaterThanOrEqualTo(topInset / dpr));
      expect(imeToolbarRect.bottom, lessThanOrEqualTo(keyboardTop + 0.001));
      expect(imeViewportRect.top, greaterThanOrEqualTo(topInset / dpr));
      expect(imeViewportRect.bottom, lessThanOrEqualTo(keyboardTop + 0.001));
      expect(imeTextureRect.top, greaterThanOrEqualTo(imeViewportRect.top));
      expect(imeTextureRect.bottom, lessThanOrEqualTo(imeViewportRect.bottom));
      expect(
        imeViewportRect.bottom,
        lessThanOrEqualTo(imeToolbarRect.top),
        reason: 'Windows picture and toolbar must not overlap with the IME up',
      );
      expect(find.byType(TextField), findsOneWidget);
      expect(imeViewportRect.height, greaterThan(400));
      expect(
          imeViewportRect.width / imeViewportRect.height, closeTo(4 / 3, .001));
      expect(find.text('Esc'), findsNothing);
      expect(t.takeException(), isNull);

      t.view.viewInsets = FakeViewPadding.zero;
      await t.pumpAndSettle();
      expect(find.byType(TextField), findsNothing);
      expect(pad, findsOneWidget);
      expect(t.getRect(toolbar), originalToolbarRect);
      expect(t.getRect(viewport), originalViewportRect);
      expect(t.getRect(texture), originalTextureRect);
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );
}
