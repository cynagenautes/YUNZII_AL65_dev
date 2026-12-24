#!/usr/bin/env bash
# Boot the AL65 firmware ELF in Renode (STM32F103 platform) and check what it
# sends to the wireless module on USART1, and what its LEDs show:
#
#   bt    BT switch position: module wake-up and "BT1" start command; the
#         module then reports "connected", the firmware sends the battery
#         level, and pressing / releasing A (matrix [2,1]) sends NKRO frames
#   bt-host-key  Bluetooth: Fn+Q held 3 s pairs; held while the switch goes
#         to USB it does not (#45)
#   bt-pair-switch  Bluetooth: the switch moves around the end of those 3 s:
#         no pair command once it is in another mode (#45, #47)
#   bt-host-switch-test  only for a build with -DAL65_HOST_SWITCH_TEST: Fn +
#         right Ctrl plays Fn+W, Fn+Q within 150 ms. BT2 is never started
#   24g   2.4G switch position: start command for mode 4
#   usb   USB switch position: module stop command
#   usb-empty-battery  the same with USB power and a battery that reads 0 % at
#         boot: no sleep, the keyboard stays on the bus (#44)
#   bt-empty-battery  Bluetooth, 0 %, no USB power: second-level sleep; the
#         USB cable wakes it for good
#   24g-sleep  2.4G: the PC sleeps, the keyboard stops the module and enters
#         STOP mode; a key bounce does not wake it, a key press does, and the
#         link comes back
#   bt-idle-sleep  Bluetooth, connected and idle: first-level sleep (STOP
#         mode, module left on); a key press wakes it; idle again, the RTC
#         alarm wakes it instead and it goes on to the second-level sleep
#   bt-hold-idle  Bluetooth, connected: A held down as the idle limit passes:
#         no sleep, the keep-alive bytes on time, its release sent (#43);
#         with no key down it sleeps, and the USB cable wakes it
#   bt-usb-connected  the module reports its connection after the switch went
#         to USB (#46): it was stopped, and is sent no keep-alive bytes
#   boot  USB switch position: the firmware boots without a fault, and
#         pressing / releasing A sends a keyboard report with A, then an
#         empty one (the reports the firmware hands to the host driver; USB
#         itself is not modelled). The wireless module is not checked.
#   leds  the port only (its WS2812 driver): after boot, the frame sent to
#         the LED chain has key and underglow LEDs lit by the default
#         effects, its last five LEDs copy underglow LEDs 27, 26, 25, 24, 24
#         (the vendor's mapping), and the LED power (A7) is on
#   leds-timing  the port only: the underglow shows at its effect's own
#         pace (20 ms steps, not the 16 / 32 ms of the vendor firmware), and
#         no frame carries half-drawn keys (at half the CPU speed, with the
#         underglow moved against the key drawing through every phase)
#   leds-idle  the port only: no frame while nothing changes, and none
#         with the LED power on while all is dark; a frame per key frame
#         when only the keys change; AL_WHTE and AL_BATT held for 12 ms show
#         and go again, on animated, still and dark LEDs
#   leds-cost  the port only: the instructions the LEDs take, animated and
#         still, and the longest frame, stay under their limits
#   24g-sleep and bt-idle-sleep also check the LEDs: dark and their power (A7)
#         off at every STOP, lit once awake (#53)
#
# The expected output is what the vendor firmware (keyboards/smart_kb16) does.
# The port to current QMK (keyboards/yunzii/al65, issue #13) is checked
# against the same expectations, one scenario at a time as it gets there.
#
# Usage: util/al65/renode/run.sh [firmware.elf]
#   default ELF: the newest .build/yunzii_al65_*.elf
#   SCENARIOS="boot usb"     run only these scenarios (default: all); a name
#                            that does not exist fails
#   RENODE=/path/to/renode   (default: renode on PATH)
#   KEEP=1                   keep the generated scripts, logs and UART dumps
#
# Not modelled by Renode's stm32f103 platform and stubbed here: RCC_CFGR clock
# switch status, DWT cycle counter, ADC1, LSI/RTC ready flags, the flash size
# signature, the vendor bootloader marker and NVIC ICSR.RETTOBASE (see the
# comments in the generated script). USB is not modelled at all.
set -euo pipefail

HERE=$(cd "$(dirname "$0")" && pwd)
ROOT=$(cd "$HERE/../../.." && pwd)
RENODE=${RENODE:-renode}
ELF=${1:-$(ls -t "$ROOT"/.build/yunzii_al65_*.elf 2>/dev/null | head -1 || true)}
[ -f "$ELF" ] || { echo "no firmware ELF (build it first: make yunzii/al65:<keymap>)"; exit 2; }
ELF=$(cd "$(dirname "$ELF")" && pwd)/$(basename "$ELF")
command -v "$RENODE" >/dev/null || [ -x "$RENODE" ] || { echo "renode not found (set RENODE=/path/to/renode)"; exit 2; }
OBJDUMP=${OBJDUMP:-arm-none-eabi-objdump}
NM=${NM:-arm-none-eabi-nm}

WORK=$(mktemp -d)
cleanup() { if [ "${KEEP:-}" = 1 ]; then echo "kept: $WORK"; else rm -rf "$WORK"; fi; }
trap cleanup EXIT

# ---- ChibiOS IRQ epilogue patch -------------------------------------------
# __port_irq_epilogue reads SCB->ICSR and only switches threads when
# RETTOBASE (bit 11) is set. Renode reads it as 0, so no thread ever wakes
# from an interrupt. Every handler tail-calls the epilogue, so LR still holds
# EXC_RETURN there: replace
#     ldr r3, [pc, #..]   ; &SCB
#     ldr r3, [r3, #4]    ; ICSR
#     ands.w r3, r3, #2048
# with
#     tst.w lr, #14       ; EXC_RETURN 0x9/0xD: returning to thread mode
#     mov.w r3, #0        ; the skip path writes r3 to BASEPRI
# (in the simulator's memory only; the ELF is untouched).
epi=$("$NM" "$ELF" | awk '/ __port_irq_epilogue$/{print $1}')
[ -n "$epi" ] || { echo "__port_irq_epilogue not found in $ELF"; exit 2; }
patch_at=$("$OBJDUMP" -d "$ELF" --start-address=0x$epi --stop-address=$(printf '0x%x' $((0x$epi + 0x40))) |
    awk '/ldr\tr3, \[pc/ {a=$1; next} a && /ldr\tr3, \[r3, #4\]/ {b=1; next} a && b && /ands.w\tr3, r3, #2048/ {sub(":","",a); print a; exit} {a=""; b=0}')
[ -n "$patch_at" ] || { echo "RETTOBASE check not found in __port_irq_epilogue (ChibiOS changed?): update run.sh"; exit 2; }
p=$((0x$patch_at))

