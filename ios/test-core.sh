#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Exercise the same non-JIT CPU interpreter and pixel conversions on Apple silicon.
set -eu
cd "$(dirname "$0")/.."
export PATH="/opt/homebrew/bin:/usr/local/bin:$PATH"
export NEO98_CPU=unicorn
case "${NEO98_TCI_VARIANT:-TUNED}" in
    REUSE) python3 ios/build_core.py macosx -j 3 --tci-tuned
           core=build/ios/macosx/tci-lab/libNeo98-reuse.a ;;
    TUNED) python3 ios/build_core.py macosx -j 3 --tci-tuned
           core=build/ios/macosx/tci-lab/libNeo98-tuned.a ;;
    PATHS) python3 ios/build_core.py macosx -j 3 --tci-paths
           core=build/ios/macosx/tci-lab/libNeo98-paths.a ;;
    DEFAULT) python3 ios/build_core.py macosx -j 3
             core=build/ios/macosx/libNeo98Core.a ;;
    *) echo 'Use REUSE, TUNED, PATHS or DEFAULT for test-core.sh' >&2; exit 1 ;;
esac
out=build/ios/tests
mkdir -p "$out"
xcrun swiftc -import-objc-header mobile/core/Input.h ios/Neo98/RelativeMouse.swift \
    ios/tests/test_relative_mouse.swift "$core" -lc++ -o "$out/test_relative_mouse"
"$out/test_relative_mouse"
for source in mobile/core/tests/test_*.cpp \
              ios/tests/test_mobile_charset.cpp ios/tests/test_dos_dbcs.cpp ios/tests/test_ddraw_rows.cpp ios/tests/test_indexed_surface.cpp \
              ios/tests/test_hardware_keyboard.cpp ios/tests/test_volume_keys.cpp ios/tests/test_simulator_window.cpp ios/tests/test_simulator_canvas.cpp \
              ios/tests/test_cpu_*.cpp ios/tests/tci_paths.cpp ios/tests/test_idle_wait.cpp \
              tools/test_cpu_nested_run.cpp tools/test_cpu_code_flush.cpp \
              tools/test_cpu_self_patch.cpp tools/test_cpu_mixed_page.cpp tools/test_cpu_bound.cpp \
              tools/test_cpu_segment_load.cpp tools/test_cpu_page_rights.cpp tools/test_host_surface_pixels.cpp
do
    test_name=$(basename "$source" .cpp)
    xcrun clang++ -std=c++17 -O2 -Wl,-dead_strip -Isrc -Itools -Ibuild/ios/macosx/unicorn/include "$source" \
        "$core" -lz -framework Foundation -framework Metal -o "$out/$test_name"
    "$out/$test_name"
done
for test_name in test_registry_index test_exclusive_input test_guest_read
do
    xcrun clang++ -std=c++17 -O2 -Wl,-dead_strip -DNEO98_MOBILE -DNEO98_RUNTIME_CONTENT \
        -DNEO98_NO_REGISTRY_IMAGE -Isrc -Itools "ios/tests/$test_name.cpp" \
        "$core" -lz -framework Foundation -framework Metal -o "$out/$test_name"
    "$out/$test_name"
done
build_display_test() {
    source_file="ios/tests/$1.mm"
    target="$out/$1"
    shift
    xcrun clang++ -std=c++17 -fobjc-arc -O2 -Wl,-dead_strip -DNEO98_MOBILE -DNEO98_RUNTIME_CONTENT \
        -DNEO98_NO_REGISTRY_IMAGE -Isrc -Itools -Iios/runtime "$source_file" "$@" \
        "$core" -lz -framework Foundation -framework Metal \
        -framework CoreVideo -framework IOSurface -framework CoreGraphics -framework ImageIO -o "$target"
}
build_display_test test_metal_display
"$out/test_metal_display"
build_display_test test_metal_dxt
"$out/test_metal_dxt"
xcrun clang++ -std=c++17 -O2 -Wl,-dead_strip -Isrc -Itools tools/test_d3d_compressed_cube_metal.cpp \
    "$core" -lz -framework Foundation -framework Metal -o "$out/test_mobile_cube"
NEO98_METAL_DECODE_DXT=1 "$out/test_mobile_cube" > "$out/mobile-cube.log"
tail -1 "$out/mobile-cube.log"
xcrun clang++ -std=c++17 -O2 -Wl,-dead_strip -DNEO98_MOBILE -Isrc -Itools tools/test_metal_passes.cpp \
    "$core" -lz -framework Foundation -framework Metal -o "$out/test_mobile_passes"
"$out/test_mobile_passes" merged

