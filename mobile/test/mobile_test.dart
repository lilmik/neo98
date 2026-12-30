// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';

import 'package:flutter/gestures.dart';
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:neo98_mobile/desktop.dart';
import 'package:neo98_mobile/main.dart';
import 'package:neo98_mobile/portrait_controls.dart';
import 'package:neo98_mobile/runtime.dart';

class FakePort implements RuntimePort {
  final List<MethodCall> calls = [];
  final Map<String, Object> state = {
    'machines': [
      {
        'id': 'one',
        'language': 'CN',
        'bytes': 855638016,
        'title': 'Win98SE-zh-CN'
      }
    ],
    'panel': [2360, 1640],
    'resolution': '800 × 600',
    'compatibility': 7,
    'active': '',
    'programs': ['notepad', 'dos', 'excel'],
    'texture': -1,
    'width': 0,
    'height': 0,
    'ready': false,
    'paused': false,
    'stopped': '',
    'window': '',
  };
  Future<void> Function(String, Object?)? callback;
  Completer<Object?>? importing;
  @override
  void listen(Future<void> Function(String, Object?)? listener) {
    callback = listener;
  }

  List<Object?> args(String name) => [
        for (final call in calls)
          if (call.method == name) call.arguments
      ];
  @override
  Future<Object?> call(String method, [Object? arguments]) async {
    calls.add(MethodCall(method, arguments));
    switch (method) {
      case 'resolution':
        state['resolution'] = arguments!;
      case 'compatibility':
        state['compatibility'] = arguments!;
      case 'screenPlane':
        state['screenPlane'] = arguments!;
        return arguments as bool;
      case 'start':
        final params = arguments as Map;
        state.addAll({
          'active': params['id'],
          'startupProgram': params['program'] ?? state['startupProgram'] ?? '',
          'width': params['width'],
          'height': params['height'],
          'texture': 0,
          'ready': true,
          'stopped': '',
          'paused': false
        });
      case 'pause':
        state['paused'] = arguments!;
      case 'capture':
        await callback!('capture', {'enabled': arguments, 'locked': false});
      case 'import':
        return (importing = Completer<Object?>()).future;
      case 'cancelImport':
        importing?.complete(null);
      case 'remove':
        state['machines'] = [];
    }
    return state;
  }
}

Future<FakePort> show(WidgetTester tester,
    {bool desktop = false, Size? size, FakePort? fake}) async {
  tester.view.devicePixelRatio = 1;
  tester.view.physicalSize = size ?? const Size(1180, 820);
  addTearDown(tester.view.resetPhysicalSize);
  addTearDown(tester.view.resetDevicePixelRatio);
  final port = fake ?? FakePort();
  await tester.pumpWidget(Neo98App(model: RuntimeModel(port)));
  await tester.pumpAndSettle();
  if (desktop) {
    await tester.tap(find.text('启动 Windows'));
    await tester.pumpAndSettle();
  }
  return port;
}

Future<void> relay(WidgetTester t, FakePort port, int phase, Offset point,
    {int vertical = 0, int horizontal = 0}) {
  final view = t.view.physicalSize / t.view.devicePixelRatio;
  return port.callback!('simulatorRight', [
    phase,
    point.dx / view.width,
    point.dy / view.height,
    if (phase == 6) ...[vertical, horizontal],
  ]);
}

Future<void> expectFixedScreen(
    WidgetTester t, FakePort port, Finder screen) async {
  final rect = t.getRect(screen);
  final start = port.args('pointer').length;
  final first = await t.startGesture(rect.center - const Offset(60, 0));
  final second = await t.startGesture(rect.center + const Offset(60, 0));
  await first.moveBy(const Offset(-60, 30));
  await second.moveBy(const Offset(60, 30));
  await t.pump(const Duration(seconds: 1));
  expect(t.getRect(screen), rect);
  await first.up();
  await second.moveBy(const Offset(0, 50));
  await second.up();
  await t.pump(const Duration(milliseconds: 100));
  expect(t.getRect(screen), rect);
  expect(
      port.args('pointer').sublist(start).cast<List>().map((e) => e.last), [0]);
}

