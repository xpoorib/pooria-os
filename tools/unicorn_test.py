#!/usr/bin/env python3
"""Boot POORIA OS under the Unicorn CPU emulator (no QEMU needed).

Loads the raw multiboot image at 1 MiB, fabricates a Multiboot info
block with a memory map, emulates the few I/O ports the kernel
touches (COM1 serial -> log, isa-debug-exit -> stop, CMOS/PIT/PIC
reads -> benign constants), and runs until the guest powers off or
an instruction budget is exhausted.

Unicorn has no interrupt delivery, so PIT ticks never advance: this
harness is for catching early-boot/VM bugs without QEMU.  The real
interrupt-driven boot (timers, keyboard IRQs) is tested in CI with
QEMU (tools/qemu_test.sh).

Usage: unicorn_test.py <pooria-os.bin> [hello|features|error|fizzbuzz]
Exit status 0 iff the expected markers appear and the guest exited
with the expected debug-exit code.
"""
import os
import struct
import sys
import time

RAM_BASE = 0x00000000
RAM_END = 0x08000000          # 128 MiB
LOAD_BASE = 0x00100000
MB_INFO = 0x00020000
MB_MMAP = 0x00021000
STACK_TOP = 0x07F00000

try:
    from unicorn import (Uc, UC_ARCH_X86, UC_HOOK_INSN, UC_HOOK_BLOCK,
                         UC_HOOK_CODE, UC_HOOK_INTR, UC_MODE_32, UcError)
    from unicorn.x86_const import (UC_X86_INS_IN, UC_X86_INS_OUT,
                                   UC_X86_REG_EAX, UC_X86_REG_EBX,
                                   UC_X86_REG_ECX, UC_X86_REG_EDX,
                                   UC_X86_REG_ESP, UC_X86_REG_EIP)
except ImportError:
    print("error: unicorn python package not available", file=sys.stderr)
    print("install: pip install unicorn   (or unzip the wheel to PYTHONPATH)", file=sys.stderr)
    sys.exit(2)


class Machine:
    def __init__(self):
        self.serial = bytearray()
        self.dlab = False
        self.cmos_index = 0
        self.cmos = {}
        self.exit_code = None
        self.acpi_off = False
        self.faults = []

    # ---- IN ----
    def port_read(self, port, size):
        if port == 0x3FD:      # COM1 LSR: THRE+TSRE set, no data ready
            return 0x60
        if port == 0x3FA:      # COM1 IIR: no interrupt pending
            return 0x01
        if port == 0x71:       # CMOS data
            return self.cmos.get(self.cmos_index, 0x00)
        if port in (0x21, 0xA1):  # PIC masks
            return 0xFF
        return 0x00

    # ---- OUT ----
    def port_write(self, port, size, value):
        value &= (1 << (size * 8)) - 1
        if port == 0x3FB:      # COM1 LCR: DLAB bit 7
            self.dlab = bool(value & 0x80)
        elif port == 0x3F8 and not self.dlab:
            self.serial += bytes([value & 0xFF])
        elif port == 0xF4:     # isa-debug-exit: guest writes raw code byte
            self.exit_code = value & 0xFF
            raise GuestStop()
        elif port == 0xB004:   # ACPI PM1a SLP_TYP|SLEEP_EN
            self.acpi_off = True
            raise GuestStop()
        elif port == 0x70:
            self.cmos_index = value & 0x7F
        elif port == 0x71:
            self.cmos[self.cmos_index] = value & 0xFF


class GuestStop(Exception):
    pass


