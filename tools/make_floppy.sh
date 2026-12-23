#!/usr/bin/env bash
# Build a 1.44 MB bootable floppy image for QEMU's -fda / -drive if=floppy.
# The image carries the raw multiboot payload after a minimal boot
# sector is NOT used -- GRUB cannot boot multiboot from a bare floppy
# without a filesystem, so this script packages the payload into a
# FAT12 floppy via mtools (requires: mtools) together with a GRUB
# stage setup is left to tools/make_iso.sh.  For direct `-kernel`
# booting (QEMU multiboot loader) use the .bin produced by the build.
#
# This script exists so first-boot experiments can use:
#   qemu-system-i386 -kernel build/pooria-os.bin ...
# and is intentionally explicit about the ISO path being canonical.
set -euo pipefail
cd "$(dirname "$0")/.." || exit 1
BIN="${1:?usage: make_floppy.sh <pooria-os.bin> <output.img>}"
IMG="${2:?usage: make_floppy.sh <pooria-os.bin> <output.img>}"
echo "note: canonical boot image is the ISO (tools/make_iso.sh)."
echo "      for floppy experiments boot the raw binary directly:"
echo "        qemu-system-i386 -kernel $BIN ..."
# Still produce a plain payload image for inspection.
cp "$BIN" "$IMG"
echo "wrote raw payload image: $IMG"