base_script() { # $1: uart dump, $2: C15 (BT_MODE) level, $3: C14 (PRF_MODE) level
    cat <<EOF
mach create "al65"
machine LoadPlatformDescription @platforms/cpus/stm32f103.repl
machine LoadPlatformDescriptionFromString "rcc_cfgr: Python.PythonPeripheral @ sysbus 0x40021004 { size: 0x4; initable: true; filename: \"$HERE/models/rcc_cfgr.py\" }"
machine LoadPlatformDescriptionFromString "dwt: Python.PythonPeripheral @ sysbus 0xE0001000 { size: 0x1000; initable: true; filename: \"$HERE/models/dwt.py\" }"
machine LoadPlatformDescriptionFromString "adc1: Python.PythonPeripheral @ sysbus 0x40012400 { size: 0x400; initable: true; filename: \"$HERE/models/adc.py\" }"
machine LoadPlatformDescriptionFromString "dma1: Python.PythonPeripheral @ sysbus 0x40020000 { size: 0x400; initable: true; filename: \"$HERE/models/dma.py\" }"
sysbus LoadELF @$ELF
# the settings storage (wear leveling) starts blank: the last 8 KB of the
# flash as ChibiOS sees it (a 512 KB F103xE, board.h), see issue #19
sysbus LoadBinary @$WORK/ff8k.bin 0x0807E000
# the vendor bootloader carries 0xDEADBEEF at 0x080000F0; encode_boot() (smart.c) hangs without it
sysbus WriteDoubleWord 0x080000F0 0xDEADBEEF
# device signature: 128 KB flash, as the keyboard reports it
sysbus WriteWord 0x1FFFF7E0 128
# RCC_CSR: LSI ready (rtc.c waits for it); RTC_CRL: RSF and RTOFF set
sysbus Tag <0x40021024, 0x40021027> "RCC_CSR" 0x0C000003
sysbus Tag <0x40002804, 0x40002807> "RTC_CRL" 0x00000028
cpu VectorTableOffset 0x08002000
# __port_irq_epilogue: RETTOBASE from EXC_RETURN (see run.sh)
sysbus WriteWord $(printf '0x%x' $p) 0xF01E
sysbus WriteWord $(printf '0x%x' $((p + 2))) 0x0F0E
sysbus WriteWord $(printf '0x%x' $((p + 4))) 0xF04F
sysbus WriteWord $(printf '0x%x' $((p + 6))) 0x0300
# matrix rows PA0-PA4 read high: no key held (ROW2COL, rows are pulled-up inputs)
sysbus.gpioPortA OnGPIO 0 true
sysbus.gpioPortA OnGPIO 3 true
# Key A = matrix [2,1]: row PA2, column PB2. PA2 = PB2 OR keyA, keyA an inverted
# button (high while released): PA2 goes low only while the key is held and its
# column is selected. The GPIO port model does not pass its inputs on to EXTI,
# so the row is wired to EXTI line 2 as well (AFIO_EXTICR selects port A for
# it in set_row_and_col_when_sleep()): a key edge ends STOP mode.
# The same for Q = matrix [1,1] (row PA1, column PB2) and Fn = matrix [4,9]
# (row PA4, column PB3): Fn+Q is AL_BT1.
machine LoadPlatformDescriptionFromString """
keyA: Miscellaneous.Button @ gpioPortA 2
    invert: true
    -> orA2@1
orA2: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> gpioPortA@2 | exti@2
keyQ: Miscellaneous.Button @ gpioPortA 1
    invert: true
    -> orA1@1
orA1: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> gpioPortA@1 | exti@1
keyFn: Miscellaneous.Button @ gpioPortA 4
    invert: true
    -> orA4@1
orA4: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> gpioPortA@4 | exti@4
gpioPortB:
    2 -> orA2@0 | orA1@0
    3 -> orA4@0
"""
sysbus.gpioPortA.keyA Release
sysbus.gpioPortA.keyQ Release
sysbus.gpioPortA.keyFn Release
# mode switch: BT_MODE (PC15) low = Bluetooth, PRF_MODE (PC14) low = 2.4G, both high = USB
sysbus.gpioPortC OnGPIO 15 $2
sysbus.gpioPortC OnGPIO 14 $3
sysbus.usart1 CreateFileBackend @$1 true
cpu AddHook \`sysbus GetSymbolAddress "_unhandled_exception"\` "self.Log(LogLevel.Error, 'FAULT unhandled exception')"
cpu AddHook \`sysbus GetSymbolAddress "chSysHalt"\` "self.Log(LogLevel.Error, 'FAULT chSysHalt')"
$report_hooks
$stopped_tick
logLevel 3
EOF
}

# STOP mode stops the system tick with the CPU clock. Renode's SysTick can
# still raise a tick that falls into the few microseconds after the WFI: it
# ends the STOP, and the firmware takes that for the USB cable or the switch.
# Whether one falls there changes with every build. So stop it at the WFI in
# go_to_sleep(), and start it again behind it. The vendor firmware has no such
# function: its tick is left alone, and the output says so.
stop_at=$("$OBJDUMP" -d "$ELF" | awk '/^[0-9a-f]+ </ {f = $2} f == "<go_to_sleep>:" && $3 == "wfi" {sub(":", "", $1); if (!n++) print $1}')
stopped_tick=""
if [ -z "$stop_at" ]; then
    echo "note: no WFI found in go_to_sleep() (the vendor firmware, or renamed): the tick runs on in STOP mode"
else
    stopped_tick="cpu AddHook 0x$stop_at \"self.Bus.WriteDoubleWord(0xE000E010, self.Bus.ReadDoubleWord(0xE000E010) & ~1)\"
cpu AddHook $(printf '0x%x' $((0x$stop_at + 2))) \"self.Bus.WriteDoubleWord(0xE000E010, self.Bus.ReadDoubleWord(0xE000E010) | 1)\""
fi

head -c 8192 /dev/zero | tr '\0' '\377' > "$WORK/ff8k.bin"

# The keyboard reports the firmware hands to the host driver (first argument
# of host_keyboard_send / host_nkro_send), logged as "REPORT kbd|nkro <hex>"
# for the scenarios that check them. Only for the symbols the ELF has.
# NKRO: modifiers and the first 16 bytes of the key bits, without the report
# ID (set inside host_nkro_send, after this hook, by some QMK versions).
report_hook() { # $1 tag, $2 symbol, $3 first byte logged, $4 bytes logged
    local addr
    addr=$("$NM" "$ELF" | awk -v s="$2" '$3 == s {print $1}' | head -1)
    [ -n "$addr" ] || return 0
    echo "cpu AddHook 0x$addr \"r = self.GetRegisterUnsafe(0).RawValue; self.Log(LogLevel.Error, 'REPORT $1 ' + ' '.join('%02x' % self.Bus.ReadByte(r + i) for i in range($3, $3 + $4)))\""
}
report_hooks="$(report_hook kbd host_keyboard_send 0 8; report_hook nkro host_nkro_send 1 17)"

# The LED frame (port only): on each ws2812_flush, A7 (GPIOA_ODR bit 7, LED
# power), the instructions executed so far (the time) and the colour array
# (green, red, blue per LED), logged as "FRAME <A7> <instructions> <hex>".
# And each frame RGB Matrix or rgblight finishes (keys_flush, underglow_flush:
# the colours drawn in keys_drawing, underglow_drawing: red, green, blue), as
# "KEYS <instructions> <hex>" and "UNDER <instructions> <hex>". Builds from
# before issue #39 drew straight into keys and underglow.
frame_hook() {
    local flush leds size part
    flush=$("$NM" "$ELF" | awk '$3 == "ws2812_flush" {print $1}')
    read -r leds size < <("$NM" -S "$ELF" | awk '$4 == "ws2812_leds" {print $1, $2}')
    [ -n "$flush" ] && [ -n "$leds" ] || return 0
    echo "cpu AddHook 0x$flush \"self.Log(LogLevel.Error, 'FRAME %d %d ' % ((self.Bus.ReadDoubleWord(0x4001080C) >> 7) & 1, self.ExecutedInstructions) + ''.join('%02x' % self.Bus.ReadByte(0x$leds + i) for i in range(0x$size)))\""
    for part in KEYS:keys UNDER:underglow; do
        local tag=${part%%:*} name=${part##*:} at buf buf_size
        at=$("$NM" "$ELF" | awk -v s="${name}_flush" '$3 == s {print $1}')
        read -r buf buf_size < <("$NM" -S "$ELF" | awk -v s="${name}_drawing" '$4 == s {print $1, $2}')
        [ -n "$buf" ] || read -r buf buf_size < <("$NM" -S "$ELF" | awk -v s="$name" '$4 == s {print $1, $2}')
        [ -n "$at" ] && [ -n "$buf" ] || continue
        echo "cpu AddHook 0x$at \"self.Log(LogLevel.Error, '$tag %d ' % self.ExecutedInstructions + ''.join('%02x' % self.Bus.ReadByte(0x$buf + i) for i in range(0x$buf_size)))\""
    done
}
report_hooks+=$'\n'"$(frame_hook)"

# Entering STOP mode (the port only): the WFI in go_to_sleep(), logged as
# "STOP <A7>".
stop_hook() {
    local at
    at=$("$OBJDUMP" -d "$ELF" | awk '/^[0-9a-f]+ </ {f = $2} f == "<go_to_sleep>:" && $3 == "wfi" {sub(":", "", $1); print $1; exit}')
    [ -n "$at" ] || return 0
    echo "cpu AddHook 0x$at \"self.Log(LogLevel.Error, 'STOP %d' % ((self.Bus.ReadDoubleWord(0x4001080C) >> 7) & 1))\""
}
report_hooks+=$'\n'"$(stop_hook)"

# What a check of the log finds wrong, on one line; nothing if all is well.
# A check that does not run to its end (awk stops on an error in its
# program, or on its input) has found something wrong: its messages and its
# exit status count, not only what it prints as findings. The checks keep
# grep from ending them (no match is for awk to report).
findings() { # $1 check function, $2 log
    local out status=0
    out=$("$1" "$2" 2>&1) || status=$?
    [ "$status" = 0 ] || out+=$'\n'"the check $1 did not run to its end (status $status)"
    echo -n "$out" | paste -sd';' | sed 's/;/; /g'
}

# leds: the last frame logged. 153 LEDs of 3 bytes: keys 0-67, underglow 68-152.
leds_check() { # $1 log; prints what is wrong, nothing if all is well
    { grep -o 'FRAME .*' "$1" || true; } | tail -1 | awk '
        { pwr = $2; hex = $4 }
        END {
            if (hex == "") { print "no LED frame sent"; exit }
            n = length(hex) / 6
            if (n != 153) { print "frame of " n " LEDs, not 153"; exit }
            for (i = 0; i < n; i++) led[i] = substr(hex, i * 6 + 1, 6)
            for (i = 0; i < 68; i++) if (led[i] != "000000") keys++
            for (i = 68; i < 148; i++) if (led[i] != "000000") under++
            if (!keys) print "no key LED lit"
            if (!under) print "no underglow LED lit"
            split("27 26 25 24 24", tail, " ")
            for (j = 1; j <= 5; j++) if (led[147 + j] != led[68 + tail[j]]) print "LED " 147 + j " is not a copy of underglow LED " tail[j]
            if (pwr != 1) print "LED power (A7) off"
        }'
}

# A scenario with the mark "asleep": at every STOP the last frame sent is dark and the LED power (A7)
# is off (issue #53). The scenario marks where it expects the keyboard asleep
# ("MARK asleep", at least one STOP since the mark before) and awake ("MARK
# awake": the last frame is lit and A7 on), and ends with a mark.
leds_sleep_check() { # $1 log; prints what is wrong, nothing if all is well
    { tr -d '\r' < "$1" | grep -o 'MARK [a-z0-9_]* [0-9]* [01]\|FRAME [01] [0-9]* [0-9a-f]*\|STOP [01]' || true; } | awk '
        $1 == "FRAME" { hex = $4 }
        $1 == "STOP" {
            stops++; all++
            if (hex == "") print "STOP " all ": no LED frame sent before"
            else if (hex !~ /^0+$/) print "STOP " all ": LEDs lit"
            if ($2 != 0) print "STOP " all ": LED power (A7) on"
        }
        $1 == "MARK" {
            marks++; seen[$2]++
            if ($2 == "asleep" && !stops) print "mark " marks ": not asleep, no STOP"
            if ($2 == "awake" && (hex == "" || hex ~ /^0+$/)) print "mark " marks ": awake, but the LEDs are dark"
            if ($2 == "awake" && $4 != 1) print "mark " marks ": awake, but the LED power (A7) is off"
            stops = 0
        }
        END { if (!seen["asleep"] || !seen["awake"]) print "marks missing in the log" }'
}

# The LED scenarios below turn the instructions executed, logged with each
# frame, into milliseconds (at the scenario's MIPS). That clock runs behind
# the emulation's (the CPU waits while booting), so a scenario marks its
# steps in the log with the same count and the LED power (A7) then ("MARK
# <name> <instructions> <A7>"), and the checks go by those.
# A symbol of the ELF for a scenario that changes the firmware's memory. One
# that is not there fails the scenario ("NOSYM <name>" in the log): it would
# pass without having tried anything.
sym_addr() { "$NM" "$ELF" | awk -v s="$1" '$3 == s {print "0x"$1}' | head -1; }
poke() { # $1 symbol, $2 offset, $3 Python expression of the byte v
    local a; a=$(sym_addr "$1")
    [ -n "$a" ] || { echo "python \"print('NOSYM $1')\""; return; }
    echo "python \"b = self.Machine.SystemBus; v = b.ReadByte($((a + $2))); b.WriteByte($((a + $2)), $3)\""
}
mark() { echo "python \"print('MARK $1 %d %d' % (self.Machine['sysbus.cpu'].ExecutedInstructions, (self.Machine.SystemBus.ReadDoubleWord(0x4001080C) >> 7) & 1))\""; }
led_events() { grep -o 'MARK [a-z0-9_]* [0-9]* [01]\|FRAME [01] [0-9]* [0-9a-f]*\|KEYS [0-9]* [0-9a-f]*\|UNDER [0-9]* [0-9a-f]*\|SHIFT [0-9]* [0-9]* [0-9]*' "$1" || true; }

# For their awk programs: the events of the log, in order, and what a frame
# is when no indicator shows, "plain": the last key frame RGB Matrix
# finished and the last underglow frame rgblight finished, LED for LED (the
# last five of the chain copy underglow LEDs 27, 26, 25, 24, 24). Anything
# else in a frame is a half-drawn part, a left-over indicator or a wrong LED.
#   m[name], a7[name]   the marks
#   shift_at[i], shift_from[i], shift_to[i]   leds-timing: the underglow
#       animation moved (its last_timer before and after), shifts times
#   at[e], hex[e]       frame e of n: its time, its colours (green, red, blue)
#   part_at[i], part[i] a part ("keys", "underglow") finished a frame that
#       differs from its one before, i of parts
LED_AWK='
    function ms(a, b) { return (b - a) / (mips * 1000) }
    function led(e, i) { return substr(hex[e], i * 6 + 1, 6) }
    function rgb(e, i) { return substr(hex[e], i * 6 + 3, 2) substr(hex[e], i * 6 + 1, 2) substr(hex[e], i * 6 + 5, 2) }
    function plain_keys(e,    i) {
        if (keys_at[e] == "") return 0
        for (i = 0; i < 68; i++) if (rgb(e, i) != substr(keys_at[e], i * 6 + 1, 6)) return 0
        return 1
    }
    function plain_underglow(e,    i, u) {
        if (under_at[e] == "") return 0
        for (i = 0; i < 85; i++) {
            u = i < 80 ? i : (i == 80 ? 27 : i == 81 ? 26 : i == 82 ? 25 : 24)
            if (rgb(e, 68 + i) != substr(under_at[e], u * 6 + 1, 6)) return 0
        }
        return 1
    }
    function plain(e) { return plain_keys(e) && plain_underglow(e) }
    # the frames a part finished from mark a on that differ from its one before
    # (react ms before mark b at the latest): how many, and how many of them
    # without a frame sent within react ms. A frame for every one of them: the
    # frames must not stop coming while the parts go on changing.
    function drawn(a, b, which,    i, c) {
        for (i = 1; i <= parts; i++) if (part_at[i] >= m[a] && ms(part_at[i], m[b]) >= react && (which == "" || part[i] == which)) c++
        return c + 0
    }
    function unsent(a, b,    i, e, c) {
        e = 1
        for (i = 1; i <= parts; i++) {
            if (part_at[i] < m[a] || ms(part_at[i], m[b]) < react) continue
            while (e <= n && at[e] < part_at[i]) e++
            if (e > n || ms(part_at[i], at[e]) > react) c++
        }
        return c + 0
    }
    $1 == "MARK" { m[$2] = $3; a7[$2] = $4; next }
    $1 == "SHIFT" { shift_at[++shifts] = $2; shift_from[shifts] = $3; shift_to[shifts] = $4; next }
    $1 == "KEYS" { if ($3 != keys) { part_at[++parts] = $2; part[parts] = "keys" } keys = $3; next }
    $1 == "UNDER" { if ($3 != under) { part_at[++parts] = $2; part[parts] = "underglow" } under = $3; next }
    $1 == "FRAME" { at[++n] = $3; hex[n] = $4; keys_at[n] = keys; under_at[n] = under }
'

# leds-timing: the underglow steps are checked from the mark "steady" to
# the mark "shift" (where the scenario starts moving its animation), and
# every frame from "steady" on must be plain. Each of the stretches that
# follow (to the marks step1 .. step8) must have had its frames looked at,
# and must have begun with the underglow animation moved by exactly 1 ms,
# once (the scenario logs each move, "SHIFT <instructions> <last_timer
# before> <after>"): the keys come every 16 ms and the underglow every
# 20 ms, so moves of 4 ms, or none, would meet the key drawing at the same
# four points again. That the moves took is seen in the frames: in stretch
# s the underglow is about s ms ahead.
LEDS_TIMING_MIPS=36
LEDS_TIMING_STEPS=8
leds_timing_check() { # $1 log; prints what is wrong, nothing if all is well
    led_events "$1" | awk -v mips=$LEDS_TIMING_MIPS -v react=3 -v nsteps=$LEDS_TIMING_STEPS "$LED_AWK"'
        END {
            if (!n) { print "no LED frame sent"; exit }
            if (keys == "" || under == "") { print "no finished key or underglow frame logged (keys_flush, underglow_flush or their buffers not found?)"; exit }
            if (!("steady" in m) || !("shift" in m)) { print "marks missing in the log"; exit }
            for (s = 1; s <= nsteps; s++) if (!(("step" s) in m)) { print "mark step" s " missing in the log: the scenario did not run to its end"; exit }
            for (e = 1; e <= n; e++) {
                if (at[e] < m["steady"] || at[e] >= m["step" nsteps]) continue
                s = 0 # the stretch the frame is in: 0 before the mark shift
                while (s < nsteps && at[e] >= m[s ? "step" s : "shift"]) s++
                looked[s]++
                if (!plain_keys(e)) torn_keys++
                if (!plain_underglow(e)) torn_under++
                if (prev != "" && under_at[e] != prev) {
                    moved[s]++
                    if (first_change == "") first_change = at[e]
                    if (s == 0 && last_change != "") {
                        d = ms(last_change, at[e])
                        if (d < 18 || d > 22) bad = bad sprintf(" %.1f", d)
                        steps++
                    }
                    last_change = at[e]
                    # 20 ms steps, moved 1 ms earlier in each stretch: s ms ahead in stretch s
                    ahead[s] = (20 - ms(first_change, at[e]) % 20) % 20
                }
                prev = under_at[e]
            }
            if (steps < 10) print "the underglow changed " steps + 0 " times only"
            if (bad != "") print "underglow steps of" bad " ms, not 20"
            if (shifts != nsteps) print "the underglow animation was moved " shifts + 0 " times, not " nsteps
            for (s = 1; s <= nsteps; s++) {
                lo = m[s > 1 ? "step" (s - 1) : "shift"]; moves = 0
                for (i = 1; i <= shifts; i++) if (shift_at[i] >= lo && shift_at[i] < m["step" s]) {
                    moves++
                    if (shift_to[i] != (shift_from[i] + 65535) % 65536) print "stretch " s ": last_timer went from " shift_from[i] " to " shift_to[i] ", not 1 ms earlier"
                }
                if (moves != 1) print "stretch " s ": the underglow animation was moved " moves " times at its start, not once"
                if (looked[s] < 6) print "stretch " s ": " looked[s] + 0 " frames only"
                if (moved[s] < 3) { print "stretch " s ": the underglow changed " moved[s] + 0 " times only"; continue }
                d = ahead[s] - s; if (d < 0) d = -d; if (d > 10) d = 20 - d
                if (d > 3) printf "stretch %d: the underglow is %.1f ms ahead, not %d: its animation was not moved as asked\n", s, ahead[s], s
            }
            if (unsent("steady", "step" nsteps)) print unsent("steady", "step" nsteps) " of " drawn("steady", "step" nsteps) " finished frames that differ were not sent within " react " ms"
            if (torn_keys) print torn_keys " frames whose keys are not the last key frame finished (half-drawn?)"
            if (torn_under) print torn_under " frames whose underglow is not the last underglow frame finished"
        }'
}

# leds-idle: what the marks of the scenario stand for is said there. A key
# held must show in a frame within react ms of the mark, and stay; within
# react ms of its release a frame must be plain again, and all after it.
# A frame already being made when the key changes may still go out as it
# was, so it is the first frame with the change that counts; but every
# frame is either plain or shows the key held, nothing in between.
LEDS_IDLE_MIPS=72
leds_idle_check() { # $1 log; prints what is wrong, nothing if all is well
    led_events "$1" | awk -v mips=$LEDS_IDLE_MIPS -v react=3 "$LED_AWK"'
        function white(e,    i) { # AL_WHTE: the keys at 60, the underglow at 28
            for (i = 0; i < 68; i++) if (led(e, i) != "3c3c3c") return 0
            for (i = 68; i < 153; i++) if (led(e, i) != "1c1c1c") return 0
            return 1
        }
        function level(e,    i) { # AL_BATT at 76 %: 1 to 8 of the number row green (144), the other keys dark, the underglow as it is
            for (i = 0; i < 68; i++) if (led(e, i) != (i >= 54 && i < 62 ? "900000" : "000000")) return 0
            return plain_underglow(e)
        }
        function shows(what, e) { return what == "white" ? white(e) : level(e) }
        function dark(e) { return hex[e] ~ /^0+$/ }
        function count(a, b,    e, c) { for (e = 1; e <= n; e++) if (at[e] >= m[a] && at[e] < m[b]) c++; return c + 0 }
        function before(a,    e, last) { for (e = 1; e <= n; e++) if (at[e] < m[a]) last = e; return last }
        function gaps(from, to, lo, hi, what,    e, last, d, c, bad) {
            for (e = 1; e <= n; e++) {
                if (at[e] < m[from] || at[e] >= m[to]) continue
                if (last != "") { d = ms(last, at[e]); c++; if (d < lo || d > hi) bad = bad sprintf(" %.1f", d) }
                last = at[e]
            }
            if (c < 6) print c + 0 " frames only while " what
            if (bad != "") print "frames" bad " ms apart while " what
        }
        # a key held from mark p_on to p_off, released until p_end; shown[p] and
        # back[p] are the first frame that shows it and the first plain one after.
        # one: nothing else changes, so one frame each way and no more
        function press(p, what, name, one,    e, wrong) {
            shown[p] = back[p] = 0
            for (e = 1; e <= n; e++) {
                if (at[e] < m[p "_on"] || at[e] >= m[p "_end"]) continue
                if (at[e] < m[p "_off"]) {
                    if (shows(what, e)) { if (!shown[p]) shown[p] = e }
                    else if (shown[p] || !plain(e)) wrong++
                } else {
                    if (plain(e)) { if (!back[p]) back[p] = e }
                    else if (back[p] || !shows(what, e)) wrong++
                }
            }
            if (wrong) print name ": " wrong " frames that are neither it nor the pattern, or out of turn"
            if (!shown[p]) print name ": never shown"
            else if (ms(m[p "_on"], at[shown[p]]) > react) printf "%s: shown %.1f ms late\n", name, ms(m[p "_on"], at[shown[p]])
            if (!back[p]) print name ": the pattern is not back after the release"
            else if (ms(m[p "_off"], at[back[p]]) > react) printf "%s: the pattern is back %.1f ms late\n", name, ms(m[p "_off"], at[back[p]])
            if (one && (count(p "_on", p "_off") != 1 || count(p "_off", p "_end") != 1)) print name ": " count(p "_on", p "_off") " frames while held, " count(p "_off", p "_end") " after the release, not one each"
            return shown[p] && back[p]
        }
        END {
            if (!n) { print "no LED frame sent"; exit }
            if (keys == "" || under == "") { print "no finished key or underglow frame logged (keys_flush, underglow_flush or their buffers not found?)"; exit }
            np = split("a b c d e f", p, " ")
            for (i = 1; i <= np; i++) need = need " " p[i] "_on " p[i] "_off " p[i] "_end"
            nn = split("start" need " keys keys_end still still_end dark dark_end", names, " ")
            for (i = 1; i <= nn; i++) if (!(names[i] in m)) { print "mark " names[i] " missing in the log"; exit }

            # no key held: every frame is plain
            for (e = 1; e <= n; e++) {
                if (at[e] < m["start"]) continue
                held = 0
                for (i = 1; i <= np; i++) if (at[e] >= m[p[i] "_on"] && at[e] < m[p[i] "_end"]) held = 1
                if (!held) { checked++; if (!plain(e)) odd++ }
            }
            if (checked < 20) print checked + 0 " frames only with no key held"

            # whatever a part finishes that differs is sent, to the end
            if (unsent("start", "f_end")) print unsent("start", "f_end") " of " drawn("start", "f_end") " finished frames that differ were not sent within " react " ms"
            if (odd) print odd " frames with no key held that are not the last finished keys and underglow"

            # AL_WHTE, then AL_BATT, for 12 ms each while both parts are animated
            press("a", "white", "AL_WHTE, animated", 0)
            press("b", "level", "AL_BATT, animated", 0)

            gaps("keys", "keys_end", 14, 18.5, "the keys alone are drawn (16 ms)")
            if (drawn("keys", "keys_end", "keys") < 12) print drawn("keys", "keys_end", "keys") " key frames only while the keys alone are drawn"
            if (drawn("keys", "keys_end", "underglow")) print "the underglow changed while the keys alone were to be drawn"

            # nothing changes: no frame, and the pattern stays lit
            if (count("still", "still_end")) print count("still", "still_end") " frames while nothing changes"
            if (a7["still_end"] != 1) print "LED power (A7) off while a still pattern is lit"

            # the same keys on the still pattern: one frame each way
            press("c", "white", "AL_WHTE, still", 1)
            press("d", "level", "AL_BATT, still", 1)

            # all dark: no frame, LED power off; a key switches it on, its release off again
            if (count("dark", "dark_end")) print count("dark", "dark_end") " frames while all is dark"
            if (!dark(before("dark"))) print "the last frame before the dark stretch is not dark"
            if (a7["dark_end"] != 0) print "LED power (A7) on while all is dark"
            what["e"] = "white"; what["f"] = "level"; key["e"] = "AL_WHTE, dark"; key["f"] = "AL_BATT, dark"
            for (i = 5; i <= 6; i++) if (press(p[i], what[p[i]], key[p[i]], 1)) {
                if (a7[p[i] "_off"] != 1) print key[p[i]] ": LED power (A7) off while held"
                if (!dark(back[p[i]])) print key[p[i]] ": not dark again after the release"
                if (a7[p[i] "_end"] != 0) print key[p[i]] ": LED power (A7) still on after the release"
            }
        }'
}

# leds-cost: the lines "COST <stretch> <instructions> <passes> <in the
# effects> <in al65_lighting_task> <its longest call>" the scenario prints,
# against LED_COST_LIMITS: per stretch, the most the LEDs may take of the CPU
# (the effects and al65_lighting_task together, in percent), and the least
# and the most the longest al65_lighting_task call may be, in instructions:
# with the effects running a frame is made and sent (about 38,000), on a
# still pattern none is (about 400). Measured: animated 14.2 to 14.4 % of
# the CPU, still 6.4 to 6.5 % (ARM GCC 13.2 and 12.3). The limits leave room
# for another compiler, not for frames sent while nothing changes (9 %) or
# for looking at the indicators on every pass of the main loop (7.5 to 8 %).
# Each stretch must be there once, with every count above zero: hooks that
# no longer catch the calls must not pass for a low cost.
LED_COST_LIMITS="animated 17 20000 60000
still 7.5 1 1000"
leds_cost_lines() { tr -d '\r' < "$1" | grep -o '^COST [a-z]* [0-9]* [0-9]* [0-9]* [0-9]* [0-9]*$' || true; }
leds_cost_summary() { # $1 log: "animated 14.6 %, ..."
    leds_cost_lines "$1" | awk '{ printf "%s%s %.1f %% of the CPU, longest call %d instructions", sep, $2, ($5 + $6) * 100 / $3, $7; sep = "; " }'
}
leds_cost_check() { # $1 log; prints what is wrong, nothing if all is well
    { echo "$LED_COST_LIMITS"; leds_cost_lines "$1"; } | awk '
        $1 != "COST" { max_cpu[$1] = $2; min_call[$1] = $3; max_call[$1] = $4; order[++want] = $1; next }
        {
            seen[$2]++
            if (!($2 in max_cpu)) { print "a stretch \"" $2 "\" that has no limits"; next }
            if ($3 < 1 || $5 < 1 || $6 < 1) { print $2 ": nothing counted (" $3 " instructions, " $5 " in the effects, " $6 " in al65_lighting_task): hooks not placed?"; next }
            cpu = ($5 + $6) * 100 / $3
            if ($4 < 100) print $2 ": " $4 " passes of the main loop only"
            if (cpu > max_cpu[$2]) printf "%s: the LEDs take %.1f %% of the CPU, over %s\n", $2, cpu, max_cpu[$2]
            if ($7 > max_call[$2]) print $2 ": an al65_lighting_task call of " $7 " instructions, over " max_call[$2]
            if ($7 < min_call[$2]) print $2 ": the longest al65_lighting_task call is " $7 " instructions, under " min_call[$2] ": not what was to be measured"
        }
        END { for (i = 1; i <= want; i++) if (seen[order[i]] != 1) print order[i] ": measured " seen[order[i]] + 0 " times, not once" }'
}

hex() { od -An -tx1 -v "$1" | tr -s ' \n' ' ' | sed 's/^ //; s/ $//'; }
zeros() { local s=""; for ((i = 0; i < $1; i++)); do s+="00 "; done; echo -n "$s"; }
# start command (smart_ble.c): 55 len=20 cmd=00 mode "YUNZII AL65 BT<mode>" 00 00 00
start_cmd() { echo -n "55 14 00 0$1 59 55 4e 5a 49 49 20 41 4c 36 35 20 42 54 3$1 00 00 00 "; }

fail=0
# $1 name, $2 script body, $3 expected hex, $4 C15 level, $5 C14 level,
# $6 (optional) the output of a known, not yet fixed bug, $7 its description:
# reported without failing, so the scenario turns "ok" once the fix lands.
# A line "phase" in the body starts a new capture: the expected hex then names
# the output of each phase, separated by "|" (an empty phase: nothing sent).
# An expected hex of "-" skips the UART check. With reports="..." set for the
# call, the logged keyboard reports are checked too ("kbd <hex>" or
# "nkro <hex>", separated by "|").
# Only the scenarios named in SCENARIOS, when set.
known_names=" "
want() { known_names+="$1 "; [ -z "${SCENARIOS:-}" ] || [[ " $SCENARIOS " == *" $1 "* ]]; }
# At the end: a name in SCENARIOS that is no scenario fails, or a wrong name
# would pass without having run anything. So does a SCENARIOS of blanks.
check_names() {
    local s named=0
    for s in ${SCENARIOS:-}; do
        named=1
        [[ "$known_names" == *" $s "* ]] || { echo "FAIL $s: no such scenario (there are:$known_names)"; fail=1; }
    done
    [ -z "${SCENARIOS:-}" ] || [ $named = 1 ] || { echo "FAIL: SCENARIOS names no scenario"; fail=1; }
}

run() {
    local name=$1 n=0 body="" line
    want "$name" || return 0
    rm -f "$WORK/$name".*.bin
    while IFS= read -r line; do
        if [ "$line" = phase ]; then
            body+="sysbus.usart1 CloseFileBackend @$WORK/$name.$n.bin"$'\n'
            n=$((n + 1))
            body+="sysbus.usart1 CreateFileBackend @$WORK/$name.$n.bin true"$'\n'
        else
            body+="$line"$'\n'
        fi
    done <<< "$2"
    # The mark is the last line of the log: Renode got through the scenario.
    { base_script "$WORK/$name.0.bin" "$4" "$5"; echo -n "$body"; echo 'cpu Log 3 "AL65 SCENARIO END"'; echo quit; } > "$WORK/$name.resc"
    (cd "$(dirname "$(command -v "$RENODE" || echo "$RENODE")")" &&
        timeout 900 "$RENODE" --disable-gui --console --plain -e "include @$WORK/$name.resc" < /dev/null > "$WORK/$name.log" 2>&1) || true
    if ! grep -q "AL65 SCENARIO END" "$WORK/$name.log"; then
        # stopped half way (an error in the script, out of memory, the time
        # limit): what is missing would pass where nothing is expected
        echo "FAIL $name: did not run to its end: $(grep -m1 -o 'FAULT.*\|There was an error.*\|Out of memory' "$WORK/$name.log" || echo "Renode stopped")"
        fail=1
        return 0
    fi
    local got="" exp known i bytes=0
    for ((i = 0; i <= n; i++)); do
        [ $i = 0 ] || got+=" | "
        if [ -f "$WORK/$name.$i.bin" ]; then
            got+=$(hex "$WORK/$name.$i.bin")
            bytes=$((bytes + $(stat -c %s "$WORK/$name.$i.bin")))
        fi
    done
    got=$(echo "$got" | tr -s ' ' | sed 's/^ //; s/ $//')
    exp=$(echo "$3" | tr -s ' ' | sed 's/^ //; s/ $//')
    known=$(echo "${6:-}" | tr -s ' ' | sed 's/^ //; s/ $//')
    local got_reports="" exp_reports
    got_reports=$(grep -o 'REPORT .*' "$WORK/$name.log" | sed 's/^REPORT //; s/ *$//' | paste -sd'|' | sed 's/|/ | /g' || true)
    exp_reports=$(echo "${reports:-}" | tr -s ' ' | sed 's/^ //; s/ $//')
    # the LED scenarios: what their check finds in the log
    local led_check="" led_found="" led_summary=""
    [ -z "${leds:-}" ] || led_check=leds_check
    [ -z "${leds_timing:-}" ] || led_check=leds_timing_check
    [ -z "${leds_idle:-}" ] || led_check=leds_idle_check
    [ -z "${leds_cost:-}" ] || led_check=leds_cost_check
    [[ "$2" != *"MARK asleep"* ]] || led_check=leds_sleep_check
    [ -z "$led_check" ] || led_found=$(findings "$led_check" "$WORK/$name.log")
    if [ -n "${leds_cost:-}" ] && [ -z "$led_found" ]; then
        led_summary=$(leds_cost_summary "$WORK/$name.log" 2>&1) || led_found="the figures could not be worked out: $led_summary"
    fi
    if grep -q "FAULT\|There was an error\|Out of memory" "$WORK/$name.log"; then
        echo "FAIL $name: $(grep -m1 -o 'FAULT.*\|There was an error.*\|Out of memory' "$WORK/$name.log")"
        fail=1
    elif grep -q '^NOSYM ' "$WORK/$name.log"; then
        echo "FAIL $name: not in the ELF: $(tr -d '\r' < "$WORK/$name.log" | sed -n 's/^NOSYM //p' | sort -u | paste -sd' ')"
        fail=1
    elif [ -n "$led_check" ] && [ -n "$led_found" ]; then
        echo "FAIL $name: $led_found"
        fail=1
    elif [ -n "${leds_cost:-}" ]; then
        echo "ok   $name ($led_summary)"
    elif [ -n "${reports+x}" ] && [ "$got_reports" != "$exp_reports" ]; then
        echo "FAIL $name: keyboard reports differ"
        echo "  got:      $got_reports"
        echo "  expected: $exp_reports"
        fail=1
    elif [ "$exp" = - ]; then
        echo "ok   $name"
    elif [ -n "$known" ] && [ "$got" = "$known" ]; then
        echo "known $name: $7"
    elif [ "$got" != "$exp" ]; then
        echo "FAIL $name: UART1 output differs"
        echo "  got:      $got"
        echo "  expected: $exp"
        fail=1
    else
        echo "ok   $name ($bytes bytes on USART1)"
    fi
}

nkro_a="55 12 06 00 10 $(zeros 15)"
nkro_none="55 12 06 00 $(zeros 16)"

# USB position: boot, then A pressed and released. NKRO is on in fresh
# settings: modifiers, then the key bits (A = usage 4: 0x10 in the first).
leds=1 run leds 'emulation RunFor "1"' - true true

# USB position, the default effects, the CPU at half speed so that RGB Matrix
# takes more than a millisecond to draw the keys (over several passes of the
# main loop). For 0.3 s the underglow (rainbow swirl, 20 ms) changes every
# 20 ms. Then the underglow animation is moved 1 ms earlier every 0.1 s (its
# last_timer, the first field of animation_status, taken down by one):
# over the 8 stretches its frames are sent at every point of the key
# drawing, and none may carry half-drawn keys.
shift_underglow() {
    local a; a=$(sym_addr animation_status)
    [ -n "$a" ] || { echo "python \"print('NOSYM animation_status')\""; return; }
    echo "python \"b = self.Machine.SystemBus; v = b.ReadWord($a); b.WriteWord($a, (v - 1) & 0xFFFF); print('SHIFT %d %d %d' % (self.Machine['sysbus.cpu'].ExecutedInstructions, v, b.ReadWord($a)))\""
}
leds_timing=1 run leds-timing "
cpu PerformanceInMips $LEDS_TIMING_MIPS
emulation RunFor \"1\"
$(mark steady)
emulation RunFor \"0.3\"
$(mark shift)
$(for i in $(seq $LEDS_TIMING_STEPS); do shift_underglow; echo 'emulation RunFor "0.1"'; mark "step$i"; done)" - true true

# USB position. The settings are changed in the firmware's memory, as its
# keys would (the marks say where in the log). A key is held for 12 ms and
# then released, <x>_on .. <x>_off .. <x>_end:
#   a, b   AL_WHTE (al65_led_white), then AL_BATT (al65_led_battery_query),
#       while both parts are animated: frames that show it, then frames
#       that do not
#   keys .. keys_end   the underglow animation stopped (rgblight_status.
#       timer_enabled, its second byte): only the keys change, one frame per
#       key frame
#   still .. still_end   the keys in one colour too (rgb_matrix_config.mode
#       1, the bits above enable): nothing changes, no frame
#   c, d   AL_WHTE, then AL_BATT: one frame that shows it (all white; the
#       level, 76 %, as 1 to 8 of the number row in green), one with the
#       pattern back
#   dark .. dark_end   the underglow drawn at brightness 0 (rgblight_config.
#       val, its fourth byte, one step of the animation) and the key lighting
#       off (rgb_matrix_config.enable, the low two bits): all dark, no frame,
#       the LED power (A7) off
#   e, f   AL_WHTE, then AL_BATT: one frame that shows it and A7 on, a dark
#       frame and A7 off
hold() { # $1 mark prefix, $2 symbol: held for 12 ms, released for 50 ms
    mark "$1_on"; poke "$2" 0 1; echo 'emulation RunFor "0.012"'
    mark "$1_off"; poke "$2" 0 0; echo 'emulation RunFor "0.05"'
    mark "$1_end"
}
leds_idle=1 run leds-idle "
cpu PerformanceInMips $LEDS_IDLE_MIPS
emulation RunFor \"1\"
$(mark start)
emulation RunFor \"0.1\"
$(hold a al65_led_white)
$(hold b al65_led_battery_query)
$(poke rgblight_status 1 0)
emulation RunFor \"0.05\"
$(mark keys)
emulation RunFor \"0.25\"
$(mark keys_end)
$(poke rgb_matrix_config 0 '(v & 0x03) | 0x04')
emulation RunFor \"0.1\"
$(mark still)
emulation RunFor \"0.3\"
$(mark still_end)
$(hold c al65_led_white)
$(hold d al65_led_battery_query)
$(poke rgblight_config 3 0)
$(poke rgblight_status 1 1)
emulation RunFor \"0.05\"
$(poke rgblight_status 1 0)
$(poke rgb_matrix_config 0 'v & 0xFC')
emulation RunFor \"0.1\"
$(mark dark)
emulation RunFor \"0.2\"
$(mark dark_end)
$(hold e al65_led_white)
$(hold f al65_led_battery_query)" - true true

# USB position: what the LEDs cost, for 0.1 s with the default effects and
# for 0.1 s with a still pattern (as in leds-idle). Hooks around the calls of
# rgblight_task and rgb_matrix_task in keyboard_task (the effects) and of
# al65_lighting_task count the instructions spent in them, in a stretch of
# memory the firmware does not use (0x60000000, the platform's FSMC bank);
# they are placed after booting, a hook on every pass makes Renode slow.
call_of() { "$OBJDUMP" -d "$ELF" | awk -v f="<$1>" '$4 == "bl" && $6 == f && !done {sub(":", "", $1); print "0x" $1; done = 1}'; }
COST=$((0x60000000)) # +0 passes, +8 effects, +16 al65_lighting_task, +24 its longest call, +32 / +40 where each began, +48 instructions at the start
cost_span() { # $1 first address, $2 address after, $3 Python run with the instructions spent as d, $4 slot for the start
    echo "cpu AddHook $1 \"self.Bus.WriteQuadWord($((COST + $4)), self.ExecutedInstructions)\""
    echo "cpu AddHook $2 \"b = self.Bus; s = b.ReadQuadWord($((COST + $4))); d = self.ExecutedInstructions - s; b.WriteQuadWord($((COST + $4)), 0); s and ($3)\""
}
cost_add() { echo "b.WriteQuadWord($((COST + $1)), b.ReadQuadWord($((COST + $1))) + $2)"; }
cost_hooks() {
    local fx_a fx_b lt
    fx_a=$(call_of rgblight_task); fx_b=$(call_of rgb_matrix_task); lt=$(call_of al65_lighting_task)
    [ -n "$fx_a" ] && [ -n "$fx_b" ] && [ -n "$lt" ] && [ $((fx_a + 4)) = $((fx_b)) ] || return 0
    cost_span "$fx_a" "$(printf '0x%x' $((fx_b + 4)))" "$(cost_add 8 d), $(cost_add 0 1)" 32
    cost_span "$lt" "$(printf '0x%x' $((lt + 4)))" "$(cost_add 16 d), d > b.ReadQuadWord($((COST + 24))) and b.WriteQuadWord($((COST + 24)), d)" 40
}
cost_start() { echo "python \"b = self.Machine.SystemBus; [b.WriteQuadWord($COST + 8 * i, 0) for i in range(6)]; b.WriteQuadWord($((COST + 48)), self.Machine['sysbus.cpu'].ExecutedInstructions)\""; }
cost_end() { echo "python \"b = self.Machine.SystemBus; print('COST $1 %d %d %d %d %d' % ((self.Machine['sysbus.cpu'].ExecutedInstructions - b.ReadQuadWord($((COST + 48))),) + tuple(b.ReadQuadWord($COST + 8 * i) for i in range(4))))\""; }
leds_cost=1 run leds-cost "
cpu PerformanceInMips 72
emulation RunFor \"1\"
$(cost_hooks)
$(cost_start)
emulation RunFor \"0.1\"
$(cost_end animated)
$(poke rgblight_status 1 0)
$(poke rgb_matrix_config 0 '(v & 0x03) | 0x04')
emulation RunFor \"0.1\"
$(cost_start)
emulation RunFor \"0.1\"
$(cost_end still)" - true true

reports="nkro 00 10 $(zeros 15) | nkro 00 $(zeros 16)" run boot '
emulation RunFor "1.5"
sysbus.gpioPortA.keyA Press
emulation RunFor "0.3"
sysbus.gpioPortA.keyA Release
emulation RunFor "0.3"' - true true

run bt '
emulation RunFor "3"
sysbus.usart1 WriteChar 0x55
sysbus.usart1 WriteChar 0x03
sysbus.usart1 WriteChar 0x00
sysbus.usart1 WriteChar 0x01
sysbus.usart1 WriteChar 0x00
emulation RunFor "0.2"
sysbus.gpioPortA.keyA Press
emulation RunFor "0.3"
sysbus.gpioPortA.keyA Release
emulation RunFor "0.3"' \
    "$(zeros 60) $(start_cmd 1) $(start_cmd 1) 55 02 09 4c $nkro_a $nkro_none" false true

run 24g 'emulation RunFor "1.5"' "$(zeros 60) $(start_cmd 4) $(start_cmd 4)" true false

run usb 'emulation RunFor "1.5"' "$(zeros 60) 55 02 00 00" true true

module_says() { local b; for b in "$@"; do echo "sysbus.usart1 WriteChar 0x$b"; done; }
wake_up="$(zeros 60)"
module_stop="55 02 00 00"
empty_battery='sysbus WriteDoubleWord 0x400127FC 2617' # models/adc.py: 0 %

# USB position with USB power (B9 high), and the battery reads 0 % at boot
# (issue #44): no second-level sleep. A keyboard asleep would be woken by A and
# stop the module a second time: nothing may be sent in the second phase.
reports="nkro 00 10 $(zeros 15) | nkro 00 $(zeros 16)" run usb-empty-battery "
$empty_battery
sysbus.gpioPortB OnGPIO 9 true
emulation RunFor \"1\"
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.3\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"0.3\"" "$wake_up $module_stop |" true true

# Bluetooth position, 0 % and no USB power. One phase each:
#   - boot: the module is stopped, second-level sleep
#   - the USB cable plugged in (B9, and EXTI line 9 by hand: the GPIO model
#     does not pass its inputs on): it wakes and stays awake, the module is
#     started
run bt-empty-battery "
$empty_battery
emulation RunFor \"1\"
phase
sysbus.gpioPortB OnGPIO 9 true
sysbus.exti OnGPIO 9 true
emulation RunFor \"1\"" "$wake_up $module_stop | $wake_up $(start_cmd 1) $(start_cmd 1)" false true

# 2.4G, the dongle reports the PC asleep (55 03 02 04 AA): the firmware stops
# the module (Second_Level_Sleep: wake-up bytes + stop command) and enters
# STOP mode. Then, one phase each:
#   - a 1 ms bounce on the row of A: the EXTI interrupt ends STOP mode,
#     key_debounce() finds no key down and goes back to sleep. Nothing sent.
#     (It only does so when the interrupt came from a matrix line; if that
#     is not noticed, the keyboard wakes up here.)
#   - A pressed for 100 ms: the firmware wakes up and restarts the module (the
#     key is released before the link is back, so it is not sent)
#   - the dongle reports connected: nothing sent. The vendor code tapped
#     KC_F24 here (issue #4).
run 24g-sleep "
emulation RunFor \"1.5\"
$(module_says 55 03 00 04 00)
emulation RunFor \"0.5\"
$(mark awake)
$(module_says 55 03 02 04 AA)
emulation RunFor \"0.5\"
$(mark asleep)
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.001\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"0.5\"
$(mark asleep)
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"1.5\"
$(mark awake)
phase
$(module_says 55 03 00 04 00)
emulation RunFor \"1\"" \
    "$wake_up $(start_cmd 4) $(start_cmd 4) $wake_up $module_stop | | $wake_up $(start_cmd 4) $(start_cmd 4) |" true false

# Bluetooth, the host key Fn+Q (AL_BT1, already the host). At half the CPU
# speed: it is mostly waiting. One phase each:
#   - held for 3 s: pair command, twice
#   - the module reports connected again; Fn+Q pressed, and half a second later
#     the switch goes to USB: the module is stopped. Fn+Q stays down past the
#     3 s: the long press was for the mode left. It used to pair 3 s after the
#     press, in USB mode (issue #45)
#   - back to Bluetooth, the keys still down: started, nothing else
module_pair="55 03 00 01 01"
press_fn_q='sysbus.gpioPortA.keyFn Press
emulation RunFor "0.1"
sysbus.gpioPortA.keyQ Press'
release_fn_q='sysbus.gpioPortA.keyQ Release
emulation RunFor "0.1"
sysbus.gpioPortA.keyFn Release'
run bt-host-key "
cpu PerformanceInMips 36
emulation RunFor \"1.5\"
$(module_says 55 03 00 01 00)
emulation RunFor \"0.5\"
phase
$press_fn_q
emulation RunFor \"3.5\"
$release_fn_q
emulation RunFor \"0.1\"
phase
$(module_says 55 03 00 01 00)
emulation RunFor \"0.2\"
$press_fn_q
emulation RunFor \"0.5\"
sysbus.gpioPortC OnGPIO 15 true
emulation RunFor \"3\"
phase
sysbus.gpioPortC OnGPIO 15 false
emulation RunFor \"0.5\"" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $wake_up $module_pair $module_pair | $wake_up $module_stop | $wake_up $(start_cmd 1) $(start_cmd 1)" false true

# Bluetooth, Fn+Q, and the switch moves around the end of the 3 s. It has to
# hold for 20 ms before it counts, and the pair command follows its wake-up
# bytes by 350 ms: in between, the mode can change. The wake-up bytes may have
# gone out, a pair command may not follow (issues #45, #47). One phase each:
#   - from 10 ms before the 3 s are up the switch bounces, 2 ms on USB and
#     15 ms back on Bluetooth, five times, then stays on USB: stopped
#   - back to Bluetooth: started
#   - Fn+Q again, and the switch goes to 2.4 GHz 100 ms after the 3 s: started
#     on mode 4
bounce=""
for i in 1 2 3 4 5; do
    bounce+='sysbus.gpioPortC OnGPIO 15 true
emulation RunFor "0.002"
sysbus.gpioPortC OnGPIO 15 false
emulation RunFor "0.015"
'
done
run bt-pair-switch "
cpu PerformanceInMips 36
emulation RunFor \"1.5\"
$(module_says 55 03 00 01 00)
emulation RunFor \"0.5\"
phase
$press_fn_q
emulation RunFor \"2.99\"
$bounce
sysbus.gpioPortC OnGPIO 15 true
emulation RunFor \"0.7\"
$release_fn_q
emulation RunFor \"0.1\"
phase
sysbus.gpioPortC OnGPIO 15 false
emulation RunFor \"0.5\"
phase
$press_fn_q
emulation RunFor \"3.1\"
sysbus.gpioPortC OnGPIO 15 true
sysbus.gpioPortC OnGPIO 14 false
emulation RunFor \"1\"" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $wake_up $wake_up $module_stop | $wake_up $(start_cmd 1) $(start_cmd 1) | $wake_up $wake_up $(start_cmd 4) $(start_cmd 4)" false true

# Bluetooth, connected. The idle time is set past the 10 minute limit by
# moving the time of the last key back:
# first-level sleep, STOP mode with the module left on and the RTC alarm
# armed. Then, one phase each:
#   - A pressed: awake again. The module was left on: no stop command, one
#     start command, and A is sent
#   - idle again, and this time the RTC alarm interrupt (IRQ 41, raised by hand
#     with ALRF set: the RTC is not modelled) ends STOP mode: the handler
#     (VectorE4) tells sleep_mode(), which goes on to the second-level sleep
#     and stops the module
# the time of the last key: the vendor's wireless_no_operation_time, the port's al65_idle_since
idle_var=wireless_no_operation_time
if "$NM" "$ELF" | awk '$3 == "al65_idle_since" {found = 1} END {exit !found}'; then idle_var=al65_idle_since; fi
idle_10min="sysbus WriteDoubleWord \`sysbus GetSymbolAddress \"$idle_var\"\` 0xFFF00000"

# Bluetooth, connected (issue #43). The idle limit is made to pass as above.
# At half the CPU speed: it is mostly waiting. One phase each:
#   - A pressed 4 s after the connection: sent
#   - held down, the idle limit passes 6 s after the press: nothing up to
#     7.5 s. No sleep, and no keep-alive bytes 8 s after the connection: a key
#     puts them 8 s off, as every report does in the vendor firmware
#   - and on to 8.5 s: the keep-alive bytes, on time. Asleep there are none;
#     put off by the idle time starting over they would come at 14 s
#   - A released: sent. Asleep, the release is taken for a bounce, and the host
#     keeps A pressed until the next key
#   - idle with no key down, 9 s: asleep, so no keep-alive bytes
#   - the USB cable plugged in: awake, the battery level is sent again, after
#     the wake-up bytes and one start command
#   - A pressed and released: sent
keep_alive="$(zeros 5)"
run bt-hold-idle "
cpu PerformanceInMips 36
emulation RunFor \"1.5\"
$(module_says 55 03 00 01 00)
emulation RunFor \"4\"
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.3\"
phase
emulation RunFor \"5.7\"
$idle_10min
emulation RunFor \"1.5\"
phase
emulation RunFor \"1\"
phase
sysbus.gpioPortA.keyA Release
emulation RunFor \"0.3\"
phase
$idle_10min
emulation RunFor \"9\"
phase
sysbus.gpioPortB OnGPIO 9 true
sysbus.exti OnGPIO 9 true
emulation RunFor \"1.5\"
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"0.3\"" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $nkro_a | | $keep_alive | $nkro_none | | $wake_up $(start_cmd 1) 55 02 09 4c | $nkro_a $nkro_none" false true

# Bluetooth, connected, and the switch goes to USB: the module is stopped. It
# still reports "connected" (issue #46): no keep-alive bytes may go to it, in
# the 8.5 s that follow. Then back to Bluetooth: it is started again.
run bt-usb-connected "
cpu PerformanceInMips 36
emulation RunFor \"1.5\"
$(module_says 55 03 00 01 00)
emulation RunFor \"0.5\"
phase
sysbus.gpioPortC OnGPIO 15 true
emulation RunFor \"0.5\"
$(module_says 55 03 00 01 00)
emulation RunFor \"8.5\"
phase
sysbus.gpioPortC OnGPIO 15 false
emulation RunFor \"0.5\"" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $wake_up $module_stop | $wake_up $(start_cmd 1) $(start_cmd 1)" false true

run bt-idle-sleep "
emulation RunFor \"3\"
$(module_says 55 03 00 01 00)
emulation RunFor \"0.5\"
$idle_10min
emulation RunFor \"0.5\"
$(mark asleep)
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"1\"
$(mark awake)
phase
$idle_10min
emulation RunFor \"0.5\"
$(mark asleep)
sysbus Tag <0x40002804, 0x40002807> \"RTC_CRL\" 0x0000002A
sysbus.nvic OnGPIO 41 true
sysbus.nvic OnGPIO 41 false
emulation RunFor \"1\"
$(mark asleep)" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $wake_up $(start_cmd 1) $nkro_a $nkro_none | $wake_up $module_stop" false true

# The test build for the keyboard (TESTING.md, AL65_HOST_SWITCH_TEST). The
# reports here are the calls of module_start() (the host asked for) and the
# keyboard reports. One phase each:
#   - Bluetooth, started, not connected yet
#   - Fn + right Ctrl: refused, nothing is sent
#   - BT1 connected: the battery level
#   - Fn + right Ctrl, and once more 50 ms later, which must not start it
#     again. BT2 is asked for, and BT1 100 ms later: the wake-up bytes of both
#     go out, but only the start command of BT1
#   - A before the module reports the connection: QMK hands it over, nothing is
#     sent
#   - the module reports BT1 connected: the battery level, and A is sent
# Right Ctrl = matrix [4,10] (column PA15) shares the row of Fn, PA4.
if "$NM" "$ELF" | grep ' al65_host_switch_test$' > /dev/null; then
    tap_ctrl='sysbus.gpioPortA.keyCtrl Press
emulation RunFor "0.03"
sysbus.gpioPortA.keyCtrl Release'
    tap_a='sysbus.gpioPortA.keyA Press
emulation RunFor "0.1"
sysbus.gpioPortA.keyA Release
emulation RunFor "0.1"'
    a_reports="nkro 00 10 $(zeros 15) | nkro 00 $(zeros 16)"
    reports="start 01 | start 02 | start 01 | $a_reports | $a_reports" run bt-host-switch-test "
include @$HERE/models/and_gate.cs
machine LoadPlatformDescriptionFromString \"\"\"
keyCtrl: Miscellaneous.Button @ gpioPortA 5
    invert: true
    -> orCtrl@1
orCtrl: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> rowA4@1
rowA4: Miscellaneous.AndGate @ none
    -> gpioPortA@4 | exti@4
orFn: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> rowA4@0
keyFn:
    -> orFn@1
gpioPortA:
    15 -> orCtrl@0
gpioPortB:
    3 -> orFn@0
\"\"\"
sysbus.gpioPortA.keyCtrl Release
sysbus.gpioPortA.keyFn Press
sysbus.gpioPortA.keyFn Release
cpu AddHook \`sysbus GetSymbolAddress \"module_start\"\` \"self.Log(LogLevel.Error, 'REPORT start %02x' % self.GetRegisterUnsafe(0).RawValue); self.Log(LogLevel.Error, 'START AT %s' % self.Bus.Machine.ElapsedVirtualTime.TimeElapsed)\"
emulation RunFor \"1\"
phase
sysbus.gpioPortA.keyFn Press
emulation RunFor \"0.1\"
$tap_ctrl
emulation RunFor \"0.4\"
phase
$(module_says 55 03 00 01 00)
emulation RunFor \"1.5\"
phase
$tap_ctrl
emulation RunFor \"0.02\"
$tap_ctrl
sysbus.gpioPortA.keyFn Release
emulation RunFor \"0.9\"
phase
$tap_a
phase
$(module_says 55 03 00 01 00)
emulation RunFor \"1.5\"
$tap_a" \
        "$wake_up $(start_cmd 1) $(start_cmd 1) | | 55 02 09 4c | $wake_up $wake_up $(start_cmd 1) $(start_cmd 1) | | 55 02 09 4c $nkro_a $nkro_none" false true
fi

check_names
exit $fail