def find_symbol(elf_path, name):
    """Minimal 32-bit ELF symbol lookup (for tick_count injection)."""
    with open(elf_path, "rb") as f:
        data = f.read()
    if data[:4] != b"\x7fELF" or data[4] != 1:
        return None
    (e_shoff,) = struct.unpack_from("<I", data, 32)
    (e_shentsize, e_shnum, e_shstrndx) = struct.unpack_from("<HHH", data, 46)
    sections = []
    for i in range(e_shnum):
        off = e_shoff + i * e_shentsize
        sh = struct.unpack_from("<IIIIIIIIII", data, off)
        sections.append(sh)  # name,type,flags,addr,offset,size,link,info,align,entsize
    def sec_data(sh):
        return data[sh[4]:sh[4] + sh[5]]
    for sh in sections:
        if sh[1] != 2:  # SHT_SYMTAB
            continue
        strtab = sec_data(sections[sh[6]])
        entsize = sh[9] or 16
        for off in range(0, sh[5] - entsize + 1, entsize):
            st_name, st_value = struct.unpack_from("<II", data, sh[4] + off)
            if not st_name:
                continue
            end = strtab.find(b"\x00", st_name)
            if strtab[st_name:end].decode("ascii", "ignore") == name:
                return st_value
    return None


def build_multiboot_info(uc):
    # flags = bit6 (memmap present); mem_lower/mem_upper in KiB
    fields = [
        0x40, 640, (RAM_END >> 10) - 1024, 0, 0,   # flags, lower, upper, bootdev, cmdline
        0, 0,                                      # mods_count, mods_addr
        0, 0, 0, 0,                                # syms[4]
        48, MB_MMAP,                               # mmap_length, mmap_addr
        0, 0,                                      # drives_length, drives_addr
        0, 0, 0,                                   # config_table, boot_loader_name, apm_table
    ]
    assert len(fields) == 18, len(fields)
    uc.mem_write(MB_INFO, struct.pack("<18I", *fields))
    def entry(addr, length, typ=1):
        return struct.pack("<IQ QI".replace(" ", ""), 20, addr, length, typ)
    mmap = entry(0x0, 0x9FC00) + entry(0x100000, RAM_END - 0x100000)
    uc.mem_write(MB_MMAP, mmap)


