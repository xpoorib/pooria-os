#!/usr/bin/env python3
"""Structural sanity check for the POORIA OS bootable ISO.

Parses the ISO9660 primary volume descriptor and the El Torito boot
catalog and verifies: MBR signature, catalog validation entry, and
that the default boot entry points at a non-empty boot image.
Usage: check_iso.py <image.iso> [boot.img]
Exit 0 iff the structure looks bootable.  Diagnostics go to stdout
(in CI these are picked up as annotations by make_iso.sh).
"""
import struct
import sys


def both_endian32(b):
    return struct.unpack_from("<I", b, 0)[0]


def main():
    if len(sys.argv) < 2:
        print("usage: check_iso.py <image.iso> [boot.img]", file=sys.stderr)
        return 2
    path = sys.argv[1]
    with open(path, "rb") as f:
        data = f.read()
    sec = 2048
    print(f"iso size: {len(data)} bytes ({len(data) // sec} sectors)")
    ok = True

    # MBR signature (sector 0, bytes 510-511)
    if len(data) < 512 or data[510:512] != b"\x55\xaa":
        print("FAIL: MBR signature 0x55AA missing at offset 510")
        ok = False
    else:
        print("MBR signature: OK")

    # Primary volume descriptor at sector 16
    pvd = data[16 * sec:17 * sec]
    if len(pvd) < 88 or pvd[0] != 1 or pvd[1:6] != b"CD001":
        print("FAIL: no ISO9660 primary volume descriptor at sector 16")
        return 1
    vol_id = pvd[40:72].decode("ascii", "replace").strip()
    print(f"PVD volume id: {vol_id!r}")

    # Boot record volume descriptor at sector 17 (El Torito)
    br = data[17 * sec:18 * sec]
    if len(br) < 80 or br[0] != 0 or br[1:6] != b"CD001" \
            or br[7:30] != b"EL TORITO SPECIFICATION":
        print("FAIL: no El Torito boot record at sector 17")
        return 1
    cat_lba = both_endian32(br[71:75])
    print(f"El Torito catalog LBA: {cat_lba}")
    cat = data[cat_lba * sec:(cat_lba + 1) * sec]
    if len(cat) < 64:
        print("FAIL: catalog sector truncated")
        return 1
    # validation entry: header id 1, platform, checksum sums to 0
    words = struct.unpack_from("<16H", cat, 0)
    if cat[0] != 1 or (sum(words) & 0xFFFF) != 0:
        print(f"FAIL: catalog validation entry bad (header={cat[0]}, sum={sum(words) & 0xFFFF:#x})")
        ok = False
    else:
        print(f"catalog validation entry: OK (platform=0x{cat[1]:02x})")
    # default boot entry at offset 32
    e = cat[32:64]
    boot_ind, media = e[0], e[1]
    seg_count = struct.unpack_from("<H", e, 6)[0]
    load_lba = struct.unpack_from("<I", e, 8)[0]
    print(f"default boot entry: indicator=0x{boot_ind:02x} media={media} "
          f"virtual_sectors={seg_count} load_lba={load_lba}")
    if boot_ind != 0x88:
        print("FAIL: default boot entry is not bootable (indicator != 0x88)")
        ok = False
    if media != 0:
        print("FAIL: boot media is not no-emulation (media != 0)")
        ok = False
    img_off = load_lba * sec
    img = data[img_off:img_off + 16]
    if len(img) < 16 or img == b"\x00" * 16:
        print("FAIL: boot image at load LBA is empty")
        ok = False
    else:
        print(f"boot image first bytes: {img.hex()}")
    if len(sys.argv) > 2:
        with open(sys.argv[2], "rb") as f:
            bootimg = f.read(512)
        if img[:2] == bootimg[:2] and img[:2] != b"\x00\x00":
            print("boot image starts like GRUB boot.img: OK")
        else:
            print(f"note: boot image prefix {img[:4].hex()} != boot.img prefix {bootimg[:4].hex()}")
    print("ISO CHECK:", "OK" if ok else "FAILED")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
