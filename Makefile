.DEFAULT_GOAL := all
TC32 ?= tc32
CC := $(TC32)-elf-gcc
LD := $(TC32)-elf-ld
SDK_PATH := tl_zigbee_sdk
OUT_PATH := out
NAME := BG-BLINDV1_1.0.03
ELF := out/$(NAME).elf
BIN := bin/$(NAME).bin
INCLUDE_PATHS := -Isrc $(addprefix -I$(SDK_PATH)/,apps/common platform proj/common proj/drivers proj platform/chip_8258 zigbee/common/includes zigbee/zbapi zigbee/bdb/includes zigbee/gp zigbee/zcl zigbee/ota zbhci)
BOOT_FLAG := -DMCU_CORE_8258 -DMCU_STARTUP_8258
GCC_FLAGS := -ffunction-sections -fdata-sections -Wall -O2 -fpack-struct -fshort-enums -finline-small-functions -std=gnu99 -fshort-wchar -fms-extensions -DEND_DEVICE=1 -DMCU_CORE_8258=1
ifneq ($(MAKECMDGOALS),test)
include $(addprefix make/,$(addsuffix .mk,zdo zcl wwah ss ota mac gp common bdb aps af zbhci proj platformS div_mod platform))
endif
OBJS += out/zigbee/zcl/zcl_reporting.o out/apps/common/main.o out/apps/common/factory_reset.o $(patsubst %.c,out/%.o,$(wildcard src/*.c))
out/apps/common/%.o: $(SDK_PATH)/apps/common/%.c
	@$(CC) $(GCC_FLAGS) $(INCLUDE_PATHS) -c -o $@ $<
out/src/%.o: src/%.c
	$(CC) $(GCC_FLAGS) $(INCLUDE_PATHS) -c -o $@ $<
$(OBJS): $(wildcard src/*.h) Makefile | dirs
.PHONY: all dirs clean test
dirs:
	@mkdir -p bin $(sort $(dir $(OBJS)))
out/blind.link: $(SDK_PATH)/platform/boot/8258/boot_8258.link Makefile | dirs
	sed -e "s/_stack_end_ = 0x850000/_stack_end_ = 0x84ff00/" -e '$$i\    .sws_mailbox 0x84ff00 (NOLOAD) : { KEEP(*(.sws_mailbox)) }\n    ASSERT(SIZEOF(.sws_mailbox) == 256, "SWS mailbox")' $< > $@
$(ELF): $(OBJS) out/blind.link
	$(LD) --gc-sections -Map out/app.map -L $(SDK_PATH)/zigbee/lib/tc32 -L $(SDK_PATH)/platform/lib -L $(SDK_PATH)/platform/tc32 -T out/blind.link -o $@ $(OBJS) -lzb_ed -ldrivers_8258
	$(TC32)-elf-size $@
$(BIN): $(ELF)
	$(TC32)-elf-objcopy -O binary $< $@
	python3 tools/tl_check_fw.py $@
all: $(BIN)
	python3 pack.py $(BIN)
clean:
	rm -rf out
test:
	@mkdir -p out
	gcc -std=c99 -Isrc -Wall -Wextra -Werror -fsanitize=address,undefined -no-pie tests/test.c src/protocol.c -o out/test
	./out/test

# Native regression test with the real Telink ZCL dispatcher and simulated radio.
.PHONY: test-zcl
test-zcl:
	@mkdir -p out
	gcc -std=gnu99 -O1 -fpack-struct -fshort-enums -fms-extensions -fno-builtin -no-pie -ffunction-sections -fdata-sections -Wl,--gc-sections -DEND_DEVICE=1 -DMCU_CORE_8258=1 $(INCLUDE_PATHS) -Wno-int-to-pointer-cast -Wno-pointer-to-int-cast tests/zcl_pool.c $(SDK_PATH)/zigbee/zcl/zcl.c -o out/test-zcl
	./out/test-zcl
