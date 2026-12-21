# AL65 firmware tests without hardware

Four layers, cheapest first. CI (`.github/workflows/al65_firmware.yml`) runs
all of them on every push that touches the firmware.

The firmware is being ported to current QMK (`keyboards/yunzii/al65`, issue
#13), in stages. The vendor firmware (`keyboards/smart_kb16`) stays in the
tree as the reference: its host tests still run, and the Renode scenarios
spell out what it does, so the port is checked against the same
expectations as it gets there. The vendor firmware itself no longer builds
on this QMK; build it from `master` before the port lands.

| Layer | Command | Checks | Time |
|---|---|---|---|
| Build + VIA | `make yunzii/al65:default SKIP_GIT=yes` then `uv run --no-project python util/al65/check_via_json.py` | builds with no warnings; the VIA JSON (`keyboards/yunzii/al65/al65_via.json`) matches the build | 15 s |
| Host tests | `make -C util/al65/host_tests` | the vendor's `keyboards/smart_kb16/smart_ble.c` (UART protocol to the wireless module) and `mk650/battery.c`, compiled unchanged against stubs, and the port's `keyboards/yunzii/al65/module.c` against the same bytes | 5 s |
| QMK unit tests | `make test:all SKIP_GIT=yes -j$(nproc)` | QMK's googletest suites (tap-hold, combos, ...) on this tree's `quantum/` | 2.5 min |
| Renode | `RENODE=/path/to/renode util/al65/renode/run.sh [elf]` | the real ELF booted on an emulated STM32F103: the keyboard reports, and what reaches the wireless module on USART1 | 3 min |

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

The port's `module.c` (test_module.c) is held to the bytes the vendor
firmware sends; on top, it is tested for what the port changes: frames go
out from a queue at the module's pace (8 ms Bluetooth, 2 ms 2.4 GHz) without
stopping the caller (#6), queued reports are dropped when the link changes
and the keys from 0x78 up are sent again after a reconnect (#20), mouse
movement from rest is sent (the vendor's bug above).

## QMK unit tests

Everything outside `keyboards/`, `util/al65/` and `.github/` is QMK master:
the vendor's changes to the core were dropped with the merge. The one
change since: `tmk_core/protocol/usb_descriptor.h` lets a keyboard set
`RAW_EPSIZE` (`#ifndef`), for the AL65's 64-byte raw HID (module firmware
update relay, issue #8).

## Renode

Renode's `stm32f103.repl` has the CPU, NVIC, GPIO, USART, timers and DMA, not
USB. `run.sh` adds what the firmware needs to reach its main loop:

- `models/rcc_cfgr.py`: clock switch status follows the switch request
- `models/dwt.py`: a cycle counter for ChibiOS polled delays (`wait_us`)
- `models/adc.py`: ADC1 with fixed readings (battery about 3.9 V, 76 %;
  a scenario can set another one, see the top of the file),
  read polled (the vendor firmware) or through DMA (ChibiOS' ADC driver, the
  port): then the model writes the readings to the memory DMA1 channel 1
  points at, sets its flags and raises its interrupt
- `models/dma.py`: DMA1's registers (no transfers of its own)
- tags: LSI ready, RTC synchronised, 128 KB flash size signature
- the settings storage starts blank (0xFF) at `0x0807E000`, where both
  firmwares put it (#19)
- 0xDEADBEEF at 0x080000F0: `encode_boot()` (`smart.c`) hangs unless the
  vendor bootloader's marker is there (so does real hardware with another
  bootloader)
- `ICSR.RETTOBASE` is not modelled, so ChibiOS would never switch threads on
  interrupt exit: `run.sh` patches the check in `__port_irq_epilogue` in the
  simulator's memory (not the ELF) to test `EXC_RETURN` instead
- key A (matrix [2,1]) wired so it can be pressed from the script, its row
  also to EXTI line 2 (the GPIO model does not pass inputs on to EXTI), so a
  key edge ends STOP mode
- Q (matrix [1,1]) and Fn (matrix [4,9]) wired the same way: Fn+Q is
  `AL_BT1`

Scenarios (expected USART1 bytes are spelled out in `run.sh`, as the vendor
firmware sends them):

- `boot`: USB switch position: no fault while booting, and pressing and
  releasing A hands the host driver a keyboard report with A, then an empty
  one (hooks on `host_keyboard_send` / `host_nkro_send` log their argument;
  USB itself is not there). Does not look at the wireless module
- `leds` (the port only, it hooks its WS2812 driver): a second after boot,
  the last frame sent to the LED chain has key and underglow LEDs lit by the
  default effects, LEDs 148-152 copy underglow LEDs 27, 26, 25, 24, 24 (the
  vendor's mapping of the end of the strip) and the LED power (A7) is on- `bt`: BT switch position: 60 wake-up bytes and the "YUNZII AL65 BT1" start
  command twice; after the module reports "connected", the battery frame
  (`55 02 09 4C`), then an NKRO frame with A pressed and one with nothing
- `24g`: 2.4G switch position: start command for mode 4
- `usb`: USB switch position: the module stop command
- `24g-sleep`: 2.4G; the dongle reports the PC asleep, the firmware stops the
  module and enters STOP mode. A 1 ms bounce on a row must not wake it
  (`key_debounce()` goes back to sleep when the interrupt came from the matrix
  and no key is down); pressing A wakes it, it restarts the module and the
  dongle reports connected again. Nothing may be sent then (the vendor code
  tapped KC_F24 there, #4)
- `bt-idle-sleep`: Bluetooth, connected, idle past the 10 minute limit (the
  script moves the idle timestamp back): first-level sleep, STOP mode with the
  module left on. Pressing A wakes it and A is sent. Idle again, the RTC alarm
  interrupt wakes it instead (raised by hand, the RTC is not modelled): the
  firmware goes on to the second-level sleep and stops the module
- `bt-hold-idle`: Bluetooth, connected. Typing, a key every 1.5 s: no
  keep-alive bytes (every report puts them 8 s off, as in the vendor
  firmware). Then A held down while the idle limit passes (moved from the
  script relative to the press, with the keep-alive count used up just
  before): no sleep, the count starts over and the keep-alive bytes go out
  8 s after the press, and the release of A is sent (the vendor firmware
  looked at the matrix; QMK's activity time only moves when the matrix
  changes, #43). Idle with no key down, it sleeps as before
- `usb-low-battery`: USB position, USB power, and the battery reads 0 % at
  boot: no second-level sleep, the keyboard stays on the bus and A is sent
  (#44)
- `bt-host-key`: Bluetooth, Fn+Q (`AL_BT1`) held 3 s: the pair command.
  Fn+Q held while the switch goes to USB, and on past the 3 s: the module
  is stopped and no pair command follows (#45)
- `bt-host-key-late`: the same with the switch moved 10 ms before the 3 s
  are up, inside the 20 ms the switch has to hold before it counts: stopped,
  no pair command first
- `bt-host-key-chatter`: the same with the switch bouncing between USB and
  Bluetooth when the 3 s are up (2 ms / 15 ms, never the 20 ms), then on
  USB: stopped, no pair command first

`SCENARIOS="boot usb"` runs only those. CI runs them all on the port
(`RENODE_SCENARIOS` in the workflow): since stage 4 it does what the vendor
firmware does in every one of them.

Every scenario must run to its end: the script logs a mark after its last
line, and a log without it fails, so that a Renode that stopped half way
(out of memory, say) does not pass a phase that expects nothing.

A line `phase` in a scenario starts a new capture, so the expected output can
say when something is sent, not only what (`a | | b`: nothing in the second
phase).

A scenario can name the output of a known bug: it is reported as `known`
without failing, and turns `ok` once the fix lands (then drop the known output
from `run.sh`). None at the moment.

In the emulator any interrupt ends `WFI`, also in STOP mode, where the real
MCU only wakes on EXTI lines: do not send module bytes to a sleeping keyboard
in a scenario and take the result for a wake-up by key.

## Settings storage test on the keyboard (issue #19)

The settings live in the MCU flash (wear leveling): writes go to a log,
and when the log is full the storage is erased and written back
(consolidation). A test build of the port makes that happen on demand:

    make yunzii/al65:default SKIP_GIT=yes EXTRAFLAGS=-DAL65_WL_STRESS

Fn + right Ctrl (`AL_BATT`, which does nothing else before stage 4) then
rewrites one setting 3000 times, which fills the log several times over,
and types `wl ok` when done. A change made in VIA before, and Win Lock,
must still be there afterwards and after unplugging. Rebuild from clean
(`rm -rf .build/obj_yunzii_al65_default`) when the flags change, and do not
publish such a build.

## Sleep tests on the keyboard without the wait

A wireless keyboard left alone sleeps after 10 minutes (first level, the
module stays on) and 26 minutes later the RTC alarm moves it on to the second
level (module off). A test build can shorten both, here to 30 seconds each:

    make yunzii/al65:default SKIP_GIT=yes \
        EXTRAFLAGS="-DAL65_IDLE_SLEEP_MS=30000 -DRTC_ALARM_SECONDS=30"

(The vendor firmware on `master`: `make smart_kb16/mk650:default` with
`-DRGB_MATRIX_WIRELESS_TIME=30000 -DRTC_ALARM_SECONDS=30`.) Rebuild from
clean (`rm -rf .build/obj_yunzii_al65_default`) when the flags change, and
do not publish such a build.

Not covered anywhere without hardware: USB (enumeration, suspend / wakeup,
VIA over raw HID), the RTC itself (alarm timing), the LED chain timing, the wireless module itself and the
clone MCU's own quirks.
