#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-only
"""The identity of a recovery image, as fki_fox.h compares it at boot.

usage: fox.py RECOVERY.img
"""
from hashlib import sha256
from pathlib import Path
import re
import struct
import sys


def ramdisk(image):
    """Header version 3 or 4: one 4096 byte page, then the kernel, if any."""
    b = Path(image).read_bytes()
    if len(b) < 4096 or b[:8] != b'ANDROID!' or struct.unpack_from('<I', b, 40)[0] not in (3, 4):
        raise ValueError('not a version 3 or 4 boot image')
    kernel, size = struct.unpack_from('<2I', b, 8)
    at = 4096+(kernel+4095 & ~4095)
    if not 1 << 20 <= size <= len(b)-at:
        raise ValueError('unexpected ramdisk size')
    return b[at:at+size]


def constants(image):
    d = ramdisk(image)
    h = sha256(d).digest()
    rows = ',\n'.join('\t\t'+','.join(f'0x{x:02x}' for x in h[i:i+8]) for i in range(0, 32, 8))
    return dict(size=len(d), digest=h.hex(), rows=rows, prefix=', '.join(hex(x) if x > 9 else str(x) for x in d[:8]))


def apply(code, image):
    """fki_fox.h for this image, in place of the one the template was made for."""
    c = constants(image)
    for pattern, new in ((r'(#define FOX_RD_BYTES )\d+(UL)', str(c['size'])),
                         (r'(digest\[SHA256_DIGEST_SIZE\] = \{\n)[^}]*(\n\t\};)', c['rows']),
                         (r'(prefix\[\] = \{ )[^}]*( \};)', c['prefix'])):
        code, n = re.subn(pattern, lambda m: m[1]+new+m[2], code)
        if n != 1:
            raise ValueError('fki_fox.h has changed')
    return code


if __name__ == '__main__':
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    c = constants(sys.argv[1])
    print('size', c['size'], 'sha256', c['digest'], 'starts', c['prefix'])
