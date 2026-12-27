# SPDX-License-Identifier: GPL-2.0-or-later
"""Build the pinned FEXCore library with Deepin's LLVM and glibc."""
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

import build_fex_host as f

os.environ.update(CC='clang', CXX='clang++')
if 'prepare' in sys.argv:
    f.prepare_source()
here = Path(__file__).resolve().parent
interface = f.SOURCE / 'FEXCore/Source/Interface'
if 'NEO98Session.h' not in (interface / 'Core/Core.cpp').read_text():
    subprocess.run(['patch', '--forward', '--fuzz=0', '-p1', '-i', here / 'fex-session.patch'],
                   cwd=f.SOURCE, check=True)
session = interface / 'Core/NEO98Session.h'
if not session.exists() or session.read_bytes() != (here / 'fex-session.h').read_bytes():
    shutil.copyfile(here / 'fex-session.h', session)
cm = f.SOURCE / 'CMakeLists.txt'
cm.write_text(cm.read_text().replace('add_subdirectory(Source/)', '# Neo98 builds only FEXCore'))
trig = f.SOURCE / 'FEXCore/Source/Interface/Core/Interpreter/Fallbacks/F80Fallbacks.h'
if '__sincos(' in trig.read_text():
    trig.write_text(trig.read_text().replace('__sincos(', 'sincos('))

# The source archive does not contain a .git directory. Letting CMake run
# rev-parse here would pick up the outer Neo98 checkout, or an unborn HEAD.
revision = json.loads(f.PINS.read_text())['fex']['revision']
args = [a for a in f.cmake_arguments() if not a.startswith(('-DCMAKE_CXX_FLAGS=', '-DTUNE_CPU='))]
subprocess.run(['cmake', '-S', f.SOURCE, '-B', f.BUILD, *args,
                '-DOVERRIDE_HASH=' + revision, '-DOVERRIDE_VERSION=FEX-' + revision[:12],
                '-DCMAKE_CXX_SCAN_FOR_MODULES=OFF', '-DTUNE_CPU=native',
                '-DCMAKE_C_FLAGS=--gcc-install-dir=/usr/lib/gcc/aarch64-linux-gnu/12'], check=True)
jobs = os.environ.get('NEO98_FEX_JOBS', '12')
subprocess.run(['ninja', '-C', f.BUILD, '-j' + jobs, *f.TARGETS], check=True)
