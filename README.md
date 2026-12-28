# pooria-os

**POORIA OS** is an experimental operating-system development toolkit for
the [POORIA](https://github.com/xpoorib/pooria-language) programming
language: a small freestanding i386 kernel (no host OS underneath) that
boots in QEMU and runs real POORIA programs.

It embeds the unmodified POORIA bytecode VM core on top of a custom
freestanding libc (`libk`) and kernel-backed natives. Programs are
compiled to portable `.pbc` bytecode with the stock host `por`
compiler, baked into the kernel image at build time, verified by the
VM's own bytecode verifier at boot, and executed as a kernel task.

```
make            # build build/pooria-os.bin (hello program embedded)
make iso        # build build/pooria-os.iso (GRUB, bootable CD)
make test       # boot in QEMU, check serial output + exit status
make test-all   # hosted goldens + all five demo programs in QEMU
make unicorn-test  # boot without QEMU (Unicorn CPU emulator)
```

Example serial console (QEMU or Unicorn):

```
POORIA OS 0.1.0 -- experimental (boot via Multiboot)
[000000 ms][INFO] boot: multiboot magic=0x2badb002 ...
[000000 ms][INFO] pmm: tracked 128 MiB, free 126 MiB
[000000 ms][INFO] vmm: paging on, identity-mapped 128 MiB
[000000 ms][INFO] heap: 32 MiB at ...
===POORIA-PROGRAM-BEGIN===
Hello from POORIA OS!
This POORIA program ran on a freestanding kernel (no host OS).
6 * 7 = 42
===POORIA-PROGRAM-END===
POORIA OS: embedded POORIA program completed successfully
```

## Demo programs (`programs/`)

| Program | Shows |
|---|---|
| `hello.pooria` | prelude, string concat (default `make` target) |
| `fizzbuzz.pooria` | loops/conditionals 1..20 |
| `features.pooria` | records, closures, recursion, Math/Strings/Collections/Conversion/JSON, text+binary files, env, locks — output byte-identical to hosted `por` |
| `echo.pooria` | interactive console input (serial/keyboard) |
| `error.pooria` | negative test: uncaught `division by zero` → VM reports it, kernel exits 42 |

Build any of them with `make PROG=features`, etc.

## Architecture

- **`vendor/pooria-language/src/`** — vendored, byte-for-byte unmodified
  VM core (17 files) from pooria-language @ `b52ee81`. Verify with
  `make verify-vendor`. The language repository is *not* modified.
- **`kernel/libk/`** — freestanding libc subset: memory/string/ctype,
  printf with exact float→decimal, stdio over the console (+ in-memory
  `tmpfile`), stdlib over the kernel heap, x87 libm, software 64-bit
  helpers, and an exactly-rounded `strtod`.
- **`kernel/core/`** — boot (Multiboot + own GDT/TSS), IDT/PIC/PIT/PS-2/
  serial, PMM bitmap, paging, heap, cooperative scheduler, `int 0x80`
  syscalls, ramfs (volatile in-RAM filesystem), logging/panic.
- **`kernel/runtime/`** — kernel natives: the freestanding counterpart
  of the hosted `natives.c` table (prelude, math, strings, collections,
  JSON, files, Binary, base64, time, env, locks). Network natives are
  deliberately absent until there is a network stack.
- **`tools/`** — host-compiler fetch/build, `.pbc` embedding, ELF→raw
  Multiboot conversion, ISO creation, QEMU test runner, Unicorn
  harness, hosted golden tests.

See [`docs/FREESTANDING_AUDIT.md`](docs/FREESTANDING_AUDIT.md) for the
full investigation, design rationale, and the list of intentional
deviations from hosted semantics.

## Requirements

- `gcc` (with `-m32` codegen; no 32-bit libc needed — the kernel is
  freestanding), GNU `ld`, `python3`, `make`
- For `make iso` / `make test`: `xorriso`, GRUB i386-pc modules
  (`grub-common`, `grub-pc-bin`), `qemu-system-i386`
- The host `por` compiler is fetched and built automatically on first
  `make` (pinned to pooria-language `b52ee81…`); override with
  `POORIA_POR=/path/to/por`.

## Status

Milestone 1 complete: bootable image executing POORIA programs in
QEMU (and under Unicorn) with no host OS. This is an experimental,
long-term project built incrementally. Known limitations (volatile
ramfs, no network stack, cooperative scheduling, ring-0 VM) are listed
in the audit document. Neither repo currently has a LICENSE file;
vendoring is for experimentation pending a licensing decision.