void main() {
  test('half-width input supports DOS paths, redirection and formulas', () {
    expect(halfWidthInput('ｄｉｒ　Ｃ：、目录、文件。txt》Ｃ：、a。txt'),
        r'dir C:\目录\文件.txt>C:\a.txt');
    expect(halfWidthInput('＝ＳＵＭ（Ａ１：Ａ２）'), '=SUM(A1:A2)');
    expect(halfWidthInput(r'C:\WINDOWS\CALC.EXE'), r'C:\WINDOWS\CALC.EXE');
  });

  testWidgets('the keyboard button toggles custom controls without an IME',
      (t) async {
    await show(t, desktop: true);
    await t.longPress(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.byType(EditableText), findsNothing);
    expect(find.text('Esc'), findsOneWidget);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.byType(EditableText), findsNothing);
    expect(find.text('Esc'), findsNothing);
    await t.longPress(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    expect(find.text('记事本'), findsOneWidget);
  });

  test('iPad resolutions are bounded, proportional and distinct', () {
    const pad = Size(2360, 1640);
    expect(Resolution.supported(pad).map((r) => r.size(pad)), const [
      Size(800, 600),
      Size(1024, 768),
      Size(1180, 820),
      Size(1888, 1312),
      pad
    ]);
    expect(Resolution.supported(const Size(800, 600)),
        [Resolution.scaled, Resolution.native]);
    for (final panel in const [
      Size(2048, 1536),
      Size(2388, 1668),
      Size(2796, 1290),
      Size(2732, 2048)
    ]) {
      final modes = Resolution.supported(panel);
      expect(modes.map((r) => r.size(panel)).toSet().length, modes.length);
      expect(modes.last.size(panel), panel);
      for (final ratio in [Resolution.half, Resolution.scaled]) {
        final s = ratio.size(panel);
        expect(s.aspectRatio, closeTo(panel.aspectRatio, .002));
      }
    }
  });

  testWidgets('an iPad starts at half width and keeps the desktop on rotation',
      (t) async {
    final port = FakePort();
    port.state['resolution'] = '';
    await show(t, desktop: true, size: const Size(820, 1180), fake: port);
    final boot = port.args('start').single as Map;
    expect([boot['width'], boot['height']], [820, 615]);
    expect(t.getSize(find.byType(Texture)), const Size(820, 615));
    expect(t.getTopLeft(find.byType(Texture)), const Offset(0, 54));
    t.view.physicalSize = const Size(1180, 820);
    await t.pumpAndSettle();
    expect(port.args('resize'), [
      [1180, 722]
    ]);
    await port.callback!('frame', {'width': 1180, 'height': 722});
    await t.pumpAndSettle();
    t.view.physicalSize = const Size(820, 1180);
    await t.pumpAndSettle();
    expect(port.args('resize').last, [820, 615]);
    await port.callback!('frame', {'width': 820, 'height': 615});
    await t.pumpAndSettle();
    expect(t.getTopLeft(find.byType(Texture)), const Offset(0, 54));
    expect(port.args('start'), hasLength(1));
  });

  testWidgets('compatibility options persist and lock until shutdown',
      (t) async {
    final fake = FakePort()..state['hostReservedKeys'] = true;
    final port = await show(t, fake: fake, size: const Size(320, 568));
    Finder chip(String label) =>
        find.ancestor(of: find.text(label), matching: find.byType(ChoiceChip));
    Future<void> choose(String label) async {
      await t.ensureVisible(chip(label));
      await t.tap(chip(label));
      await t.pumpAndSettle();
    }

    await t.tap(find.byTooltip('兼容性设置'));
    await t.pumpAndSettle();
    expect(t.widget<ChoiceChip>(chip('持续按住')).selected, isTrue);
    expect(t.widget<ChoiceChip>(chip('系统 GM.DLS 优先')).selected, isTrue);
    expect(t.widget<ChoiceChip>(chip('请求关闭窗口')).selected, isTrue);
    await choose('重复点按（兼容旧版）');
    await choose('内置合成');
    await choose('原始按键');
    expect(port.args('compatibility'), [6, 4, 0]);
    expect(t.widget<ChoiceChip>(chip('原始按键')).selected, isTrue);
    await t.tap(find.text('完成'));
    await t.pumpAndSettle();
    await t.ensureVisible(find.text('启动 Windows'));
    await t.tap(find.text('启动 Windows'));
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('系统库'));
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('兼容性设置'));
    await t.pumpAndSettle();
    expect(t.widget<ChoiceChip>(chip('重复点按（兼容旧版）')).selected, isTrue);
    expect(t.widget<ChoiceChip>(chip('持续按住')).onSelected, isNull);
    expect(port.args('compatibility'), [6, 4, 0]);
    fake.state['stopped'] = 'Windows 已关闭';
    fake.state['paused'] = false;
    fake.state['ready'] = false;
    await port.callback!('stopped', 'Windows 已关闭');
    await t.pumpAndSettle();
    expect(t.widget<ChoiceChip>(chip('持续按住')).onSelected, isNotNull);
    await choose('持续按住');
    expect(port.args('compatibility'), [6, 4, 0, 1]);
    expect(t.takeException(), isNull);
  });

  testWidgets('legacy direction option sends repeated key taps until release',
      (t) async {
    final fake = FakePort()..state['compatibility'] = 6;
    final port =
        await show(t, fake: fake, desktop: true, size: const Size(430, 932));
    final up = await t.startGesture(t.getCenter(find.text('↑')));
    expect(port.args('key'), [
      [38, 0]
    ]);
    await t.pump(const Duration(milliseconds: 750));
    await up.up();
    final taps = port.args('key');
    expect(taps.length, greaterThan(1));
    expect(taps, everyElement([38, 0]));
    await t.pump(const Duration(seconds: 2));
    expect(port.args('key'), taps);
    expect(port.args('arrow'), isEmpty);
  });

  testWidgets('a stopped guest powers on from either screen and can reboot',
      (t) async {
    final port = await show(t, desktop: true);
    Future<void> shutdown() async {
      await port.callback!('stopped', 'Windows 已关闭');
      await t.pumpAndSettle();
      expect(find.text('开机'), findsOneWidget);
      expect(find.byType(Texture), findsNothing);
    }

    await shutdown();
    await t.tap(find.text('开机'));
    await t.pumpAndSettle();
    expect(port.args('start'), hasLength(2));
    expect(find.byType(Texture), findsOneWidget);
    await shutdown();
    await t.tap(find.text('返回系统库'));
    await t.pumpAndSettle();
    expect(find.text('已关机'), findsOneWidget);
    await t.tap(find.text('800 × 600'));
    await t.pumpAndSettle();
    await t.tap(find.text('1024 × 768'));
    await t.pumpAndSettle();
    await t.tap(find.text('开机'));
    await t.pumpAndSettle();
    expect((port.args('start').last as Map)['width'], 1024);
    await port.callback!('reboot', '正在重新启动 Windows');
    await t.pumpAndSettle();
    expect(port.args('start'), hasLength(4));
    expect(find.byType(Texture), findsOneWidget);
    expect(find.text('开机'), findsNothing);
  });

  testWidgets('library selects an actual guest mode, keeps a paused machine',
      (t) async {
    final port = await show(t);
    expect(find.byTooltip('选择显示方式'), findsNothing);
    expect(find.textContaining('816 MB'), findsOneWidget);
    await t.tap(find.text('800 × 600'));
    await t.pumpAndSettle();
    await t.tap(find.text('1888 × 1312（80%）'));
    await t.pumpAndSettle();
    await t.tap(find.text('启动 Windows'));
    await t.pumpAndSettle();
    final args = port.args('start').single as Map;
    expect([args['width'], args['height']], [1888, 1312]);
    expect(t.widget<Texture>(find.byType(Texture)).textureId, 0);
    await t.tap(find.byTooltip('系统库'));
    await t.pumpAndSettle();
    expect(port.args('pause'), [true]);
    expect(find.text('已暂停'), findsOneWidget);
    await t.tap(find.text('返回桌面'));
    await t.pumpAndSettle();
    expect(port.args('start').length, 2);
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    expect(t.getSize(find.byType(Texture)), const Size(1180, 820));
    expect(find.text('Ctrl+Alt+Del'), findsNothing);
    final restore = find.byTooltip('退出全屏');
    final before = t.getCenter(restore);
    await t.drag(restore, const Offset(-160, 100));
    await t.pumpAndSettle();
    expect(t.getCenter(restore), before);
    expect(port.args('pointer'), isEmpty);
    await t.tap(find.byTooltip('退出全屏'));
    await t.pumpAndSettle();
    expect(find.text('Ctrl+Alt+Del'), findsOneWidget);
    expect(find.byTooltip('键盘'), findsOneWidget);
  });

  testWidgets('display choice can change both ways with a paused guest',
      (t) async {
    final port = FakePort();
    port.state['supportsDisplayChoice'] = true;
    port.state['screenPlane'] = false;
    await show(t, fake: port, size: const Size(360, 760), desktop: true);
    await t.tap(find.byTooltip('系统库'));
    await t.pumpAndSettle();
    final picker = find.byTooltip('选择显示方式');
    expect(find.text('像素清晰'), findsOneWidget);
    expect(find.text('已暂停'), findsOneWidget);
    await t.tap(picker);
    await t.pumpAndSettle();
    await t.tap(find.text('视频直显'));
    await t.pumpAndSettle();
    expect(find.text('视频直显'), findsOneWidget);
    expect(find.text('已暂停'), findsOneWidget);
    await t.tap(picker);
    await t.pumpAndSettle();
    await t.tap(find.text('像素清晰'));
    await t.pumpAndSettle();
    expect(find.text('像素清晰'), findsOneWidget);
    expect(find.text('800 × 600'), findsOneWidget);
    expect(port.args('screenPlane'), [true, false]);
    expect(port.args('start'), hasLength(1));
    expect(port.args('resolution'), isEmpty);
    expect(port.args('resize'), isEmpty);
    expect(port.args('pause'), [true]);
    expect(t.takeException(), isNull);
  });

  testWidgets('display choice is disabled during a library operation',
      (t) async {
    final port = FakePort();
    port.state['supportsDisplayChoice'] = true;
    port.state['screenPlane'] = true;
    await show(t, fake: port);
    expect(find.text('视频直显'), findsOneWidget);
    final picker = find.byType(PopupMenuButton<bool>);
    expect(t.widget<PopupMenuButton<bool>>(picker).enabled, isTrue);
    await t.tap(find.text('导入系统包'));
    await t.pump();
    expect(t.widget<PopupMenuButton<bool>>(picker).enabled, isFalse);
    port.importing!.complete(null);
    await t.pumpAndSettle();
    expect(t.widget<PopupMenuButton<bool>>(picker).enabled, isTrue);
  });

  testWidgets('import progress and cancellation keep library intact',
      (t) async {
    final port = FakePort();
    port.state['machines'] = [];
    await show(t, fake: port, size: const Size(360, 760));
    await t.tap(find.text('导入系统包'));
    await t.pump();
    await port.callback!('progress', .4);
    await t.pump();
    expect(find.textContaining('40%'), findsOneWidget);
    await t.tap(find.text('取消'));
    await t.pumpAndSettle();
    expect(port.args('cancelImport').length, 1);
    expect(find.textContaining('40%'), findsNothing);
    expect(find.text('启动 Windows'), findsNothing);
  });

  testWidgets('program groups only show applications found in the active drive',
      (t) async {
    final port = await show(t, desktop: true);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    expect(find.text('MS-DOS 方式'), findsOneWidget);
    expect(find.text('3DMark2000'), findsNothing);
    expect(find.text('浏览器'), findsNothing);
    await t.tap(find.text('Office XP'));
    await t.pumpAndSettle();
    expect(find.text('Word'), findsNothing);
    await t.tap(find.text('Excel'));
    await t.pumpAndSettle();
    expect(port.args('program'), ['excel']);
  });

  testWidgets('the games menu opens titles installed on the data drive',
      (t) async {
    final port = FakePort();
    port.state['programs'] = ['ekd', 'shin', 'shintw', 'pal98', 'elemarts'];
    await show(t, fake: port, desktop: true);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await t.tap(find.text('游戏'));
    await t.pumpAndSettle();
    expect(find.text('魔法少年'), findsOneWidget);
    expect(find.text('仙剑奇侠传98'), findsOneWidget);
    expect(find.text('蜡笔小新（粤语）'), findsOneWidget);
    expect(find.text('蜡笔小新（台配国语）'), findsOneWidget);
    expect(find.text('扫雷'), findsNothing);
    await t.tap(find.text('三国志英杰传（DOS）'));
    await t.pumpAndSettle();
    expect(port.args('program'), ['ekd']);
  });

  testWidgets('Elemental Arts settings opens its own desktop shortcut',
      (t) async {
    final port = FakePort();
    port.state['programs'] = ['elemarts', 'elemartsSetup'];
    await show(t, fake: port, desktop: true);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await t.tap(find.text('游戏'));
    await t.pumpAndSettle();
    expect(find.text('魔法少年'), findsOneWidget);
    await t.tap(find.text('魔法少年设置'));
    await t.pumpAndSettle();
    expect(port.args('program'), ['elemartsSetup']);
    expect(Program.all.firstWhere((p) => p.id == 'elemartsSetup').file,
        'WINDOWS/Desktop/游戏/魔法少年设置.lnk');
  });

  testWidgets('the original SWD starts via its sound driver batch file',
      (t) async {
    final port = FakePort();
    port.state['programs'] = ['swd', 'swd2', 'swda'];
    await show(t, fake: port, desktop: true);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await t.tap(find.text('游戏'));
    await t.pumpAndSettle();
    expect(find.text('轩辕剑贰'), findsOneWidget);
    expect(find.text('轩辕剑外传·枫之舞'), findsOneWidget);
    expect(find.text('魔法少年'), findsNothing);
    await t.tap(find.text('轩辕剑'));
    await t.pumpAndSettle();
    expect(port.args('program'), ['swd']);
    expect(
        Program.all.firstWhere((p) => p.id == 'swd').file, 'D:/SWD/Play.bat');
  });

  testWidgets('status-bar tap cannot close a new iPad sheet', (t) async {
    t.view.padding = const FakeViewPadding(top: 32);
    addTearDown(t.view.resetPadding);
    await show(t, desktop: true);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await t.tapAt(Offset.zero);
    await t.pumpAndSettle();
    expect(find.text('MS-DOS 方式'), findsOneWidget);
    await t.tapAt(const Offset(50, 100));
    await t.pumpAndSettle();
    expect(find.text('MS-DOS 方式'), findsNothing);
  },
      variant:
          const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.iOS}));

  FakePort withGameDrive() {
    final port = FakePort();
    port.state['machines'] = [
      ...(port.state['machines'] as List),
      {
        'id': 'game',
        'title': '魔法少年',
        'language': 'CN',
        'bytes': 780000000,
        'elementalArts': true,
      }
    ];
    return port;
  }

  testWidgets('all library cards start Windows without a game shortcut',
      (t) async {
    final port = withGameDrive();
    await show(t, fake: port);
    expect(find.text('启动魔法少年'), findsNothing);
    expect(find.text('启动 Windows'), findsNWidgets(2));
    await t.tap(find.text('启动 Windows').last);
    await t.pumpAndSettle();
    final args = port.args('start').single as Map;
    expect(args['id'], 'game');
    expect(args.containsKey('program'), isFalse);
    expect(find.byTooltip('打开程序'), findsOneWidget);
  });

  testWidgets('test launch retains game controls and resume', (t) async {
    final port = withGameDrive();
    port.state['test'] = ['--test-start', '--test-elemarts'];
    await show(t, fake: port);
    final args = port.args('start').single as Map;
    expect(args['id'], 'game');
    expect(args['program'], 'elemarts');
    expect(args['programs']['elemarts'], 'Elemarts/FT.exe');
    expect(find.byTooltip('打开程序'), findsNothing);
    for (final label in ['←', '↑', '↓', '→', 'Esc', '确认']) {
      await t.tapAt(t.getCenter(find.text(label)));
      await t.pump();
    }
    expect(port.args('arrow'), [
      for (final vk in [37, 38, 40, 39]) ...[
        [vk, 1],
        [vk, 0]
      ],
    ]);
    expect(port.args('key'), [
      [27, 0],
      [13, 0]
    ]);
    final left = await t.startGesture(t.getCenter(find.text('←')));
    final up = await t.startGesture(t.getCenter(find.text('↑')));
    await t.pump(const Duration(seconds: 1));
    await left.up();
    await up.cancel();
    expect(port.args('arrow').sublist(8), [
      [37, 1],
      [38, 1],
      [37, 0],
      [38, 0]
    ]);
    await t.tap(find.byTooltip('系统库'));
    await t.pumpAndSettle();
    await t.tap(find.text('返回游戏'));
    await t.pumpAndSettle();
    expect(find.text('确认'), findsOneWidget);
    t.view.physicalSize = const Size(320, 568);
    await t.pumpAndSettle();
    expect(t.takeException(), isNull);
  });

  for (final size in [const Size(820, 1180), const Size(430, 932)]) {
    testWidgets('portrait arrow, navigation and volume keys align at $size',
        (t) async {
      final port = await show(t, desktop: true, size: size);
      Rect cap(String label) =>
          t.getRect(find.bySemanticsIdentifier('desktop.key.$label'));
      final up = cap('38'),
          down = cap('40'),
          left = cap('37'),
          right = cap('39');
      expect(up.center.dx, closeTo(down.center.dx, .01));
      expect(up.bottom, lessThanOrEqualTo(down.top + .01));
      final media = [cap('173'), cap('174'), cap('175')];
      final top = [cap('45'), cap('36'), cap('33')];
      final bottom = [cap('46'), cap('35'), cap('34')];
      for (var i = 0; i < 3; i++) {
        expect(media[i].center.dx, closeTo(top[i].center.dx, .01));
        expect(media[i].width, closeTo(top[i].width, .01));
        expect(media[i].bottom, closeTo(top[i].top, .01));
        expect(media[i].top, closeTo(cap('123').top, .01));
        expect(media[i].height, closeTo(cap('123').height * 7 / 8, .01));
        expect(top[i].center.dx, closeTo(bottom[i].center.dx, .01));
        expect(top[i].center.dy, closeTo(top.first.center.dy, .01));
        expect(bottom[i].center.dy, closeTo(bottom.first.center.dy, .01));
        expect(top[i].bottom, lessThanOrEqualTo(bottom[i].top + .01));
        if (i > 0) expect(top[i].left, greaterThan(top[i - 1].left));
      }
      expect(cap('123').right, lessThan(media.first.left));
      expect(top.first.height, closeTo(cap('8').height * .8, .01));
      expect(bottom.first.height, closeTo(top.first.height, .01));
      final pad = t.getRect(find.byKey(const ValueKey('trackpad')));
      expect(pad.top, closeTo(bottom.first.bottom, .01));
      expect(pad.bottom, closeTo(cap('32').top, .01));
      expect(left.center.dy, closeTo(down.center.dy, .01));
      expect(right.center.dy, closeTo(down.center.dy, .01));
      expect(
          left.center.dx + right.center.dx, closeTo(2 * down.center.dx, .01));
      for (final key in [left, right, up]) {
        expect(key.width, closeTo(down.width, .01));
      }
      for (final arrow in ['↑', '←', '↓', '→']) {
        await t.tap(find.text(arrow));
        await t.pump();
      }
      expect(port.args('arrow'), [
        for (final vk in [38, 37, 40, 39]) ...[
          [vk, 1],
          [vk, 0]
        ],
      ]);
      expect(port.args('key'), isEmpty);
    });
  }

  testWidgets(
      'portrait arrows hold independently and release on exit or cancel',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(430, 932));
    Offset center(String label) => t.getCenter(find.text(label));
    final left = await t.startGesture(center('←'));
    final up = await t.startGesture(center('↑'));
    await t.pump(const Duration(seconds: 2));
    expect(port.args('arrow'), [
      [37, 1],
      [38, 1]
    ]);
    await left.moveTo(center('Space'));
    await t.pump();
    expect(port.args('arrow'), [
      [37, 1],
      [38, 1],
      [37, 0]
    ]);
    await left.up();
    await up.cancel();
    await t.pump();
    expect(port.args('arrow'), [
      [37, 1],
      [38, 1],
      [37, 0],
      [38, 0]
    ]);
    expect(port.args('key'), isEmpty);
    expect(port.args('hardware'), isEmpty);

    final shift = await t.startGesture(t.getCenter(find.text('Shift')));
    await t.tap(find.text('↑'));
    await shift.up();
    expect(port.args('key'), [
      [16, 0x100],
      [16, 0x200]
    ]);
    expect(port.args('arrow').sublist(4), [
      [38, 1],
      [38, 0]
    ]);
    await t.tap(find.text('↑'));
    expect(port.args('arrow').sublist(6), [
      [38, 1],
      [38, 0]
    ]);
  });

  testWidgets('portrait arrows release on keyboard, background and pause',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(430, 932));
    Future<TestGesture> hold() => t.startGesture(t.getCenter(find.text('→')));
    final keyboard = await hold();
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await keyboard.up();
    expect(port.args('arrow'), [
      [39, 1],
      [39, 0]
    ]);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();

    final background = await hold();
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
    await t.pump();
    expect(port.args('arrow').sublist(2), [
      [39, 1],
      [39, 0]
    ]);
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
    await background.up();
    await t.pump();

    final pause = await hold();
    await t.tap(find.byTooltip('暂停'));
    await t.pumpAndSettle();
    await pause.up();
    expect(port.args('arrow').sublist(4), [
      [39, 1],
      [39, 0]
    ]);
  });

  testWidgets('portrait iPad reserves the top inset for the toolbar',
      (t) async {
    const padding = FakeViewPadding(top: 24, bottom: 20);
    t.view.padding = padding;
    t.view.viewPadding = padding;
    addTearDown(t.view.resetPadding);
    addTearDown(t.view.resetViewPadding);
    final port = await show(t, desktop: true, size: const Size(800, 1200));
    expect(
        t.getBottomLeft(find.byType(PortraitControls)).dy, closeTo(1180, .001));
    expect(t.getTopLeft(find.byType(Texture)), const Offset(0, 54));
    await t.tapAt(const Offset(400, 12));
    await t.pump(const Duration(milliseconds: 120));
    expect(port.args('pointer'), isEmpty);
    await t.tapAt(const Offset(400, 66));
    await t.pump(const Duration(milliseconds: 120));
    expect(port.args('pointer'), [
      [400, 12, 0],
      [400, 12, 1],
      [400, 12, 0],
    ]);
  },
      variant:
          const TargetPlatformVariant(<TargetPlatform>{TargetPlatform.iOS}));

  testWidgets('portrait keeps the display below the toolbar and sends PC keys',
      (t) async {
    t.view.padding = const FakeViewPadding(top: 24, bottom: 20);
    addTearDown(t.view.resetPadding);
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final picture = find.byType(Texture);
    final pad = find.byKey(const ValueKey('trackpad'));
    expect(t.getTopLeft(picture), offsetMoreOrLessEquals(const Offset(0, 54)));
    expect(t.getSize(picture).height, closeTo(615, .001));
    for (final label in ['系统库', '打开程序', '系统快捷键', '捕获键鼠', '键盘', '暂停', '全屏']) {
      expect(t.getCenter(find.byTooltip(label)).dy, closeTo(27, .001));
    }
    expect(t.getTopLeft(pad).dx,
        greaterThan(t.getTopRight(find.text('Enter')).dx));
    expect(t.getCenter(find.text('左键')).dx,
        lessThan(t.getCenter(find.text('右键')).dx));
    for (final label in [
      'Ctrl',
      'Alt',
      'Del',
      'Shift',
      ':',
      'Caps',
      'N',
      'Caps',
      'F12',
      'Enter'
    ]) {
      await t.tap(find.text(label));
      await t.pump();
    }
    expect(port.args('key'), [
      for (final vk in [17, 18, 46]) ...[
        [vk, 0x100],
        [vk, 0x200],
      ],
      [16, 0x100],
      [186, 0x100],
      [186, 0x200],
      [16, 0x200],
      for (final vk in [20, 78, 20, 123, 13]) ...[
        [vk, 0x100],
        [vk, 0x200],
      ]
    ]);
    await port.callback!(
        'frame', {'width': 640, 'height': 400, 'halfWidth': true});
    await t.pumpAndSettle();
    expect(t.getTopLeft(picture).dy, closeTo(54, .001));
    expect(t.getSize(picture).aspectRatio, closeTo(1.6, .001));
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(pad, findsNothing);
    expect(t.getTopLeft(picture).dy, closeTo(54, .001));
    expect(find.byType(EditableText), findsNothing);
    expect(find.text('Esc'), findsNothing);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(pad, findsOneWidget);
    expect(t.getTopLeft(picture).dy, closeTo(54, .001));
    expect(t.takeException(), isNull);
  });

  testWidgets(
      'trackpad keeps relative motion, clicks, held drags and releases on rotation',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final pad = find.byKey(const ValueKey('trackpad'));
    await t.tap(pad);
    await t.pump(const Duration(milliseconds: 100));
    await t.tap(find.text('右键'));
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('trackpad'), [
      [0, 0, 1],
      [0, 0, 0],
      [0, 0, 2],
      [0, 0, 0]
    ]);
    final left = await t.startGesture(t.getCenter(find.text('左键')), pointer: 5);
    final move = await t.startGesture(t.getCenter(pad), pointer: 6);
    await move.moveBy(const Offset(20, -7));
    await move.up();
    expect((port.args('trackpad').last as List).last, 1);
    expect((port.args('trackpad').last as List)[0], greaterThan(0));
    expect((port.args('trackpad').last as List)[1], lessThan(0));
    await t.pump(const Duration(milliseconds: 100));
    await left.up();
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('trackpad').last, [0, 0, 0]);
    final right =
        await t.startGesture(t.getCenter(find.text('右键')), pointer: 7);
    t.view.physicalSize = const Size(1180, 820);
    await t.pumpAndSettle();
    await right.up();
    expect(port.args('trackpad').last, [0, 0, 0]);
    expect(pad, findsNothing);
    expect(port.args('start'), hasLength(1));
    expect(t.takeException(), isNull);
  });

  Future<void> checkWheel(WidgetTester t, FakePort port, TestGesture first,
      TestGesture second) async {
    Future<void> slide(double dy) async {
      await first.moveBy(Offset(0, dy));
      await second.moveBy(Offset(0, dy));
      await t.pump();
    }

    await slide(-3);
    await slide(-5);
    expect(port.args('touchScroll'), isEmpty);
    await slide(-1);
    expect(port.args('touchScroll'), [
      [-40, 0]
    ]);
    await slide(-9);
    await slide(-9);
    expect(port.args('touchScroll'), [
      [-40, 0],
      [-40, 0],
      [-40, 0]
    ]);

    // A fast swipe sends one combined delta and leaves 8 pixels behind.
    await slide(-35);
    expect(port.args('touchScroll'), hasLength(4));
    expect(port.args('touchScroll').last, [-120, 0]);
    await slide(4);
    await slide(4);
    expect(port.args('touchScroll'), hasLength(4));
    await slide(1);
    expect(port.args('touchScroll'), hasLength(5));
    expect(port.args('touchScroll').last, [40, 0]);

    await slide(26);
    expect(port.args('touchScroll'), hasLength(6));
    expect(port.args('touchScroll').last, [80, 0]);
    await slide(-9);
    expect(port.args('touchScroll'), hasLength(7));
    expect(port.args('touchScroll').last, [-40, 0]);
  }

  for (final locked in [false, true]) {
    testWidgets(
        'trackpad two-finger wheel suppresses motion and taps until both fingers lift '
        '(locked=$locked)', (t) async {
      final port = await show(t, desktop: true, size: const Size(820, 1180));
      if (locked) {
        await port.callback!('capture', {'enabled': true, 'locked': true});
        await t.pumpAndSettle();
      }
      final center = t.getCenter(find.byKey(const ValueKey('trackpad')));
      final first = await t.startGesture(center - const Offset(30, 0));
      final second = await t.startGesture(center + const Offset(30, 0));
      await checkWheel(t, port, first, second);
      final beforeLift = port.args('touchScroll');
      await second.up();
      await first.moveBy(const Offset(20, 40));
      await first.up();
      await t.pump(const Duration(milliseconds: 100));
      expect(port.args('touchScroll'), beforeLift);
      expect(port.args('pointer'), isEmpty);
      expect(port.args('trackpad'), isEmpty);

      final finger = await t.startGesture(center);
      await finger.moveBy(const Offset(20, 0));
      await finger.up();
      await t.pump(const Duration(milliseconds: 100));
      expect(port.args('trackpad'), [
        [greaterThan(0), 0, 0]
      ]);
    });
  }

  testWidgets('a narrow window and rotation keep the same live texture',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(375, 667));
    final picture = find.byType(Texture);
    expect(t.getSize(picture).aspectRatio, closeTo(4 / 3, .001));
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsNothing);
    t.view.physicalSize = const Size(667, 375);
    t.view.viewInsets = const FakeViewPadding(bottom: 176);
    addTearDown(t.view.resetViewInsets);
    await t.pumpAndSettle();
    expect(t.getSize(picture).height, greaterThan(0));
    expect(t.getSize(picture).aspectRatio, closeTo(4 / 3, .001));
    await t.tap(find.byTooltip('键盘'));
    t.view.resetViewInsets();
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    expect(t.getSize(picture), const Size(500, 375));
    expect(port.args('start'), hasLength(1));
    expect(port.args('pointer'), isEmpty);
    expect(t.takeException(), isNull);
  });

  testWidgets('portrait fullscreen fills both axes and maps the entire guest',
      (t) async {
    const size = Size(800, 1200);
    final port = await show(t, desktop: true, size: size);
    final picture = find.byType(Texture);
    final original = t.getRect(picture);
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    expect(port.args('resize').last, [800, 1200]);
    expect(t.getSize(picture), const Size(800, 600));
    await port.callback!('frame', {'width': 800, 'height': 1200});
    await t.pumpAndSettle();
    expect(t.getRect(picture), Offset.zero & size);
    await expectFixedScreen(t, port, picture);
    expect(find.byKey(const ValueKey('trackpad')), findsNothing);
    for (final x in [0, 799]) {
      for (final y in [0, 1199]) {
        await t.tapAt(Offset(x + .5, y + .5));
        await t.pump(const Duration(milliseconds: 120));
        expect(port.args('pointer').last, [x, y, 0]);
      }
    }
    await port.callback!('frame', {'width': 640, 'height': 400});
    await t.pumpAndSettle();
    expect(t.getRect(picture), const Rect.fromLTWH(0, 350, 800, 500));
    await t.tapAt(const Offset(400, 725));
    await t.pump(const Duration(milliseconds: 120));
    expect(port.args('pointer').last, [320, 300, 0]);
    await port.callback!('frame', {'width': 800, 'height': 600});
    await t.tap(find.byTooltip('退出全屏'));
    await t.pumpAndSettle();
    expect(port.args('resize').last, [800, 600]);
    expect(t.getRect(picture), original);
    expect(port.args('start'), hasLength(1));
  });

  testWidgets('portrait, landscape and fullscreen keep keyboard modes separate',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final pad = find.byKey(const ValueKey('trackpad'));
    expect(pad, findsOneWidget);
    expect(find.text('Esc'), findsOneWidget);

    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsNothing);
    expect(find.byType(EditableText), findsNothing);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(pad, findsOneWidget);

    t.view.physicalSize = const Size(1180, 820);
    await t.pumpAndSettle();
    expect(pad, findsNothing);
    expect(find.text('Esc'), findsNothing);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsOneWidget);
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsNothing);
    expect(find.byTooltip('退出全屏'), findsOneWidget);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsOneWidget);
    expect(find.byType(EditableText), findsNothing);
    await t.tap(find.byTooltip('退出全屏'));
    await t.pumpAndSettle();
    expect(find.text('Esc'), findsOneWidget);
    expect(port.args('start'), hasLength(1));
  });

  testWidgets('portrait fullscreen fits the guest above custom keys',
      (t) async {
    const size = Size(800, 1200);
    final port = await show(t, desktop: true, size: size);
    final picture = find.byType(Texture);
    final viewport = find.byKey(const ValueKey('desktop.viewport'));
    final keys = find.byType(PortraitControls);
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    expect(port.args('resize').last, [800, 1200]);
    await port.callback!('frame', {'width': 800, 'height': 1200});
    await t.pumpAndSettle();
    expect(t.getRect(picture), Offset.zero & size);

    final resizeCount = port.args('resize').length;
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(keys, findsOneWidget);
    final availableHeight = size.height - t.getSize(keys).height;
    final guestHeight = (800 * availableHeight / size.width).round();
    expect(t.getSize(viewport), Size(size.width, availableHeight));
    expect(port.args('resize').skip(resizeCount), [
      [800, guestHeight]
    ]);
    await port.callback!('frame', {'width': 800, 'height': guestHeight});
    await t.pumpAndSettle();
    expect(t.getRect(picture), t.getRect(viewport));

    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(keys, findsNothing);
    expect(port.args('resize').skip(resizeCount), [
      [800, guestHeight],
      [800, 1200]
    ]);
    await port.callback!('frame', {'width': 800, 'height': 1200});
    await t.pumpAndSettle();
    expect(t.getRect(picture), Offset.zero & size);
    expect(port.args('start'), hasLength(1));
    expect(t.takeException(), isNull);
  });

  testWidgets('screen plane fallback keeps the host texture ID', (t) async {
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(
            SystemChannels.platform_views, (call) async => null);
    final port = await show(t, desktop: true);
    final model = t.widget<Neo98App>(find.byType(Neo98App)).model;
    final textureId = t.widget<Texture>(find.byType(Texture)).textureId;
    expect(model.screenPlane, isFalse);
    expect(find.byType(UiKitView), findsNothing);
    const screenLabel = 'Windows 98 桌面，800 × 600';
    expect(find.bySemanticsLabel(screenLabel), findsOneWidget);

    await t.tap(find.byTooltip('系统库'));
    await t.pumpAndSettle();
    port.state['screenPlane'] = true;
    await t.tap(find.text('返回桌面'));
    await t.pumpAndSettle();
    expect(model.screenPlane, isTrue);
    expect(model.texture, textureId);
    expect(t.widget<UiKitView>(find.byType(UiKitView)).viewType,
        'org.neo98/screen');
    expect(find.byType(Texture), findsNothing);

    final plane = find.descendant(
        of: find.byType(GuestSurface), matching: find.byType(UiKitView));
    final rect = t.getRect(plane);
    expect(find.bySemanticsLabel(screenLabel), findsOneWidget);
    await expectFixedScreen(t, port, plane);
    expect(find.bySemanticsLabel(screenLabel), findsOneWidget);

    await port.callback!('textureFallback', null);
    await t.pumpAndSettle();
    expect(model.screenPlane, isFalse);
    expect(find.byType(UiKitView), findsNothing);
    expect(t.widget<Texture>(find.byType(Texture)).textureId, textureId);
    expect(t.getRect(find.byType(Texture)), rect);
    expect(find.bySemanticsLabel(screenLabel), findsOneWidget);
    expect(port.args('start'), hasLength(2));
    expect(t.takeException(), isNull);
  });

  testWidgets('guest Enter and Space cannot activate a focused toolbar button',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    await port.callback!('frame', {'width': 640, 'height': 400});
    await t.pump();
    final pad = find.byKey(const ValueKey('trackpad'));
    final initial = t.getRect(pad);
    for (final icon in [
      Icons.keyboard_alt_outlined,
      Icons.fullscreen,
      Icons.pause_rounded
    ]) {
      final button = Focus.of(t.element(find.byIcon(icon)));
      button.requestFocus();
      await t.pump();
      expect(button.hasPrimaryFocus, isTrue);
      await t.sendKeyEvent(LogicalKeyboardKey.enter);
      await t.pumpAndSettle();
      expect(pad, findsOneWidget);
      expect(t.getRect(pad), initial);
      await t.sendKeyEvent(LogicalKeyboardKey.space);
      await t.pumpAndSettle();
      expect(pad, findsOneWidget);
      expect(t.getRect(pad), initial);
      expect(find.byType(EditableText), findsNothing);
      expect(find.byTooltip('退出全屏'), findsNothing);
    }
    expect(port.args('pause'), isEmpty);
    expect(port.args('hardware'), [
      for (var i = 0; i < 3; ++i) ...[
        [40, 1],
        [40, 0],
        [44, 1],
        [44, 0],
      ],
    ]);
    await t.tap(find.text('Enter'));
    await t.pumpAndSettle();
    expect(port.args('key').last, [13, 0x200]);
    expect(t.getRect(pad), initial);
  });

  testWidgets(
      'system shortcuts send exactly one guest chord and keep the viewport',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final viewport = find.byKey(const ValueKey('desktop.viewport'));
    final bounds = t.getRect(viewport);
    final toggle = find.byTooltip('系统快捷键');
    expect(find.text('Ctrl+Alt+Del'), findsOneWidget);
    await t.tap(toggle);
    await t.pumpAndSettle();
    expect(find.text('Ctrl+Alt+Del'), findsNothing);
    expect(t.getRect(viewport), bounds);
    await t.tap(toggle);
    await t.pumpAndSettle();
    expect(t.getRect(viewport), bounds);
    expect(find.byKey(const ValueKey('trackpad')), findsOneWidget);
    final cad = t.getCenter(find.text('Ctrl+Alt+Del'));
    final finger = await t.startGesture(cad);
    await t.pump(const Duration(seconds: 1));
    expect(port.args('key'), isEmpty);
    await finger.up();
    await t.pumpAndSettle();
    expect(port.args('key'), [
      [46, 6]
    ]);
    await t.tap(find.text('A'));
    await t.tap(find.bySemanticsIdentifier('desktop.shortcut.0.91'));
    await t.pump();
    for (final label in [
      'Alt+Tab',
      'Ctrl+Esc',
      'Win+R',
      'Win+E',
      'Shift+F10',
      'Alt+F4'
    ]) {
      await t.tap(find.text(label));
      await t.pump();
    }
    expect(port.args('key'), [
      [46, 6],
      [65, 0x100],
      [65, 0x200],
      [91, 0],
      [9, 4],
      [27, 2],
      [82, 8],
      [69, 8],
      [121, 1],
      [115, 4]
    ]);
    Focus.of(t.element(find.text('Alt+F4'))).requestFocus();
    await t.pump();
    await t.sendKeyEvent(LogicalKeyboardKey.enter);
    await t.pumpAndSettle();
    expect(port.args('key'), hasLength(10));
    expect(port.args('hardware'), [
      [40, 1],
      [40, 0]
    ]);
    await port.callback!('frame', {'width': 640, 'height': 400});
    await t.pumpAndSettle();
    expect(t.getRect(viewport), bounds);
    await t.tap(toggle);
    await t.pumpAndSettle();
    expect(find.text('Ctrl+Alt+Del'), findsNothing);
    expect(t.getRect(viewport), bounds);
  });

  testWidgets(
      'shortcut scrolling does not send a chord and pause hides shortcuts',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(390, 844));
    expect(find.text('Ctrl+Alt+Del'), findsOneWidget);
    await t.drag(find.text('Alt+Tab'), const Offset(-280, 0));
    await t.pumpAndSettle();
    expect(port.args('key'), isEmpty);
    t.view.physicalSize = const Size(320, 568);
    await t.pumpAndSettle();
    expect(t.takeException(), isNull);
    expect(find.byTooltip('系统快捷键').hitTestable(), findsOneWidget);
    expect(find.byTooltip('全屏').hitTestable(), findsOneWidget);
    t.view.physicalSize = const Size(1180, 820);
    await t.pumpAndSettle();
    await t.tap(find.text('Win+R'));
    await t.pumpAndSettle();
    expect(port.args('key'), [
      [82, 8]
    ]);
    await t.tap(find.byTooltip('暂停'));
    await t.pumpAndSettle();
    expect(find.text('Ctrl+Alt+Del'), findsNothing);
    expect(t.takeException(), isNull);
  });

  testWidgets('volume keys repeat, show mixer state and preserve modifiers',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    Finder cap(int vk) => find.bySemanticsIdentifier('desktop.key.$vk');
    final pad = find.byKey(const ValueKey('trackpad'));
    final before = t.getRect(pad);
    final ctrl = await t.startGesture(t.getCenter(find.text('Ctrl')));
    await t.longPress(cap(173));
    expect(port.args('key'), [
      [17, 0x100],
      [173, 0]
    ]);
    await port.callback!('volume', {'level': 95, 'muted': true});
    await t.pump();
    expect(find.text('静音 95%'), findsOneWidget);
    await t.tap(cap(173));
    await t.tap(cap(174));
    await t.tap(cap(175));
    await port.callback!('volume', {'level': 100, 'muted': false});
    await t.pump();
    expect(find.text('100%'), findsOneWidget);
    expect(t.getRect(pad), before);
    await t.tap(find.text('A'));
    await ctrl.up();
    expect(port.args('key'), [
      [17, 0x100],
      [173, 0],
      [173, 0],
      [174, 0],
      [175, 0],
      [65, 0x100],
      [65, 0x200],
      [17, 0x200]
    ]);
    final down = await t.startGesture(t.getCenter(cap(174)));
    await t.pump(const Duration(milliseconds: 750));
    await down.up();
    final count = port.args('key').length;
    expect(count, greaterThan(6));
    await t.pump(const Duration(seconds: 2));
    expect(port.args('key'), hasLength(count));
    expect(find.text('100%'), findsNothing);
    expect(t.getRect(pad), before);
  });

  testWidgets('a solo Win key taps on release and host shortcuts stay local',
      (t) async {
    final port = await show(t, desktop: true);
    const win = LogicalKeyboardKey.metaLeft;
    await t.sendKeyDownEvent(win);
    await t.sendKeyRepeatEvent(win);
    expect(port.args('key'), isEmpty);
    await t.sendKeyUpEvent(win);
    await t.sendKeyEvent(LogicalKeyboardKey.metaRight);
    expect(port.args('key'), [
      [91, 0],
      [92, 0]
    ]);
    for (final key in [
      LogicalKeyboardKey.tab,
      LogicalKeyboardKey.keyQ,
      LogicalKeyboardKey.keyC
    ]) {
      await t.sendKeyDownEvent(win);
      await t.sendKeyEvent(key);
      await t.sendKeyUpEvent(win);
    }
    await t.sendKeyDownEvent(win);
    await t.tap(find.byType(Texture));
    await t.pump(const Duration(milliseconds: 100));
    await t.sendKeyUpEvent(win);
    expect(port.args('key'), hasLength(2));
    expect(port.args('hardware'), isEmpty);
    await t.tap(find.byTooltip('捕获键鼠'));
    await t.pumpAndSettle();
    await t.sendKeyEvent(win);
    expect(port.args('key').last, [91, 0]);
    expect(port.args('key'), hasLength(3));
    await t.sendKeyDownEvent(win);
    await t.sendKeyEvent(LogicalKeyboardKey.tab);
    await t.sendKeyUpEvent(win);
    expect(port.args('key'), hasLength(3));
    expect(port.args('hardware'), isEmpty);
  });

  testWidgets('Android leaves reserved Win and Alt+Tab with the host',
      (t) async {
    final fake = FakePort()..state['hostReservedKeys'] = true;
    final port = await show(t, desktop: true, fake: fake);
    await t.sendKeyEvent(LogicalKeyboardKey.metaLeft);
    await t.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.tab);
    await t.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    expect(port.args('key'), isEmpty);
    expect(port.args('hardware'), [
      [0xe2, 1],
      [0xe2, 0]
    ]);
    await t.tap(find.byTooltip('捕获键鼠'));
    await t.pumpAndSettle();
    expect(find.textContaining('Win/Alt+Tab 由系统保留'), findsOneWidget);
    await t.sendKeyEvent(LogicalKeyboardKey.metaLeft);
    await t.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.tab);
    await t.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    expect(port.args('key'), isEmpty);
    expect(port.args('hardware'), hasLength(2));
    await t.tap(find.bySemanticsIdentifier('desktop.shortcut.0.91'));
    await t.tap(find.text('Alt+Tab'));
    expect(port.args('key'), [
      [91, 0],
      [9, 4]
    ]);
  });

  testWidgets('host Start shortcut only targets an active Win98 desktop',
      (t) async {
    final port = await show(t, desktop: true);
    Future<void> shortcut() => port.callback!('openStartMenu', null);
    await shortcut();
    expect(port.args('key'), [
      [91, 0]
    ]);
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await shortcut();
    await t.tapAt(const Offset(12, 12));
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await shortcut();
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('暂停'));
    await t.pumpAndSettle();
    await shortcut();
    expect(port.args('key'), [
      [91, 0],
      [91, 0]
    ]);
    expect(port.args('hardware'), isEmpty);
  });

  testWidgets('a hardware keyboard sends physical chords and real releases',
      (t) async {
    final port = await show(t, desktop: true);
    await t.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.f4);
    await t.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.arrowUp);
    await t.sendKeyEvent(LogicalKeyboardKey.keyA, character: 'a');
    expect(port.args('hardware'), [
      [0xe2, 1],
      [0x3d, 1],
      [0x3d, 0],
      [0xe2, 0],
      [0x52, 1],
      [0x52, 0],
      [4, 1],
      [4, 0],
    ]);
    expect(port.args('text'), isEmpty);
    expect(port.args('key'), isEmpty);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    expect(find.byType(EditableText), findsNothing);
    await t.sendKeyEvent(LogicalKeyboardKey.keyB);
    expect(port.args('hardware').sublist(8), [
      [5, 1],
      [5, 0],
    ]);
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await t.sendKeyDownEvent(LogicalKeyboardKey.keyW);
    await t.sendKeyRepeatEvent(LogicalKeyboardKey.keyW);
    await t.sendKeyDownEvent(LogicalKeyboardKey.arrowLeft);
    await t.sendKeyRepeatEvent(LogicalKeyboardKey.arrowLeft);
    await t.sendKeyUpEvent(LogicalKeyboardKey.keyW);
    expect(port.args('hardware').sublist(10), [
      [26, 1],
      [80, 1],
      [26, 0],
    ]);
    await t.tap(find.byTooltip('暂停'));
    await t.pumpAndSettle();
    expect(port.args('releaseInput'), hasLength(1));
    await t.sendKeyUpEvent(LogicalKeyboardKey.arrowLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.escape);
    expect(port.args('hardware'), hasLength(13));
  });

  testWidgets('Escape and Alt+F4 reach the guest without stuck modifiers',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));

    await t.sendKeyDownEvent(LogicalKeyboardKey.escape);
    expect(port.args('hardware'), [
      [0x29, 1],
    ]);
    await t.sendKeyUpEvent(LogicalKeyboardKey.escape);
    await t.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyDownEvent(LogicalKeyboardKey.f4);
    await t.sendKeyUpEvent(LogicalKeyboardKey.f4);
    await t.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    expect(port.args('hardware'), [
      [0x29, 1],
      [0x29, 0],
      [0xe2, 1],
      [0x3d, 1],
      [0x3d, 0],
      [0xe2, 0],
    ]);

    final esc = await t.startGesture(t.getCenter(find.text('Esc')));
    expect(port.args('key'), [
      [27, 0x100],
    ]);
    await esc.up();
    await t.pump();
    final alt = await t.startGesture(t.getCenter(find.text('Alt')));
    await t.pump();
    await t.tap(find.text('F4'));
    await t.pump();
    await alt.up();
    await t.tap(find.text('Esc'));
    await t.pump();
    expect(port.args('key'), [
      [27, 0x100],
      [27, 0x200],
      [18, 0x100],
      [115, 0x100],
      [115, 0x200],
      [18, 0x200],
      [27, 0x100],
      [27, 0x200],
    ]);
    expect(port.args('hardware'), hasLength(6));
  });

  testWidgets(
      'portrait letter and function keys hold independently and release',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final letter = await t.startGesture(t.getCenter(find.text('A')));
    final function = await t.startGesture(t.getCenter(find.text('F4')));
    await t.pump(const Duration(seconds: 1));
    expect(port.args('key'), [
      [65, 0x100],
      [115, 0x100],
    ]);
    await letter.up();
    await function.cancel();
    await t.pump();
    expect(port.args('key'), [
      [65, 0x100],
      [115, 0x100],
      [65, 0x200],
      [115, 0x200],
    ]);
    await t.tap(find.text('F4'));
    await t.pump();
    expect(port.args('key').sublist(4), [
      [115, 0x100],
      [115, 0x200],
    ]);
  });

  testWidgets('portrait Ctrl and Alt taps and held chords use contact edges',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    await t.tap(find.text('Ctrl'));
    await t.tap(find.text('Alt'));
    await t.tap(find.text('Enter'));
    final ctrl = await t.startGesture(t.getCenter(find.text('Ctrl')));
    final letter = await t.startGesture(t.getCenter(find.text('C')));
    await letter.up();
    await ctrl.up();
    await t.tap(find.bySemanticsIdentifier('desktop.key.91'));
    await t.tap(find.text('Caps'));
    await t.pump();
    expect(port.args('key'), [
      [17, 0x100],
      [17, 0x200],
      [18, 0x100],
      [18, 0x200],
      [13, 0x100],
      [13, 0x200],
      [17, 0x100],
      [67, 0x100],
      [67, 0x200],
      [17, 0x200],
      [91, 0x100],
      [91, 0x200],
      [20, 0x100],
      [20, 0x200],
    ]);
  });

  testWidgets('portrait navigation keys have no Flutter typematic timer',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final keys = {
      '⌫': 8,
      'Ins': 45,
      'Home': 36,
      'PgUp': 33,
      'Del': 46,
      'End': 35,
      'PgDn': 34
    };
    for (final label in keys.keys) {
      final finger = await t.startGesture(t.getCenter(find.text(label)));
      await t.pump(const Duration(seconds: 1));
      await finger.up();
    }
    expect(port.args('key'), [
      for (final vk in keys.values) ...[
        [vk, 0x100],
        [vk, 0x200],
      ]
    ]);
  });

  testWidgets('both portrait Shift keys hold distinct edges and punctuation',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    expect(find.text(';'), findsOneWidget);
    final left = await t.startGesture(t.getCenter(find.text('Shift')));
    await t.pump();
    expect(find.text(':'), findsOneWidget);
    final right = await t.startGesture(t.getCenter(find.text('⇧')));
    await t.pump();
    await left.up();
    await t.pump();
    expect(find.text(':'), findsOneWidget);
    await t.tap(find.text(':'));
    await right.cancel();
    await t.pump();
    expect(find.text(';'), findsOneWidget);
    expect(find.text(':'), findsNothing);
    expect(port.args('key'), [
      [16, 0x100],
      [161, 0x100],
      [16, 0x200],
      [186, 0x100],
      [186, 0x200],
      [161, 0x200],
    ]);
  });

  testWidgets('one-shot Shift ends after an arrow, cancel or second tap',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    await t.tap(find.text('Shift'));
    await t.pump();
    await t.tap(find.text('↑'));
    await t.pump();
    expect(find.text('1'), findsOneWidget);
    expect(port.args('arrow'), [
      [38, 1],
      [38, 0]
    ]);
    await t.tap(find.text('Shift'));
    await t.tap(find.text('⇧'));
    await t.pump();
    expect(find.text('1'), findsOneWidget);
    final shift = await t.startGesture(t.getCenter(find.text('Shift')));
    await t.pump(const Duration(milliseconds: 600));
    await shift.cancel();
    await t.pump();
    expect(find.text('1'), findsOneWidget);
    expect(port.args('key'), [
      for (var i = 0; i < 3; i++) ...[
        [16, 0x100],
        [16, 0x200]
      ]
    ]);
  });

  testWidgets('either portrait Shift taps latch until an ordinary key is up',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    for (final (label, vk) in [('Shift', 16), ('⇧', 161)]) {
      final start = port.args('key').length;
      expect(find.text('1'), findsOneWidget);
      await t.tap(find.text(label));
      await t.pump();
      expect(find.text('!'), findsOneWidget);
      expect(find.text('1'), findsNothing);
      expect(port.args('key').skip(start), [
        [vk, 0x100]
      ]);
      final digit = await t.startGesture(t.getCenter(find.text('!')));
      await t.pump();
      expect(find.text('!'), findsOneWidget);
      expect(port.args('key').skip(start), [
        [vk, 0x100],
        [49, 0x100],
      ]);
      await digit.up();
      await t.pump();
      expect(find.text('1'), findsOneWidget);
      expect(find.text('!'), findsNothing);
      expect(port.args('key').skip(start), [
        [vk, 0x100],
        [49, 0x100],
        [49, 0x200],
        [vk, 0x200],
      ]);
    }
  });

  testWidgets('portrait long Shift locks across keys until tapped again',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final shift = await t.startGesture(t.getCenter(find.text('Shift')));
    await t.pump(const Duration(milliseconds: 500));
    await shift.up();
    await t.pump();
    expect(port.args('key'), [
      [16, 0x100]
    ]);
    for (final label in ['!', '@', 'A']) {
      await t.tap(find.text(label));
      await t.pump();
      expect(find.text('!'), findsOneWidget);
    }
    expect(port.args('key'), [
      [16, 0x100],
      for (final vk in [49, 50, 65]) ...[
        [vk, 0x100],
        [vk, 0x200],
      ]
    ]);
    await t.tap(find.text('Shift'));
    await t.pump();
    expect(port.args('key').last, [16, 0x200]);
    expect(port.args('key'), hasLength(8));
    expect(find.text('1'), findsOneWidget);
    expect(find.text('!'), findsNothing);
  });

  testWidgets('portrait Caps toggles guest state and preserves letter VK',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final caps = find.bySemanticsIdentifier('desktop.key.20');
    final letter = find.bySemanticsIdentifier('desktop.key.65');
    expect(find.text('A'), findsOneWidget);
    await t.tap(caps);
    await t.pump();
    expect(t.getSemantics(caps), containsSemantics(isSelected: true));
    await t.tap(letter);
    await t.tap(caps);
    await t.pump();
    expect(t.getSemantics(caps), containsSemantics(isSelected: false));
    await t.tap(letter);
    expect(port.args('key'), [
      for (final vk in [20, 65, 20, 65]) ...[
        [vk, 0x100],
        [vk, 0x200],
      ]
    ]);
  });

  testWidgets('portrait long Ctrl and Alt latch together until Del releases',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    for (final label in ['Ctrl', 'Alt']) {
      final finger = await t.startGesture(t.getCenter(find.text(label)));
      await t.pump(const Duration(milliseconds: 500));
      await finger.up();
      await t.pump();
    }
    expect(port.args('key'), [
      [17, 0x100],
      [18, 0x100]
    ]);
    final del = await t.startGesture(t.getCenter(find.text('Del')));
    await t.pump();
    expect(port.args('key').skip(2), [
      [46, 0x100]
    ]);
    await del.up();
    await t.pump();
    expect(port.args('key').skip(3).first, [46, 0x200]);
    expect(
        port.args('key').skip(4),
        unorderedEquals([
          [17, 0x200],
          [18, 0x200]
        ]));
    await t.tap(find.text('Enter'));
    expect(port.args('key').skip(6), [
      [13, 0x100],
      [13, 0x200]
    ]);
  });

  testWidgets('shortcuts consume one-shot modifiers and preserve Shift lock',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    await t.tap(find.text('Shift'));
    for (final label in ['Ctrl', 'Alt']) {
      final finger = await t.startGesture(t.getCenter(find.text(label)));
      await t.pump(const Duration(milliseconds: 500));
      await finger.up();
    }
    await t.tap(find.text('Win+R'));
    await t.pump();
    expect(find.text('1'), findsOneWidget);
    expect(port.args('key'), [
      for (final vk in [16, 17, 18]) [vk, 0x100],
      for (final vk in [16, 17, 18]) [vk, 0x200],
      [82, 8],
    ]);

    final shift = await t.startGesture(t.getCenter(find.text('⇧')));
    await t.pump(const Duration(milliseconds: 500));
    await shift.up();
    await t.tap(find.text('Shift+F10'));
    await t.pump();
    expect(find.text('!'), findsOneWidget);
    await t.tap(find.text('Shift'));
    expect(port.args('key').skip(7), [
      [161, 0x100],
      [121, 1],
      [161, 0x200],
    ]);
  });

  testWidgets('a modifier held through a shortcut releases on finger up',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final ctrl = await t.startGesture(t.getCenter(find.text('Ctrl')));
    await t.pump(const Duration(milliseconds: 500));
    await t.tap(find.text('Ctrl+Esc'));
    await ctrl.up();
    await t.tap(find.text('A'));
    expect(port.args('key'), [
      [17, 0x100],
      [27, 2],
      [17, 0x200],
      [65, 0x100],
      [65, 0x200],
    ]);
  });

  testWidgets('portrait latched and locked modifiers release on background',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    for (final label in ['⇧', 'Ctrl', 'Alt']) {
      final finger = await t.startGesture(t.getCenter(find.text(label)));
      await t.pump(const Duration(milliseconds: 500));
      await finger.up();
      await t.pump();
    }
    expect(port.args('key'), [
      [161, 0x100],
      [17, 0x100],
      [18, 0x100]
    ]);
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
    await t.pump();
    expect(
        port.args('key').skip(3),
        unorderedEquals([
          [161, 0x200],
          [17, 0x200],
          [18, 0x200]
        ]));
    expect(find.text('1'), findsOneWidget);
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
    await t.tap(find.text('A'));
    expect(port.args('key').skip(6), [
      [65, 0x100],
      [65, 0x200]
    ]);
  });

  testWidgets('portrait keys release on background and keyboard removal',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final shift = await t.startGesture(t.getCenter(find.text('Shift')));
    final letter = await t.startGesture(t.getCenter(find.text('A')));
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
    await t.pump();
    expect(find.text(';'), findsOneWidget);
    t.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
    await shift.up();
    await letter.up();
    expect(port.args('key').take(2), [
      [16, 0x100],
      [65, 0x100],
    ]);
    expect(
        port.args('key').skip(2),
        unorderedEquals([
          [16, 0x200],
          [65, 0x200],
        ]));
    final alt = await t.startGesture(t.getCenter(find.text('Alt')));
    await t.tap(find.byTooltip('键盘'));
    await t.pumpAndSettle();
    await alt.up();
    expect(port.args('key').skip(4), [
      [18, 0x100],
      [18, 0x200],
    ]);
  });

  testWidgets(
      'long primary mouse holds stay left and secondary clicks open once',
      (t) async {
    final port = await show(t, desktop: true);
    final center = t.getCenter(find.byType(Texture));
    for (final mask in [kPrimaryMouseButton, kSecondaryMouseButton]) {
      final mouse =
          await t.createGesture(kind: PointerDeviceKind.mouse, buttons: mask);
      await mouse.addPointer(location: center);
      final n = port.args('pointer').length;
      await mouse.down(center);
      await t.pump(const Duration(milliseconds: 900));
      await mouse.up();
      await t.pump(const Duration(milliseconds: 250));
      expect(port.args('pointer').sublist(n), [
        [400, 300, mask],
        [400, 300, 0]
      ]);
      await mouse.removePointer();
    }
    final n = port.args('pointer').length;
    await t.longPressAt(center);
    await t.pump(const Duration(milliseconds: 200));
    expect(port.args('capture'), isEmpty);
    expect(port.args('pointer').sublist(n), [
      [400, 300, 0],
      [400, 300, 2],
      [400, 300, 0]
    ]);
  });

  testWidgets(
      'simulated finger holds and drags stay left until the button is released',
      (t) async {
    final fake = FakePort();
    fake.state['supportsPointerLock'] = false;
    fake.state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    await t.tap(find.byTooltip('系统快捷键'));
    await t.pumpAndSettle();
    expect(find.textContaining('长按右键'), findsNothing);
    final center = t.getCenter(find.byType(Texture));
    final press = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 20));
    expect(port.args('pointer').last, [400, 300, 1]);
    await t.pump(const Duration(milliseconds: 900));
    expect(port.args('pointer'), [
      [400, 300, 0],
      [400, 300, 1]
    ]);
    await press.moveBy(const Offset(40, 20));
    final drag = port.args('pointer').last as List;
    expect(drag[0], greaterThan(400));
    expect(drag[1], greaterThan(300));
    expect(drag.last, 1);
    await press.up();
    await t.pump(const Duration(seconds: 1));
    expect(port.args('pointer').last, [drag[0], drag[1], 0]);
    final cancel = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 650));
    await cancel.cancel();
    await t.pump(const Duration(seconds: 1));
    expect((port.args('pointer').last as List).last, 0);
    expect(port.args('pointer').map((e) => (e as List).last),
        [0, 1, 1, 0, 0, 1, 0]);
    expect(port.args('simulatorCalibration'), isEmpty);
    expect(port.args('capture'), isEmpty);
  });

  testWidgets(
      'simulator calibrates once at the panel position of a primary touch',
      (t) async {
    final fake = FakePort()
      ..state['touchAsMouse'] = true
      ..state['simulatorCalibration'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final screen = t.getRect(find.byType(Texture));
    expect(screen.left, greaterThan(0));
    final a = screen.topLeft + const Offset(64.5, 40.5);
    final b = screen.bottomRight - const Offset(90, 90);
    await t.tapAt(a);
    await t.pump(const Duration(milliseconds: 100));
    final drag = await t.startGesture(b);
    await t.pump();
    await drag.moveBy(const Offset(25, 25));
    await drag.up();
    expect(port.args('simulatorCalibration'), [
      [a.dx, a.dy],
      [b.dx, b.dy]
    ]);
    expect(port.args('pointer').map((e) => (e as List).last),
        [0, 1, 0, 0, 1, 1, 0]);
  });

  testWidgets(
      'simulator ignores controls, secondary clicks and pinch for calibration',
      (t) async {
    final fake = FakePort()
      ..state['touchAsMouse'] = true
      ..state['simulatorCalibration'] = true;
    final port =
        await show(t, desktop: true, size: const Size(820, 1180), fake: fake);
    final center = t.getCenter(find.byType(Texture));
    await t.tap(find.byKey(const ValueKey('trackpad')));
    await t.tap(find.text('Esc'));
    await relay(t, port, 1, center);
    await relay(t, port, 3, center);
    final right = await t.startGesture(center, buttons: kSecondaryMouseButton);
    await t.pump();
    await right.up();
    final first = await t.startGesture(center);
    final second = await t.startGesture(center + const Offset(100, 0));
    await t.pump();
    await first.up();
    await second.up();
    await t.pumpAndSettle();
    expect(port.args('simulatorCalibration'), isEmpty);
  });

  testWidgets(
      'simulator keeps the incoming button on a quick click and a held drag',
      (t) async {
    final fake = FakePort();
    fake.state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final center = t.getCenter(find.byType(Texture));
    for (final mask in [kPrimaryMouseButton, kSecondaryMouseButton]) {
      final start = port.args('pointer').length;
      final tap = await t.startGesture(center, buttons: mask);
      await tap.up();
      await t.pump(const Duration(milliseconds: 100));
      final drag = await t.startGesture(center, buttons: mask);
      await t.pump(const Duration(milliseconds: 900));
      await drag.moveBy(const Offset(40, 20));
      await drag.up();
      await t.pump(const Duration(milliseconds: 100));
      final events = port.args('pointer').sublist(start).cast<List>();
      expect(events.map((e) => e.last), [0, mask, 0, 0, mask, mask, 0]);
      expect(events[5].first, greaterThan(400));
      expect(events[6].take(2), events[5].take(2));
    }
    expect(port.args('capture'), isEmpty);
  });

  testWidgets(
      'a display mode change releases a simulated hold without a later click',
      (t) async {
    final fake = FakePort();
    fake.state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final contact = await t.startGesture(t.getCenter(find.byType(Texture)));
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').last, [400, 300, 1]);
    await port.callback!('frame', {'width': 640, 'height': 480});
    await t.pump();
    expect(port.args('trackpad'), [
      [0, 0, 0]
    ]);
    await contact.up();
    await t.pump(const Duration(seconds: 1));
    expect(port.args('pointer'), [
      [400, 300, 0],
      [400, 300, 1]
    ]);
  });

  testWidgets('touchscreen fixtures retain physical iPad long press behavior',
      (t) async {
    final fake = FakePort();
    fake.state['supportsPointerLock'] = false;
    fake.state['touchAsMouse'] = true;
    fake.state['simulatorCalibration'] = true;
    fake.state['test'] = ['--test-touchscreen'];
    final port = await show(t, desktop: true, fake: fake);
    await t.tap(find.byTooltip('系统快捷键'));
    await t.pumpAndSettle();
    expect(find.textContaining('长按右键'), findsOneWidget);
    final center = t.getCenter(find.byType(Texture));
    await relay(t, port, 1, center);
    await relay(t, port, 3, center);
    await relay(t, port, 5, center);
    await relay(t, port, 6, center, vertical: 120);
    expect(port.args('pointer'), isEmpty);
    expect(port.args('scroll'), isEmpty);
    await t.longPressAt(center);
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').map((e) => (e as List).last), [0, 2, 0]);
    expect(port.args('simulatorCalibration'), isEmpty);
    expect(port.args('capture'), isEmpty);
  });

  testWidgets(
      'simulator right click and drag use the live picture and release once',
      (t) async {
    final fake = FakePort()..state['touchAsMouse'] = true;
    final port =
        await show(t, desktop: true, size: const Size(820, 1180), fake: fake);
    final screen = t.getRect(find.byType(Texture));
    final start =
        screen.topLeft + Offset(screen.width * .251, screen.height * .251);
    final end =
        screen.topLeft + Offset(screen.width * .751, screen.height * .751);
    for (final phase in [1, 3, 3, 1]) {
      await relay(t, port, phase, start);
    }
    await relay(t, port, 2, end);
    await relay(t, port, 3, end);
    await t.pump(const Duration(seconds: 1));
    expect(port.args('pointer'), [
      [200, 150, 2],
      [200, 150, 0],
      [200, 150, 2],
      [600, 450, 2],
      [600, 450, 0]
    ]);
    expect(port.args('capture'), isEmpty);
    expect(port.args('trackpad'), isEmpty);
  });

  testWidgets(
      'simulator hover, wheel and right click follow the picture after rotation',
      (t) async {
    final fake = FakePort()..state['touchAsMouse'] = true;
    final port =
        await show(t, desktop: true, size: const Size(820, 1180), fake: fake);
    for (final size in [const Size(820, 1180), const Size(1180, 820)]) {
      t.view.physicalSize = size;
      await t.pumpAndSettle();
      final screen = t.getRect(find.byType(Texture));
      final a =
          screen.topLeft + Offset(screen.width * .251, screen.height * .751);
      final b =
          screen.topLeft + Offset(screen.width * .751, screen.height * .251);
      port.calls.clear();
      await relay(t, port, 5, a);
      await relay(t, port, 6, b, vertical: -120, horizontal: 32);
      await relay(t, port, 6, a, horizontal: -120);
      await relay(t, port, 1, b);
      await relay(t, port, 3, b);
      expect(port.calls.map((c) => c.method), [
        'pointer',
        'pointer',
        'scroll',
        'pointer',
        'scroll',
        'pointer',
        'pointer'
      ]);
      expect(port.args('pointer'), [
        [200, 450, 0],
        [600, 150, 0],
        [200, 450, 0],
        [600, 150, 2],
        [600, 150, 0]
      ]);
      expect(port.args('scroll'), [
        [-120, 32],
        [0, -120]
      ]);
    }
  });

  testWidgets('simulator hover and wheel never interrupt a held button',
      (t) async {
    final fake = FakePort()..state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final center = t.getCenter(find.byType(Texture));
    final other = center + const Offset(80, 40);
    Future<void> passive() async {
      await relay(t, port, 5, other);
      await relay(t, port, 6, other, vertical: 120);
    }

    final left = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 20));
    await passive();
    await left.up();
    await relay(t, port, 1, center);
    await passive();
    await relay(t, port, 3, center);
    await port.callback!('capture', {'enabled': true, 'locked': true});
    await passive();
    expect(port.args('pointer'), [
      [400, 300, 0],
      [400, 300, 1],
      [400, 300, 0],
      [400, 300, 2],
      [400, 300, 0]
    ]);
    expect(port.args('scroll'), isEmpty);
  });

  testWidgets(
      'simulator pointer events cannot reach Windows through UI or black bars',
      (t) async {
    final fake = FakePort()..state['touchAsMouse'] = true;
    final port =
        await show(t, desktop: true, size: const Size(820, 1180), fake: fake);
    await port.callback!('frame', {'width': 640, 'height': 400});
    await t.pump();
    final screen = t.getRect(find.byType(Texture));
    final spots = [
      screen.bottomCenter + const Offset(0, 10),
      t.getCenter(find.byTooltip('暂停')),
      t.getCenter(find.text('右键'))
    ];
    for (final spot in spots) {
      await relay(t, port, 5, spot);
      await relay(t, port, 6, spot, vertical: 120);
      await relay(t, port, 1, spot);
      await relay(t, port, 3, screen.center);
    }
    await t.tap(find.byTooltip('打开程序'));
    await t.pumpAndSettle();
    await relay(t, port, 5, screen.center);
    await relay(t, port, 6, screen.center, horizontal: 120);
    await relay(t, port, 1, screen.center);
    await relay(t, port, 3, screen.center);
    expect(port.args('pointer'), isEmpty);
    expect(port.args('scroll'), isEmpty);
    expect(port.args('trackpad'), isEmpty);
  });

  testWidgets(
      'simulator right button releases on cancel, pause or resize and leaves left drag alone',
      (t) async {
    final fake = FakePort()..state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final center = t.getCenter(find.byType(Texture));
    final left = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 20));
    await relay(t, port, 1, center);
    await relay(t, port, 3, center);
    await left.up();
    expect(port.args('pointer').map((e) => (e as List).last), [0, 1, 0]);
    await relay(t, port, 1, center);
    await relay(t, port, 4, Offset.zero);
    await relay(t, port, 1, center);
    await t.tap(find.byTooltip('暂停'));
    await t.pumpAndSettle();
    await relay(t, port, 1, center);
    await relay(t, port, 3, center);
    await t.tap(find.byTooltip('继续'));
    await t.pumpAndSettle();
    await relay(t, port, 1, center);
    t.view.physicalSize = const Size(820, 1180);
    await t.pumpAndSettle();
    await relay(t, port, 3, center);
    expect(port.args('pointer').map((e) => (e as List).last),
        [0, 1, 0, 2, 0, 2, 0, 2]);
    expect(port.args('trackpad'), [
      [0, 0, 0]
    ]);
    final portrait = t.getCenter(find.byType(Texture));
    await relay(t, port, 1, portrait);
    await relay(t, port, 3, portrait);
    expect(port.args('pointer').last, [400, 300, 0]);
  });

  testWidgets(
      'simulated pinch does not click and a real right click fires once',
      (t) async {
    final fake = FakePort();
    fake.state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final picture = find.byType(Texture);
    final center = t.getCenter(picture);
    await expectFixedScreen(t, port, picture);
    final mouse = await t.createGesture(
        kind: PointerDeviceKind.mouse, buttons: kSecondaryMouseButton);
    await mouse.addPointer(location: center);
    final start = port.args('pointer').length;
    await mouse.down(center);
    await t.pump(const Duration(seconds: 1));
    await mouse.up();
    await t.pump(const Duration(milliseconds: 200));
    expect(port.args('pointer').sublist(start), [
      [400, 300, 2],
      [400, 300, 0]
    ]);
    await mouse.removePointer();
  });

  testWidgets(
      'simulator captures only the keyboard and never suppresses the mouse',
      (t) async {
    final fake = FakePort();
    fake.state['supportsPointerLock'] = false;
    fake.state['touchAsMouse'] = true;
    final port = await show(t, desktop: true, fake: fake);
    final center = t.getCenter(find.byType(Texture));
    final mouse = await t.createGesture(kind: PointerDeviceKind.mouse);
    await mouse.addPointer(location: center);
    await mouse.down(center);
    await mouse.up();
    expect(port.args('capture'), isEmpty);
    await t.tap(find.byTooltip('捕获外接键盘'));
    await t.pumpAndSettle();
    expect(find.textContaining('仅捕获键盘'), findsOneWidget);
    // Even a stale lock notification must leave absolute input working.
    await port.callback!('capture', {'enabled': true, 'locked': true});
    await t.pumpAndSettle();
    final start = port.args('pointer').length;
    await mouse.down(center);
    await mouse.moveTo(center + const Offset(53, 16));
    await mouse.up();
    final packets = port.args('pointer').sublist(start);
    expect(packets.first, [400, 300, 1]);
    expect((packets.last as List).first, greaterThan(400));
    expect((packets.last as List).last, 0);
    await t.sendEventToBinding(
        PointerScrollEvent(position: center, scrollDelta: const Offset(0, 20)));
    expect(port.args('scroll'), [
      [-120, 0]
    ]);
    await t.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
    await t.sendKeyDownEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyEvent(LogicalKeyboardKey.keyG);
    await t.sendKeyUpEvent(LogicalKeyboardKey.altLeft);
    await t.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
    await t.pumpAndSettle();
    expect(port.args('capture'), [true]);
    await t.tap(find.byTooltip('释放外接键盘'));
    await t.pumpAndSettle();
    expect(port.args('capture'), [true, false]);
    expect(port.args('hardware'), isEmpty);
    expect(find.byTooltip('捕获外接键盘'), findsOneWidget);
    await mouse.removePointer();
  });

  testWidgets('an unlocked mouse keeps absolute drag and scroll positions',
      (t) async {
    final port = await show(t, desktop: true);
    await t.tap(find.byTooltip('捕获键鼠'));
    await t.pumpAndSettle();
    final center = t.getCenter(find.byType(Texture));
    final mouse = await t.createGesture(
        kind: PointerDeviceKind.mouse, buttons: kSecondaryMouseButton);
    await mouse.addPointer(location: center);
    final n = port.args('pointer').length;
    await mouse.down(center);
    await mouse.moveTo(center - const Offset(40, 20));
    await mouse.up();
    final drag = port.args('pointer').sublist(n);
    expect(drag, hasLength(3));
    expect(drag.first, [400, 300, 2]);
    final moved = drag[1] as List;
    expect(moved[0], lessThan(400));
    expect(moved[1], lessThan(300));
    expect(moved.last, 2);
    expect(drag.last, [moved[0], moved[1], 0]);
    await t.sendEventToBinding(PointerScrollEvent(
        position: center, scrollDelta: const Offset(10, -20)));
    expect(port.args('pointer').last, [400, 300, 0]);
    expect(port.args('scroll'), [
      [120, 60]
    ]);
    await port.callback!('capture', {'enabled': true, 'locked': true});
    await t.pumpAndSettle();
    await t.sendEventToBinding(
        PointerScrollEvent(position: center, scrollDelta: const Offset(0, 20)));
    expect(port.args('scroll'), hasLength(1));
    await mouse.removePointer();
  });

  testWidgets('locked mouse and keyboard have no second Flutter input path',
      (t) async {
    final port = await show(t, desktop: true);
    final center = t.getCenter(find.byType(Texture));
    final mouse = await t.createGesture(
        kind: PointerDeviceKind.mouse, buttons: kSecondaryMouseButton);
    await mouse.addPointer(location: center);
    await t.tap(find.byTooltip('捕获键鼠'));
    await t.pumpAndSettle();
    expect(find.textContaining('鼠标未锁定'), findsOneWidget);
    await mouse.down(center);
    await mouse.up();
    expect(port.args('pointer').last, [400, 300, 0]);
    expect((port.args('pointer').reversed.elementAt(1) as List).last, 2);
    await port.callback!('capture', {'enabled': true, 'locked': true});
    await t.pumpAndSettle();
    final n = port.args('pointer').length;
    await mouse.moveTo(center + const Offset(45, 10));
    await mouse.down(center);
    await mouse.up();
    await t.sendKeyEvent(LogicalKeyboardKey.enter);
    expect(port.args('pointer'), hasLength(n));
    expect(port.args('hardware'), isEmpty);
    expect(port.args('key'), isEmpty);
    await t.tapAt(center);
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').sublist(n), [
      [400, 300, 0],
      [400, 300, 1],
      [400, 300, 0],
    ]);
    await t.tap(find.byTooltip('全屏'));
    await t.pumpAndSettle();
    await t.tap(find.byTooltip('释放键鼠'));
    await t.pumpAndSettle();
    expect(port.args('capture'), [true, false]);
    await mouse.removePointer();
  });

  testWidgets('capture transitions cancel a pending guest long press',
      (t) async {
    final port = await show(t, desktop: true);
    final center = t.getCenter(find.byType(Texture));
    final pending = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 300));
    await port.callback!('capture', {'enabled': true, 'locked': true});
    await t.pump(const Duration(milliseconds: 300));
    await pending.up();
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').map((e) => (e as List).last), everyElement(0));

    // An intentional new touch still produces a right click under capture.
    final start = port.args('pointer').length;
    final held = await t.startGesture(center);
    await t.pump(const Duration(milliseconds: 500));
    await t.pump(const Duration(milliseconds: 100));
    await held.up();
    expect(port.args('pointer').sublist(start).map((e) => (e as List).last),
        [0, 2, 0]);
  });

  testWidgets('game mode switches preserve the monitor, controls and hit map',
      (t) async {
    final port = await show(t, desktop: true, size: const Size(820, 1180));
    final viewport = find.byKey(const ValueKey('desktop.viewport'));
    final pad = find.byKey(const ValueKey('trackpad'));
    final bar = find.byTooltip('打开程序');
    final screen = t.getRect(viewport);
    final padBox = t.getRect(pad), barBox = t.getRect(bar);
    final resizeCount = port.args('resize').length;
    for (final (w, h) in [(320, 240), (640, 400), (1280, 720), (800, 600)]) {
      await port.callback!('frame', {'width': w, 'height': h});
      await t.pump();
      expect(t.getRect(viewport), screen);
      expect(t.getRect(pad), padBox);
      expect(t.getRect(bar), barBox);
      final picture = t.getRect(find.byType(Texture));
      expect(screen.contains(picture.center), isTrue);
      expect(picture.width, lessThanOrEqualTo(screen.width + .01));
      expect(picture.height, lessThanOrEqualTo(screen.height + .01));
      expect(picture.size.aspectRatio, closeTo(w / h, .001));
      await t.tapAt(picture.center);
      await t.pump(const Duration(milliseconds: 100));
      expect(port.args('pointer').last, [w ~/ 2, h ~/ 2, 0]);
    }
    expect(port.args('resize'), hasLength(resizeCount));
    expect(port.args('start'), hasLength(1));
    final finger = await t.startGesture(screen.center);
    final n = port.args('pointer').length;
    await port.callback!('frame', {'width': 640, 'height': 400});
    await t.pump();
    await finger.up();
    await t.pump(const Duration(milliseconds: 550));
    expect(port.args('pointer'), hasLength(n));
  });

  for (final fullscreen in [false, true]) {
    testWidgets(
        'Win98 two-finger wheel sends 40 units per 9 logical pixels '
        '(fullscreen=$fullscreen)', (t) async {
      final port = await show(t, desktop: true);
      if (fullscreen) {
        await t.tap(find.byTooltip('全屏'));
        await t.pumpAndSettle();
        expect(find.byTooltip('退出全屏'), findsOneWidget);
      }
      final screen = find.byType(Texture);
      final rect = t.getRect(screen);
      final first = await t.startGesture(rect.center - const Offset(60, 0));
      final second = await t.startGesture(rect.center + const Offset(60, 0));
      await checkWheel(t, port, first, second);
      final beforeLift = port.args('touchScroll');
      await first.up();
      await second.moveBy(const Offset(0, 90));
      await t.pump(const Duration(seconds: 1));
      await second.up();
      await t.pumpAndSettle();
      expect(port.args('touchScroll'), beforeLift);
      expect(port.args('pointer').cast<List>().map((e) => e.last),
          everyElement(0));
      expect(t.getRect(screen), rect);
    });
  }

  testWidgets(
      'Win98 pinch and horizontal swipe keep the screen fixed without scrolling',
      (t) async {
    final port = await show(t, desktop: true);
    final screen = find.byType(Texture);
    final rect = t.getRect(screen);
    for (final pinch in [true, false]) {
      final first = await t.startGesture(rect.center - const Offset(60, 0));
      final second = await t.startGesture(rect.center + const Offset(60, 0));
      await first.moveBy(pinch ? const Offset(-90, -80) : const Offset(90, 40));
      await second.moveBy(pinch ? const Offset(90, 80) : const Offset(90, 40));
      await t.pump();
      expect(t.getRect(screen), rect);
      await first.up();
      await second.up();
      await t.pumpAndSettle();
      expect(t.getRect(screen), rect);
      expect(port.args('touchScroll'), isEmpty);
      expect(port.args('pointer').cast<List>().map((e) => e.last),
          everyElement(0));
    }
  });

  testWidgets('a third finger blocks the Win98 wheel until all fingers lift',
      (t) async {
    final port = await show(t, desktop: true);
    final center = t.getCenter(find.byType(Texture));
    for (final interrupt in [true, false]) {
      final first = await t.startGesture(center - const Offset(60, 0));
      final second = await t.startGesture(center + const Offset(60, 0));
      await first.moveBy(const Offset(0, -36));
      await second.moveBy(const Offset(0, -36));
      expect(port.args('touchScroll'), hasLength(interrupt ? 1 : 2));
      if (interrupt) {
        final third = await t.startGesture(center);
        await first.moveBy(const Offset(0, -36));
        await second.moveBy(const Offset(0, -36));
        await third.up();
        await first.moveBy(const Offset(0, -36));
        await second.moveBy(const Offset(0, -36));
        expect(port.args('touchScroll'), hasLength(1));
      }
      await first.up();
      await second.up();
      await t.pumpAndSettle();
    }
    expect(
        port.args('pointer').cast<List>().map((e) => e.last), everyElement(0));
  });

  testWidgets('second touch releases a drag until every finger lifts',
      (t) async {
    final port = await show(t, desktop: true);
    final center = t.getCenter(find.byType(Texture));
    final first = await t.startGesture(center);
    await first.moveBy(const Offset(40, 0));
    expect((port.args('pointer').last as List).last, 1);
    final second = await t.startGesture(center - const Offset(60, 0));
    expect((port.args('pointer').last as List).last, 0);
    final released = port.args('pointer').length;
    await second.up();
    await first.moveBy(const Offset(40, 0));
    await t.pump(const Duration(seconds: 1));
    await first.up();
    expect(port.args('pointer'), hasLength(released));

    await t.tapAt(center);
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').sublist(released), [
      [400, 300, 0],
      [400, 300, 1],
      [400, 300, 0]
    ]);
  });

  testWidgets('letterboxing, tap, right click, drag, pinch and DOS mode switch',
      (t) async {
    final port = await show(t, desktop: true);
    final texture = find.byType(Texture);
    final rect = t.getRect(texture);
    await t.tapAt(Offset(15, rect.center.dy));
    expect(port.args('pointer'), isEmpty);
    await t.tapAt(rect.center);
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer'), [
      [400, 300, 0],
      [400, 300, 1],
      [400, 300, 0]
    ]);
    await t.longPressAt(rect.center);
    await t.pump(const Duration(milliseconds: 100));
    expect(port.args('pointer').sublist(3), [
      [400, 300, 0],
      [400, 300, 2],
      [400, 300, 0]
    ]);
    await t.dragFrom(rect.center, const Offset(100, 50));
    expect((port.args('pointer').last as List).last, 0);
    await expectFixedScreen(t, port, texture);
    await port.callback!(
        'frame', {'width': 640, 'height': 400, 'window': 'tty|0|0|DOS'});
    await t.pump();
    expect(t.getSize(texture).aspectRatio, closeTo(1.6, .001));
    expect(t.getSize(texture).width, lessThanOrEqualTo(1180));
  });
}
