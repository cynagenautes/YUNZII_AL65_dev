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
| Renode | `RENODE=/path/to/renode util/al65/renode/run.sh [elf]` | the real ELF booted on an emulated STM32F103: the keyboard reports, and what reaches the wireless module on USART1 | 10 s to 2 min per scenario |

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
stopping the caller (#6), a new command replaces those still queued (#47),
queued reports are dropped when the link changes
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
- `models/rtc_crl.py`: RTC_CRL with its flags cleared as the MCU does; a
  scenario can set the alarm flag. The rest of the RTC is not there
- tags: LSI ready, 128 KB flash size signature
- the settings storage starts blank (0xFF) at `0x0807E000`, where both
  firmwares put it (#19)
- 0xDEADBEEF at 0x080000F0: `encode_boot()` (`smart.c`) hangs unless the
  vendor bootloader's marker is there (so does real hardware with another
  bootloader)
- `ICSR.RETTOBASE` is not modelled, so ChibiOS would never switch threads on
  interrupt exit: `run.sh` patches the check in `__port_irq_epilogue` in the
  simulator's memory (not the ELF) to test `EXC_RETURN` instead
- STOP mode stops the system tick (SysTick), as the hardware does: a tick
  just after the WFI could still end Renode's STOP, in some builds and not in
  others. (The firmware stops it as well: `sleep-stray` looks before `run.sh`
  does)
- behind the WFI of STOP mode the system clock is the internal 8 MHz: a
  scenario that ends awake on it says "slow" and fails
- key A (matrix [2,1]) wired so it can be pressed from the script, its row
  also to EXTI line 2 (the GPIO model does not pass inputs on to EXTI), so a
  key edge ends STOP mode
- Q (matrix [1,1]) and Fn (matrix [4,9]) wired the same way: Fn+Q is `AL_BT1`

Scenarios (expected USART1 bytes are spelled out in `run.sh`, as the vendor
firmware sends them):

- `boot`: USB switch position: no fault while booting, and pressing and
  releasing A hands the host driver a keyboard report with A, then an empty
  one (hooks on `host_keyboard_send` / `host_nkro_send` log their argument;
  USB itself is not there). Does not look at the wireless module
- `leds` (the port only, it hooks its WS2812 driver): a second after boot,
  the last frame sent to the LED chain has key and underglow LEDs lit by the
  default effects, LEDs 148-152 copy underglow LEDs 27, 26, 25, 24, 24 (the
  vendor's mapping of the end of the strip) and the LED power (A7) is on
- `leds-timing` (the port only, #39): at half the CPU speed, so that RGB
  Matrix needs more than a millisecond to draw the keys over several passes
  of the main loop. For 0.3 s the underglow (rainbow swirl) changes every
  20 ms, as its effect says (the vendor firmware showed it at 16 / 32 ms
  steps, with the keys). Then the underglow animation is moved 1 ms earlier
  every 0.1 s, eight times, so its frames meet the key drawing at every
  phase: every frame must be plain (below), never with a half-drawn part.
  So that it cannot pass without having tried: each of the eight stretches
  must have had frames looked at and must have begun with the animation
  moved by exactly 1 ms, once (each move is logged with its time and the
  value before and after), and in stretch s the underglow must be about
  s ms ahead in the frames
- `leds-idle` (the port only, #39): the settings are changed in the
  firmware's memory, as its keys would. With the underglow animation
  stopped only the keys change: one frame per key frame, 16 ms apart. With
  the keys in one colour too nothing changes: no frame is sent, and the LED
  power stays on. With everything dark no frame is sent and the LED power
  (A7) is off. In each of the three states (animated, still, dark) AL_WHTE
  and then AL_BATT are held for 12 ms: a frame shows it within 3 ms (all
  white; the level, 76 %, as 1 to 8 of the number row in green over the
  underglow as it is) and a plain one follows within 3 ms of the release.
  On still and dark LEDs that is exactly one frame each way; on dark LEDs
  A7 goes on and off again. On animated LEDs a frame already being made
  when the key changes may still go out as it was: the first frame with the
  change counts, and all after it must have it. Every frame is either plain
  or shows the key held, and plain whenever no key is held
- `leds-cost` (the port only, #39): the instructions spent on the LEDs
  (rgblight_task, rgb_matrix_task and al65_lighting_task, counted by hooks
  around their calls) over 0.1 s with the default effects and 0.1 s with a
  still pattern, and the longest al65_lighting_task call (a frame made and
  sent), against the limits in `run.sh` (`LED_COST_LIMITS`). The `ok` line
  gives the figures. The limits are loose enough for another compiler and
  tight enough to fail when frames are sent while nothing changes or the
  indicators are looked at on every pass of the main loop. Each stretch
  must be measured once with every count above zero, and with the effects
  running the longest call must be a frame's worth: hooks that no longer
  catch the calls do not pass for a low cost
- `bt`: BT switch position: 60 wake-up bytes and the "YUNZII AL65 BT1" start
  command twice; after the module reports "connected", the battery frame
  (`55 02 09 4C`), then an NKRO frame with A pressed and one with nothing
- `bt-host-key`: Bluetooth, Fn+Q (`AL_BT1`) held 3 s: the pair command. Fn+Q
  held while the switch goes to USB, and on past the 3 s: the module is stopped
  and no pair command follows (#45)
- `bt-pair-switch`: the switch moves around the end of the 3 s: bouncing from
  10 ms before it and settling on USB, and going to 2.4 GHz 100 ms after it. A
  pair command not sent yet is replaced by the new mode's command (#45, #47)
- `24g`: 2.4G switch position: start command for mode 4
- `usb`: USB switch position: the module stop command
- `usb-empty-battery`: the same with USB power and a battery that reads 0 % at
  boot: no second-level sleep, the keyboard stays on the bus and A is sent (#44)
- `bt-empty-battery`: Bluetooth, 0 % and no USB power: second-level sleep;
  plugging in the USB cable wakes the keyboard and it stays awake
- `24g-sleep`: 2.4G; the dongle reports the PC asleep, the firmware stops the
  module and enters STOP mode. A 1 ms bounce on a row must not wake it
  (`key_debounce()` goes back to sleep when the interrupt came from the matrix
  and no key is down); pressing A wakes it, it restarts the module and the
  dongle reports connected again. Nothing may be sent then (the vendor code
  tapped KC_F24 there, #4)
- `bt-hold-idle`: Bluetooth, connected, A held down while the idle limit passes
  (moved the same way as in `bt-idle-sleep`): no sleep, the keep-alive bytes go
  out 8 s after the press, and the release of A is sent (#43). Idle with no key
  down it sleeps; the USB cable (B9, and EXTI line 9 by hand) wakes it, and A
  is sent
- `bt-usb-connected`: the module reports its connection after the switch went
  to USB (#46): it was stopped, and gets no keep-alive bytes
- `bt-idle-sleep`: Bluetooth, connected, idle past the 10 minute limit (the
  script moves the idle timestamp back): first-level sleep, STOP mode with the
  module left on. Pressing A wakes it and A is sent. Idle again, the RTC alarm
  interrupt wakes it instead (raised by hand, the RTC is not modelled): the
  firmware goes on to the second-level sleep and stops the module

`SCENARIOS="boot usb"` runs only those; a name that is no scenario fails. CI
runs them all on the port (`RENODE_SCENARIOS` in the workflow). They expect
what the vendor firmware does, except where an issue named with the scenario
says why the port differs.

Every scenario must run to its end: the script logs a mark after its last
line, and a log without it fails. A Renode that stopped half way (out of
memory, say) would otherwise pass a phase that expects nothing.

A line `phase` in a scenario starts a new capture, so the expected output can
say when something is sent, not only what (`a | | b`: nothing in the second
phase).

A scenario can name the output of a known bug: it is reported as `known`
without failing, and turns `ok` once the fix lands (then drop the known output
from `run.sh`). None at the moment.

The LED scenarios go by what the hooks log: each frame sent (`ws2812_flush`)
and each frame RGB Matrix or rgblight finishes (`keys_flush`,
`underglow_flush`). A frame is plain when it is the last finished key frame
and the last finished underglow frame, LED for LED: what every frame must be
while no indicator shows. And whenever a part finishes a frame that differs
from its one before, a frame must be sent within 3 ms: the frames may not
stop coming while the parts go on changing.

Their times are the instructions executed, logged with each of those events.
That clock runs behind the emulation's (the CPU waits while booting), so the
scenarios log a mark with the same count (and the LED power, A7) at each step
and the checks go by the marks.

A check that does not run to its end, awk stopping on an error in its program
for one, fails its scenario like a finding: its messages and exit status count,
not only what it prints. A scenario that changes the firmware's memory fails
when the ELF does not have the symbol.

`24g-sleep` and `bt-idle-sleep` also check the LEDs (#53): at every STOP (a hook
on the `WFI` in `go_to_sleep()`) the last frame sent is dark and the LED power is
off, and once awake the LEDs are lit again. The other path to dark LEDs, the PC
asleep over USB (`usb_suspend_task()`), is not covered: USB is not modelled. On
the keyboard: put the PC to sleep with the cable in, the LEDs go dark, and come
back when it wakes.

In the emulator any interrupt ends `WFI`, also in STOP mode, where the real
MCU only wakes on EXTI lines: do not send module bytes to a sleeping keyboard
in a scenario and take the result for a wake-up by key.

### On the way into STOP mode (#61)

That the keyboard is awake does not say why. The `sleep-*` scenarios therefore
name, for each phase, what ended its STOPs and how it was left (`wakes="..."`,
`wake_phases` in `run.sh`), from hooks on the `WFI` and on the EXTI handlers:

- `awake`: it never got to the `WFI`, the sleep was given up on the way
- `2 awake`: STOP, ended by EXTI line 2 (the row of A). Lines 0-4 are the rows,
  9 the USB cable, 14 and 15 the switch, 17 the RTC alarm
- `none ...`: the `WFI` ended without any of them, as no real STOP does
- `2 asleep`: line 2 ended the STOP, and it went back to sleep
- `flagged`: a STOP was begun with the RTC alarm flag set. Renode does not mind;
  the MCU's manual says that it does not stop then

The scenarios (when an early phase fails, the later ones start from a keyboard
in the wrong state: their result then says nothing about their own case):

- `sleep-race-key`: 2.4G, the PC sleeps; A is pressed, or pressed and released,
  while the module is being stopped, or one instruction before the `WFI`
- `sleep-race-first`: Bluetooth, idle: A is pressed 2 ms before the 10 minutes
  are over, or one instruction before the `WFI`. Its press and release are sent
- `sleep-race-usb`: 0 % battery: the USB cable is plugged in while the module is
  being stopped, or one instruction before the `WFI`. Before that, A held down
  at 0 % wakes the keyboard once, not over and over
- `sleep-race-switch`: the switch moves while the module is being stopped, one
  instruction before the `WFI`, or 5 ms before the sleep (it counts after 20 ms)
- `sleep-race-alarm`: A is pressed while the RTC alarm moves the keyboard on to
  the second level (not sent), or together with the alarm (sent)
- `sleep-alarm-flag`: the RTC alarm flag, set 26 minutes after the counter was
  last reset, is cleared before each STOP
- `sleep-held-key`: 2.4G, the PC sleeps with A held down: asleep, and only a new
  key wakes it. It passed before #61 was fixed too: it guards the fix
- `sleep-stray`: a system tick that ends the `WFI`, and a glitch on the USB pin,
  do not wake the keyboard; and if the MCU never stops, it gives up after 100
  tries and stays awake

What they do not show: that the real MCU, with an interrupt pending and
PRIMASK set, falls through the `WFI` as the ARM manual says, that it refuses
to stop with the alarm flag set, and that STOP draws what it should. "The way
into STOP mode, on the keyboard" below has a build for the first.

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

## The way into STOP mode, on the keyboard (issue #61)

From the LEDs going dark to the `WFI` it takes 130 ms (up to 480 ms right after
the module was started), and the last bit before the `WFI` takes microseconds:
not to be hit by hand. A test build holds
the keyboard there, for twice `AL65_SLEEP_HOLD_MS`: first with interrupts on,
the keys watched as while the module is being stopped, then with interrupts
off, one instruction before the `WFI`. Only before the first STOP of a sleep:

    make yunzii/al65:default SKIP_GIT=yes \
        EXTRAFLAGS="-DAL65_SLEEP_HOLD_MS=3000 -DAL65_IDLE_SLEEP_MS=15000 -DRTC_ALARM_SECONDS=60"

Something pressed, plugged in or moved in the first 3 seconds of darkness wakes
the keyboard at once (a key) or when they are over (the cable, the switch); in
the 3 seconds after that, at their end. Keep a key down until the LEDs are
back. A keyboard that stays dark has missed it. Rebuild from clean when the
flags change, and do not publish such a build.

Not covered anywhere without hardware: USB (enumeration, suspend / wakeup,
VIA over raw HID), the RTC itself (alarm timing), the LED chain timing, the wireless module itself and the
clone MCU's own quirks.
