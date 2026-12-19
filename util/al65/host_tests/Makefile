# Host tests for the YUNZII AL65 vendor code (keyboards/smart_kb16) and for
# the parts of the port (keyboards/yunzii/al65) that do not touch hardware.
#
#   make -C util/al65/host_tests
#
# The vendor sources are compiled unchanged with the host compiler against the
# stubs in stubs/ (UART, timer, host driver, EEPROM, ADC, GPIO) and the real
# QMK report structs. The defines mirror the firmware build's (see
# .build/obj_smart_kb16_mk650_*/cflags.txt): the report layouts depend on them.

ROOT    := ../../..
KB      := $(ROOT)/keyboards/smart_kb16
PORT    := $(ROOT)/keyboards/yunzii/al65
BUILD   := build

CC      ?= cc
CFLAGS  ?= -O1 -g
CFLAGS  += -std=gnu11 -Wall -Wno-unused-variable -Wno-unused-but-set-variable \
           -fcommon -fsanitize=address,undefined -fno-omit-frame-pointer
DEFS    := -DNKRO_ENABLE -DEXTRAKEY_ENABLE -DMOUSEKEY_ENABLE -DMOUSE_SHARED_EP \
           -DRAW_ENABLE -DVIA_ENABLE
INC     := -Istubs -I. -I$(ROOT)/tmk_core/protocol -I$(ROOT)/quantum -I$(KB) -I$(KB)/mk650

COMMON  := check.c fakes.c

TESTS   := $(BUILD)/test_smart_ble $(BUILD)/test_battery $(BUILD)/test_module $(BUILD)/test_battery_level

.PHONY: test clean
test: $(TESTS)
	@status=0; for t in $(TESTS); do $$t || status=1; done; exit $$status

$(BUILD)/test_smart_ble: test_smart_ble.c $(COMMON) $(KB)/smart_ble.c $(wildcard stubs/*.h) check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -o $@ test_smart_ble.c $(COMMON) $(KB)/smart_ble.c

$(BUILD)/test_battery: test_battery.c $(COMMON) $(KB)/mk650/battery.c $(wildcard stubs/*.h) check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -o $@ test_battery.c $(COMMON) $(KB)/mk650/battery.c

$(BUILD)/test_module: test_module.c $(COMMON) $(PORT)/module.c $(PORT)/module.h $(wildcard stubs/*.h) check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -I$(PORT) -o $@ test_module.c $(COMMON) $(PORT)/module.c

$(BUILD)/test_battery_level: test_battery_level.c $(COMMON) $(PORT)/battery_level.c $(PORT)/battery_level.h check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -I$(PORT) -o $@ test_battery_level.c $(COMMON) $(PORT)/battery_level.c

clean:
	rm -rf $(BUILD)
