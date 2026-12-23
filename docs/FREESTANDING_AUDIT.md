# Freestanding audit: running the POORIA VM without a host OS

This document records the investigation that shaped POORIA OS: what the
existing POORIA compiler/VM needs, what can run bare-metal unchanged, and
the exact deviations of the kernel implementation.

## Question

Can the existing POORIA compiler/VM operate without a conventional host
OS?  Investigated areas: freestanding compilation, native code
generation, minimal runtime, memory allocation, GC dependencies, calling
conventions, native bindings, boot compatibility.

## Findings (pooria-language @ b52ee81)

- **Pipeline:** source → lexer → parser → AST → sema → IR → codegen →
  stack bytecode (`.pbc`, magic `POBC` v1) → verifier → VM.
- **No native code generation.** The VM is a bytecode interpreter over a
  tagged `Value` type with a mark–sweep GC. `.pbc` files are portable
  across hosts and architectures, which makes "compile on host, run on
  bare metal" viable without porting the compiler.
- **VM core is nearly freestanding.** `vm.c`, `gc.c`, `value.c`, `bc.c`,
  `format.c`, `verify.c`, `common.c`, `json.c` depend only on:
  `malloc/calloc/realloc/free`, `memcpy/memset/memcmp/strlen/strcmp`,
  `snprintf/vsnprintf/fprintf/fwrite/fflush`, `stdin/stdout/stderr`,
  `getenv`, `exit`, `strtod`, `fmod`. The JSON module additionally uses
  `tmpfile/fread/ftell/rewind/fclose/fputs/fputc/fprintf`.
- **Hosted-only parts:** `cli.c`, `repl.c`, the package manager
  (`pkgman/registry/http/...`), and parts of `natives.c` that talk to
  sockets, the host filesystem, `localtime`, `nanosleep`, `getenv`,
  advisory file locks via `flock`.
- **Natives are resolved by name** at runtime through `native_find()`.
  A freestanding build therefore supplies its own native table; missing
  names raise the VM's normal `"native 'x' is not provided by this
  runtime"` fault. No VM source changes are needed.
- **The VM holds `FILE *in, *out`** and allocates everything through
  `malloc`, with a single GC choke point (`gc_alloc`). Mark–sweep roots
  are the value stack, a small temp-root stack, modules, and the pending
  error. This fits a small freestanding heap.

**Conclusion:** the architecture supports a freestanding runtime with no
changes to the language repository. Strategy: host-compile programs to
`.pbc`, embed the bytecode in a freestanding i386 kernel, run the
vendored VM core unmodified on top of a custom libk and kernel-backed
natives.

## What was built

- `vendor/pooria-language/src/` — the 17 VM-core files, copied verbatim
  (check with `make verify-vendor`). The language repo is not modified.
- `kernel/libk/` — freestanding C library: string/ctype, a printf engine
  with exact binary→decimal conversion, stdio over the kernel console
  (plus an in-memory `tmpfile`), stdlib over the kernel heap, x87 libm
  wrappers, monotonic time, software 64-bit integer helpers (no libgcc),
  and an **exactly-rounded `strtod`** (bignum; bit-identical to glibc on
  20k+ fuzz cases including subnormals and halfway ties — required
  because `value.c`'s float formatter trims output by strtod
  round-trip).
- `kernel/core/` — Multiboot boot, own GDT/TSS, IDT + PIC + PIT (100 Hz)
  + PS/2 keyboard + COM1 serial, physical-memory bitmap from the
  Multiboot map, identity paging + arena, boundary-tag heap,
  cooperative task scheduler (the VM runs as a kernel task), `int 0x80`
  syscall gate, logging/panic, isa-debug-exit + ACPI poweroff.
- `kernel/runtime/` — kernel natives mirroring the hosted table:
  prelude, conversions, math (x87), strings, collections, JSON, text
  files over ramfs, Binary buffers/files, base64, env table, advisory
  locks, PIT-based time. Observable error kinds/messages match the
  hosted build.
- Boot: the kernel image carries a Multiboot-1 header (`PF_ADDR` form)
  at offset 0, loads at 1 MiB, and boots both via GRUB from ISO
  (`make iso`) and via QEMU `-kernel`.

## Intentional deviations from hosted semantics

| Area | Hosted | POORIA OS | Why |
|---|---|---|---|
| `Time.now_ms()` | epoch ms (realtime) | uptime ms since boot | no RTC epoch discipline; monotonic |
| `Time.date_map()` | local time | CMOS RTC (UTC, no TZ) | no timezone database |
| `Files.mtime()` | real mtime (s) | synthetic fake-clock seconds | ramfs has no persistent clock |
| temp paths | `$TMPDIR/...` | `/tmp/pooria-N.tmp` in ramfs | no host env |
| `Files.cwd()` | process cwd | `"/"` | single flat namespace |
| env vars | process environment | kernel table (32 entries), no inheritance | — |
| locks | `flock` with timeout | in-process advisory set; contention never waits | single cooperative task set |
| Binary file writes | buffered stdio | whole file synced to ramfs on write/flush | stronger visibility, documented |
| network natives | TCP/HTTP | **absent** (VM raises "not provided") | no network stack yet |
| `pow()` | libm `pow` | `exp(y*log(x))` for x>0 (x87 has no `pow`) | accuracy limits on edge cases |
| scheduling | preemptive OS threads | cooperative tasks; VM yields on `sleep_ms`/input only | v0 scheduler |

Everything not listed matches the hosted build, including `%g` number
formatting (e.g. `Math.sqrt(2.0)` prints `1.4142135623731` on both).

## Known limitations / next milestones

- Single-address-space, ring-0 VM: `int 0x80` exists but the VM natives
  call the kernel directly; there is no privilege boundary yet.
- ramfs is volatile: 64 entries, 256 KiB/file, lost on reboot.
- No persistent block device, no network, no preemptive scheduling,
  no ELF/module loading of user programs (bytecode is embedded at
  build time).
- i386 only (softfloat-free x87 math; kernel assumes SSE-less codegen).
- Neither repository currently carries a LICENSE file; vendoring is
  for experimentation pending a licensing decision by the authors.

## Verification

- Hosted golden outputs: `tests/hosted/*.expected` produced by the
  reference `por` binary; `tools/run_hosted_tests.py` replays them.
- Unicorn harness (`tools/unicorn_test.py`): boots the raw image
  without QEMU (no interrupt delivery — PIT ticks and the `int 0x80`
  self-test are emulated; documented in the harness).
- QEMU matrix (`make test-all`): boots the ISO (built with
  `grub-mkrescue`, structurally checked by `tools/check_iso.py`)
  under GRUB for hello/fizzbuzz/features/error/echo and checks
  serial output plus isa-debug-exit status; CI also boots the raw
  multiboot image directly via `-kernel`. Runs in CI. The echo
  test delivers its stdin line after a short delay so SeaBIOS/GRUB
  cannot consume it during boot; the kernel additionally preserves
  any UART bytes received before the RX interrupt is enabled and
  polls the UART as a fallback in the console input path.
