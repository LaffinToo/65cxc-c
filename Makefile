# ==============================================================================
# Makefile - 65cxc-c (Small-C Compiler & $0300 Interactive Loader for 6502)
# ==============================================================================
# Build, test, and standalone release packaging
# Targets:
#   all       - Build build/bin/cxc-c and build/bin/cxc-loader (default)
#   test      - Run verification suite into build/tests
#   valid65   - 65C02 execution validation on cx65 (output-checked)
#   asm-audit - Emit raw vs. -O2 assembly for tests/ & examples/ into build/asm_audit
#   dist      - Package dev and prod tarballs into ../release
#   dist-dev  - Package clean source/dev archive
#   dist-prod - Package compiled binaries and docs archive
#   clean     - Remove build artifacts and stray legacy outputs
# ==============================================================================

# --- Toolchain & Project Metadata ---------------------------------------------
CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -O2 -Iinclude -Iinclude/cxc -D_DEFAULT_SOURCE
CFLAGS += $(EXTRA_CFLAGS)
# -Wno-stringop-truncation is GCC-only; clang/clcl warns [-Wunknown-warning-option] for it
ifeq ($(findstring clang,$(CC)),)
CFLAGS += -Wno-stringop-truncation
endif
PROJECT ?= 65cxc-c
VERSION ?= 1.14.0

ifeq ($(OS),Windows_NT)
  EXE = .exe
  RUN_PREFIX = .\\
  CX65 ?= cx65.exe
  PLATFORM ?= win64
else
  EXE =
  RUN_PREFIX = ./
  CX65 ?= cx65
  ifneq ($(MSYSTEM),)
    PLATFORM ?= $(shell echo $(MSYSTEM) | tr '[:upper:]' '[:lower:]')-x86_64
  else
    PLATFORM ?= posix
  endif
endif

# Check if cx65 emulator is available on PATH (or passed via CX65=...)
HAVE_CX65 := $(shell command -v $(CX65) >/dev/null 2>&1 && echo 1 || echo 0)
# cx65 needs its ROM image to load raw binaries at an address; without it cx65
# falls back to compiling the .bin as C source and fails the test step.
CX65_BIN := $(shell command -v $(CX65) 2>/dev/null)
# Resolve the ROM path explicitly and pass --rom to every emulator run:
# cx65's loader does NOT search this project dir (it looks beside the
# binary / in the sysroot), and without a ROM it falls back to compiling
# the .bin as CxC source and fails the step. --rom overrides its search.
# Prefer rom/cx65_os.bin: `make clean` removes /*.bin in this dir, so a
# root-level copy found at parse time is gone by the time tests run.
CX65_ROM := $(firstword $(wildcard rom/cx65_os.bin) $(wildcard cx65_os.bin) $(if $(CX65_BIN),$(wildcard $(dir $(CX65_BIN))cx65_os.bin)))
HAVE_CX65_ROM := $(if $(CX65_ROM),1,0)
# Optional per-run timeout for emulator validation runs (empty if absent)
TIMEOUT65 := $(shell command -v timeout >/dev/null 2>&1 && echo "timeout 15")

# --- Directories & Output Targets ---------------------------------------------
BUILD_DIR ?= build
BIN_DIR = $(BUILD_DIR)/bin
OBJ_DIR = $(BUILD_DIR)/obj
TEST_DIR = $(BUILD_DIR)/tests
ASM_AUDIT_DIR = $(BUILD_DIR)/asm_audit
RELEASE_DIR ?= ../release

TARGET_C = $(BIN_DIR)/cxc-c$(EXE)
TARGET_LOADER = $(BIN_DIR)/cxc-loader$(EXE)

# RUN_PREFIX (./) is only needed to invoke a relative-path binary. With an
# absolute BUILD_DIR (e.g. cxbuild cache dirs) gluing it on yields .//data/...
BIN_RUN_PREFIX := $(if $(filter /% %:/%,$(BIN_DIR)),,$(RUN_PREFIX))

# --- Sources & Object Mapping -------------------------------------------------
COMMON_SRCS = src/c_lexer.c \
              src/c_parser.c \
              src/clcl_ourohash65.c \
              src/clcl_poolmem65.c \
              src/clcl_symbols65.c \
              src/cxc_packet.c \
              src/cxc_symbols.c \
              src/cxc_target_6502.c \
              src/clcl_tini.c \
              src/cxc_optimizer.c \
              src/c_preprocessor.c

