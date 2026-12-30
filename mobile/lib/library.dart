// SPDX-License-Identifier: GPL-2.0-or-later
import 'package:flutter/material.dart';
import 'package:flutter/services.dart';

import 'runtime.dart';

const _teal = Color(0xff006b65);
const _muted = Color(0xff536d74);
const _line = Color(0xffd8e3e4);

class Library extends StatelessWidget {
  const Library({super.key, required this.model});
  final RuntimeModel model;

  Future<void> _remove(BuildContext context, Machine item) async {
    final confirmed = await showDialog<bool>(
        context: context,
        builder: (ctx) => AlertDialog(
              title: const Text('移除这套系统？'),
              content: Text(
                  '将删除“${item.title}”的全部本地文件，包括 C 盘、附加的 D 盘和游戏存档。原来的 ZIP 文件会保留。'),
              actions: [
                TextButton(
                    onPressed: () => Navigator.pop(ctx, false),
                    child: const Text('取消')),
                FilledButton(
                  style: FilledButton.styleFrom(
                      backgroundColor: const Color(0xffaf3434)),
                  onPressed: () => Navigator.pop(ctx, true),
                  child: const Text('移除'),
                ),
              ],
            ));
    if (confirmed == true) await model.remove(item);
  }

  Widget importButton({bool compact = false}) => Semantics(
        container: true,
        identifier: 'library.import',
        child: FilledButton.icon(
            onPressed: model.busy ? null : model.importSystem,
            style: compact
                ? FilledButton.styleFrom(
                    padding: const EdgeInsets.symmetric(horizontal: 12))
                : null,
            icon: const Icon(Icons.add_rounded),
            label: const Text('导入系统包')),
      );

