# AL65 firmware tests without hardware

Four layers, cheapest first. CI (`.github/workflows/al65_firmware.yml`) runs
all of them on every push that touches the firmware.

| Layer | Command | Checks | Time |
|---|---|---|---|
| Build + VIA | `make smart_kb16/mk650:via SKIP_GIT=yes` then `uv run --no-project python util/al65/check_via_json.py` | builds with no warnings; the VIA JSON matches the build | 15 s |
| Vendor code host tests | `make -C util/al65/host_tests` | `keyboards/smart_kb16/smart_ble.c` (UART protocol to the wireless module) and `mk650/battery.c`, compiled unchanged against stubs | 5 s |
| QMK unit tests | `make test:all SKIP_GIT=yes -j$(nproc)` | QMK's googletest suites (tap-hold, combos, ...) on this tree's `quantum/` | 2.5 min |
| Renode | `RENODE=/path/to/renode util/al65/renode/run.sh [elf]` | the real ELF booted on an emulated STM32F103: what reaches the wireless module on USART1 | 1 min |

## Vendor code host tests

`util/al65/host_tests/` builds `smart_ble.c` and `battery.c` with the host
compiler (`-fsanitize=address,undefined`), the real QMK report structs and the
same feature defines as the firmware. Fakes record every byte written to the
UART, queue the bytes the module sends, and stand in for the timer, EEPROM,
raw HID, ADC and GPIO. The struct sizes the frames depend on are asserted and
were checked against the firmware ELF.

Covered: keyboard / NKRO / consumer / mouse frames, the 6KRO frame for usages
from 0x78 up, module wake-up and start / pair / stop commands per mode, the
battery frame, the parser for what the module sends (connection state, host
LEDs, 2.4G suspend, resync after noise), the module-update relay to raw HID,
the battery percentage curve, charge state debouncing and the slow-moving
reported level.

`KNOWN BUG` lines are vendor behaviour that is wrong but left as is for now;
they do not fail the run, and fail it once fixed so the test gets updated:

- mouse movement and wheel starting from rest are never sent over BT / 2.4G:
  `ap2_ble_mouse()` calls `has_mouse_report_changed(last, new)`, QMK's
  signature is `(new, old)`
- the module-update relay pads the 64-byte raw HID packet with 0xFF only up to
  `64 - len`, the last `len` bytes stay 0x00
- `batt_level()`: a reading of exactly `BATT_OFF` keeps the previous percentage

## QMK unit tests

The vendor changes in `quantum/eeconfig.c` and `quantum/keyboard.c` are
wrapped in `#ifdef KEYBOARD_smart_kb16` (defined by the keyboard build only),
so the test builds compile upstream QMK there. The firmware is byte for byte
the same.

## Renode

Renode's `stm32f103.repl` has the CPU, NVIC, GPIO, USART, timers and DMA, not
USB. `run.sh` adds what the firmware needs to reach its main loop:

- `models/rcc_cfgr.py`: clock switch status follows the switch request
- `models/dwt.py`: a cycle counter for ChibiOS polled delays (`wait_us`)
- `models/adc.py`: ADC1 with fixed readings (battery about 3.9 V, 76 %)
- tags: LSI ready, RTC synchronised, 128 KB flash size signature
- 0xDEADBEEF at 0x080000F0: `encode_boot()` (`smart.c`) hangs unless the
  vendor bootloader's marker is there (so does real hardware with another
  bootloader)
- `ICSR.RETTOBASE` is not modelled, so ChibiOS would never switch threads on
  interrupt exit: `run.sh` patches the check in `__port_irq_epilogue` in the
  simulator's memory (not the ELF) to test `EXC_RETURN` instead
- key A (matrix [2,1]) wired so it can be pressed from the script

Scenarios (expected USART1 bytes are spelled out in `run.sh`):

- `bt`: BT switch position: 60 wake-up bytes and the "YUNZII AL65 BT1" start
  command twice; after the module reports "connected", the battery frame
  (`55 02 09 4C`), then an NKRO frame with A pressed and one with nothing
- `24g`: 2.4G switch position: start command for mode 4
- `usb`: USB switch position: the module stop command
- `24g-sleep`: 2.4G; the dongle reports the PC asleep, the firmware stops the
  module and enters STOP mode, pressing A wakes it through EXTI, it restarts
  the module and the dongle reports connected again. Nothing may be sent then.
  master taps KC_F24 there and reports `known` (#4, fixed on
  `claude/remove-wake-f24-tap`); a scenario reported `known` does not fail

A scenario can name the output of a known bug: it is reported as `known`
without failing, and turns `ok` once the fix lands (then drop the known output
from `run.sh`).

Not covered anywhere without hardware: USB (enumeration, suspend / wakeup,
VIA over raw HID), the LED chain timing, the wireless module itself and the
clone MCU's own quirks.
