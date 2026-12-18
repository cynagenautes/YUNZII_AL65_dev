# 128 KB of flash; the default STM32F103 linker script is for 64 KB parts
MCU_LDSCRIPT = STM32F103xB

# Debug info in the ELF (the .bin is the same): util/al65/check_via_json.py
# reads the keycode numbers from it, and a debugger can use it.
DEBUG_ENABLE = yes
