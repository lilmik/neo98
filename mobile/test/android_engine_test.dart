// SPDX-License-Identifier: GPL-2.0-or-later
import 'dart:async';

import 'package:flutter/material.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:neo98_mobile/main.dart';
import 'package:neo98_mobile/runtime.dart';

import 'android_tablet_test.dart' show TabletPort;

class _EnginePort extends TabletPort {
  Completer<Object?>? modeChange;

  @override
  Future<Object?> call(String method, [Object? arguments]) async {
    if (method == 'cpuMode') {
      calls.add(MethodCall(method, arguments));
      return (modeChange = Completer<Object?>()).future;
    }
    return super.call(method, arguments);
  }

  void confirm(String mode) {
    state['cpuMode'] = mode;
    modeChange!.complete(state);
  }
}

final _picker = find.byType(PopupMenuButton<CpuMode>);

Future<RuntimeModel> _show(WidgetTester tester, _EnginePort port,
    {Size size = const Size(1180, 820)}) async {
  tester.view.devicePixelRatio = 1;
  tester.view.physicalSize = size;
  addTearDown(tester.view.resetPhysicalSize);
  addTearDown(tester.view.resetDevicePixelRatio);
  final model = RuntimeModel(port);
  await tester.pumpWidget(Neo98App(model: model));
  await tester.pumpAndSettle();
  return model;
}

Future<void> _choose(WidgetTester tester, String label) async {
  await tester.tap(_picker);
  await tester.pumpAndSettle();
  await tester.tap(find.text(label));
  await tester.pumpAndSettle();
}

void main() {
  testWidgets('hosts without cpuMode keep the original library', (t) async {
    final port = _EnginePort();
    final model = await _show(t, port);
    expect(find.text('系统库'), findsOneWidget);
    expect(find.byTooltip('选择桌面分辨率'), findsOneWidget);
    expect(find.text('启动 Windows'), findsOneWidget);
    expect(_picker, findsNothing);
    expect(find.text('FEX · 自动'), findsNothing);
    expect(find.text('REUSE · 兼容'), findsNothing);
    expect(model.cpuMode, isNull);
    await model.setCpuMode(CpuMode.reuse);
    expect(port.args('cpuMode'), isEmpty);
  });

  testWidgets('REUSE-only devices show a fixed engine label', (t) async {
    final port = _EnginePort()..state['cpuMode'] = 'fallback';
    final model = await _show(t, port);
    expect(find.text('REUSE · 兼容'), findsOneWidget);
    expect(find.byTooltip('此设备仅支持 REUSE 兼容模式'), findsOneWidget);
    expect(_picker, findsNothing);
    await t.tap(find.text('REUSE · 兼容'));
    await t.pumpAndSettle();
    await model.setCpuMode(CpuMode.auto);
    expect(port.args('cpuMode'), isEmpty);
  });

  testWidgets('switches engines only after the host confirms full state',
      (t) async {
    final port = _EnginePort()..state['cpuMode'] = 'auto';
    final model = await _show(t, port);
    expect(find.text('FEX · 自动'), findsOneWidget);
    await _choose(t, '兼容（REUSE）');
    expect(port.args('cpuMode'), ['reuse']);
    expect(model.busy, isTrue);
    expect(find.text('FEX · 自动'), findsOneWidget);
    expect(t.widget<PopupMenuButton<CpuMode>>(_picker).enabled, isFalse);
    await model.setCpuMode(CpuMode.reuse);
    expect(port.args('cpuMode'), ['reuse']);

    port.confirm('auto');
    await t.pumpAndSettle();
    expect(find.text('FEX · 自动'), findsOneWidget);
    expect(t.widget<PopupMenuButton<CpuMode>>(_picker).enabled, isTrue);

    await _choose(t, '兼容（REUSE）');
    port.confirm('reuse');
    await t.pumpAndSettle();
    expect(model.cpuMode, CpuMode.reuse);
    expect(find.text('REUSE · 兼容'), findsOneWidget);
    await _choose(t, '自动（FEX）');
    port.confirm('auto');
    await t.pumpAndSettle();
    expect(find.text('FEX · 自动'), findsOneWidget);
    expect(port.args('cpuMode'), ['reuse', 'reuse', 'auto']);
  });

  testWidgets('engine selection stays locked until the VM shuts down',
      (t) async {
    final port = _EnginePort()
      ..state.addAll({'cpuMode': 'auto', 'active': 'tablet', 'paused': true});
    final model = await _show(t, port);
    expect(t.widget<PopupMenuButton<CpuMode>>(_picker).enabled, isFalse);
    expect(find.text('关机后可切换引擎、分辨率及兼容性设置。切换系统请重新打开 Neo98。'), findsOneWidget);
    await t.tap(find.text('FEX · 自动'));
    await t.pumpAndSettle();
    expect(find.text('兼容（REUSE）'), findsNothing);
    await model.setCpuMode(CpuMode.reuse);
    expect(port.args('cpuMode'), isEmpty);

    port.state['stopped'] = 'shutdown';
    await port.callback!('stopped', 'shutdown');
    await t.pumpAndSettle();
    expect(t.widget<PopupMenuButton<CpuMode>>(_picker).enabled, isTrue);
    await _choose(t, '兼容（REUSE）');
    port.confirm('reuse');
    await t.pumpAndSettle();
    expect(port.args('cpuMode'), ['reuse']);
  });

  testWidgets('narrow library keeps the engine picker on the title row',
      (t) async {
    final port = _EnginePort();
    await _show(t, port, size: const Size(360, 800));
    final resolution = t.getTopLeft(find.byTooltip('选择桌面分辨率'));
    final start = t.getTopLeft(find.text('启动 Windows'));
    final title = find.text('系统库');
    port.state['cpuMode'] = 'reuse';
    await t.tap(find.text('导入系统包'));
    await t.pumpAndSettle();
    expect(t.getTopLeft(find.byTooltip('选择桌面分辨率')), resolution);
    expect(t.getTopLeft(find.text('启动 Windows')), start);
    expect(t.getCenter(_picker).dy, closeTo(t.getCenter(title).dy, 0.01));
    expect(t.takeException(), isNull);
  });
}
