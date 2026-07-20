# sr16/Makefile
CC         ?= cc
ARMCC      ?= arm-none-eabi-gcc
ARMOBJCOPY ?= arm-none-eabi-objcopy
ARMFLAGS = -mcpu=cortex-m0plus -mthumb -Os -ffunction-sections -fdata-sections \
           -ffreestanding -fno-builtin -I explorer
BUILD = build

.PHONY: test blob patch clean
test: | $(BUILD)
	$(CC) -std=c99 -Wall -Wextra -I explorer -o $(BUILD)/t_handler \
	  tests/test_explorer_handler.c explorer/explorer_handler.c && $(BUILD)/t_handler
	@for t in tests/test_*.py; do echo "== $$t"; python3 "$$t" || exit 1; done

$(BUILD):
	mkdir -p $(BUILD)

blob: | $(BUILD)
	$(ARMCC) $(ARMFLAGS) -nostdlib -Wl,--gc-sections -T explorer/par2860.ld \
	  explorer/explorer_target.c explorer/explorer_handler.c -o $(BUILD)/explorer_blob.elf
	$(ARMOBJCOPY) -O binary $(BUILD)/explorer_blob.elf $(BUILD)/explorer_blob.bin

patch: blob
	python3 tools/patch_image.py tests/fixtures/ring_2.5.5.bin $(BUILD)/explorer_blob.bin $(BUILD)/ring_2.5.5_explorer.bin
	python3 tools/verify_patch.py tests/fixtures/ring_2.5.5.bin $(BUILD)/ring_2.5.5_explorer.bin

# diagnostic build: explorer + display STEP->TEST (proves OTA delivery on-screen)
patch-marker: blob
	python3 tools/patch_image.py --mark tests/fixtures/ring_2.5.5.bin $(BUILD)/explorer_blob.bin $(BUILD)/ring_2.5.5_explorer_mark.bin
	python3 tools/verify_patch.py --mark tests/fixtures/ring_2.5.5.bin $(BUILD)/ring_2.5.5_explorer_mark.bin

clean:
	rm -rf $(BUILD)