# An installed system is optional. Mount a disposable copy, including its
# registry journal, so the test cannot leave changes in the supplied drive.
if [ -n "${NEO98_TEST_DRIVE:-}" ]; then
    build_display_test test_font_widths -DNEO98_TEST_UNCACHED_FONT src/gdi_truetype.cpp
    mv "$out/test_font_widths" "$out/test_font_original"
    build_display_test test_font_widths
    build_display_test test_display_session
    # Link an alternate provider into the same guest without the Apple
    # screen, GPU or speaker adapters.
    xcrun clang++ -std=c++17 -O2 -Wl,-dead_strip -DNEO98_MOBILE -DNEO98_RUNTIME_CONTENT \
        -DNEO98_NO_REGISTRY_IMAGE mobile/runtime/tests/test_outputs.cpp \
        "$core" -lz \
        -o "$out/test_outputs"
    python3 - "$NEO98_TEST_DRIVE" "$out/test_display_session" <<'PY'
from pathlib import Path
import os
import shutil
import subprocess
import sys
import tempfile

source, test = (Path(arg).resolve() for arg in sys.argv[1:])
if not (source / 'WINDOWS' / 'EXPLORER.EXE').is_file():
    raise SystemExit('NEO98_TEST_DRIVE should be the installed C directory')

def copy_drive(tmp):
    drive = Path(tmp) / 'C'
    shutil.copytree(source, drive)
    journal = source.with_name(source.name + '.registry')
    if journal.is_file():
        shutil.copyfile(journal, drive.with_suffix('.registry'))
    return drive

def fonts(binary):
    with tempfile.TemporaryDirectory(prefix='fonts-', dir=test.parent) as tmp:
        output = subprocess.check_output([test.with_name(binary), '--disposable-copy', copy_drive(tmp)],
                                         cwd=tmp, timeout=300)
    return [row for row in output.splitlines() if row.startswith((b'FNT ', b'GLYPH '))]

original, mobile = fonts('test_font_original'), fonts('test_font_widths')
tables = sum(row.startswith(b'FNT ') for row in original)
if not tables or len(original) != len(mobile):
    raise SystemExit('Unexpected number of font measurements')
for ref, row in zip(original, mobile):
    if ref != row:
        raise SystemExit(f'Win98 TrueType mismatch in {ref[:55]!r} vs {row[:55]!r}')
print(f'Win98 TrueType matched {tables} tables, {tables * 256} widths and {len(mobile)-tables} glyph images')

with tempfile.TemporaryDirectory(prefix='outputs-', dir=test.parent) as tmp:
    subprocess.run([test.with_name('test_outputs'), '--disposable-copy', copy_drive(tmp)],
                   check=True, cwd=tmp, timeout=90)

with tempfile.TemporaryDirectory(prefix='display-', dir=test.parent) as tmp:
    subprocess.run([test, '--disposable-copy', copy_drive(tmp)], check=True, cwd=tmp,
                   env=dict(os.environ, NEO98_TEST_NO_SESSION_WINDOW='1'), timeout=180)

with tempfile.TemporaryDirectory(prefix='display-', dir=test.parent) as tmp:
    drive = copy_drive(tmp)
    subprocess.run([test, '--disposable-copy', drive], check=True, cwd=tmp)
    count = int(os.environ.get('NEO98_TEST_CYCLES', '0'))
    if os.getenv('NEO98_TEST_DEMO_CYCLES') == '1' and (not count or not (drive / 'N98TEST/DEMO3D.EXE').is_file()):
        raise SystemExit('Set NEO98_TEST_CYCLES and use a drive prepared with --checks for Direct3D boot tests')
    if count:
        if count < 2:
            raise SystemExit('NEO98_TEST_CYCLES must be at least 2')
        os.environ.pop('NEO98_UNCAPPED', None)  # The demo check waits for actual paced flips.
        sys.path.insert(0, str(Path('tools').resolve()))
        import shell_fixture
        import win98_c
        if (drive / 'REBOOT').exists() or (drive / 'REBOOT.EXE').exists():
            raise SystemExit('The test fixture needs C:\\REBOOT and C:\\REBOOT.EXE')
        shell_fixture.build('reboot_registry_fixture.c', drive / 'REBOOT.EXE', ('kernel32', 'user32', 'advapi32'))
        subprocess.run([test, '--disposable-copy', drive, '--cycles', str(count)], check=True, cwd=tmp)
        result = win98_c.path(r'C:\REBOOT\RESULT.TXT', drive)
        if not result or result.read_text().strip() != 'value=written before the restart':
            raise SystemExit('Registry entry lost across a guest restart')
        print('Win98 reboot and shutdown cycles passed, registry value retained')
PY
fi
