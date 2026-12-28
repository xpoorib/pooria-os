## POORIA OS -- freestanding kernel + vendored POORIA VM
##
##   make            build build/pooria-os.bin (needs host `por` compiler)
##   make iso        build build/pooria-os.iso (needs xorrisofs + grub)
##   make test       boot the image in QEMU and check the serial console
##   make test-all   hosted golden tests + all QEMU program tests
##   make clean
##
## The host compiler is obtained automatically (tools/host_por.sh)
## unless POORIA_POR=/path/to/por is set.

PROG        ?= hello
PROG_SRC    := programs/$(PROG).pooria
POR         ?= $(shell tools/host_por.sh $(CURDIR)/tools/build/por 2>/dev/null)
BUILD       := build
OBJDIR      := $(BUILD)/obj
VEND        := vendor/pooria-language/src
KERNEL_INC  := kernel/include
LIBK_INC    := kernel/libk/include
RUNTIME_INC := kernel/runtime

CC         ?= gcc
CFLAGS     := -m32 -std=c11 -O2 -ffreestanding -fno-builtin -fno-stack-protector -fno-pie -fno-pic \
              -fno-asynchronous-unwind-tables -fno-unwind-tables \
              -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare \
              -I$(KERNEL_INC) -I$(LIBK_INC) -I$(VEND) -I$(RUNTIME_INC)
ASFLAGS    := -m32
LD         := ld
LDFLAGS    := -m elf_i386 -T kernel/boot/linker.ld -nostdlib -static

VM_CORE_SRC := $(VEND)/common.c $(VEND)/bc.c $(VEND)/format.c $(VEND)/verify.c \
               $(VEND)/value.c $(VEND)/gc.c $(VEND)/vm.c $(VEND)/json.c
LIBK_SRC    := kernel/libk/src/string.c kernel/libk/src/ctype.c \
               kernel/libk/src/printf.c kernel/libk/src/stdio.c \
               kernel/libk/src/stdlib.c kernel/libk/src/math.c \
               kernel/libk/src/time.c kernel/libk/src/soft64.c \
               kernel/libk/src/strtod.c
KERNEL_SRC  := kernel/core/heap.c kernel/core/serial.c kernel/core/console.c \
               kernel/core/pic.c kernel/core/pit.c kernel/core/keyboard.c \
               kernel/core/platform.c kernel/core/log.c kernel/core/pmm.c \
               kernel/core/vmm.c kernel/core/idt.c kernel/core/task.c \
               kernel/core/syscall.c kernel/core/ramfs.c kernel/core/kmain.c
RUNTIME_SRC := kernel/runtime/kernel_natives.c kernel/runtime/kernel_natives_bin.c
ASM_SRC     := kernel/boot/boot.S kernel/core/idt.S kernel/core/task.S

OBJS := $(patsubst %.c,$(OBJDIR)/%.o,$(VM_CORE_SRC) $(LIBK_SRC) $(KERNEL_SRC) $(RUNTIME_SRC)) \
        $(patsubst %.S,$(OBJDIR)/%.S.o,$(ASM_SRC)) \
        $(OBJDIR)/embedded_program.o

.PHONY: all iso test test-all unicorn-test clean verify-vendor

all: $(BUILD)/pooria-os.bin

iso: $(BUILD)/pooria-os.bin
	tools/make_iso.sh $(BUILD)/pooria-os.bin $(BUILD)/pooria-os.iso

$(OBJDIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CC) $(CFLAGS) -c $< -o $@

$(OBJDIR)/%.S.o: %.S
	@mkdir -p $(dir $@)
	$(CC) $(ASFLAGS) $(CFLAGS) -c $< -o $@

# The embedded program: compiled by the stock host `por`, then turned
# into a C array.  A .pbc is portable bytecode; the kernel never sees
# the host filesystem.  A stamp file tracks which program is embedded
# so switching PROG without `make clean` rebuilds the right object.
$(BUILD)/$(PROG).pbc: $(PROG_SRC)
	@mkdir -p $(BUILD)
	@test -n "$(POR)" || { echo "error: host por compiler unavailable (set POORIA_POR)"; exit 1; }
	$(POR) build $(PROG_SRC) -o $@

$(BUILD)/.current-program: FORCE
	@mkdir -p $(BUILD)
	@echo '$(PROG)' | cmp -s - $@ || echo '$(PROG)' > $@

$(OBJDIR)/embedded_program.o: $(BUILD)/.current-program $(BUILD)/$(PROG).pbc $(PROG_SRC) tools/embed_program.py
	python3 tools/embed_program.py $(BUILD)/$(PROG).pbc $(PROG_SRC) $(BUILD)/embedded_program.c $(PROG).pbc
	$(CC) $(CFLAGS) -c $(BUILD)/embedded_program.c -o $@
.PHONY: FORCE
FORCE:

$(BUILD)/pooria-os.elf: $(OBJS)
	@mkdir -p $(BUILD)
	$(LD) $(LDFLAGS) -o $@ $(OBJS)

$(BUILD)/pooria-os.bin: $(BUILD)/pooria-os.elf tools/elf_to_multiboot.py
	python3 tools/elf_to_multiboot.py $< $@

test: iso
	tools/qemu_test.sh $(BUILD)/pooria-os.iso $(PROG)

test-all: $(BUILD)/pooria-os.bin
	python3 tools/run_hosted_tests.py
	@rc=0; \
	for p in hello fizzbuzz features error echo; do \
	  echo "=== QEMU test: $$p ==="; \
	  if [ "$$p" = echo ]; then \
	    printf 'Ada Lovelace\n' > $(BUILD)/stdin.txt; \
	    POORIA_STDIN_FILE=$(CURDIR)/$(BUILD)/stdin.txt $(MAKE) PROG=$$p --no-print-directory test || rc=1; \
	  else \
	    $(MAKE) PROG=$$p --no-print-directory test || rc=1; \
	  fi; \
	done; \
	exit $$rc

clean:
	rm -rf $(BUILD) tools/build

verify-vendor:
	cd vendor/pooria-language && sha256sum -c SHA256SUMS
