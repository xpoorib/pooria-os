#!/usr/bin/env bash
# Boot POORIA OS in QEMU and check the serial console for expected
# output.  Usage:
#   tools/qemu_test.sh <image.bin|image.iso> [program]
#
# program: hello|fizzbuzz|features|echo|error (default: embedded into
# the image at build time; this script just runs it).  The embedded
# program is baked in by the Makefile, so rebuild to change it.
#
# The guest signals its result through QEMU's isa-debug-exit device:
# the kernel writes the raw guest code byte to port 0xF4 and QEMU
# exits with host status ((code << 1) | 1) & 0xff (hw/misc/debugexit.c
# does exit((val << 1) | 1)): code 0 (ok) -> rc 1, code 42 -> rc 85,
# kernel panic (0xEE) -> rc 221.  We additionally grep the serial log
# for markers and print PASS/FAIL.
#
# Guest stdin (for the echo program) comes from $POORIA_STDIN_FILE if
# set, else /dev/null.  Serial output is captured via a stdio chardev
# logfile, which records guest output only (input is not echoed by
# QEMU itself; the guest may echo it, as a real terminal would).
set -uo pipefail
cd "$(dirname "$0")/.." || exit 1

IMG="${1:?usage: qemu_test.sh <image.bin|image.iso> [program-name]}"
PROG="${2:-embedded}"
LOG="${TMPDIR:-/tmp}/pooria-os-serial.log"
TIMEOUT="${QEMU_TIMEOUT:-60}"

QEMU=""
for cand in qemu-system-i386 qemu-system-x86_64; do
  if command -v "$cand" >/dev/null 2>&1; then QEMU="$cand"; break; fi
done
if [ -z "$QEMU" ]; then
  echo "error: qemu-system-i386 not found" >&2
  exit 2
fi

rm -f "$LOG" "${LOG}.qemu" "${LOG}.int" "${LOG}.bios"
case "$IMG" in
  *.iso)
    DRIVE=(-drive file="$IMG",format=raw,if=ide,index=2,media=cdrom,readonly=on)
    BOOTDEV=(-boot order=cd)
    ;;
  *.bin)
    DRIVE=(-kernel "$IMG")
    BOOTDEV=()
    ;;
  *.img)
    DRIVE=(-drive file="$IMG",format=raw,if=floppy,index=0)
    BOOTDEV=(-boot order=a)
    ;;
  *)
    echo "error: unknown image type: $IMG" >&2
    exit 2
    ;;
esac

STDIN_FILE="${POORIA_STDIN_FILE:-/dev/null}"

# Deliver guest stdin only after the guest has had time to boot
# (SeaBIOS + GRUB both consume serial input): feed through a FIFO
# whose writer opens immediately (so QEMU can start), sleeps, then
# writes the file.  POORIA_STDIN_DELAY overrides the delay (seconds).
FEEDER_PID=""
STDIN_FIFO=""
if [ "$STDIN_FILE" != "/dev/null" ]; then
  STDIN_FIFO="${LOG}.stdin.fifo"
  rm -f "$STDIN_FIFO"
  mkfifo "$STDIN_FIFO" || true
  ( exec 3>"$STDIN_FIFO"; sleep "${POORIA_STDIN_DELAY:-3}"; cat "$STDIN_FILE" >&3; exec 3>&- ) &
  FEEDER_PID=$!
fi

set +e
timeout "$TIMEOUT" "$QEMU" \
  -machine pc,accel=tcg -cpu qemu32 -m 128 \
  "${DRIVE[@]}" "${BOOTDEV[@]}" \
  -display none -vga std \
  -chardev stdio,id=ser0,logfile="$LOG" \
  -serial chardev:ser0 -monitor none \
  -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
  -no-reboot -d int,cpu_reset -D "${LOG}.int" -debugcon "file:${LOG}.bios" \
  < "${STDIN_FIFO:-$STDIN_FILE}" > "${LOG}.qemu" 2>&1
QEMU_RC=$?
set -e

if [ -n "$FEEDER_PID" ]; then
  kill "$FEEDER_PID" 2>/dev/null || true
  wait "$FEEDER_PID" 2>/dev/null || true
fi
if [ -n "$STDIN_FIFO" ]; then rm -f "$STDIN_FIFO"; fi

echo "--- serial console ($LOG) ---"
cat "$LOG" 2>/dev/null || echo "(no serial output)"
echo "--- qemu stderr ---"
cat "${LOG}.qemu" 2>/dev/null || true
echo "-----------------------------"
echo "qemu exit code: $QEMU_RC (isa-debug-exit guest status)"

