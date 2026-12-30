// SPDX-License-Identifier: GPL-2.0-or-later
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:neo98_mobile/main.dart';
import 'package:neo98_mobile/portrait_controls.dart';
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

// The tablet fixture runs at 50% on a DPR 2 display by default.
Future<void> expectLandscapeFrame(WidgetTester t, TabletPort port,
    {int pixelsPerPoint = 1, bool fullscreen = false}) async {
  final size = t.view.physicalSize / t.view.devicePixelRatio;
  final padding =
      EdgeInsets.fromViewPadding(t.view.padding, t.view.devicePixelRatio);
  const toolbarHeight = kMinInteractiveDimension + 6;
  final desktop = fullscreen
      ? Offset.zero & size
      : Rect.fromLTRB(
          padding.left,
          padding.top + toolbarHeight,
          size.width - padding.right,
          size.height - padding.bottom - SystemShortcuts.landscapeHeight);
  if (!fullscreen) {
    expect(t.getTopLeft(find.byType(SystemShortcuts)).dy, desktop.bottom);
  }
  final width = (desktop.width * pixelsPerPoint).round();
  final height = (desktop.height * pixelsPerPoint).round();
  expect(port.args('resize').last, [width, height]);
  await port.callback!('frame', {'width': width, 'height': height});
  await t.pumpAndSettle();
  expect(t.getRect(find.byKey(const ValueKey('desktop.viewport'))),
      rectMoreOrLessEquals(desktop));
  expect(t.getRect(find.byType(Texture)), rectMoreOrLessEquals(desktop));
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
    'Android large tablet keeps custom controls separate by orientation',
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
      await expectLandscapeFrame(t, port);
      final shortcuts = find.byTooltip('系统快捷键');
      await t.tap(shortcuts);
      await t.pumpAndSettle();
      final screen = t.getRect(find.byKey(const ValueKey('desktop.viewport')));
      expect(screen.height, greaterThan(702));
      expect(port.args('resize').last, [1280, screen.height.round()]);
      await t.tap(shortcuts);
      await t.pumpAndSettle();
      await expectLandscapeFrame(t, port);
      final pad = find.byKey(const ValueKey('trackpad'));
      expect(pad, findsNothing); // Landscape uses a mouse-style touch surface.
      expect(find.text('Enter'), findsNothing);
      expect(find.byType(TextField), findsNothing);
      expect(find.byTooltip('键盘'), findsOneWidget);

      t.view.physicalSize = const Size(1600, 2560);
      await t.pumpAndSettle();
      expect(port.args('resize').last, [800, 600]);
      await port.callback!('frame', {'width': 800, 'height': 600});
      await t.pumpAndSettle();
      expect(t.getSize(find.byType(Texture)).aspectRatio, closeTo(4 / 3, .001));
      expect(t.getSize(find.byType(SystemShortcuts)).height, 62);
      expect(pad, findsOneWidget);
      expect(find.text('Enter'), findsOneWidget);
      expect(find.byType(TextField), findsNothing);

      // The portrait default is the custom key panel. Enter is sent as a
      // guest key and the panel toggle returns to the trackpad surface.
      await t.tap(find.text('Enter'));
      await t.pump();
      expect(port.args('key').last, [13, 0x200]);
      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(pad, findsNothing);
      expect(find.text('Enter'), findsNothing);
      expect(find.byType(TextField), findsNothing);
      expect(t.testTextInput.isVisible, isFalse);

      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(pad, findsOneWidget);
      expect(find.text('Enter'), findsOneWidget);

      // External keyboard input continues through the hardware path while
      // the custom portrait controls are shown.
      await t.sendKeyDownEvent(LogicalKeyboardKey.keyA);
      await t.sendKeyUpEvent(LogicalKeyboardKey.keyA);
      expect(
          port.args('hardware'),
          containsAll([
            [4, 1],
            [4, 0],
          ]));

      // The portrait choice does not carry into the landscape mode, whose
      // default is the mouse-style touch surface.
      t.view.physicalSize = const Size(2560, 1600);
      await t.pumpAndSettle();
      await expectLandscapeFrame(t, port);
      expect(pad, findsNothing);
      expect(find.text('Enter'), findsNothing);
      expect(find.byType(TextField), findsNothing);

      // A landscape-only toggle opens its compact guest keyboard without
      // changing the saved portrait controls state.
      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(find.text('Esc'), findsOneWidget);
      expect(find.byType(TextField), findsNothing);
      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(find.text('Esc'), findsNothing);
      t.view.physicalSize = const Size(1600, 2560);
      await t.pumpAndSettle();
      await port.callback!('frame', {'width': 800, 'height': 600});
      await t.pumpAndSettle();
      expect(pad, findsOneWidget);
      expect(find.text('Enter'), findsOneWidget);
      expect(find.byType(TextField), findsNothing);
      expect(port.args('start'), hasLength(1));
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

  testWidgets('native landscape keyboard excludes the safe area and toolbar',
      (t) async {
    t.view.devicePixelRatio = 2;
    t.view.physicalSize = const Size(2560, 1600);
    t.view.padding = const FakeViewPadding(top: 48);
    addTearDown(t.view.resetPadding);
    addTearDown(t.view.resetPhysicalSize);
    addTearDown(t.view.resetDevicePixelRatio);
    final port = TabletPort()..state['resolution'] = Resolution.native.key;
    await t.pumpWidget(Neo98App(model: RuntimeModel(port)));
    await t.pumpAndSettle();
    await t.tap(find.text('启动 Windows'));
    await t.pumpAndSettle();
    await expectLandscapeFrame(t, port, pixelsPerPoint: 2);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    final keys = t.getRect(find.byType(PortraitControls));
    final toolbar = t.getRect(find.byTooltip('键盘'));
    expect(keys.top, greaterThan(toolbar.bottom));
    // 24 logical pixels of system padding, then a 54 pixel toolbar.
    expect(port.args('resize').last, [2560, ((keys.top - 78) * 2).round()]);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await expectLandscapeFrame(t, port, pixelsPerPoint: 2);
  },
      variant: const TargetPlatformVariant(
          <TargetPlatform>{TargetPlatform.android}));

  for (final fullscreen in [false, true]) {
    testWidgets(
      'Android landscape keyboard resizes and restores the desktop '
      '(fullscreen: $fullscreen)',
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
        if (fullscreen) {
          await t.tap(find.byTooltip('全屏'));
          await t.pumpAndSettle();
        }

        Future<void> expectResize(int width, int height) async {
          await t.pumpAndSettle();
          expect(port.args('resize').last, [width, height]);
          await port.callback!('frame', {'width': width, 'height': height});
          await t.pumpAndSettle();
        }

        final texture = find.byType(Texture);
        await expectLandscapeFrame(t, port, fullscreen: fullscreen);
        final keyboard = find.byTooltip('键盘');
        await t.tap(keyboard);
        await expectResize(1280, 480);
        expect(find.text('Esc'), findsOneWidget);
        // Leave 480 logical pixels for the guest by shortening the keyboard.
        final top = fullscreen ? 0.0 : kMinInteractiveDimension + 6;
        final desktop = Rect.fromLTWH(0, top, 1280, 480);
        expect(
            t.getRect(find.byKey(const ValueKey('desktop.viewport'))), desktop);
        expect(t.getRect(texture), desktop);
        expect(t.getRect(find.byType(PortraitControls)),
            Rect.fromLTRB(0, desktop.bottom, 1280, 800));

        if (!fullscreen) {
          // Rotating with the keyboard open restores portrait's own monitor.
          t.view.physicalSize = const Size(1600, 2560);
          await expectResize(800, 600);
          expect(t.getSize(texture), const Size(800, 600));
          t.view.physicalSize = const Size(2560, 1600);
          await expectResize(1280, 480);
          expect(t.getRect(texture), desktop);
        }

        await t.tap(keyboard);
        await t.pumpAndSettle();
        await expectLandscapeFrame(t, port, fullscreen: fullscreen);
        expect(find.text('Esc'), findsNothing);
        expect(port.args('start'), hasLength(1));
        expect(t.takeException(), isNull);
      },
      variant:
          const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
    );
  }

  testWidgets(
    'Android fullscreen tools stay fixed through rotation and keyboard mode',
    (t) async {
      final overlays = <Object?>[];
      final messenger = t.binding.defaultBinaryMessenger;
      messenger.setMockMethodCallHandler(SystemChannels.platform, (call) async {
        if (call.method == 'SystemChrome.setEnabledSystemUIOverlays') {
          overlays.add(call.arguments);
        }
        return null;
      });
      addTearDown(() =>
          messenger.setMockMethodCallHandler(SystemChannels.platform, null));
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
      expect(tools, findsNothing);
      expect(find.byTooltip('暂停'), findsOneWidget);
      expect(find.byTooltip('全屏'), findsOneWidget);
      await t.tap(find.byTooltip('全屏'));
      await t.pumpAndSettle();
      expect(tools, findsOneWidget);
      expect(port.args('resize').last, [800, 1280]);
      await port.callback!('frame', {'width': 800, 'height': 1280});
      await t.pumpAndSettle();
      expect(t.getSize(find.byType(Texture)), const Size(800, 1280));
      expect(find.byKey(const ValueKey('desktop.toolsGrip')), findsNothing);
      expect(find.byTooltip('暂停'), findsNothing);
      final keyboardButton = find.byTooltip('键盘');
      final captureButton = find.byTooltip('捕获键鼠');
      final exitButton = find.byTooltip('退出全屏');
      expect(keyboardButton, findsOneWidget);
      expect(captureButton, findsOneWidget);
      expect(exitButton, findsOneWidget);
      expect(find.byType(TextField), findsNothing);
      expect(find.text('Enter'), findsNothing); // Fullscreen defaults closed.
      final toolsRect = t.getRect(tools);
      expect(toolsRect.right, lessThanOrEqualTo(800));
      expect((toolsRect.center.dy - 640).abs(), lessThan(180));
      expect(t.getRect(keyboardButton).center.dy,
          lessThan(t.getRect(captureButton).center.dy));
      expect(t.getRect(captureButton).center.dy,
          lessThan(t.getRect(exitButton).center.dy));

      final pointerCallsBeforeDrag = port.args('pointer').length;
      final beforeButtonDrag = t.getRect(tools);
      final drag = await t.startGesture(t.getCenter(keyboardButton));
      await drag.moveBy(const Offset(-180, 120));
      await drag.up();
      await t.pumpAndSettle();
      expect(t.getRect(tools), beforeButtonDrag);
      expect(port.args('pointer'), hasLength(pointerCallsBeforeDrag));

      await t.tap(keyboardButton);
      await t.pumpAndSettle();
      expect(find.byType(TextField), findsNothing);
      expect(find.text('Esc'), findsOneWidget);
      expect(find.byTooltip('键盘'), findsOneWidget);
      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(find.text('Esc'), findsNothing);
      expect(find.byType(TextField), findsNothing);
      expect(tools, findsOneWidget);

      t.view.physicalSize = const Size(1280, 800);
      await t.pumpAndSettle();
      await expectLandscapeFrame(t, port, fullscreen: true);
      final landscapeRect = t.getRect(tools);
      expect(landscapeRect.left, greaterThanOrEqualTo(0));
      expect(landscapeRect.top, greaterThanOrEqualTo(0));
      expect(landscapeRect.right, lessThanOrEqualTo(1280));
      expect(landscapeRect.bottom, lessThanOrEqualTo(800));
      expect((landscapeRect.center.dy - 400).abs(), lessThan(180));

      await t.tap(find.byTooltip('退出全屏'));
      await t.pumpAndSettle();
      await expectLandscapeFrame(t, port);
      expect(overlays.last, ['SystemUiOverlay.bottom']);
      expect(t.getSize(find.byType(SystemShortcuts)).height, 44);
      expect(tools, findsNothing);
      expect(find.byTooltip('全屏'), findsOneWidget);
      await t.tap(find.byTooltip('全屏'));
      await t.pumpAndSettle();
      expect(tools, findsOneWidget);
      final reentered = t.getRect(tools);
      expect(reentered.left, greaterThanOrEqualTo(0));
      expect(reentered.top, greaterThanOrEqualTo(0));
      expect(reentered.right, lessThanOrEqualTo(1280));
      expect(reentered.bottom, lessThanOrEqualTo(800));
      expect((reentered.center.dy - 400).abs(), lessThan(180));
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );

  testWidgets(
    'Android portrait custom controls never request the platform keyboard',
    (t) async {
      t.view.devicePixelRatio = 1;
      t.view.physicalSize = const Size(800, 1280);
      t.view.viewPadding = const FakeViewPadding(top: 105, bottom: 16);
      t.view.padding = const FakeViewPadding(top: 105, bottom: 16);
      addTearDown(t.view.resetPadding);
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

      final pad = find.byKey(const ValueKey('trackpad'));
      final viewport = find.byKey(const ValueKey('desktop.viewport'));
      expect(find.text('Enter'), findsOneWidget);
      expect(find.byType(TextField), findsNothing);
      expect(t.testTextInput.isVisible, isFalse);
      final shownRect = t.getRect(viewport);
      final library = find.byTooltip('系统库');
      expect(t.getTopLeft(library).dy, 3);
      expect(shownRect.top, kMinInteractiveDimension + 6);
      expect(t.getTopLeft(find.byType(Texture)).dy, shownRect.top);
      expect(t.getBottomRight(find.byType(PortraitControls)).dy, 1280 - 16);

      await t.tap(find.text('Esc'));
      await t.pump();
      expect(port.args('key').last, [27, 0x200]);
      expect(t.testTextInput.isVisible, isFalse);

      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(pad, findsNothing);
      expect(find.text('Enter'), findsNothing);
      expect(find.byType(TextField), findsNothing);
      expect(t.testTextInput.isVisible, isFalse);
      final hiddenRect = t.getRect(viewport);
      expect(hiddenRect.top, shownRect.top);
      expect(t.getTopLeft(library).dy, 3);
      expect(t.getTopLeft(find.byType(Texture)).dy, shownRect.top);

      // Inset changes alone never create an editor or show the system IME.
      for (final inset in <double>[0, 180, 420]) {
        t.view.viewInsets = FakeViewPadding(bottom: inset);
        await t.pumpAndSettle();
        expect(find.byType(TextField), findsNothing);
        expect(t.testTextInput.isVisible, isFalse);
      }
      t.view.viewInsets = FakeViewPadding.zero;
      await t.pumpAndSettle();
      await t.tap(find.byTooltip('键盘'));
      await t.pumpAndSettle();
      expect(find.text('Enter'), findsOneWidget);
      expect(t.getRect(viewport).top, closeTo(shownRect.top, 1));
      expect(t.takeException(), isNull);
    },
    variant:
        const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.android}),
  );
}
