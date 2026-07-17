CC       ?= cc
CFLAGS   := -std=c99 -Wall -Wextra -Werror -pedantic -g -Isrc
SANFLAGS := -fsanitize=address,undefined

CORE_SRCS := $(wildcard src/supervisor/*.c)
GUEST_SRCS := $(wildcard src/guest/*.c)
VM_SRCS   := $(wildcard src/vm/*.c)
SIM_SRCS  := $(wildcard src/emulator/*.c)
RING_SRCS :=   # empty until Phase 0 / 3b

HDRS := $(shell find src -name '*.h')
BIN  := build/sr08emu

.DEFAULT_GOAL := all
.PHONY: all test test-tools scan flash clean

all: $(BIN)

$(BIN): $(CORE_SRCS) $(GUEST_SRCS) $(VM_SRCS) $(SIM_SRCS) $(HDRS) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) $(SANFLAGS) -o $@ $(CORE_SRCS) $(GUEST_SRCS) $(VM_SRCS) $(SIM_SRCS)

VMTEST_SRCS := tests/vm_test.c tests/vm_stub_api.c $(VM_SRCS) \
               src/supervisor/loader.c src/supervisor/vm_guest.c

build/vm_test: $(VMTEST_SRCS) $(HDRS) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) $(SANFLAGS) -o $@ $(VMTEST_SRCS)

# The .cmds suites stage compiled scripts via the harness push_file verb;
# compile the fixtures fresh (plain python3, stdlib-only compiler).
LANG_PY  := $(wildcard tools/suota/sr08_suota/lang/*.py)
RBC_OUT  := $(patsubst examples/%.lua,build/%.rbc,$(wildcard examples/*.lua)) \
            $(patsubst tests/scripts/%.lua,build/tests/%.rbc,$(wildcard tests/scripts/*.lua))

build/%.rbc: examples/%.lua $(LANG_PY) tools/rbc_compile.py
	@mkdir -p build
	python3 tools/rbc_compile.py $< $@

build/tests/%.rbc: tests/scripts/%.lua $(LANG_PY) tools/rbc_compile.py
	@mkdir -p build/tests
	python3 tools/rbc_compile.py $< $@

test: $(BIN) build/vm_test $(RBC_OUT) test-tools
	@./build/vm_test
	@fail=0; \
	for t in tests/*.cmds; do \
		if $(BIN) < $$t >/dev/null 2>&1; then echo "PASS $$t"; \
		else echo "FAIL $$t"; fail=1; fi; \
	done; \
	exit $$fail

test-tools:
	@set -e; for t in tests/tools/*_test.py tests/tools/*_test.sh; do \
		[ -e "$$t" ] || continue; \
		case $$t in *.py) python3 $$t;; *.sh) sh $$t;; esac; \
		echo "PASS $$t"; \
	done

scan:
	uv run --project tools/suota sr08 scan

flash: ota
	uv run --project tools/suota sr08 push build/target/output.bin $(if $(RING),--device "$(RING)",) $(if $(FLASH_YES),--yes,)

clean:
	rm -rf build

include mk/target.mk
