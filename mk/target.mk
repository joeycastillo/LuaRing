# Cross-build of the SR08 target firmware (recipe from Phase 0, sources
# restructured to src/target/ in Phase 1b; see docs/build-toolchain.md).
# Usage: make target | make ota  [LTO=0]

TCROSS   := arm-none-eabi-
TCC      := $(TCROSS)gcc
TOBJCOPY := $(TCROSS)objcopy
TSIZE    := $(TCROSS)size

FW       := Firmware_src
TBUILD   := build/target

# The whole image budget: code + data, copied into SysRAM at boot. No XIP.
SIZE_BUDGET := 82524
# Room reserved for the Phase 5 VM -- stays 0 until there is a MEASURED number.
VM_RESERVE  ?= 0

# LTO is what ATC's .cproject uses; LTO=0 is the escape hatch if GCC 13's LTO
# misbehaves with the SDK (any use must be documented in docs/build-toolchain.md).
LTO ?= 1

include mk/target-sources.mk
include mk/target-includes.mk

TLDSCRIPT := $(TBUILD)/ldscript_DA14585_586.lds

TARCHFLAGS := -mcpu=cortex-m0 -mthumb
TOPTFLAGS  := -Os -g3 $(if $(filter 1,$(LTO)),-flto)

TCFLAGS := $(TARCHFLAGS) $(TOPTFLAGS) -std=c99 -Wall -fmessage-length=0 \
  -ffunction-sections -fdata-sections -MMD -MP \
  $(addprefix -I,$(TARGET_INCS)) \
  -include src/target/config/da1458x_config_basic.h \
  -include src/target/config/da1458x_config_advanced.h \
  -include src/target/config/user_config.h

# make target CANARY=1: the console-canary image -- custs1 TUs compiled and
# registered, but the profile add takes the breaker-skip path (proves the new
# boot path AND the skip continuation on hardware before the service goes live).
# The stamp file forces the flavor-carrying TU to rebuild when CANARY flips
# (same-second touches otherwise leave the stale .o in the link -- observed).
ifeq ($(CANARY),1)
TCFLAGS += -DSR08_CONSOLE_FORCE_SKIP
TCANARY_STAMP := $(TBUILD)/.canary-on
else
TCANARY_STAMP := $(TBUILD)/.canary-off
endif

$(TCANARY_STAMP):
	@mkdir -p $(TBUILD)
	@rm -f $(TBUILD)/.canary-* $(TBUILD)/obj/src/target/user_proxr.o
	@touch $@

$(TBUILD)/obj/src/target/user_proxr.o: $(TCANARY_STAMP)

TASFLAGS := $(TARCHFLAGS) -g3 -x assembler-with-cpp

TLDFLAGS := $(TARCHFLAGS) $(TOPTFLAGS) \
  --specs=nano.specs --specs=nosys.specs \
  -T $(TLDSCRIPT) \
  -L $(FW)/sdk/common_project_files/misc \
  -L $(FW)/sdk/platform/system_library/output/Keil_5 \
  -Wl,--gc-sections -Wl,--no-wchar-size-warning \
  -Wl,-Map=$(TBUILD)/prox_reporter.map

TOBJS := $(addprefix $(TBUILD)/obj/,$(addsuffix .o,$(basename $(TARGET_SRCS))))

.PHONY: target target-objs ota target-clean

target: $(TBUILD)/prox_reporter.bin
	tools/size_gate.sh $< $(SIZE_BUDGET) $(VM_RESERVE) $(TBUILD)/prox_reporter.map 0x07FD3000

target-objs: $(TOBJS)

$(TLDSCRIPT): $(FW)/sdk/common_project_files/ldscripts/ldscript_DA14585_586.lds.S
	@mkdir -p $(dir $@)
	$(TCC) -I src/target/config -I $(FW)/sdk/common_project_files -E -P -c $< -o $@

$(TBUILD)/obj/%.o: %.c
	@mkdir -p $(dir $@)
	$(TCC) $(TCFLAGS) -c $< -o $@

$(TBUILD)/obj/%.o: %.S
	@mkdir -p $(dir $@)
	$(TCC) $(TASFLAGS) -c $< -o $@

$(TBUILD)/prox_reporter.elf: $(TOBJS) $(TLDSCRIPT) $(FW)/sdk/common_project_files/misc/da14585_symbols.lds
	$(TCC) $(TLDFLAGS) -o $@ $(TOBJS) -l:da14585_586.lib
	$(TSIZE) $@

$(TBUILD)/prox_reporter.bin: $(TBUILD)/prox_reporter.elf
	$(TOBJCOPY) -O binary $< $@

ota: target
	python3 tools/make_bin_ota.py $(TBUILD)/prox_reporter.bin -o $(TBUILD)/output.bin
	@ls -l $(TBUILD)/output.bin

target-clean:
	rm -rf $(TBUILD)

-include $(TOBJS:.o=.d)
