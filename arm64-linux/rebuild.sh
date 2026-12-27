#!/bin/bash
# Deepin 25 ARM64, system GCC 12, Python 3, CMake, git and make.
set -eo pipefail
cd "$(dirname "$0")/.."
test "$(uname -m)" = aarch64
mkdir -p build/local
(
 cd build/local
 while read -r pkg; do
    if ! compgen -G "${pkg}_*.deb" >/dev/null; then apt-get download "$pkg"; fi
    dpkg-deb -x "${pkg}"_*.deb .
 done < ../../arm64-linux/packages
 cd usr/bin
 for b in clang llvm-objcopy llvm-objdump llvm-cxxfilt llvm-ar llvm-dlltool lld-link ld.lld; do ln -sfn "$b-19" "$b"; done
 printf '#!/bin/sh\nexec clang++-19 --gcc-install-dir=/usr/lib/gcc/aarch64-linux-gnu/12 "$@"\n' >clang++
 chmod +x clang++
 cd ../share
 ln -sfn tesseract-ocr/5/tessdata tessdata
 cd qemu
 ln -sf ../seabios/*.bin .
)
source arm64-linux/env
python3 - <<'PY'
import unicorn_dependencies as d
for key in d.PINS:
    archive=d.ROOT/'build/local'/(key+'.tgz')
    if archive.is_file():
        d.PINS[key]['url']=archive.as_uri()
    d.ensure(key)
PY
python3 tools/build_unicorn_host.py
python3 tools/build_dosbox_pure.py --jobs 8
bash arm64-linux/build-devices.sh
python3 arm64-linux/fex.py prepare
bash arm64-linux/adapter.sh
python3 arm64-linux/make.py
ninja -f build/build.ninja -j12
bash arm64-linux/build-state.sh --install
./neo98-arm64 --help
