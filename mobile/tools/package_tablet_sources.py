#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Create the offline third-party source archive for the tablet releases."""

from __future__ import annotations

import argparse
import gzip
import hashlib
import io
import json
import os
from pathlib import Path
import re
import stat
import tarfile
import tempfile

ROOT = Path(__file__).resolve().parents[2]
NDK_VERSION = '28.2.13676358'
GLSLANG = Path('sources/third_party/shaderc/third_party/glslang')
GLSLANG_LICENSE = Path('LICENSES/glslang-LICENSE.txt')
# SHA-256 of the sorted "<file SHA-256>  <relative filename>\n" manifest
# for the glslang source tree shipped with the release build's NDK r28c.
GLSLANG_TREE_SHA256 = 'bd5b745d8f70c2187f099ca65fe9a0d424095a9df58691fec1989a8677b93e68'
GLSLANG_LICENSE_SHA256 = '17e70c676e1521ff3e4686f04a2053d93a7e28a33be8de7ec37ab0ff72feb677'

# ios/dependencies.py INPUTS. Keep these fixed to the tablet build's source pins.
IOS_INPUTS = {
    'tci.c': ('QEMU v5.0.1 TCI', 'https://raw.githubusercontent.com/qemu/qemu/v5.0.1/tcg/tci.c',
              '35796a4f3ee883fdfb7ea25ced049544bf87fa1c42c6c4f99f2cf179d0a1bb39'),
    'tcg-target.h': ('QEMU v5.0.1 TCI', 'https://raw.githubusercontent.com/qemu/qemu/v5.0.1/tcg/tci/tcg-target.h',
                     '9440020dbbef4b25dbfc8e6aef4fd1e6b6fbe301994af432bafe7da579fb5638'),
    'tcg-target.inc.c': ('QEMU v5.0.1 TCI', 'https://raw.githubusercontent.com/qemu/qemu/v5.0.1/tcg/tci/tcg-target.inc.c',
                         '4c63d656f87b8a15f2b7828b24530c0b5f31f9d6fde932e4a6364a4a666296eb'),
    'freetype-2.14.1.tar.gz': ('FreeType 2.14.1', 'https://codeload.github.com/freetype/freetype/tar.gz/refs/tags/VER-2-14-1',
                             '44bd69d1f0750603410cfd4f26f1c5523c5a3a087a2dfa8639b757dc7c6677be'),
    'zlib-1.3.1.tar.gz': ('zlib 1.3.1', 'https://codeload.github.com/madler/zlib/tar.gz/refs/tags/v1.3.1',
                         '17e88863f3600672ab49182f217281b6fc4d3c762bde361935e436a95214d05c'),
}

README = """Neo98 tablet releases: pinned third-party corresponding sources

This archive contains the unmodified pinned upstream downloads used in the
tablet release builds, and the Android NDK r28c glslang source files used
by the Android static runtime shader compiler, together with its license.

Every item in build/ has its repository-relative cache filename. Extract
those files into the corresponding build/ directories in the separate
Neo98 release source checkout to make the original downloads available to
its build scripts. The release's source archive contains the build recipes,
configuration and patches applied to these dependencies. The glslang files
are under ndk/28.2.13676358/ at their paths within the NDK installation.
The Android build uses the SDK's NDK r28c toolchain.

SOURCES.json lists the dependency versions, originating pins and cache paths.
SHA256SUMS lists the SHA-256 checksum of each source or license file
and SOURCES.json. The checksum file can be verified with sha256sum -c
SHA256SUMS from the root of the extracted archive.

The archive was assembled offline from the pinned local inputs.
"""


def sha(data):
    return hashlib.sha256(data).hexdigest()


def default_ndk():
    sdk = Path(os.environ.get('ANDROID_HOME') or os.environ.get('ANDROID_SDK_ROOT')
               or Path.home() / 'Library/Android/sdk')
    return sdk / 'ndk' / NDK_VERSION


def read_regular(root, relative):
    """Read an explicitly selected file without following links under root."""
    current = root
    for part in relative.parts[:-1]:
        current /= part
        if not stat.S_ISDIR(current.lstat().st_mode):
            raise ValueError(f'Unexpected source directory: {relative}')
    path = root / relative
    fd = os.open(path, os.O_RDONLY | os.O_NONBLOCK | os.O_NOFOLLOW)
    with os.fdopen(fd, 'rb') as source:
        if not stat.S_ISREG(os.fstat(source.fileno()).st_mode):
            raise ValueError(f'Expected a regular file: {relative}')
        return source.read()


def read_pin_json(relative):
    return json.loads(read_regular(ROOT, Path(relative)))


