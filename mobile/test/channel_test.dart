// SPDX-License-Identifier: GPL-2.0-or-later
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:neo98_mobile/runtime.dart';

// Exercise the real codec in both directions. The test host needs no Apple
// frameworks, filesystem or imported Windows data.
void main() {
  const channel = MethodChannel('org.neo98/mobile');
  final messenger =
      TestWidgetsFlutterBinding.ensureInitialized().defaultBinaryMessenger;

  Future<void> event(String name, Object? args) async {
    final reply = await messenger.handlePlatformMessage(channel.name,
        channel.codec.encodeMethodCall(MethodCall(name, args)), null);
    expect(reply, isNotNull);
    expect(channel.codec.decodeEnvelope(reply!), isNull);
  }

  late RuntimeModel model;
  late List<MethodCall> calls;
  late Map<String, Object> state;

  setUp(() {
    model = RuntimeModel(ChannelPort());
    calls = [];
    state = {
      'machines': [
        {'id': 'cn', 'title': '本地系统', 'language': 'CN', 'bytes': 1 << 33}
      ],
      'active': '',
      'panel': [2360, 1640],
      'resolution': '80%',
      'programs': [],
      'texture': -1,
      'width': 0,
      'height': 0,
      'ready': false,
      'paused': false,
      'stopped': '',
    };
    messenger.setMockMethodCallHandler(channel, (call) async {
      calls.add(call);
      if (call.method == 'start') {
        final params = call.arguments as Map;
        state.addAll({
          'active': params['id'],
          'programs': ['dos', 'notepad', 'unrecognized'],
          'texture': 1 << 34,
        });
      }
      if (call.method == 'import') {
        throw PlatformException(code: 'neo98', message: '系统包校验未通过');
      }
      return state;
    });
  });
  tearDown(() {
    model.dispose();
    messenger.setMockMethodCallHandler(channel, null);
  });

  test('native input takes ownership only after confirmed capture', () async {
    await model.initialize();
    await model.launch(model.machines.single);
    await event('ready', null);
    await event('frame', {'width': 640, 'height': 400});
    calls.clear();
    model.hardware(0x50, true);
    model.hardware(0x50, false);
    model.capture(true);
    await event('capture', {'enabled': true, 'locked': false});
    model.hardware(4, true);
    model.scroll(120, -60);
    await event('capture', {'enabled': true, 'locked': true});
    model.scroll(120, -60);
    expect(model.pointerLocked, isTrue);
    model.pause(true);
    expect(model.capturing, isFalse);
    expect(model.pointerLocked, isFalse);
    await event('capture', {'enabled': true, 'locked': true});
    expect(model.capturing, isFalse);
    model.hardware(4, true);
    model.capture(true);
    expect(calls.map((c) => [c.method, c.arguments]), [
      [
        'hardware',
        [0x50, 1]
      ],
      [
        'hardware',
        [0x50, 0]
      ],
      ['capture', true],
      [
        'scroll',
        [120, -60]
      ],
      ['pause', true]
    ]);
  });

  test('channel carries machine and texture ids, sizes, events and input',
      () async {
    await model.initialize();
    expect(model.machines.single.bytes, 1 << 33);
    await model.launch(model.machines.single);
    final args = calls.last.arguments as Map;
    expect(args['id'], 'cn');
    expect([args['width'], args['height']], [1888, 1312]);
    expect((args['programs'] as Map)['dos'], 'WINDOWS/COMMAND.COM');
    expect(model.texture, 1 << 34);
    expect(model.programs.map((p) => p.id).toSet(), {'dos', 'notepad'});
    await event('ready', null);
    await event('frame', {'width': 800, 'height': 600, 'halfWidth': true});
    expect(model.ready, isTrue);
    expect(model.halfWidth, isTrue);
    expect([model.frame.width, model.frame.height], [800, 600]);
    calls.clear();
    model.pointer(-4, 1311, 1);
    model.pointer(802, 4, 0);
    model.type('A中文\r\nB\rC\n');
    model.key(115, 4);
    model.open(model.programs.firstWhere((p) => p.id == 'dos'));
    expect(calls.map((c) => [c.method, c.arguments]), [
      [
        'pointer',
        [0, 599, 1]
      ],
      [
        'pointer',
        [799, 4, 0]
      ],
      ['text', 'A中文'],
      [
        'key',
        [13, 0]
      ],
      ['text', 'B'],
      [
        'key',
        [13, 0]
      ],
      ['text', 'C'],
      [
        'key',
        [13, 0]
      ],
      [
        'key',
        [115, 4]
      ],
      ['program', 'dos'],
    ]);
    await event('stopped', 'Windows 已关闭');
    calls.clear();
    model.key(13);
    model.type('后续输入');
    model.pointer(10, 20, 1);
    expect(calls, isEmpty);
  });

  test('paused sessions survive library navigation and reject removal',
      () async {
    await model.initialize();
    final item = model.machines.single;
    await model.launch(item);
    await event('ready', null);
    model.library();
    expect(model.desktop, isFalse);
    expect(model.paused, isTrue);
    calls.clear();
    model.open(model.programs.first);
    model.setResolution(Resolution.native);
    model.key(13);
    model.type('暂停');
    await model.remove(item);
    expect(calls, isEmpty);
    expect(model.machines.single.id, item.id);
  });

  test('a platform import error leaves the current library intact', () async {
    await model.initialize();
    await model.importSystem();
    expect(model.busy, isFalse);
    expect(model.error, '系统包校验未通过');
    expect(model.machines.single.title, '本地系统');
  });

  test('a missing platform reports the absent runtime without starting',
      () async {
    messenger.setMockMethodCallHandler(channel, null);
    await model.initialize();
    expect(model.loaded, isTrue);
    expect(model.error, contains('运行层'));
    expect(model.desktop, isFalse);
  });
}