def run(image_path, budget_slices=25):
    with open(image_path, "rb") as f:
        image = f.read()
    magic, flags, csum = struct.unpack_from("<III", image, 0)
    assert magic == 0x1BADB002, "bad multiboot magic"
    header_addr, load_addr, _le, _be, entry = struct.unpack_from("<IIIII", image, 12)
    assert load_addr == LOAD_BASE and header_addr == LOAD_BASE

    uc = Uc(UC_ARCH_X86, UC_MODE_32)
    uc.mem_map(RAM_BASE, RAM_END - RAM_BASE)
    uc.mem_write(LOAD_BASE, image)
    build_multiboot_info(uc)
    uc.reg_write(UC_X86_REG_EAX, 0x2BADB002)
    uc.reg_write(UC_X86_REG_EBX, MB_INFO)
    uc.reg_write(UC_X86_REG_ESP, STACK_TOP)
    uc.reg_write(UC_X86_REG_EIP, entry)

    m = Machine()

    def on_in(uc_, port, size, user):
        return m.pooriat_read(port, size)

    def on_out(uc_, port, size, value, user):
        try:
            m.pooriat_write(port, size, value)
        except GuestStop:
            uc_.emu_stop()

    ticks = {"blocks": 0, "addr": None}

    def on_block(uc_, address, size, user):
        # No interrupts will ever arrive under Unicorn:
        #  * skip a HLT that starts a block (1 byte) so cooperative
        #    scheduling continues;
        #  * periodically advance the kernel's PIT tick counter so
        #    sleep/timing loops make progress (the counter address
        #    comes from the ELF symtab; see find_symbol()).
        if uc_.mem_read(address, 1)[0] == 0xF4:  # HLT opcode
            uc_.reg_write(UC_X86_REG_EIP, address + 1)
            return
        ticks["blocks"] += 1
        if ticks["addr"] and ticks["blocks"] % 2000 == 0:
            cur = struct.unpack("<I", uc_.mem_read(ticks["addr"], 4))[0]
            uc_.mem_write(ticks["addr"], struct.pack("<I", (cur + 1) & 0xFFFFFFFF))

    # Unicorn does not deliver software interrupts through the guest
    # IDT.  Kernel kmain only uses int 0x80 in its syscall self-test
    # (SYS_PING + SYS_WRITE; ABI in kernel/include/syscall.h), so
    # emulate that gate here.  The real gate is exercised under QEMU.
    def on_intr(uc_, vector, user):
        if vector != 0x80:
            m.faults.append(vector)
            uc_.emu_stop()
            return
        nr = uc_.reg_read(UC_X86_REG_EAX)
        if nr == 99:      # SYS_PING
            uc_.reg_write(UC_X86_REG_EAX, 0x504F4F52)
        elif nr == 0:     # SYS_WRITE ecx=buf edx=len
            buf = uc_.reg_read(UC_X86_REG_ECX)
            ln = uc_.reg_read(UC_X86_REG_EDX)
            m.serial += bytes(uc_.mem_read(buf, ln))
            uc_.reg_write(UC_X86_REG_EAX, ln)
        elif nr == 3:     # SYS_PUTC ebx=char
            m.serial += bytes([uc_.reg_read(UC_X86_REG_EBX) & 0xFF])
            uc_.reg_write(UC_X86_REG_EAX, 0)
        else:             # SYS_TICKS / others -> 0 / -ENOSYS
            uc_.reg_write(UC_X86_REG_EAX, 0 if nr == 2 else 0xFFFFFFDA)

    uc.hook_add(UC_HOOK_INSN, on_in, None, 0, 0, UC_X86_INS_IN)
    uc.hook_add(UC_HOOK_INSN, on_out, None, 0, 0, UC_X86_INS_OUT)
    uc.hook_add(UC_HOOK_BLOCK, on_block)
    uc.hook_add(UC_HOOK_INTR, on_intr)

    elf_path = os.environ.get("POORIA_ELF")
    syms = {}
    if elf_path:
        ticks["addr"] = find_symbol(elf_path, "tick_count")
        if ticks["addr"]:
            print(f"tick injection: tick_count at 0x{ticks['addr']:08x}")
        else:
            print("warning: tick_count symbol not found; sleeps may hang", file=sys.stderr)
        for name in ("irq_0", "irq_common_stub", "idt", "idt_ptr", "isr_13"):
            a = find_symbol(elf_path, name)
            if a:
                syms[name] = a
                print(f"symbol {name} = 0x{a:08x}")

    irq_sim_done = False

    def simulate_irq0():
        """Deliver a fake PIT IRQ0 through the guest IDT gate and check
        that the stub/handler/iret round-trips.  This is the path QEMU
        exercises for real; Unicorn never delivers interrupts itself."""
        nonlocal irq_sim_done
        irq_sim_done = True
        try:
            ptr = syms.get("idt_ptr")
            if ptr:
                limit, base = struct.unpack("<HI", bytes(uc.mem_read(ptr, 6)))
                gate = uc.mem_read(base + 32 * 8, 8)
                gbase = struct.unpack("<H", gate[0:2])[0] | (struct.unpack("<H", gate[6:8])[0] << 16)
                gsel = struct.unpack("<H", gate[2:4])[0]
                gflags = gate[5]
                print(f"IDT gate32: base=0x{gbase:08x} sel=0x{gsel:04x} flags=0x{gflags:02x} "
                      f"(irq_0 sym=0x{syms.get('irq_0', 0):08x})")
            else:
                gbase = syms.get("irq_0", 0)
            if not gbase:
                print("IRQ SIM: no gate/symbol, skipping")
                return
            saved_eip = uc.reg_read(UC_X86_REG_EIP)
            saved_esp = uc.reg_read(UC_X86_REG_ESP)
            ret_eip = 0x00008000  # scratch RAM; sim stops here via `until`
            tick_addr = ticks["addr"]
            before = struct.unpack("<I", uc.mem_read(tick_addr, 4))[0] if tick_addr else 0
            # push CPU interrupt frame: eflags(IF=1), cs=0x08, eip=ret
            esp = saved_esp
            for val in (0x202, 0x08, ret_eip):
                esp -= 4
                uc.mem_write(esp, struct.pack("<I", val))
            uc.reg_write(UC_X86_REG_ESP, esp)
            uc.reg_write(UC_X86_REG_EIP, gbase)
            trace = []

            def tracer(uc_, address, size, user):
                if len(trace) < 80:
                    trace.append(address)

            th = uc.hook_add(UC_HOOK_CODE, tracer)
            sim_err = None
            try:
                uc.emu_start(gbase, ret_eip, timeout=10 * 1000000, count=200000)
            except UcError as e:
                sim_err = e
            uc.hook_del(th)
            print("IRQ SIM trace: " + " ".join(f"{a:x}" for a in trace))
            eip_now = uc.reg_read(UC_X86_REG_EIP)
            esp_now = uc.reg_read(UC_X86_REG_ESP)
            after = struct.unpack("<I", uc.mem_read(tick_addr, 4))[0] if tick_addr else 0
            print(f"IRQ SIM: err={sim_err} stopped_eip=0x{eip_now:08x} "
                  f"esp_ok={esp_now == saved_esp} tick {before}->{after}")
            # restore interrupted context exactly
            uc.reg_write(UC_X86_REG_ESP, saved_esp)
            uc.reg_write(UC_X86_REG_EIP, saved_eip)
        except Exception as ex:  # harness-side failure must not kill the run
            print(f"IRQ SIM harness error: {ex!r}")

    start = time.time()
    error = None
    slices = 0
    try:
        while m.exit_code is None and not m.acpi_off and slices < budget_slices:
            # first slice starts at the entry point; later slices RESUME
            # at the current EIP (restarting at entry would reboot the guest)
            begin = entry if slices == 0 else uc.reg_read(UC_X86_REG_EIP)
            uc.emu_start(begin, 0, timeout=30 * 1000000, count=400_000_000)
            slices += 1
            if not irq_sim_done and b"interrupts on" in bytes(m.serial):
                simulate_irq0()
            if m.exit_code is not None or m.acpi_off:
                break
            eip_now = uc.reg_read(UC_X86_REG_EIP)
            # stopped on a HLT we did not skip? step over it
            try:
                if uc.mem_read(eip_now, 1)[0] == 0xF4:
                    uc.reg_write(UC_X86_REG_EIP, eip_now + 1)
            except UcError:
                break
    except UcError as e:
        error = e
    except GuestStop:
        pass
    elapsed = time.time() - start
    eip = uc.reg_read(UC_X86_REG_EIP)
    return m, error, eip, slices, elapsed