def downloads():
    """List only the 13 pinned downloads in the release build's local caches."""
    pins = read_pin_json('unicorn/dependencies.json')
    for name in ('unicorn', 'dosbox-pure'):
        pin = pins[name]
        digest = pin['sha256']
        if not re.fullmatch(r'[0-9a-f]{64}', digest):
            raise ValueError(f'Invalid SHA-256 pin: {name}')
        yield Path('build/release-downloads') / f'{digest}.tar.gz', pin

    for name, (version, url, digest) in IOS_INPUTS.items():
        yield Path('build/ios/downloads') / name, {
            'version': version, 'url': url, 'sha256': digest,
        }

    pins = read_pin_json('fex/dependencies.json')
    for name in ('fex', 'fmt', 'range-v3', 'unordered_dense', 'vixl', 'xxhash'):
        pin = pins[name]
        revision = pin['revision']
        if not re.fullmatch(r'[0-9a-f]{40}', revision):
            raise ValueError(f'Invalid FEX dependency revision: {name}')
        yield Path('build/fex-host/downloads') / f'{name}-{revision}.tar.gz', pin


def glslang_files(ndk):
    properties = read_regular(ndk, Path('source.properties')).decode()
    if not re.search(r'^Pkg.Revision\s*=\s*28\.2\.13676358\s*$', properties, re.M):
        raise ValueError(f'Expected Android NDK {NDK_VERSION}')

    tree = ndk
    for part in GLSLANG.parts:
        tree /= part
        if not stat.S_ISDIR(tree.lstat().st_mode):
            raise ValueError('Expected a regular glslang source directory')
    entries = {}
    checksums = []
    source_suffixes = {'.cpp', '.h', '.hpp', '.m4', '.md', '.mk', '.py', '.tmpl', '.y'}
    for path in sorted(tree.rglob('*')):
        relative = path.relative_to(tree)
        mode = path.lstat().st_mode
        if stat.S_ISDIR(mode):
            continue
        if (not stat.S_ISREG(mode) or path.suffix not in source_suffixes
                or any(part.startswith('.') for part in relative.parts)):
            raise ValueError(f'Unexpected item in glslang source tree: {relative}')
        data = read_regular(tree, relative)
        data.decode('utf-8')
        if b'\0' in data:
            raise ValueError(f'Binary file in glslang source tree: {relative}')
        checksums.append(f'{sha(data)}  {relative.as_posix()}\n')
        entries[(Path('ndk') / NDK_VERSION / GLSLANG / relative).as_posix()] = data
    if sha(''.join(checksums).encode()) != GLSLANG_TREE_SHA256:
        raise ValueError('glslang source tree does not match the release NDK pin')
    license_data = read_regular(ROOT, GLSLANG_LICENSE)
    if sha(license_data) != GLSLANG_LICENSE_SHA256:
        raise ValueError('glslang license checksum mismatch')
    entries[GLSLANG_LICENSE.as_posix()] = license_data
    return entries


def collect(ndk):
    entries, sources = {}, []
    for relative, pin in downloads():
        data = read_regular(ROOT, relative)
        if sha(data) != pin['sha256']:
            raise ValueError(f'Cached source checksum mismatch: {relative}')
        name = relative.as_posix()
        entries[name] = data
        # Copy only public pin fields into the release manifest.
        metadata = {key: pin[key] for key in ('version', 'revision', 'url', 'sha256', 'license', 'path')
                    if key in pin}
        sources.append({'archive_path': name, 'cache_path': name, **metadata})
    entries.update(glslang_files(ndk))
    sources.append({
        'version': 'glslang 11.11.0 (Android NDK r28c)',
        'ndk_version': NDK_VERSION,
        'archive_path': (Path('ndk') / NDK_VERSION / GLSLANG).as_posix(),
        'ndk_source_path': GLSLANG.as_posix(),
        'tree_sha256': GLSLANG_TREE_SHA256,
        'license_path': GLSLANG_LICENSE.as_posix(),
        'license_sha256': GLSLANG_LICENSE_SHA256,
    })
    entries['SOURCES.json'] = (json.dumps(sources, indent=2, sort_keys=True) + '\n').encode()
    entries['README.txt'] = README.encode()
    entries['SHA256SUMS'] = ''.join(f'{sha(data)}  {name}\n'
                                   for name, data in sorted(entries.items())).encode()
    return entries


def write_archive(output, entries):
    if not output.name.endswith('.tar.gz'):
        raise ValueError('--out must end with .tar.gz')
    if os.path.lexists(output):
        raise FileExistsError('--out already exists')
    # Publish only a complete archive, with no replacement of a concurrent output.
    with tempfile.NamedTemporaryFile(dir=output.parent, prefix='.tablet-sources-', delete=False) as tmp:
        temporary = Path(tmp.name)
    try:
        with temporary.open('wb') as raw:
            with gzip.GzipFile(filename='', fileobj=raw, mode='wb', mtime=0) as compressed:
                with tarfile.open(fileobj=compressed, format=tarfile.PAX_FORMAT, mode='w') as archive:
                    for name, data in sorted(entries.items()):
                        member = tarfile.TarInfo(name)
                        member.size = len(data)
                        member.mode = 0o644
                        archive.addfile(member, io.BytesIO(data))
        os.link(temporary, output)
    finally:
        temporary.unlink()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--out', type=Path, required=True)
    parser.add_argument('--ndk', type=Path, default=default_ndk())
    args = parser.parse_args()
    try:
        write_archive(args.out, collect(args.ndk.resolve()))
    except (OSError, ValueError, KeyError) as error:
        parser.exit(1, f'Source archive failed: {error}\n')
    print(f'Created {args.out}')


if __name__ == '__main__':
    main()
