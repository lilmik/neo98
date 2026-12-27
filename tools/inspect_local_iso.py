"""Read the installation metadata without running the installer or asking for a key."""
import argparse
import hashlib
from pathlib import Path
import win98_iso

def inspect(path):
    files = win98_iso.setup_files(path)
    raw = win98_iso._content_files(path, files, ['SETUPPP.INF'])['SETUPPP.INF']
    # Only the ASCII setup identifiers are needed. Localized strings may use GBK.
    ascii_info = bytes(b if b < 128 else 63 for b in raw)
    version, lang, sku = win98_iso._metadata(ascii_info)
    print('OS_VERSION', version, 'LANG', lang, 'ProductType', sku)
    with path.open('rb') as image:
        sha = hashlib.sha256()
        for chunk in iter(lambda: image.read(1 << 20), b''):
            sha.update(chunk)
    print('ISO SHA256', sha.hexdigest())
    print('SETUPPP.INF SHA256', hashlib.sha256(raw).hexdigest())
    print('只读取了安装信息，未验证系统兼容性。')

if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('iso', nargs='?', type=Path)
    path = parser.parse_args().iso
    if path is None:
        candidates = [p for p in (Path.home() / 'Neo98-Media').glob('*') if p.suffix.lower() == '.iso']
        if len(candidates) != 1:
            parser.error('请指定 ISO 路径或在 ~/Neo98-Media 中放入一个 ISO 文件')
        path = candidates[0]
    try:
        inspect(path)
    except (OSError, RuntimeError, ValueError) as exc:
        parser.error(str(exc))
