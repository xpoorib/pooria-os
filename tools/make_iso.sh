#!/usr/bin/env bash
# Build a bootable CD image (ISO 9660 + El Torito) containing the
# POORIA OS multiboot payload, using xorrisofs and a GRUB BIOS core
# image.  This follows the standard GRUB manual recipe for CD booting:
#   grub-mkimage -> core.img; xorrisofs -b core.img --grub2-mbr boot.img
#
# Requirements: xorrisofs (xorriso package), grub-mkimage and the
# i386-pc modules (grub-common / grub2-tools + grub-pc-bin on Debian).
# Usage: tools/make_iso.sh <pooria-os.bin> <output.iso>
set -euo pipefail
cd "$(dirname "$0")/.." || exit 1

BIN="${1:?usage: make_iso.sh <pooria-os.bin> <output.iso>}"
ISO="${2:?usage: make_iso.sh <pooria-os.bin> <output.iso>}"
mkdir -p "$(dirname "$ISO")"

GRUB_MKIMAGE=""
for cand in grub-mkimage grub2-mkimage; do
  if command -v "$cand" >/dev/null 2>&1; then GRUB_MKIMAGE="$cand"; break; fi
done
if [ -z "$GRUB_MKIMAGE" ]; then
  echo "error: grub-mkimage not found (install grub-common or grub2-tools)" >&2
  exit 1
fi
if ! command -v xorrisofs >/dev/null 2>&1; then
  echo "error: xorrisofs not found (install xorriso)" >&2
  exit 1
fi

# Locate the i386-pc GRUB directory (contains boot.img + modules).
GRUB_PC=""
for d in /usr/lib/grub/i386-pc /usr/lib/grub2/i386-pc /usr/share/grub/i386-pc; do
  if [ -f "$d/boot.img" ]; then GRUB_PC="$d"; break; fi
done
if [ -z "$GRUB_PC" ]; then
  echo "error: GRUB i386-pc boot.img not found (install grub-pc-bin)" >&2
  exit 1
fi

STAGE="$(mktemp -d)"
trap 'rm -rf "$STAGE"' EXIT
mkdir -p "$STAGE/boot/grub"
cp "$BIN" "$STAGE/boot/pooria-os.bin"
cat > "$STAGE/boot/grub/grub.cfg" <<'EOF'
serial --unit=0 --speed=38400
terminal_input serial
terminal_output serial
set timeout=0
set default=0
menuentry "POORIA OS" {
  multiboot /boot/pooria-os.bin
}
EOF

# BIOS core image with exactly the modules needed to boot from CD and
# load a multiboot payload out of the ISO filesystem.  GRUB manual
# recipe: concatenate boot.img + core.img into the El Torito image.
"$GRUB_MKIMAGE" -O i386-pc -o "$STAGE/boot/grub/core.img" -p /boot/grub \
  biosdisk part_msdos iso9660 multiboot normal configfile linux serial

cat "$GRUB_PC/boot.img" "$STAGE/boot/grub/core.img" > "$STAGE/boot/grub/eltorito.img"

xorrisofs -o "$ISO" -J -R -V POORIA_OS \
  -b boot/grub/eltorito.img -no-emul-boot -boot-load-size 4 -boot-info-table \
  --grub2-mbr "$GRUB_PC/boot.img" \
  "$STAGE"

echo "ISO image: $ISO"
python3 tools/check_iso.py "$ISO" "$GRUB_PC/boot.img" || \
  echo "::error::ISO structural check failed (see above)"
