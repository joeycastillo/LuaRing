CC       ?= cc
CFLAGS   := -std=c99 -Wall -Wextra -Werror -pedantic -g -Isrc
SANFLAGS := -fsanitize=address,undefined

CORE_SRCS := $(wildcard src/supervisor/*.c)
GUEST_SRCS := $(wildcard src/guest/*.c)
SIM_SRCS  := $(wildcard src/hal/sim/*.c) $(wildcard src/emulator/*.c)
RING_SRCS :=   # empty until Phase 0 / 3b

HDRS := $(shell find src -name '*.h')
BIN  := build/sr08emu

.PHONY: all test clean

all: $(BIN)

$(BIN): $(CORE_SRCS) $(GUEST_SRCS) $(SIM_SRCS) $(HDRS) Makefile
	@mkdir -p build
	$(CC) $(CFLAGS) $(SANFLAGS) -o $@ $(CORE_SRCS) $(GUEST_SRCS) $(SIM_SRCS)

test: $(BIN)
	@fail=0; \
	for t in tests/*.cmds; do \
		if $(BIN) < $$t >/dev/null 2>&1; then echo "PASS $$t"; \
		else echo "FAIL $$t"; fail=1; fi; \
	done; \
	exit $$fail

clean:
	rm -rf build