  void _compatibility(BuildContext context) {
    showDialog<void>(
        context: context,
        builder: (context) => ListenableBuilder(
            listenable: model,
            builder: (context, _) {
              Widget option(String title, int bit, String on, String off) {
                final selected = model.compatibility & bit != 0;
                return Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(title,
                          style: const TextStyle(fontWeight: FontWeight.w600)),
                      const SizedBox(height: 6),
                      Wrap(spacing: 8, runSpacing: 4, children: [
                        ChoiceChip(
                            label: Text(on),
                            selected: selected,
                            onSelected: model.canSetCompatibility
                                ? (_) => model
                                    .setCompatibility(model.compatibility | bit)
                                : null),
                        ChoiceChip(
                            label: Text(off),
                            selected: !selected,
                            onSelected: model.canSetCompatibility
                                ? (_) => model.setCompatibility(
                                    model.compatibility & ~bit)
                                : null),
                      ]),
                      const SizedBox(height: 18),
                    ]);
              }

              return AlertDialog(
                  title: const Text('兼容性设置'),
                  content: SingleChildScrollView(
                      child: Column(
                          mainAxisSize: MainAxisSize.min,
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                        if (!model.canSetResolution)
                          const Padding(
                              padding: EdgeInsets.only(bottom: 16),
                              child: Text('在 Windows 内关机后即可调整。')),
                        option('方向键', 1, '持续按住', '重复点按（兼容旧版）'),
                        option('MIDI 音色', 2, '系统 GM.DLS 优先', '内置合成'),
                        option('全屏 Alt+F4', 4, '请求关闭窗口', '原始按键'),
                        if (model.hostReservedKeys)
                          const Text(
                              'Android 保留实体 Win 和 Alt+Tab。请使用底部的系统快捷键向 Windows 发送这两个组合。'),
                        if (model.error.isNotEmpty)
                          Text(model.error,
                              style: TextStyle(
                                  color: Theme.of(context).colorScheme.error)),
                      ])),
                  actions: [
                    TextButton(
                        onPressed: () => Navigator.pop(context),
                        child: const Text('完成')),
                  ]);
            }));
  }

  @override
  Widget build(BuildContext context) {
    final items = model.machines;
    return AnnotatedRegion<SystemUiOverlayStyle>(
      value: SystemUiOverlayStyle.dark,
      child: Scaffold(
          body: SafeArea(
              child: Align(
        alignment: Alignment.topCenter,
        child: ConstrainedBox(
          constraints: const BoxConstraints(maxWidth: 1100),
          child: LayoutBuilder(builder: (context, box) {
            final narrow = box.maxWidth < 610;
            final margin = narrow ? 18.0 : 38.0;
            final cell = (box.maxWidth - margin * 2 - 18) / 2;
            final title = Text('系统库',
                style: TextStyle(
                    fontSize: narrow ? 29 : 34, fontWeight: FontWeight.w700));
            return ListView(
                padding:
                    EdgeInsets.fromLTRB(margin, narrow ? 16 : 32, margin, 36),
                children: [
                  Row(children: [
                    if (box.maxWidth >= 440) ...[
                      const _Computer(size: 40),
                      const SizedBox(width: 12),
                    ],
                    const Expanded(
                        child: Align(
                            alignment: Alignment.centerLeft,
                            child: FittedBox(
                                fit: BoxFit.scaleDown,
                                child: Text('Neo98',
                                    style: TextStyle(
                                        fontWeight: FontWeight.w800,
                                        fontSize: 25,
                                        letterSpacing: -1))))),
                    Semantics(
                        identifier: 'library.compatibility',
                        child: IconButton(
                            onPressed: () => _compatibility(context),
                            tooltip: '兼容性设置',
                            icon: const Icon(Icons.settings_outlined))),
                    if (items.isNotEmpty)
                      importButton(compact: box.maxWidth < 440),
                  ]),
                  SizedBox(height: narrow ? 28 : 44),
                  if (items.isEmpty)
                    Container(
                      padding: EdgeInsets.all(narrow ? 24 : 48),
                      decoration: BoxDecoration(
                          color: const Color(0xff103e47),
                          borderRadius: BorderRadius.circular(26)),
                      child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            const _Computer(size: 90),
                            const SizedBox(height: 32),
                            const Text('Windows 98 工作区',
                                style: TextStyle(
                                    fontSize: 29,
                                    color: Colors.white,
                                    fontWeight: FontWeight.bold)),
                            const SizedBox(height: 12),
                            const Text(
                                '选择从 Neo98 导出的系统 ZIP，恢复已安装的 Windows 和软件。',
                                style: TextStyle(
                                    color: Color(0xffc3e3df),
                                    fontSize: 16,
                                    height: 1.7)),
                            const SizedBox(height: 28),
                            Theme(
                                data: Theme.of(context).copyWith(
                                    colorScheme: Theme.of(context)
                                        .colorScheme
                                        .copyWith(
                                            primary: const Color(0xff95ede1),
                                            onPrimary:
                                                const Color(0xff103e47))),
                                child: importButton()),
                          ]),
                    )
                  else ...[
                    if (model.cpuMode == null && !model.supportsDisplayChoice)
                      title
                    else
                      Row(children: [
                        Expanded(child: title),
                        const SizedBox(width: 8),
                        Expanded(
                            child: Align(
                                alignment: Alignment.centerRight,
                                child: model.supportsDisplayChoice
                                    ? _DisplayPicker(model: model)
                                    : _EnginePicker(model: model))),
                      ]),
                    const SizedBox(height: 18),
                    DecoratedBox(
                      decoration: BoxDecoration(
                          color: Colors.white,
                          borderRadius: BorderRadius.circular(16),
                          border: Border.all(color: _line)),
                      child: Padding(
                        padding: const EdgeInsets.fromLTRB(16, 6, 8, 6),
                        child: Row(children: [
                          const Icon(Icons.desktop_windows_outlined,
                              color: _teal, size: 20),
                          const SizedBox(width: 10),
                          Expanded(
                              child: Text(narrow ? '分辨率' : '桌面分辨率',
                                  style: const TextStyle(
                                      fontWeight: FontWeight.w600))),
                          Flexible(
                              flex: 2,
                              child: Align(
                                  alignment: Alignment.centerRight,
                                  child: Semantics(
                                    container: true,
                                    identifier: 'library.resolution',
                                    child: PopupMenuButton<Resolution>(
                                      enabled:
                                          model.canSetResolution && !model.busy,
                                      initialValue: model.resolution,
                                      tooltip: '选择桌面分辨率',
                                      onSelected: model.setResolution,
                                      itemBuilder: (_) => [
                                        for (final mode in Resolution.supported(
                                            model.panel))
                                          PopupMenuItem(
                                              value: mode,
                                              child: Semantics(
                                                  identifier:
                                                      'mode.${mode.name}',
                                                  child: Text(mode.label(
                                                      model.panel,
                                                      portrait:
                                                          model.portrait)))),
                                      ],
                                      child: Padding(
                                        padding: const EdgeInsets.symmetric(
                                            vertical: 14, horizontal: 6),
                                        child: Row(
                                            mainAxisSize: MainAxisSize.min,
                                            children: [
                                              Flexible(
                                                  child: Text(
                                                      model.resolution.label(
                                                          model.panel,
                                                          portrait:
                                                              model.portrait),
                                                      style: const TextStyle(
                                                          color: _teal,
                                                          fontWeight:
                                                              FontWeight.w600),
                                                      overflow: TextOverflow
                                                          .ellipsis)),
                                              const SizedBox(width: 6),
                                              Icon(
                                                  model.canSetResolution
                                                      ? Icons
                                                          .unfold_more_rounded
                                                      : Icons.lock_outline,
                                                  color: _muted,
                                                  size: 18),
                                            ]),
                                      ),
                                    ),
                                  ))),
                        ]),
                      ),
                    ),
                    if (model.active.isNotEmpty)
                      Padding(
                          padding: const EdgeInsets.only(top: 10),
                          child: Text(
                              model.supportsCpuModeSwitch
                                  ? '关机后可切换引擎、分辨率及兼容性设置。切换系统请重新打开 Neo98。'
                                  : '关机后可调整分辨率及兼容性设置。切换系统请重新打开 Neo98。',
                              style: const TextStyle(color: _muted))),
                  ],
                  if (model.progress != null) ...[
                    const SizedBox(height: 18),
                    Row(children: [
                      Expanded(
                          child: Text(
                              '正在校验和恢复系统  ${(model.progress! * 100).round()}%')),
                      TextButton(
                          onPressed: model.cancelImport,
                          child: const Text('取消')),
                    ]),
                    LinearProgressIndicator(
                        value: model.progress!.clamp(0.0, 1.0)),
                  ],
                  if (model.error.isNotEmpty)
                    Padding(
                        padding: const EdgeInsets.only(top: 18),
                        child: Text(model.error,
                            style: TextStyle(
                                color: Theme.of(context).colorScheme.error))),
                  const SizedBox(height: 20),
                  Wrap(spacing: 18, runSpacing: 18, children: [
                    for (final machine in items)
                      SizedBox(
                          width: cell < 308 ? double.infinity : cell,
                          child: _MachineCard(
                              model: model,
                              machine: machine,
                              remove: () => _remove(context, machine))),
                  ]),
                ]);
          }),
        ),
      ))),
    );
  }
}

