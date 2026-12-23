#!/usr/bin/env python3
"""Convert the freestanding kernel ELF into a Multiboot 1 boot image.

GRUB's `multiboot` loader requires the kernel image to be an ELF with
program headers (or a raw binary with a_multiboot header at a fixed
offset).  The ELF produced by GNU ld from kernel/boot/linker.ld has a
single PT_LOAD segment covering the whole image at 0x00100000 with
p_offset == p_paddr - 0x00100000 -- the ELF header itself sits at the
start of the file.  To make bootstrap more robust (independent of
linker quirks), this tool extracts the loadable segment bytes into a
raw image starting at the link address, and prefixes it with a
Multiboot header whose a_flags request address fields, pointing the
loader at the ELF entry point stored in the ELF header.

Usage: elf_to_multiboot.py <kernel.elf> <pooria-os.bin>
"""
import struct
import sys

MB_MAGIC = 0x1BADB002
MB_FLAG_ADDR = 0x00010000  # a_flags bit 16: address fields present
LOAD_BASE = 0x00100000

def main():
    if len(sys.argv) != 3:
        print("usage: elf_to_multiboot.py <kernel.elf> <output.bin>", file=sys.stderr)
        return 2
    elf_path, out_path = sys.argv[1], sys.argv[2]
    with open(elf_path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1 or data[5] != 1:
        print("error: not a 32-bit little-endian ELF", file=sys.stderr)
        return 1
    (e_entry,) = struct.unpack_from("<I", data, 24)
    (e_phoff,) = struct.unpack_from("<I", data, 28)
    (e_phentsize, e_phnum) = struct.unpack_from("<HH", data, 42)
    segs = []
    for i in range(e_phnum):
        off = e_phoff + i * e_phentsize
        p_type, p_offset, p_vaddr, p_paddr, p_filesz, p_memsz = \
            struct.unpack_from("<IIIIII", data, off)
        if p_type == 1 and p_filesz > 0:  # PT_LOAD with file content
            segs.append((p_offset, p_vaddr, p_paddr, p_filesz, p_memsz))
    if not segs:
        print("error: no PT_LOAD segments with content", file=sys.stderr)
        return 1
    lo = min(s[2] for s in segs)
    hi = max(s[2] + s[4] for s in segs)
    if lo != LOAD_BASE:
        print(f"error: lowest PT_LOAD paddr 0x{lo:x} != 0x{LOAD_BASE:x}", file=sys.stderr)
        return 1
    image = bytearray(hi - lo)
    for p_offset, _vaddr, p_paddr, p_filesz, _memsz in segs:
        dst = p_paddr - lo
        image[dst:dst + p_filesz] = data[p_offset:p_offset + p_filesz]
    # Find and validate the Multiboot header (boot.S places it first,
    # at file offset 0, with PF_ADDR fields).  Loaders scan the first
    # 8 KiB, so validate there rather than assuming offset 0 forever.
    found = -1
    limit = min(len(image) - 12, 8192)
    for off in range(0, limit, 4):
        magic, flags, csum = struct.unpack_from("<III", image, off)
        if magic == MB_MAGIC and (magic + flags + csum) & 0xFFFFFFFF == 0:
            found = off
            break
    if found < 0:
        print("error: no valid Multiboot header in first 8 KiB "
              "(boot.S/linker.ld must place .multiboot first)", file=sys.stderr)
        return 1
    if flags & MB_FLAG_ADDR:
        header_addr, load_addr, _le, _be, entry = struct.unpack_from("<IIIII", image, found + 12)
        if header_addr != lo + found or load_addr != lo:
            print(f"error: header_addr=0x{header_addr:x} load_addr=0x{load_addr:x} "
                  f"inconsistent with image base 0x{lo:x} offset {found}", file=sys.stderr)
            return 1
        if entry != e_entry:
            print(f"error: entry_addr 0x{entry:x} != ELF entry 0x{e_entry:x}", file=sys.stderr)
            return 1
    print(f"multiboot header at file offset {found}, flags 0x{flags:08x}")
    with open(out_path, "wb") as f:
        f.write(image)
    print(f"wrote {out_path}: {len(image)} bytes, entry 0x{e_entry:08x} (multiboot header from boot.S)")
    return 0

if __name__ == "__main__":
    sys.exit(main())
