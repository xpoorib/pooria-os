#!/bin/bash
# Build a bootable BIOS ISO: stage the kernel + GRUB config, then let
# grub-mkrescue assemble core.img / El Torito image and the ISO itself
# (the battle-tested path; hand-rolling El Torito proved fragile).
set -euo pipefail
cd "$(dirname "$0")/.."

BIN="${BIN:-build/pooria-os.bin}"
ISO="${ISO:-build/pooria-os.iso}"
STAGE="${STAGE:-build/iso-stage}"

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

for t in grub-mkrescue grub-mkimage xorriso mformat mcopy; do
  command -v "$t" >/dev/null 2>&1 || echo "::error::make_iso: required tool '$t' not found in PATH"
done
if ! grub-mkrescue -o "$ISO" "$STAGE" > build/mkrescue.log 2>&1; then
  sed 's/^/::error::mkrescue: /' build/mkrescue.log
  exit 1
fi
cat build/mkrescue.log

echo "ISO image: $ISO"
if ! python3 tools/check_iso.py "$ISO" /usr/lib/grub/i386-pc/boot.img > build/iso_check.txt 2>&1; then
  sed 's/^/::error::ISOCHECK: /' build/iso_check.txt
fi
cat build/iso_check.txt