class _EnginePicker extends StatelessWidget {
  const _EnginePicker({required this.model});
  final RuntimeModel model;

  @override
  Widget build(BuildContext context) {
    final mode = model.cpuMode!;
    final label = switch (mode) {
      CpuMode.auto => 'FEX · 自动',
      CpuMode.reuse => 'REUSE · 兼容',
      CpuMode.fallback => 'REUSE · 兼容',
    };
    final tooltip = model.supportsCpuModeSwitch
        ? '选择 x86 执行引擎（关机后可切换）'
        : '此设备仅支持 REUSE 兼容模式';
    final text = Text(label,
        overflow: TextOverflow.ellipsis,
        style: TextStyle(
            color: model.canSetCpuMode ? _teal : _muted,
            fontWeight: FontWeight.w600));
    return Semantics(
      container: true,
      identifier: 'library.cpuMode',
      child: model.supportsCpuModeSwitch
          ? PopupMenuButton<CpuMode>(
              enabled: model.canSetCpuMode,
              initialValue: mode,
              tooltip: tooltip,
              onSelected: model.setCpuMode,
              itemBuilder: (_) => const [
                PopupMenuItem(value: CpuMode.auto, child: Text('自动（FEX）')),
                PopupMenuItem(value: CpuMode.reuse, child: Text('兼容（REUSE）')),
              ],
              child: Padding(
                padding: const EdgeInsets.symmetric(vertical: 8),
                child: Row(mainAxisSize: MainAxisSize.min, children: [
                  Flexible(child: text),
                  const SizedBox(width: 4),
                  Icon(
                      model.canSetCpuMode
                          ? Icons.unfold_more_rounded
                          : Icons.lock_outline,
                      color: _muted,
                      size: 18),
                ]),
              ),
            )
          : Tooltip(message: tooltip, child: text),
    );
  }
}

class _DisplayPicker extends StatelessWidget {
  const _DisplayPicker({required this.model});
  final RuntimeModel model;

  @override
  Widget build(BuildContext context) {
    return Semantics(
      container: true,
      identifier: 'library.screenPlane',
      child: PopupMenuButton<bool>(
        enabled: !model.busy,
        initialValue: model.screenPlane,
        tooltip: '选择显示方式',
        onSelected: model.setScreenPlane,
        itemBuilder: (_) => const [
          PopupMenuItem(
              value: false,
              child: ListTile(
                  contentPadding: EdgeInsets.zero,
                  title: Text('像素清晰'),
                  subtitle: Text('保留清晰的像素边缘，适合文字。'))),
          PopupMenuItem(
              value: true,
              child: ListTile(
                  contentPadding: EdgeInsets.zero,
                  title: Text('视频直显'),
                  subtitle: Text('直接呈现视频画面，适合动态内容。'))),
        ],
        child: Padding(
          padding: const EdgeInsets.symmetric(vertical: 8),
          child: Row(mainAxisSize: MainAxisSize.min, children: [
            Flexible(
                child: Text(model.screenPlane ? '视频直显' : '像素清晰',
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                        color: model.busy ? _muted : _teal,
                        fontWeight: FontWeight.w600))),
            const SizedBox(width: 4),
            Icon(model.busy ? Icons.lock_outline : Icons.unfold_more_rounded,
                color: _muted, size: 18),
          ]),
        ),
      ),
    );
  }
}