C_SRCS = src/main.c $(COMMON_SRCS)
LOADER_SRCS = src/loader_host.c

C_OBJS = $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(C_SRCS))
LOADER_OBJS = $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LOADER_SRCS))
HEADERS = $(wildcard include/*.h) $(wildcard include/*/*.h)

# --- Audit Sources & Output Mapping -------------------------------------------
AUDIT_EXCLUDE =
AUDIT_SRCS = $(filter-out $(AUDIT_EXCLUDE),$(wildcard tests/*.c) $(wildcard examples/*.c))

# --- Shell & Filesystem Helpers -----------------------------------------------
MKDIR = mkdir -p $(1)
RM = rm -rf

# --- Build Rules --------------------------------------------------------------
all: $(TARGET_C) $(TARGET_LOADER)

$(TARGET_C): $(C_OBJS) | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $(C_OBJS)

$(TARGET_LOADER): $(LOADER_OBJS) | $(BIN_DIR)
	$(CC) $(CFLAGS) -o $@ $(LOADER_OBJS)

$(OBJ_DIR)/%.o: src/%.c $(HEADERS) | $(OBJ_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR) $(OBJ_DIR) $(TEST_DIR) $(ASM_AUDIT_DIR) $(RELEASE_DIR):
	@$(call MKDIR,$@)

clean:
	@$(RM) $(BUILD_DIR) src/*.o cxc-c.exe cxc-loader.exe cxc-c cxc-loader cxc_c.s cxc_oc.s *.b *.bin tests/*.bin tests/*.s tests/*.cxc tests/*.cx65

# --- Release Packaging Rules --------------------------------------------------
dist: dist-dev dist-prod
package: dist

dist-dev: | $(RELEASE_DIR)
	tar --exclude='.git' --exclude='.fskit' --exclude='build' --exclude='*.o' --exclude='*.exe' --exclude='release' -czf $(RELEASE_DIR)/$(PROJECT)-dev-$(VERSION).tar.gz Makefile clcl.tini CLCL.md README.md LICENSE include src tests examples docs inc_cxcc
	@echo Staged dev package at $(RELEASE_DIR)/$(PROJECT)-dev-$(VERSION).tar.gz

dist-prod: all | $(RELEASE_DIR)
	tar -czf $(RELEASE_DIR)/$(PROJECT)-prod-$(VERSION)-$(PLATFORM).tar.gz -C $(BIN_DIR) cxc-c$(EXE) cxc-loader$(EXE) -C $(CURDIR) docs README.md LICENSE inc_cxcc
	@echo Staged prod package at $(RELEASE_DIR)/$(PROJECT)-prod-$(VERSION)-$(PLATFORM).tar.gz
	
# --- Assembly Emission & Optimizer Audit --------------------------------------
asm-audit: $(TARGET_C) | $(ASM_AUDIT_DIR)
	@echo =================================================================
	@echo "ASM AUDIT ($(words $(AUDIT_SRCS)) candidate files -> $(ASM_AUDIT_DIR))"
	@echo =================================================================
	@for f in $(AUDIT_SRCS); do \
		out_dir="$(ASM_AUDIT_DIR)/$$(dirname "$$f")"; \
		base="$(ASM_AUDIT_DIR)/$${f%.c}"; \
		$(call MKDIR,"$$out_dir"); \
		if $(BIN_RUN_PREFIX)$(TARGET_C) "$$f" --format asm -o "$${base}.s" >/dev/null 2>&1 && \
		   $(BIN_RUN_PREFIX)$(TARGET_C) "$$f" --format asm -O2 -o "$${base}.opt.s" >/dev/null 2>&1; then \
			raw_lines=$$(wc -l < "$${base}.s"); \
			opt_lines=$$(wc -l < "$${base}.opt.s"); \
			raw_ins=$$(grep -E '^[[:space:]]+[A-Z]{3}' "$${base}.s" | wc -l); \
			opt_ins=$$(grep -E '^[[:space:]]+[A-Z]{3}' "$${base}.opt.s" | wc -l); \
			printf "%-34s raw: %3d ins (%4d ln) | -O2: %3d ins (%4d ln)\n" "$$f" "$$raw_ins" "$$raw_lines" "$$opt_ins" "$$opt_lines"; \
		else \
			rm -f "$${base}.s" "$${base}.opt.s"; \
			printf "%-34s [skipped - non-standalone helper]\n" "$$f"; \
		fi; \
	done

# --- Standalone Verification Suite --------------------------------------------
test: all | $(TEST_DIR)
	@echo [1/10] Testing test_basic.c with cxc-c...
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm -o $(TEST_DIR)/test_basic.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin -o $(TEST_DIR)/test_basic.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format dos33 -o $(TEST_DIR)/test_basic.b
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic.s -o $(TEST_DIR)/test_basic_rt.bin
	cmp $(TEST_DIR)/test_basic.bin $(TEST_DIR)/test_basic_rt.bin
	@echo "  [tINI profiles] dos33 asm round-trip + prodos SYS..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm --profile apple2/dos33 -o $(TEST_DIR)/test_basic_dos33.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic_dos33.s -o $(TEST_DIR)/test_basic_dos33_rt.bin
	dd if=$(TEST_DIR)/test_basic.b of=$(TEST_DIR)/test_basic_payload.bin bs=1 skip=4 2>/dev/null
	cmp $(TEST_DIR)/test_basic_payload.bin $(TEST_DIR)/test_basic_dos33_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format prodos -o $(TEST_DIR)/test_basic_prodos.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm --profile apple2/prodos -o $(TEST_DIR)/test_basic_prodos.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic_prodos.s -o $(TEST_DIR)/test_basic_prodos_rt.bin
	cmp $(TEST_DIR)/test_basic_prodos.bin $(TEST_DIR)/test_basic_prodos_rt.bin
	@echo "  [tINI profiles] c64/bbc/raw (raw bin == default bin)..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin --profile c64 -o $(TEST_DIR)/test_basic_c64.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm --profile c64 -o $(TEST_DIR)/test_basic_c64.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic_c64.s -o $(TEST_DIR)/test_basic_c64_rt.bin
	cmp $(TEST_DIR)/test_basic_c64.bin $(TEST_DIR)/test_basic_c64_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin --profile bbc -o $(TEST_DIR)/test_basic_bbc.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm --profile bbc -o $(TEST_DIR)/test_basic_bbc.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic_bbc.s -o $(TEST_DIR)/test_basic_bbc_rt.bin
	cmp $(TEST_DIR)/test_basic_bbc.bin $(TEST_DIR)/test_basic_bbc_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin --profile raw -o $(TEST_DIR)/test_basic_raw.bin
	cmp $(TEST_DIR)/test_basic.bin $(TEST_DIR)/test_basic_raw.bin
	@echo [2/10] Testing test_fib.c with cxc-c...
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format asm -o $(TEST_DIR)/test_fib.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format bin -o $(TEST_DIR)/test_fib.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_fib.s -o $(TEST_DIR)/test_fib_rt.bin
	cmp $(TEST_DIR)/test_fib.bin $(TEST_DIR)/test_fib_rt.bin
	@echo [3/10] Testing test_pointers.c with cxc-c...
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_pointers.c --format asm -o $(TEST_DIR)/test_pointers.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_pointers.c --format bin -o $(TEST_DIR)/test_pointers.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_pointers.s -o $(TEST_DIR)/test_pointers_rt.bin
	cmp $(TEST_DIR)/test_pointers.bin $(TEST_DIR)/test_pointers_rt.bin
	@echo "[4/10] Testing cxc-c Optimizer (-O2) on test_basic.c and test_fib.c..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm -o $(TEST_DIR)/test_basic_opt.s -O2
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format asm -o $(TEST_DIR)/test_fib_opt.s -O2
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin -o $(TEST_DIR)/test_basic_opt.bin -O2
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format bin -o $(TEST_DIR)/test_fib_opt.bin -O2
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_basic_opt.s -o $(TEST_DIR)/test_basic_opt_rt.bin
	cmp $(TEST_DIR)/test_basic_opt.bin $(TEST_DIR)/test_basic_opt_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_fib_opt.s -o $(TEST_DIR)/test_fib_opt_rt.bin
	cmp $(TEST_DIR)/test_fib_opt.bin $(TEST_DIR)/test_fib_opt_rt.bin
	@echo "[5/10] Testing Page 3 (\$0300) Interactive Loader Companion..."
ifeq ($(OS),Windows_NT)
	$(BIN_RUN_PREFIX)$(TARGET_LOADER) --batch --compiler "$(subst /,\,$(TARGET_C))" tests/test_basic.c
else
	$(BIN_RUN_PREFIX)$(TARGET_LOADER) --batch --compiler "$(TARGET_C)" tests/test_basic.c
endif
	@echo "[6/10] Testing Self-Relocatable (--reloc) Binaries (\$0800, \$1500, \$3000)..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --reloc --org 0x0800 -o $(TEST_DIR)/test_reloc.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_reloc.c -O2 --reloc --org 0x0800 -o $(TEST_DIR)/test_reloc_oc.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --reloc --org 0x0800 --format asm -o $(TEST_DIR)/test_reloc.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble --reloc --org 0x0800 $(TEST_DIR)/test_reloc.s -o $(TEST_DIR)/test_reloc_rt.bin
	cmp $(TEST_DIR)/test_reloc.bin $(TEST_DIR)/test_reloc_rt.bin
	# Emulator runs copy the test bin to a plain local name first: cx65's
	# dispatch uses strstr(path, ".c"), which matches ".cache" in absolute
	# cxbuild-cache TEST_DIR paths and misroutes raw .bin files into its
	# CxC compiler. "_emu.bin" has no ".c" substring, so it reaches cx65's
	# raw-load fallthrough. Drop the copy once cx65 uses suffix checks.
ifeq ($(HAVE_CX65)$(HAVE_CX65_ROM),11)
	@cp $(TEST_DIR)/test_reloc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
	@cp $(TEST_DIR)/test_reloc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 1500 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
	@cp $(TEST_DIR)/test_reloc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 3000 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
	@cp $(TEST_DIR)/test_reloc_oc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 2000 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
else ifeq ($(HAVE_CX65),1)
	@echo "  [skip] cx65_os.bin ROM not found -- compile verified, skipping emulator run"
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo "[7/10] Testing ROM Target (--rom, 12 KB, Hardware Vectors) and Routine Mode (--routine)..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_rom.c --rom --rom-size 12k -o $(TEST_DIR)/test_rom.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_rom.c --rom --rom-size 12k --format asm -o $(TEST_DIR)/test_rom.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --routine -o $(TEST_DIR)/test_routine.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --routine --format asm -o $(TEST_DIR)/test_routine.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_rom.s -o $(TEST_DIR)/test_rom_rt.bin
	cmp $(TEST_DIR)/test_rom.bin $(TEST_DIR)/test_rom_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_routine.s -o $(TEST_DIR)/test_routine_rt.bin
	cmp $(TEST_DIR)/test_routine.bin $(TEST_DIR)/test_routine_rt.bin
	@echo "[8/10] Testing C Struct Definition and Member Access (cxc-c)..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format asm -o $(TEST_DIR)/test_struct.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format bin -o $(TEST_DIR)/test_struct.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_struct.c -O2 --format bin -o $(TEST_DIR)/test_struct_oc.bin
ifeq ($(HAVE_CX65)$(HAVE_CX65_ROM),11)
	@cp $(TEST_DIR)/test_struct.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
	@cp $(TEST_DIR)/test_struct_oc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
else ifeq ($(HAVE_CX65),1)
	@echo "  [skip] cx65_os.bin ROM not found -- compile verified, skipping emulator run"
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo "[9/10] Testing Inline 6502 Assembly (asm, __asm__) & Stream Pipeline..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_inline_asm.c --format asm -o $(TEST_DIR)/test_inline_asm.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_inline_asm.c --format bin -o $(TEST_DIR)/test_inline_asm.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_libsrc.c --format asm -o $(TEST_DIR)/test_libsrc.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_libsrc.c --format bin -o $(TEST_DIR)/test_libsrc.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_libsrc.s -o $(TEST_DIR)/test_libsrc_rt.bin
	cmp $(TEST_DIR)/test_libsrc.bin $(TEST_DIR)/test_libsrc_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --format asm -o $(TEST_DIR)/test_global_init.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --format bin -o $(TEST_DIR)/test_global_init.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_global_init.s -o $(TEST_DIR)/test_global_init_rt.bin
	cmp $(TEST_DIR)/test_global_init.bin $(TEST_DIR)/test_global_init_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --data end --format asm -o $(TEST_DIR)/test_global_init_end.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --data end --format bin -o $(TEST_DIR)/test_global_init_end.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_global_init_end.s -o $(TEST_DIR)/test_global_init_end_rt.bin
	cmp $(TEST_DIR)/test_global_init_end.bin $(TEST_DIR)/test_global_init_end_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --data ext --data-addr 0x6000 --format asm -o $(TEST_DIR)/test_global_init_ext.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --data ext --data-addr 0x6000 --format bin -o $(TEST_DIR)/test_global_init_ext.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_global_init_ext.s -o $(TEST_DIR)/test_global_init_ext_rt.bin
	cmp $(TEST_DIR)/test_global_init_ext.bin $(TEST_DIR)/test_global_init_ext_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --rom --rom-size 12k --format asm -o $(TEST_DIR)/test_global_init_rom.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_global_init.c --rom --rom-size 12k -o $(TEST_DIR)/test_global_init_rom.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_global_init_rom.s -o $(TEST_DIR)/test_global_init_rom_rt.bin
	cmp $(TEST_DIR)/test_global_init_rom.bin $(TEST_DIR)/test_global_init_rom_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_eq_branch.c --format asm -o $(TEST_DIR)/test_eq_branch.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_eq_branch.c --format bin -o $(TEST_DIR)/test_eq_branch.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_eq_branch.s -o $(TEST_DIR)/test_eq_branch_rt.bin
	cmp $(TEST_DIR)/test_eq_branch.bin $(TEST_DIR)/test_eq_branch_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_eq_branch.c -O2 --format asm -o $(TEST_DIR)/test_eq_branch_o2.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_eq_branch.c -O2 --format bin -o $(TEST_DIR)/test_eq_branch_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_eq_branch_o2.s -o $(TEST_DIR)/test_eq_branch_o2_rt.bin
	cmp $(TEST_DIR)/test_eq_branch_o2.bin $(TEST_DIR)/test_eq_branch_o2_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_index_incdec.c --format asm -o $(TEST_DIR)/test_index_incdec.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_index_incdec.c --format bin -o $(TEST_DIR)/test_index_incdec.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_index_incdec.s -o $(TEST_DIR)/test_index_incdec_rt.bin
	cmp $(TEST_DIR)/test_index_incdec.bin $(TEST_DIR)/test_index_incdec_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_index_incdec.c -O2 --format asm -o $(TEST_DIR)/test_index_incdec_o2.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_index_incdec.c -O2 --format bin -o $(TEST_DIR)/test_index_incdec_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_index_incdec_o2.s -o $(TEST_DIR)/test_index_incdec_o2_rt.bin
	cmp $(TEST_DIR)/test_index_incdec_o2.bin $(TEST_DIR)/test_index_incdec_o2_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_valid65.c --format asm -o $(TEST_DIR)/test_valid65.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_valid65.c --format bin -o $(TEST_DIR)/test_valid65.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_valid65.s -o $(TEST_DIR)/test_valid65_rt.bin
	cmp $(TEST_DIR)/test_valid65.bin $(TEST_DIR)/test_valid65_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_local_array.c --format asm -o $(TEST_DIR)/test_local_array.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_local_array.c --format bin -o $(TEST_DIR)/test_local_array.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_local_array.s -o $(TEST_DIR)/test_local_array_rt.bin
	cmp $(TEST_DIR)/test_local_array.bin $(TEST_DIR)/test_local_array_rt.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_local_array.c -O2 --format asm -o $(TEST_DIR)/test_local_array_o2.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_local_array.c -O2 --format bin -o $(TEST_DIR)/test_local_array_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_local_array_o2.s -o $(TEST_DIR)/test_local_array_o2_rt.bin
	cmp $(TEST_DIR)/test_local_array_o2.bin $(TEST_DIR)/test_local_array_o2_rt.bin
	@echo "[9/10] (cont.) Testing .opt bitmask, cpus.tini gating & profile output blocks..."
	sed 's/\.opt 3/.opt 0/' tests/test_opt.s > $(TEST_DIR)/test_opt0.s
	sed 's/\.opt 3/.opt 1/' tests/test_opt.s > $(TEST_DIR)/test_opt1.s
	sed 's/\.opt 3/.opt 2/' tests/test_opt.s > $(TEST_DIR)/test_opt2.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_opt0.s --cpu 6502 -o $(TEST_DIR)/test_opt0.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_opt1.s --cpu 6502 -o $(TEST_DIR)/test_opt1.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_opt2.s --cpu 6502 -o $(TEST_DIR)/test_opt2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble tests/test_opt.s --cpu 6502 -o $(TEST_DIR)/test_opt3.bin
	@test `wc -c < $(TEST_DIR)/test_opt0.bin` -gt `wc -c < $(TEST_DIR)/test_opt1.bin` && test `wc -c < $(TEST_DIR)/test_opt1.bin` -gt `wc -c < $(TEST_DIR)/test_opt3.bin` && test `wc -c < $(TEST_DIR)/test_opt0.bin` -gt `wc -c < $(TEST_DIR)/test_opt2.bin` && test `wc -c < $(TEST_DIR)/test_opt2.bin` -gt `wc -c < $(TEST_DIR)/test_opt3.bin`
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble tests/test_cpus.s --cpu 65c02 -o $(TEST_DIR)/test_cpus_ok.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble tests/test_cpus.s --cpu rockwell -o $(TEST_DIR)/test_cpus_rockwell.bin
	@! $(BIN_RUN_PREFIX)$(TARGET_C) --assemble tests/test_cpus.s --cpu 2a03 -o $(TEST_DIR)/test_cpus_nes.bin 2>/dev/null
	@! $(BIN_RUN_PREFIX)$(TARGET_C) --assemble tests/test_cpus.s --profile nes -o $(TEST_DIR)/test_cpus_pnes.bin 2>/dev/null
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --profile nes --format asm -o $(TEST_DIR)/test_nes_asm.s
	@grep -q 'Profile Output Header' $(TEST_DIR)/test_nes_asm.s && grep -q 'Profile Output Footer' $(TEST_DIR)/test_nes_asm.s && grep -q 'FFFA' $(TEST_DIR)/test_nes_asm.s
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/test_nes_asm.s --cpu 2a03 -o $(TEST_DIR)/test_nes_asm.bin
	@test `wc -c < $(TEST_DIR)/test_nes_asm.bin` -eq 32768
	@echo "[10/10] Testing Zero-Page Binding (__zp, __at) & Native 8-Bit Evaluation..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format asm -o $(TEST_DIR)/test_zp.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format bin -o $(TEST_DIR)/test_zp.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_zp.c -O2 --format bin -o $(TEST_DIR)/test_zp_oc.bin
ifeq ($(HAVE_CX65)$(HAVE_CX65_ROM),11)
	@cp $(TEST_DIR)/test_zp.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
	@cp $(TEST_DIR)/test_zp_oc.bin _emu.bin; $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin; rc=$$?; rm -f _emu.bin; exit $$rc
else ifeq ($(HAVE_CX65),1)
	@echo "  [skip] cx65_os.bin ROM not found -- compile verified, skipping emulator run"
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo =================================================================
	@echo "ALL BUILDS AND TESTS (10/10) COMPLETED SUCCESSFULLY!"
	@echo =================================================================


# --- 65C02 Execution Validation (cx65 oracle) -----------------------------------
# Compiles selected tests + bench corpus with --cpu 65c02 and executes them
# on cx65 (65C02 core; its ROM at $D000+ does not collide with RAM code at
# $0800). Numeric println() output goes through COUT to the cx65 emulated
# screen (not host stdout), so computed values are validated by
# test_valid65's single-string V65OK print; other printing tests check
# their string prefixes + exit code. bench/ programs are pure compute
# with no console output, so they are exit-code smoke runs.
# test_libsrc is compile/round-trip only here: getchar() polls RDKEY and
# would block the emulator (it is not run under cx65 anywhere in `test`).
# _emu.bin copy: see the comment at the step-6 emulator runs in `test`.
valid65: $(TARGET_C) | $(TEST_DIR)
	@echo "[valid65] 65C02 execution validation (cx65 oracle)..."
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_basic.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin --cpu 65c02 -O2 -o $(TEST_DIR)/v65_basic_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_fib.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_pointers.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_pointers.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_struct.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format bin --cpu 65c02 -O2 -o $(TEST_DIR)/v65_struct_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_zp.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format bin --cpu 65c02 -O2 -o $(TEST_DIR)/v65_zp_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_valid65.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_check.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_valid65.c --format bin --cpu 65c02 -O2 -o $(TEST_DIR)/v65_check_o2.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_libsrc.c --format asm --cpu 65c02 -o $(TEST_DIR)/v65_libsrc.s
	$(BIN_RUN_PREFIX)$(TARGET_C) tests/test_libsrc.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_libsrc.bin
	$(BIN_RUN_PREFIX)$(TARGET_C) --assemble $(TEST_DIR)/v65_libsrc.s -o $(TEST_DIR)/v65_libsrc_rt.bin
	cmp $(TEST_DIR)/v65_libsrc.bin $(TEST_DIR)/v65_libsrc_rt.bin
	@for f in bench/01_hello bench/02_fmt_int bench/03_sieve bench/04_struct_idx bench/05_str_sort; do b=$$(basename $$f); $(BIN_RUN_PREFIX)$(TARGET_C) $$f.c --format bin --cpu 65c02 -o $(TEST_DIR)/v65_$${b}.bin || exit 1; $(BIN_RUN_PREFIX)$(TARGET_C) $$f.c --format bin --cpu 65c02 -O2 -o $(TEST_DIR)/v65_$${b}_o2.bin || exit 1; done
ifeq ($(HAVE_CX65)$(HAVE_CX65_ROM),11)
	@cp $(TEST_DIR)/v65_check.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 checksum (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "V65OK 80 55 150 100 52 25" || { echo "FAIL v65 checksum (--cpu 65c02) output (want: V65OK 80 55 150 100 52 25)"; exit 1; }; echo "  ok v65 checksum (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_check_o2.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 checksum -O2 (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "V65OK 80 55 150 100 52 25" || { echo "FAIL v65 checksum -O2 (--cpu 65c02) output (want: V65OK 80 55 150 100 52 25)"; exit 1; }; echo "  ok v65 checksum -O2 (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_basic.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 basic (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Result is:" || { echo "FAIL v65 basic (--cpu 65c02) output (want: Result is:)"; exit 1; }; echo "  ok v65 basic (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_basic_o2.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 basic -O2 (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Result is:" || { echo "FAIL v65 basic -O2 (--cpu 65c02) output (want: Result is:)"; exit 1; }; echo "  ok v65 basic -O2 (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_fib.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 fib (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Fibonacci of" || { echo "FAIL v65 fib (--cpu 65c02) output (want: Fibonacci of)"; exit 1; }; echo "  ok v65 fib (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_pointers.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 pointers (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Sum of array elements:" || { echo "FAIL v65 pointers (--cpu 65c02) output (want: Sum of array elements:)"; exit 1; }; echo "  ok v65 pointers (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_struct.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 struct (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Successfully loaded" || { echo "FAIL v65 struct (--cpu 65c02) output (exit-code run)"; exit 1; }; echo "  ok v65 struct (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_struct_o2.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 struct -O2 (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Successfully loaded" || { echo "FAIL v65 struct -O2 (--cpu 65c02) output (exit-code run)"; exit 1; }; echo "  ok v65 struct -O2 (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_zp.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 zp (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Successfully loaded" || { echo "FAIL v65 zp (--cpu 65c02) output (exit-code run)"; exit 1; }; echo "  ok v65 zp (--cpu 65c02)"
	@cp $(TEST_DIR)/v65_zp_o2.bin _emu.bin; out=$$($(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin 2>&1); rc=$$?; rm -f _emu.bin; printf '%s\n' "$$out"; [ $$rc -eq 0 ] || { echo "FAIL v65 zp -O2 (--cpu 65c02) exit $$rc"; exit 1; }; printf '%s' "$$out" | grep -q "Successfully loaded" || { echo "FAIL v65 zp -O2 (--cpu 65c02) output (exit-code run)"; exit 1; }; echo "  ok v65 zp -O2 (--cpu 65c02)"
	@for f in $(TEST_DIR)/v65_0*.bin; do cp $$f _emu.bin; $(TIMEOUT65) $(CX65) --rom $(CX65_ROM) --addr 0800 _emu.bin >/dev/null 2>&1; rc=$$?; rm -f _emu.bin; [ $$rc -eq 0 ] || { echo "FAIL $$f exit $$rc"; exit 1; }; echo "  ok $$f (exit-code run)"; done
	@echo "[valid65] ALL 65C02 EXECUTION CHECKS PASSED"
else ifeq ($(HAVE_CX65),1)
	@echo "  [skip] cx65_os.bin ROM not found -- 65c02 compile/round-trip verified, emulator runs skipped"
else
	@echo "  [skip] $(CX65) not found - 65c02 compile/round-trip verified, emulator runs skipped"
endif
.PHONY: all clean dist dist-dev dist-prod package test asm-audit valid65
