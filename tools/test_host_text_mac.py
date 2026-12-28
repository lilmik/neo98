#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Spanish and Simplified Chinese texts of the Mac menu bar: every fixed
text of the menus has one, names and numbers go into them, and a run without a
screen stays English, which is what the other tests read."""
from pathlib import Path
import os
import re
import subprocess
import sys

sys.path.insert(0, str(Path(__file__).resolve().parent))
sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import neo98  # noqa: E402
import setup_win98  # noqa: E402
from test_support import skip  # noqa: E402

TOOLS = Path(__file__).resolve().parent
STRING = r'@"(?:[^"\\]|\\.)*"(?:\s*@"(?:[^"\\]|\\.)*")*'
CASES = {'Machine': 'Máquina', 'Install Neo98 1.2 …': 'Instalar Neo98 1.2…', '3 saved states': '3 estados guardados',
         'Open "A.EXE"': 'Abrir «A.EXE»', 'D: /Volumes/Games': 'D: /Volumes/Games', 'Drive C': 'Unidad C',
         'Drive E': 'Unidad E', 'Drive Doom (running)': 'Drive Doom (en ejecución)',
         '131.1 MiB written since boot': '131.1 MiB escritos desde el arranque'}
NAMES = {'Drive Doom (running)': 'Drive Doom (en ejecución)', 'Program: A (running)': 'Programa: A (running)',
         '/Games (running)': '/Games (running)'}


def main():
    if sys.platform != 'darwin':
        skip('needs macOS')
    header = (TOOLS / 'host_text_mac.h').read_text()
    pairs = re.findall(r'^        @"((?:[^"\\]|\\.)*)" :\n            @"((?:[^"\\]|\\.)*)",$', header, re.M)
    texts = dict(pairs)
    assert len(texts) == len(pairs) > 100, 'a text is there twice'
    chinese = (TOOLS / 'host_text_zh_cn.h').read_text()
    zh_pairs = re.findall(r'^        @"((?:[^"\\]|\\.)*)" :\n            @"((?:[^"\\]|\\.)*)",$', chinese, re.M)
    assert len(dict(zh_pairs)) == len(zh_pairs) and dict(zh_pairs).keys() == texts.keys()
    for english, translation in pairs + zh_pairs:
        assert translation and english.count('%@') == translation.count('%@'), english
    for name in ('host_menu.mm', 'host_game_menu.mm', 'host_setup.mm'):
        source = (TOOLS / name).read_text()
        for used in re.findall(r'(?:\bTr\(|\bItem\(\w+, |\bSubmenu\(\w+, )(' + STRING + ')', source):
            text = ''.join(re.findall(r'@"((?:[^"\\]|\\.)*)"', used))
            assert text in ('', 'Neo98') or text in texts, f'{name}: no Spanish text for {text!r}'
    # What the assistant says goes through message:, and what setup prints
    # becomes the line above the progress bar.
    said = re.findall(r'message:"([^"]+)"\]', (TOOLS / 'host_setup.mm').read_text())
    said += [*setup_win98.MILESTONES.values(),
             *(label for language in setup_win98.LANGUAGES.values() for *_, label in language['dialogs'])]
    for text in said:
        assert text in texts, f'no Spanish text for {text!r}'
    out = neo98.output_directory('host-text-mac')
    out.mkdir(parents=True, exist_ok=True)
    binary = out / 'test-host-text-mac'
    subprocess.run(['clang++', '-std=c++17', '-fobjc-arc', '-Wall', '-Werror', str(TOOLS / 'test_host_text_mac.mm'),
                    '-framework', 'Foundation', '-o', str(binary)], env=neo98.tool_environment(), check=True)

    def run(**settings):
        env = {key: value for key, value in os.environ.items() if key != 'NEO98_LANGUAGE'}
        return subprocess.run([str(binary), *CASES], env=dict(env, **settings), capture_output=True, text=True,
                              check=True).stdout.splitlines()
    assert run(NEO98_LANGUAGE='es') == [*CASES.values(), *NAMES.values()], run(NEO98_LANGUAGE='es')
    for locale in ('zh', 'zh_Hans_CN', 'zh-CN', 'zh-Hans'):
        assert run(NEO98_LANGUAGE=locale) == [
            '虚拟机', '安装 Neo98 1.2…', '3 份存档', '打开“A.EXE”', 'D: /Volumes/Games',
            'C 盘', 'E 盘', 'Drive Doom（运行中）', '本次启动已写入 131.1 MiB',
            'Drive Doom（运行中）', '程序 A (running)', '/Games (running)']
    assert run(NEO98_LANGUAGE='en') == [*CASES, *NAMES]
    assert run(SDL_VIDEODRIVER='dummy') == [*CASES, *NAMES]
    print(f'HOST TEXT MAC PASS: {len(texts)} texts')
    return 0


if __name__ == '__main__':
    sys.exit(main())
