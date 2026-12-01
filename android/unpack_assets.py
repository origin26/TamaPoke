#!/usr/bin/env python3
"""Unpacks the committed web/*.pak bundles into the APK's assets.

    python3 android/unpack_assets.py OUT_DIR

writes OUT_DIR/mons/*.bin (every web/sprites-*.pak) and OUT_DIR/cries/*.adp
(web/cries.pak), the same files a board's microSD card holds. The APK stores
them compressed (~285 MB of sprites packs to a few tens of MB: they are
palettised, mostly transparent pixels), and the game reads them in place.

TPAK format (little-endian), from tools/pack_bundle.py:
    char[4] "TPAK"; uint16 count; count x {uint8 nameLen; name; uint32 size}; data...
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
WEB = os.path.join(HERE, '..', 'web')
ALLOWED = {'mons', 'cries'}


def unpack(path, out):
    blob = open(path, 'rb').read()
    if blob[:4] != b'TPAK':
        raise SystemExit(f'{path}: not a TPAK bundle')
    count = struct.unpack('<H', blob[4:6])[0]
    at = 6
    index = []
    for _ in range(count):
        n = blob[at]
        name = blob[at + 1:at + 1 + n].decode()
        at += 1 + n
        size = struct.unpack('<I', blob[at:at + 4])[0]
        at += 4
        index.append((name, size))
    written = 0
    for name, size in index:
        data = blob[at:at + size]
        at += size
        folder, _, base = name.partition('/')
        # a bundle is a file like any other: nothing may escape its folder
        if folder not in ALLOWED or not base or '/' in base or base.startswith('.'):
            raise SystemExit(f'{path}: refusing entry {name!r}')
        if len(data) != size:
            raise SystemExit(f'{path}: truncated at {name}')
        target = os.path.join(out, folder, base)
        if os.path.exists(target) and os.path.getsize(target) == size:
            continue
        with open(target, 'wb') as f:
            f.write(data)
        written += 1
    return written


def main():
    if len(sys.argv) != 2:
        raise SystemExit(__doc__)
    out = sys.argv[1]
    for folder in ALLOWED:
        os.makedirs(os.path.join(out, folder), exist_ok=True)
    packs = sorted(f for f in os.listdir(WEB)
                   if (f.startswith('sprites-') or f == 'cries.pak') and f.endswith('.pak'))
    if not packs:
        raise SystemExit('no web/*.pak found')
    for pack in packs:
        print(f'{pack}: {unpack(os.path.join(WEB, pack), out)} files written')


if __name__ == '__main__':
    main()
