# 128 KB of flash; the default STM32F103 linker script is for 64 KB parts
MCU_LDSCRIPT = STM32F103xB

# Debug info in the ELF (the .bin is the same): util/al65/check_via_json.py
# reads the keycode numbers from it, and a debugger can use it.
DEBUG_ENABLE = yes

# LEDs: RGB Matrix (keys) and rgblight (underglow) with custom drivers that
# lighting.c composes into one WS2812 frame
SRC += lighting.c
WS2812_DRIVER_REQUIRED = yes
RGB_MATRIX_CUSTOM_KB = yes

# Bluetooth and 2.4 GHz through the wireless module on USART1 (module.c),
# as QMK's Bluetooth host (wireless.c)
BLUETOOTH_ENABLE = yes
BLUETOOTH_DRIVER = custom
UART_DRIVER_REQUIRED = yes
SRC += module.c wireless.c

# The battery (battery_monitor.c, battery_level.c) on QMK's battery feature
BATTERY_ENABLE = yes
BATTERY_DRIVER = custom
SRC += battery_level.c battery_monitor.c

# The sleep modes (sleep.c) and their RTC alarm (rtc_alarm.c)
SRC += sleep.c rtc_alarm.c
SRC += event_log.c
