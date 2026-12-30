#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Package an unsigned device build for the recipient to sign locally."""
import argparse
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import zipfile

from check_tablet_release import check_ipa


def package(original: Path, output: Path):
    if original.name != 'Neo98.app' or original.is_symlink() or not original.is_dir():
        raise ValueError('Use the Release-iphoneos/Neo98.app directory')
    if any(p.is_symlink() or p.suffix == '.mobileprovision' for p in original.rglob('*')):
        raise ValueError('Expected a clean unsigned iOS app without provisioning profiles')
    meta = plistlib.loads((original / 'Info.plist').read_bytes())
    if meta.get('CFBundleIdentifier') != 'org.neo98.Neo98Mobile':
        raise ValueError('Unexpected bundle identifier')
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix='neo98-ipa-', dir=output.parent) as name:
        staging = Path(name)
        bundle = staging / 'Payload/Neo98.app'
        shutil.copytree(original, bundle)
        for code in [bundle, *sorted((bundle / 'Frameworks').glob('*.framework'))]:
            info = plistlib.loads((code / 'Info.plist').read_bytes())
            binary = code / info['CFBundleExecutable']
            if binary.parent != code or not binary.is_file():
                raise ValueError('Unexpected iOS executable path')
            subprocess.run(['lipo', '-verify_arch', 'arm64', binary], check=True)
            # Flutter's embed step ad-hoc signs the two frameworks even when
            # Xcode's CODE_SIGNING_ALLOWED=NO. Work only on our staging copy.
            signing = subprocess.run(['codesign', '-dvv', binary], capture_output=True)
            if signing.returncode == 0:
                if b'Signature=adhoc' not in signing.stderr:
                    raise ValueError('Use CODE_SIGNING_ALLOWED=NO to build a public IPA')
                subprocess.run(['codesign', '--remove-signature', binary], check=True)
            if (code / '_CodeSignature').is_dir():
                shutil.rmtree(code / '_CodeSignature')
            if code == bundle:
                # A non-archive Xcode build retains OSO object paths in the
                # debug map. Remove those records from the distribution copy.
                subprocess.run(['xcrun', 'strip', '-S', binary], check=True)
            if 'LC_CODE_SIGNATURE' in subprocess.check_output(['otool', '-l', binary], text=True):
                raise ValueError('An iOS signature is still present')
        candidate = staging / 'unsigned.ipa'
        with zipfile.ZipFile(candidate, 'x', zipfile.ZIP_DEFLATED, compresslevel=7) as archive:
            for path in sorted(bundle.rglob('*')):
                if not path.is_file():
                    continue
                # Use regular, non-personal ZIP attributes. Never include Xcode
                # intermediate products, local directory entries or resource forks.
                entry = zipfile.ZipInfo(path.relative_to(staging).as_posix())
                entry.create_system = 3
                entry.external_attr = (0o100755 if path.stat().st_mode & 0o111 else 0o100644) << 16
                archive.writestr(entry, path.read_bytes(), zipfile.ZIP_DEFLATED, compresslevel=7)
        count = check_ipa(candidate)
        if output.exists():
            raise FileExistsError(output)
        candidate.rename(output)
        print(f'{output.name} contains {count} validated files, build {meta["CFBundleVersion"]}')


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('app', type=Path)
    parser.add_argument('--out', type=Path, required=True)
    args = parser.parse_args()
    package(args.app, args.out)