class _MachineCard extends StatelessWidget {
  const _MachineCard(
      {required this.model, required this.machine, required this.remove});
  final RuntimeModel model;
  final Machine machine;
  final VoidCallback remove;
  @override
  Widget build(BuildContext context) {
    final active = machine.id == model.active;
    final available = !model.busy && (active || model.active.isEmpty);
    return Container(
      padding: const EdgeInsets.all(20),
      decoration: BoxDecoration(
          color: Colors.white,
          border: Border.all(color: active ? _teal : _line),
          borderRadius: BorderRadius.circular(21)),
      child: Column(crossAxisAlignment: CrossAxisAlignment.start, children: [
        Row(children: [
          const _Computer(size: 54),
          const Spacer(),
          if (active)
            Text(model.stopped.isEmpty ? '已暂停' : '已关机',
                style: const TextStyle(color: _teal))
          else
            PopupMenuButton<String>(
                tooltip: '管理系统',
                icon: const Icon(Icons.more_horiz_rounded),
                enabled: !model.busy,
                itemBuilder: (_) => [
                      const PopupMenuItem(
                          value: 'remove',
                          child: Text('移除本地系统',
                              style: TextStyle(color: Color(0xffae3535))))
                    ],
                onSelected: (_) => remove()),
        ]),
        const SizedBox(height: 18),
        Text(machine.title,
            style: const TextStyle(fontSize: 21, fontWeight: FontWeight.bold),
            overflow: TextOverflow.ellipsis),
        const SizedBox(height: 5),
        Text('${machine.edition}    ·    ${machine.storage}',
            style: const TextStyle(color: _muted)),
        const SizedBox(height: 24),
        if (machine.elementalArts && model.canSetResolution) ...[
          SizedBox(
              width: double.infinity,
              child: FilledButton.icon(
                  onPressed: available
                      ? () => model.launch(machine, program: 'elemarts')
                      : null,
                  icon: const Icon(Icons.sports_esports_outlined),
                  label: const Text('启动魔法少年'))),
          const SizedBox(height: 10),
        ],
        SizedBox(
            width: double.infinity,
            child: Semantics(
              container: true,
              identifier: 'library.start',
              child: FilledButton.icon(
                onPressed: available ? () => model.launch(machine) : null,
                icon: Icon(active && model.stopped.isNotEmpty
                    ? Icons.power_settings_new
                    : Icons.play_arrow_rounded),
                label: Text(active
                    ? (model.stopped.isNotEmpty
                        ? '开机'
                        : model.startupProgram == 'elemarts'
                            ? '返回游戏'
                            : '返回桌面')
                    : '启动 Windows'),
              ),
            )),
      ]),
    );
  }
}

class _Computer extends StatelessWidget {
  const _Computer({required this.size});
  final double size;
  @override
  Widget build(BuildContext context) =>
      CustomPaint(size: Size.square(size), painter: _ComputerPainter());
}

class _ComputerPainter extends CustomPainter {
  @override
  void paint(Canvas canvas, Size size) {
    final step = size.width / 24;
    void box(int x, int y, int w, int h, int color) {
      canvas.drawRect(
          Rect.fromLTWH(x * step, y * step, w * step, h * step),
          Paint()
            ..color = Color(color)
            ..isAntiAlias = false);
    }

    const dark = 0xff193e47, light = 0xffe4ebde, shade = 0xff8aa7a3;
    box(2, 1, 20, 17, dark);
    box(3, 2, 18, 15, light);
    box(4, 3, 16, 12, dark);
    box(5, 4, 14, 10, 0xff00877e);
    box(7, 6, 2, 2, 0xffa6f3e6);
    box(9, 8, 2, 2, 0xffa6f3e6);
    box(7, 10, 2, 2, 0xffa6f3e6);
    box(12, 10, 4, 2, 0xffa6f3e6);
    box(3, 16, 13, 1, shade);
    box(18, 16, 2, 1, 0xff00877e);
    box(6, 18, 12, 2, shade);
    box(1, 20, 22, 3, dark);
    box(2, 20, 20, 2, light);
    box(12, 20, 8, 1, shade);
  }

  @override
  bool shouldRepaint(_ComputerPainter oldDelegate) => false;
}