def main():
    if len(sys.argv) < 2:
        print("usage: unicorn_test.py <pooria-os.bin> [program]", file=sys.stderr)
        return 2
    image = sys.argv[1]
    prog = sys.argv[2] if len(sys.argv) > 2 else "hello"
    m, error, eip, slices, elapsed = run(image)
    log = bytes(m.serial).decode("utf-8", errors="replace")
    print("--- serial console (unicorn) ---")
    print(log, end="" if log.endswith("\n") else "\n")
    print("--------------------------------")
    print(f"stopped after {slices} slices in {elapsed:.2f}s at EIP=0x{eip:08x}"
          + (f" error={error}" if error else "")
          + (f" debug-exit={m.exit_code}" if m.exit_code is not None else "")
          + (" (acpi poweroff)" if m.acpi_off else ""))
    if error:
        print(f"FAULT: {error}")

    expect = {
        "hello": (["Hello from POORIA OS!", "6 * 7 = 42"], 0),
        "fizzbuzz": (["FizzBuzz", "Buzz"], 0),
        "features": (["55", '{"n":42,"name":"pooria"}', "aGVsbG8=", "features done"], 0),
        "error": (["division by zero", "debug-exit 42"], 42),
    }
    needs, want_code = expect.get(prog, ([], 0))
    ok = error is None and m.exit_code == want_code
    for needle in needs:
        if needle not in log:
            ok = False
            print(f"FAIL: missing marker {needle!r}")
    print("RESULT:", "PASS" if ok else "FAIL", f"({prog})")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
