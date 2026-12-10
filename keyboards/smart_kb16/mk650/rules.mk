MCU_LDSCRIPT = STM32F103xB

DEFERRED_EXEC_ENABLE = yes
UART_DRIVER_REQUIRED = yes
OPT_DEFS += -DCORTEX_ENABLE_WFI_IDLE=TRUE

SRC +=  analog.c \
		smart_ble.c \
		smart.c\
		adc.c\
		battery.c\
		rtc.c\
		rgblight_custom.c

# Debug build that logs the UART traffic with the wireless module to the
# console, see smart_ble_sniff.c. On by default on this debug branch only;
# build with SMART_BLE_SNIFF=no for the normal firmware.
SMART_BLE_SNIFF ?= yes
ifeq ($(strip $(SMART_BLE_SNIFF)), yes)
    OPT_DEFS += -DSMART_BLE_SNIFF
    SRC += smart_ble_sniff.c
    EXTRALDFLAGS += -Wl,--wrap=uart_write,--wrap=uart_transmit,--wrap=uart_read
endif

