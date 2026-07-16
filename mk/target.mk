# Phase 0 -- cross-build ATC's prox_reporter firmware for the SR08 ring.
# Recipe extracted from the Eclipse .cproject (DA14585 configuration);
# see docs/build-toolchain.md. Usage: make target | make ota  [LTO=0]

TCROSS   := arm-none-eabi-
TCC      := $(TCROSS)gcc
TOBJCOPY := $(TCROSS)objcopy
TSIZE    := $(TCROSS)size

FW       := Firmware_src
TPROJ    := $(FW)/projects/target_apps/ble_examples/prox_reporter
TBUILD   := build/target

# The whole image budget: code + data, copied into SysRAM at boot. No XIP.
SIZE_BUDGET := 82524
# Room reserved for the Phase 5 VM -- stays 0 until there is a MEASURED number.
VM_RESERVE  ?= 0

# LTO is what ATC's .cproject uses; LTO=0 is the escape hatch if GCC 13's LTO
# misbehaves with the SDK (any use must be documented in docs/build-toolchain.md).
LTO ?= 1

include mk/generated/target-sources.mk
include mk/generated/target-includes.mk

TLDSCRIPT := $(TBUILD)/ldscript_DA14585_586.lds

TARCHFLAGS := -mcpu=cortex-m0 -mthumb
TOPTFLAGS  := -Os -g3 $(if $(filter 1,$(LTO)),-flto)

TCFLAGS := $(TARCHFLAGS) $(TOPTFLAGS) -std=c99 -Wall -fmessage-length=0 \
  -ffunction-sections -fdata-sections -MMD -MP \
  $(addprefix -I,$(TARGET_INCS)) \
  -include $(TPROJ)/src/config/da1458x_config_basic.h \
  -include $(TPROJ)/src/config/da1458x_config_advanced.h \
  -include $(TPROJ)/src/config/user_config.h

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
	tools/size_gate.sh $< $(SIZE_BUDGET) $(VM_RESERVE)

target-objs: $(TOBJS)

$(TLDSCRIPT): $(FW)/sdk/common_project_files/ldscripts/ldscript_DA14585_586.lds.S
	@mkdir -p $(dir $@)
	$(TCC) -I $(TPROJ)/src/config -I $(FW)/sdk/common_project_files -E -P -c $< -o $@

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
