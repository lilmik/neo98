#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Generate a self-contained local report from a completed verify-all.sh run.

Use an allowlist of measurements and screenshots. Host logs, paths, the guest
registry and other user data never become part of the document.
"""
import argparse
import base64
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import statistics
import struct
import subprocess
import tempfile
import zlib

ROOT = Path(__file__).resolve().parents[1]
CHECK = ROOT / 'build/check'
STAGES = {
    'build': '主程序构建', 'cpu': 'x86 翻译、指令和 CPU 识别', 'storage': '卷、路径及注册表',
    'chinese': '简体中文与双字节字符', 'fonts': '字体及 GDI', 'vulkan': 'Vulkan 离屏图像与 Voodoo',
    'staging': '安装文件复制和损坏修复', 'files': '文件读写和中文文件名',
    'system': '线程、调度和堆', 'programs': '独立程序与游戏机',
    'handlers': '文件管理器、固定启动图标与退出',
    'windows': '独立窗口与剪贴板', 'pinyin': 'Fcitx 5 拼音输入',
    'wordpad': '写字板的输入法和剪贴板', 'documents': 'DOC、RTF、BMP 保存重开',
    'dos': 'DOS 光驱、DPMI、鼠标与 VGA',
    'rendering': '纹理、透明度、调色板和缓冲交换', 'installed': '独立安装和应用菜单',
    'sdl': 'SDL 1.2.15 · 原版 Win32 图形程序',
    'av': 'DirectInput 与 DirectSound', 'pipewire': 'PipeWire 双声道输出与重采样',
    'desktop': '桌面操作与图形演示菜单',
    'classic': 'Win16 游戏和三维屏保', 'dxdiag': '原版 DirectX 诊断工具',
    'states': '存档、恢复及异常处理',
    'startup': '启动和空闲占用', 'reuse': '翻译结果逐块复核', 'actions': '桌面操作计时',
    'scenes': '早期 Direct3D 像素对照', 'graphics': '二维、三维提交时间', 'soak': '持续运行',
}
CASES = {
    'DEMO3D': 'Direct3D 7 · 18,288 个三角形', 'STAR8': 'DirectDraw · 8 位滚动',
    'STAR16': 'DirectDraw · 16 位滚动', 'STAR32': 'DirectDraw · 32 位滚动',
    'D3D7': 'Direct3D 7 · 顶点色', 'D3D8': 'Direct3D 8 · 纹理', 'D3D9': 'Direct3D 9 · 纹理',
    'SHADER9': 'Direct3D 9 · 着色器', 'GLPYR': 'OpenGL · 金字塔', 'GLTEXT': 'OpenGL · 纹理',
    'GLIDE': 'Glide 2 · 网格与帧缓冲',
    'DEMO3D-FHD': 'Direct3D 7 · 1920 × 1080',
    'DEMO3D-WIDE': 'Direct3D 7 · 2048 × 1152',
    'SCALE8-FHD': 'DirectDraw · 8 位放大至 1080p',
    'SCALE8-UHD': 'DirectDraw · 8 位放大至 4K',
    'SCALE16-FHD': 'DirectDraw · 16 位放大至 1080p',
    'SCALE16-UHD': 'DirectDraw · 16 位放大至 4K',
    'SCALE32-FHD': 'DirectDraw · 32 位放大至 1080p',
    'SCALE32-QHD': 'DirectDraw · 32 位放大至 1440p',
    'SCALE32-UHD': 'DirectDraw · 32 位放大至 4K',
    'PANEL9-FHD': 'Direct3D 9 · 拉伸与着色器 1080p',
    'PANEL9-QHD': 'Direct3D 9 · 拉伸与着色器 1440p',
    'PANEL9-UHD': 'Direct3D 9 · 拉伸与着色器 4K',
    'PANEL8-FHD': 'Direct3D 8 · 顶点缓冲 1080p',
    'PANEL8-UHD': 'Direct3D 8 · 顶点缓冲 4K',
    'D9FULL-FHD': 'Direct3D 9 · 顶点缓冲 1080p',
    'D9FULL-UHD': 'Direct3D 9 · 顶点缓冲 4K',
    'GLFULL-FHD': 'OpenGL · 旋转金字塔 1080p',
    'GLFULL-UHD': 'OpenGL · 旋转金字塔 4K',
    'GLMULTI-FHD': 'OpenGL · 多重纹理 1080p',
    'GLMULTI-UHD': 'OpenGL · 多重纹理 4K',
}
SDL = {
    'dib8': 'WinDIB · 8 位窗口', 'dib32': 'WinDIB · 32 位窗口',
    'dx16': 'DirectDraw · 16 位全屏', 'dx32': 'DirectDraw · 32 位窗口',
    'alpha': '透明混合', 'palette': '调色板 · 窗口', 'palette-dx': '调色板 · 全屏',
    'gl-window': 'OpenGL · 窗口', 'gl-full': 'OpenGL · 全屏',
}
SAVE_APPS = {'notepad': '记事本', 'DEMO3D': 'Direct3D 7', 'GLIDE': 'Glide 2',
             'GLPYR': 'OpenGL', 'STAR16': 'DirectDraw 16 位',
             'SCALE8': '8 位放大', 'SCALE16': '16 位放大', 'SCALE32': '32 位放大',
             'PANEL9': 'Direct3D 9 着色器'}
PICTURES = {
    'desktop/paint': '画图 · 线条与中文', 'desktop/dos': 'MS-DOS · 系统版本',
    'desktop/reopen': '记事本 · 重开中文文件', 'windows/pinyin': '独立窗口 · 拼音输入',
    'wordpad/pinyin': '写字板 · 拼音输入', 'documents/fex-doc-reopened': '写字板 · 重开 DOC',
    'documents/fex-reopened': '写字板 · 重开 RTF', 'documents/fex-paint': '画图 · 重开 BMP',
    'dos/before': 'DOS · VGA 调色板', 'dos/after': 'DOS · 按键切换调色板',
    'desktop/calc': '计算器 · 按键输入', 'classic/menu': '扫雷 · 中文菜单',
    'classic/winmine': '扫雷 · 新开局', 'classic/sol': '纸牌 · 翻牌',
    'classic/freecell': '空当接龙 · 发牌', 'classic/mshearts': '红心大战 · 换牌',
    'classic/pipes': '三维管道', 'classic/maze': '三维迷宫', 'classic/morph': '三维变形物',
    'classic/text': '三维文字', 'classic/fly': '三维飞行物',
}
DIAGNOSTICS = {
    'display': '显示设备与加速状态', 'prompt': '中文版签名检查提示',
    'bands': 'DirectDraw · 主表面', 'blit1': 'DirectDraw · 窗口中的移动方块',
    'full1': 'DirectDraw · 全屏移动方块', 'draw-complete': 'DirectDraw · 测试结果',
    'cube7b': 'Direct3D 7 · 旋转立方体', 'cube8b': 'Direct3D 8 · 旋转立方体',
    'cube9b': 'Direct3D 9 · 旋转立方体', 'cubes-complete': 'Direct3D · 测试结果',
}
ACTIONS = {
    'Start menu': '打开开始菜单', 'Start menu > Programs': '展开程序菜单',
    'start Notepad': '启动记事本', 'Notepad: open File menu': '记事本文件菜单',
    'Notepad: Open dialog': '打开文件对话框', 'Notepad: type 1000 characters': '输入 1,000 个字符',
    'start WordPad': '启动写字板', 'start Paint': '启动画图',
    r'Explorer: open C:\WINDOWS': '打开 Windows 目录', r'Explorer: open C:\WINDOWS\SYSTEM': '打开 System 目录',
    'Explorer: large icons': '切换大图标', 'Explorer: details': '切换详细资料',
    'Explorer: scroll 10 pages': '向下翻 10 页', 'Explorer: close': '关闭资源管理器',
    'Control Panel': '打开控制面板', 'Display Properties': '打开显示属性',
}


def value(pattern, raw):
    found = re.search(pattern, raw, re.MULTILINE)
    if not found:
        raise ValueError(f'Missing evidence for {pattern}')
    return found[1]


def picture(path):
    """Repack Neo98's uncompressed RGB PNGs losslessly, without any auxiliary metadata."""
    data = path.read_bytes()
    signature = b'\x89PNG\r\n\x1a\n'
    if not data.startswith(signature):
        raise ValueError(path)
    pos = 8
    header, pixels = b'', bytearray()
    while pos < len(data):
        n, kind = struct.unpack_from('>I4s', data, pos)
        chunk = data[pos+8:pos+8+n]
        if kind == b'IHDR':
            header = chunk
        if kind == b'IDAT':
            pixels.extend(chunk)
        pos += 12 + n
    if header[9] not in (2, 6):
        raise ValueError(f'Expected RGB or RGBA in {path.name}')

    def pack(kind, body):
        return struct.pack('>I', len(body)) + kind + body + struct.pack('>I', zlib.crc32(kind + body))

    packed = signature + pack(b'IHDR', header) + pack(b'IDAT', zlib.compress(zlib.decompress(pixels), 7)) + pack(b'IEND', b'')
    return 'data:image/png;base64,' + base64.b64encode(packed).decode('ascii')


