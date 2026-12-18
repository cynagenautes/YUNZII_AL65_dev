# Host tests for the YUNZII AL65 vendor code (keyboards/smart_kb16).
#
#   make -C util/al65/host_tests
#
# The vendor sources are compiled unchanged with the host compiler against the
# stubs in stubs/ (UART, timer, host driver, EEPROM, ADC, GPIO) and the real
# QMK report structs. The defines mirror the firmware build's (see
# .build/obj_smart_kb16_mk650_*/cflags.txt): the report layouts depend on them.

ROOT    := ../../..
KB      := $(ROOT)/keyboards/smart_kb16
BUILD   := build

CC      ?= cc
CFLAGS  ?= -O1 -g
CFLAGS  += -std=gnu11 -Wall -Wno-unused-variable -Wno-unused-but-set-variable \
           -fcommon -fsanitize=address,undefined -fno-omit-frame-pointer
DEFS    := -DNKRO_ENABLE -DEXTRAKEY_ENABLE -DMOUSEKEY_ENABLE -DMOUSE_SHARED_EP \
           -DRAW_ENABLE -DVIA_ENABLE
INC     := -Istubs -I. -I$(ROOT)/tmk_core/protocol -I$(ROOT)/quantum -I$(KB) -I$(KB)/mk650

COMMON  := check.c fakes.c

TESTS   := $(BUILD)/test_smart_ble $(BUILD)/test_battery

.PHONY: test clean
test: $(TESTS)
	@status=0; for t in $(TESTS); do $$t || status=1; done; exit $$status

$(BUILD)/test_smart_ble: test_smart_ble.c $(COMMON) $(KB)/smart_ble.c $(wildcard stubs/*.h) check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -o $@ test_smart_ble.c $(COMMON) $(KB)/smart_ble.c

$(BUILD)/test_battery: test_battery.c $(COMMON) $(KB)/mk650/battery.c $(wildcard stubs/*.h) check.h
	@mkdir -p $(BUILD)
	$(CC) $(CFLAGS) $(DEFS) $(INC) -o $@ test_battery.c $(COMMON) $(KB)/mk650/battery.c

clean:
	rm -rf $(BUILD)