# Emit diagnostics as a workflow annotation immediately (step logs can
# be hard to retrieve later).  No command properties: maximally
# compatible with the runner's parser.  Everything is failure-proof.
if [ -n "${GITHUB_ACTIONS:-}" ]; then
  sanitize() { tr '\n\r' '  ' | tr -s ' ' | cut -c1-800; }
  exc_lines="$(grep -E 'EXCEPTION|PAGE FAULT|KERNEL PANIC' "$LOG" 2>/dev/null | head -n 2 | sanitize || true)"
  last_lines="$(tail -n 6 "$LOG" 2>/dev/null | sanitize || true)"
  int_tail="$(grep -E 'check_exception|v=' "${LOG}.int" 2>/dev/null | tail -n 3 | sanitize || true)"
  bios_tail="$(tail -n 6 "${LOG}.bios" 2>/dev/null | sanitize || true)"
  int_head="$(grep -E 'check_exception|v=' "${LOG}.int" 2>/dev/null | head -n 6 | sanitize || true)"
  irq_on="$(grep -c 'interrupts on' "$LOG" 2>/dev/null || true)"
  msg="qemu-test prog=$PROG rc=$QEMU_RC irq_on=$irq_on exc=[$exc_lines] serial-tail=[$last_lines] int-tail=[$int_tail] int-head=[$int_head] bios-tail=[$bios_tail]"
  if [ "$QEMU_RC" -eq 1 ] || [ "$QEMU_RC" -eq 85 ]; then
    echo "::notice::$msg"
  else
    echo "::error::$msg"
  fi
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    { echo "## qemu_test $PROG (rc=$QEMU_RC)"; echo; echo "$msg"; echo; } >> "$GITHUB_STEP_SUMMARY" || true
  fi
fi

check() {
  local desc="$1"; local needle="$2"
  if grep -Fq "$needle" "$LOG" 2>/dev/null; then
    echo "PASS: $desc"
    return 0
  else
    echo "FAIL: $desc (missing: $needle)"
    return 1
  fi
}

fail=0
case "$PROG" in
  hello)
    check "hello output" "Hello from POORIA OS!" || fail=1
    check "arithmetic" "6 * 7 = 42" || fail=1
    check "shutdown marker" "shutdown: powering off (debug-exit 0)" || fail=1
    [ "$QEMU_RC" -eq 1 ] || { echo "FAIL: qemu exit $QEMU_RC != 1 (debug-exit 0)"; fail=1; }
    ;;
  fizzbuzz)
    check "fizzbuzz 15" "FizzBuzz" || fail=1
    check "fizzbuzz 3" "Fizz" || fail=1
    check "shutdown marker" "shutdown: powering off (debug-exit 0)" || fail=1
    [ "$QEMU_RC" -eq 1 ] || { echo "FAIL: qemu exit $QEMU_RC != 1 (debug-exit 0)"; fail=1; }
    ;;
  features)
    check "features fib" "55" || fail=1
    check "features json" '{"n":42,"name":"pooria"}' || fail=1
    check "features binary" "aGVsbG8=" || fail=1
    check "features done" "features done" || fail=1
    check "shutdown marker" "shutdown: powering off (debug-exit 0)" || fail=1
    [ "$QEMU_RC" -eq 1 ] || { echo "FAIL: qemu exit $QEMU_RC != 1 (debug-exit 0)"; fail=1; }
    ;;
  echo)
    check "echo greeting" "Hello, Ada Lovelace!" || fail=1
    check "shutdown marker" "shutdown: powering off (debug-exit 0)" || fail=1
    [ "$QEMU_RC" -eq 1 ] || { echo "FAIL: qemu exit $QEMU_RC != 1 (debug-exit 0)"; fail=1; }
    ;;
  error)
    check "error reported" "program failed" || fail=1
    check "div zero message" "division by zero" || fail=1
    check "failure shutdown" "debug-exit 42" || fail=1
    [ "$QEMU_RC" -eq 85 ] || { echo "FAIL: qemu exit $QEMU_RC != 85 (debug-exit 42)"; fail=1; }
    ;;
  embedded)
    check "boot banner" "POORIA OS" || fail=1
    check "program end marker" "===POORIA-PROGRAM-END===" || fail=1
    if [ "$QEMU_RC" -eq 1 ]; then
      echo "PASS: clean guest exit"
    elif [ "$QEMU_RC" -eq 85 ]; then
      echo "NOTE: guest failed with code 42 (expected for the error program)"
    else
      echo "FAIL: unexpected qemu exit $QEMU_RC"
      fail=1
    fi
    ;;
  *)
    echo "error: unknown program $PROG" >&2
    exit 2
    ;;
esac

if [ "$fail" -eq 0 ]; then
  echo "RESULT: PASS ($PROG)"
else
  echo "RESULT: FAIL ($PROG)"
fi

exit "$fail"