def timeline(raw, stats, warmup=2):
    events = [int(t) for t in re.findall(rb'^NEO98 DISPLAY us=(\d+) gpu=', raw, re.M) if int(t) >= warmup*1e6]
    intervals = [(t, t-prev) for prev, t in zip(events, events[1:])]
    if len(intervals) != stats['frames'] or round(max(dt for _, dt in intervals)/1000, 2) != stats['max_ms']:
        raise ValueError('Frame log and summary are from different runs')
    if sum(dt > 25000 for _, dt in intervals) != stats['over_25ms']:
        raise ValueError('Slow frame count changed')
    # Preserve the exact end time of the slowest interval in each second.
    bins = {}
    for end, duration in intervals:
        row = bins.setdefault(end//1_000_000, [0, 0, 0, 0])
        row[0] += 1
        row[1] += duration
        if duration > row[2]:
            row[2:] = [duration, end]
    return [[s, n, round(total/n/1000, 3), peak/1000, t/1e6] for s, (n, total, peak, t) in bins.items()]


def collect(check):
    acceptance = check / 'acceptance'
    written = (acceptance / 'passed.tsv').read_text().splitlines()
    times = {stage: (int(start), int(end)) for stage, start, end in (s.split('\t') for s in written)}
    required = set(STAGES) - {'staging', 'pipewire'}
    if not required <= times.keys():
        raise ValueError('Incomplete run, missing ' + ', '.join(sorted(required - times.keys())))
    binary = ROOT / 'build/neo98-host'
    digest = hashlib.sha256(binary.read_bytes()).hexdigest()
    if (acceptance / 'host.sha256').read_text().split()[0] != digest:
        raise ValueError('Host has changed since validation')

    def file(path, stage=None):
        f = check / path
        start, end = times[stage or path.split('/')[0]]
        if not start <= int(f.stat().st_mtime) <= end:
            raise ValueError(f'Stale evidence for {path}, run verify-all.sh again')
        return f

    def log(stage):
        return file('acceptance/' + stage + '.log', stage).read_text(errors='replace')

    def read(group, name='results', stage=None):
        return json.loads(file(f'{group}/{name}.json', stage).read_text())

    model = subprocess.check_output(['lscpu'], env=dict(os.environ, LC_ALL='C'), text=True)
    end = datetime.datetime.fromtimestamp(times['soak'][1]).astimezone()
    data = dict(stages=[[STAGES[name], stop-start] for name, (start, stop) in times.items()],
                when=end.strftime('%Y-%m-%d %H:%M %z'), duration=times['soak'][1]-times['build'][0],
                digest=digest, cpu=value(r'^Model name:\s*(.+)$', model),
                gpu=value(r'^VULKAN PASS: Vulkan: ([^,]+)', log('vulkan')),
                platform=platform.freedesktop_os_release().get('PRETTY_NAME', 'Linux') + ' · ' + platform.machine())
    rows = read('startup')
    data['start'] = [len(rows), statistics.median(x['tray_ms'] for x in rows),
                     statistics.median(x['idle_pct_one_core'] for x in rows)]
    data['games'] = {label: picture(file(path+'.png', 'pinyin' if path == 'windows/pinyin' else None))
                     for path, label in PICTURES.items()}
    desktop = read('handlers')
    if not (desktop['game_choice']['pinned_game_reopened'] and desktop['open']['single_instance'] and
            desktop['dock']['activate_restores'] and desktop['dock']['quit']):
        raise ValueError('Incomplete desktop integration test')
    if '红心大战 Start menu' in log('desktop'):
        data['games']['开始菜单 · 附件 → 游戏'] = picture(file('desktop/games.png'))
    data['pipewire'] = 'pipewire' in times and log('pipewire').count('PipeWire 48 kHz stereo monitor OK') == 3
    data['classic'] = read('classic')
    data['dos'] = read('dos')['vga']
    data['pixels'] = read('documents')['fex']['bmp']['matched_pixels']
    sdl = read('sdl')
    if set(sdl) != set(SDL):
        raise ValueError('Incomplete SDL test')
    data['sdl'] = []
    for name, title in SDL.items():
        m = sdl[name]
        data['sdl'].append([title, m.get('app_fps'), m['fps'], m['p95_ms'], m['over_25ms']])
        data['games']['SDL · ' + title] = picture(file(f'sdl/{name}.png'))
    for name, title in [('window', '切换前'), ('fullscreen', '切至全屏'), ('restored', '恢复窗口')]:
        data['games']['SDL · ' + title] = picture(file(f'sdl/{name}.png'))
    data['dxdiag'] = read('dxdiag')
    data['diagnostics'] = {label: picture(file('dxdiag/'+name+'.png')) for name, label in DIAGNOSTICS.items()}
    data['scenes'] = [[name, row['scenes'], row['pixel_samples']] for name, row in read('scenes').items()]
    gfx = read('graphics-release', stage='graphics')
    if gfx['uncapped'] or gfx['cpu'] != 'fex' or set(gfx['cases']) != set(CASES):
        raise ValueError('Expected the full paced FEX graphics suite')
    data.update(seconds=gfx['seconds'], warmup=gfx['warmup_seconds'], graphics={})
    for name, title in CASES.items():
        stats = gfx['cases'][name]
        raw = file(f'graphics-release/{name}.frames', 'graphics').read_bytes()
        if '-' in name and ('output' not in stats or stats['direct_percent'] < 99):
            raise ValueError(f'Missing Vulkan presentation for {name}')
        data['graphics'][name] = dict(stats, title=title, timeline=timeline(raw, stats, data['warmup']),
                                      image=picture(file(f'graphics-release/{name}.png', 'graphics')))
    soak = read('soak')
    soak.pop('samples_s_rss_mib_cpu_s')
    data['soak'] = dict(soak, title='Direct3D 7 · 持续运行', image=picture(file('soak/end.png')),
                        timeline=timeline(file('soak/display.frames').read_bytes(), soak))
    io = log('files').split('unicorn CP936')[0]
    data['io'] = re.findall(r'(\d+) bytes\s+write\s+([\d.]+) MiB/s\s+read\s+([\d.]+) MiB/s', io)
    if len(data['io']) != 3:
        raise ValueError('Missing file I/O measurements')
    state = log('states')
    data['save'] = [[label, value(rf'^{name} saved ([\d.]+) ms', state), value(rf'^{name} loaded ([\d.]+) ms', state)]
                    for name, label in SAVE_APPS.items()]
    cpu = log('cpu')
    bench = [('alu', '整数运算'), ('load', '访存'), ('create_run_free', '创建、运行并销毁'),
             ('guest_gate', '主客体调用'), ('filter_640x480', '640 × 480 像素滤镜'), ('32_16_32', '32/16 位切换')]
    data['bench'] = [[title] + [float(value(rf'^{e} {name}\s+(?:count=\d+ median_ms=|median )([\d.]+)', cpu))
                               for e in ('fex', 'unicorn')] for name, title in bench]
    before, after = read('actions', 'uncached'), read('actions')
    if [(r['id'], r['name']) for r in before] != [(r['id'], r['name']) for r in after]:
        raise ValueError('Mismatched desktop actions')
    data['actions'] = []
    for name, label in ACTIONS.items():
        a, b = ([r['wall_ms'] for r in rows if r['name'] == name] for rows in (before, after))
        seen = [r['visible_ms'] for r in after if r['name'] == name and 'visible_ms' in r]
        data['actions'].append([label, len(a), statistics.median(a), statistics.median(b),
                                statistics.median(seen) if seen else None])
    counters = read('reuse', 'reuse')
    data['reuse'] = [sum(r[key] for r in counters) for key in ('checked', 'mismatches')]
    return data


def generate(data, output):
    template = Path(__file__).with_suffix('.html').read_text()
    payload = json.dumps(data, ensure_ascii=False, separators=(',', ':'), allow_nan=False).replace('<', r'\u003c')
    if template.count('@@RESULTS@@') != 1:
        raise ValueError('Invalid template')
    with tempfile.NamedTemporaryFile('w', encoding='utf-8', dir=output.parent, delete=False) as f:
        f.write(template.replace('@@RESULTS@@', payload))
    Path(f.name).replace(output)
    print(output)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--output', type=Path, default=CHECK / 'Neo98-验收报告.html')
    args = parser.parse_args()
    generate(collect(CHECK), args.output)
