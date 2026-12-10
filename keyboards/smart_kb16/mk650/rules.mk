MCU_LDSCRIPT = STM32F103xB

DEFERRED_EXEC_ENABLE = yes
UART_DRIVER_REQUIRED = yes

# The default keymap is the product keymap, configured with VIA.
VIA_ENABLE = yes
OPT_DEFS += -DCORTEX_ENABLE_WFI_IDLE=TRUE

SRC +=  analog.c \
		smart_ble.c \
		smart.c\
		adc.c\
		battery.c\
		rtc.c\
		rgblight_custom.c


