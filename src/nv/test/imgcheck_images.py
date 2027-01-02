# SPDX-FileCopyrightText: 2026 Andre Ziviani
# SPDX-License-Identifier: GPL-2.0-or-later
"""Made-up kernel and root filesystem images for the imgcheck and slot tests:
the layouts U-Boot and squashfs define, over filler bytes.

    imgcheck_images.py DIR     writes uImage, rootfs, uImage.bad, rootfs.cut
"""
import struct
import sys
import zlib
from pathlib import Path


def kernel(size=100000, name=b"Linux Kernel Image"):
    data = bytes(i % 251 for i in range(size))
    head = struct.pack(">7I4B32s", 0x27051956, 0, 0, size, 0, 0, zlib.crc32(data), 5, 5, 2, 3, name)
    return head[:4] + struct.pack(">I", zlib.crc32(head)) + head[8:] + data


def rootfs(used=300000):
    sb = bytearray(96)
    sb[0:4] = b"hsqs"
    struct.pack_into("<I", sb, 12, 1 << 17)
    struct.pack_into("<H", sb, 22, 17)
    struct.pack_into("<HH", sb, 28, 4, 0)
    struct.pack_into("<Q", sb, 40, used)
    return bytes(sb) + bytes(i % 241 for i in range(used - 96))


def main(out):
    out = Path(out)
    out.mkdir(parents=True, exist_ok=True)
    k, r = kernel(), rootfs()
    (out / "uImage").write_bytes(k)
    (out / "uImage.bad").write_bytes(k[:-1] + bytes([k[-1] ^ 1]))
    (out / "rootfs").write_bytes(r)
    (out / "rootfs.cut").write_bytes(r[:-1])


if __name__ == "__main__":
    main(sys.argv[1])
