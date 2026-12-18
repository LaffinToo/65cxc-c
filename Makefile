# ==============================================================================
# Makefile - 65cxc-c (Small-C Compiler & $0300 Interactive Loader for 6502)
# ==============================================================================
# Build, test, and standalone release packaging
# Targets:
#   all       - Build build/bin/cxc-c and build/bin/cxc-loader (default)
#   test      - Run verification suite into build/tests
#   asm-audit - Emit raw vs. -O2 assembly for tests/ & examples/ into build/asm_audit
#   dist      - Package dev and prod tarballs into ../release
#   dist-dev  - Package clean source/dev archive
#   dist-prod - Package compiled binaries and docs archive
#   clean     - Remove build artifacts and stray legacy outputs
# ==============================================================================

# --- Toolchain & Project Metadata ---------------------------------------------
CC ?= gcc
CFLAGS ?= -std=c99 -Wall -Wextra -Wno-stringop-truncation -O2 -Iinclude -Iinclude/cxc -D_DEFAULT_SOURCE
CFLAGS += $(EXTRA_CFLAGS)
PROJECT ?= 65cxc-c
VERSION ?= 1.11.0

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

# --- Directories & Output Targets ---------------------------------------------
BUILD_DIR ?= build
BIN_DIR = $(BUILD_DIR)/bin
OBJ_DIR = $(BUILD_DIR)/obj
TEST_DIR = $(BUILD_DIR)/tests
ASM_AUDIT_DIR = $(BUILD_DIR)/asm_audit
RELEASE_DIR ?= ../release

TARGET_C = $(BIN_DIR)/cxc-c$(EXE)
TARGET_LOADER = $(BIN_DIR)/cxc-loader$(EXE)

# --- Sources & Object Mapping -------------------------------------------------
COMMON_SRCS = src/c_lexer.c \
              src/c_parser.c \
              src/clcl_ourohash65.c \
              src/clcl_poolmem65.c \
              src/clcl_symbols65.c \
              src/cxc_packet.c \
              src/cxc_symbols.c \
              src/cxc_target_6502.c \
              src/cxc_optimizer.c \
              src/c_preprocessor.c

C_SRCS = src/main.c $(COMMON_SRCS)
LOADER_SRCS = src/loader_host.c

C_OBJS = $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(C_SRCS))
LOADER_OBJS = $(patsubst src/%.c,$(OBJ_DIR)/%.o,$(LOADER_SRCS))
HEADERS = $(wildcard include/*.h) $(wildcard include/*/*.h)

# --- Audit Sources & Output Mapping -------------------------------------------
AUDIT_EXCLUDE = tests/test_fallback.c tests/test_fallback_quotes.c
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
	tar -czf $(RELEASE_DIR)/$(PROJECT)-prod-$(VERSION)-$(PLATFORM).tar.gz -C $(BIN_DIR) cxc-c$(EXE) cxc-loader$(EXE) -C ../.. docs README.md LICENSE inc_cxcc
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
		if $(RUN_PREFIX)$(TARGET_C) "$$f" --format asm -o "$${base}.s" >/dev/null 2>&1 && \
		   $(RUN_PREFIX)$(TARGET_C) "$$f" --format asm -O2 -o "$${base}.opt.s" >/dev/null 2>&1; then \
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
	$(RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm -o $(TEST_DIR)/test_basic.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format bin -o $(TEST_DIR)/test_basic.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format dos33 -o $(TEST_DIR)/test_basic.b
	@echo [2/10] Testing test_fib.c with cxc-c...
	$(RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format asm -o $(TEST_DIR)/test_fib.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format bin -o $(TEST_DIR)/test_fib.bin
	@echo [3/10] Testing test_pointers.c with cxc-c...
	$(RUN_PREFIX)$(TARGET_C) tests/test_pointers.c --format asm -o $(TEST_DIR)/test_pointers.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_pointers.c --format bin -o $(TEST_DIR)/test_pointers.bin
	@echo "[4/10] Testing cxc-c Optimizer (-O2) on test_basic.c and test_fib.c..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_basic.c --format asm -o $(TEST_DIR)/test_basic_opt.s -O2
	$(RUN_PREFIX)$(TARGET_C) tests/test_fib.c --format asm -o $(TEST_DIR)/test_fib_opt.s -O2
	@echo "[5/10] Testing Page 3 (\$0300) Interactive Loader Companion..."
	$(RUN_PREFIX)$(TARGET_LOADER) --batch tests/test_basic.c
	@echo "[6/10] Testing Self-Relocatable (--reloc) Binaries (\$0800, \$1500, \$3000)..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --reloc --org 0x0800 -o $(TEST_DIR)/test_reloc.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_reloc.c -O2 --reloc --org 0x0800 -o $(TEST_DIR)/test_reloc_oc.bin
ifeq ($(HAVE_CX65),1)
	$(CX65) --addr 0800 $(TEST_DIR)/test_reloc.bin
	$(CX65) --addr 1500 $(TEST_DIR)/test_reloc.bin
	$(CX65) --addr 3000 $(TEST_DIR)/test_reloc.bin
	$(CX65) --addr 2000 $(TEST_DIR)/test_reloc_oc.bin
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo "[7/10] Testing ROM Target (--rom, 12 KB, Hardware Vectors) and Routine Mode (--routine)..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_rom.c --rom --rom-size 12k -o $(TEST_DIR)/test_rom.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_rom.c --rom --rom-size 12k --format asm -o $(TEST_DIR)/test_rom.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --routine -o $(TEST_DIR)/test_routine.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_reloc.c --routine --format asm -o $(TEST_DIR)/test_routine.s
	@echo "[8/10] Testing C Struct Definition and Member Access (cxc-c)..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format asm -o $(TEST_DIR)/test_struct.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_struct.c --format bin -o $(TEST_DIR)/test_struct.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_struct.c -O2 --format bin -o $(TEST_DIR)/test_struct_oc.bin
ifeq ($(HAVE_CX65),1)
	$(CX65) --addr 0800 $(TEST_DIR)/test_struct.bin
	$(CX65) --addr 0800 $(TEST_DIR)/test_struct_oc.bin
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo "[9/10] Testing Inline 6502 Assembly (asm, __asm__) & Stream Pipeline..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_inline_asm.c --format asm -o $(TEST_DIR)/test_inline_asm.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_inline_asm.c --format bin -o $(TEST_DIR)/test_inline_asm.bin
	@echo "[10/10] Testing Zero-Page Binding (__zp, __at) & Native 8-Bit Evaluation..."
	$(RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format asm -o $(TEST_DIR)/test_zp.s
	$(RUN_PREFIX)$(TARGET_C) tests/test_zp.c --format bin -o $(TEST_DIR)/test_zp.bin
	$(RUN_PREFIX)$(TARGET_C) tests/test_zp.c -O2 --format bin -o $(TEST_DIR)/test_zp_oc.bin
ifeq ($(HAVE_CX65),1)
	$(CX65) --addr 0800 $(TEST_DIR)/test_zp.bin
	$(CX65) --addr 0800 $(TEST_DIR)/test_zp_oc.bin
else
	@echo "  [skip] $(CX65) not found — compile verified, skipping emulator run"
endif
	@echo =================================================================
	@echo "ALL BUILDS AND TESTS (10/10) COMPLETED SUCCESSFULLY!"
	@echo =================================================================

.PHONY: all clean dist dist-dev dist-prod package test asm-audit