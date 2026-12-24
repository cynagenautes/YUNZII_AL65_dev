#!/usr/bin/env bash
# Boot the AL65 firmware ELF in Renode (STM32F103 platform) and check what it
# sends to the wireless module on USART1 in three scenarios:
#
#   bt    BT switch position: module wake-up and "BT1" start command; the
#         module then reports "connected", the firmware sends the battery
#         level, and pressing / releasing A (matrix [2,1]) sends NKRO frames
#   bt-host-key  Bluetooth: Fn+Q held 3 s pairs; held while the switch goes
#         to USB it does not (#45)
#   bt-pair-switch  Bluetooth: the switch moves around the end of those 3 s:
#         no pair command once it is in another mode (#45, #47)
#   24g   2.4G switch position: start command for mode 4
#   usb   USB switch position: module stop command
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
# power) and the colour array, logged as "FRAME <A7> <hex>".
frame_hook() {
    local flush leds size
    flush=$("$NM" "$ELF" | awk '$3 == "ws2812_flush" {print $1}')
    read -r leds size < <("$NM" -S "$ELF" | awk '$4 == "ws2812_leds" {print $1, $2}')
    [ -n "$flush" ] && [ -n "$leds" ] || return 0
    echo "cpu AddHook 0x$flush \"self.Log(LogLevel.Error, 'FRAME %d ' % ((self.Bus.ReadDoubleWord(0x4001080C) >> 7) & 1) + ''.join('%02x' % self.Bus.ReadByte(0x$leds + i) for i in range(0x$size)))\""
}
report_hooks+=$'\n'"$(frame_hook)"

# leds: the last frame logged. 153 LEDs of 3 bytes: keys 0-67, underglow 68-152.
leds_check() { # $1 log; prints what is wrong, nothing if all is well
    grep -o 'FRAME .*' "$1" | tail -1 | awk '
        { pwr = $2; hex = $3 }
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
    if grep -q "FAULT\|There was an error\|Out of memory" "$WORK/$name.log"; then
        echo "FAIL $name: $(grep -m1 -o 'FAULT.*\|There was an error.*\|Out of memory' "$WORK/$name.log")"
        fail=1
    elif [ -n "${leds:-}" ] && [ -n "$(leds_check "$WORK/$name.log")" ]; then
        echo "FAIL $name: LED frame: $(leds_check "$WORK/$name.log" | paste -sd';' | sed 's/;/; /g')"
        fail=1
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
$(module_says 55 03 02 04 AA)
emulation RunFor \"0.5\"
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.001\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"0.5\"
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"1.5\"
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
phase
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"1\"
phase
$idle_10min
emulation RunFor \"0.5\"
sysbus Tag <0x40002804, 0x40002807> \"RTC_CRL\" 0x0000002A
sysbus.nvic OnGPIO 41 true
sysbus.nvic OnGPIO 41 false
emulation RunFor \"1\"" \
    "$wake_up $(start_cmd 1) $(start_cmd 1) 55 02 09 4c | $wake_up $(start_cmd 1) $nkro_a $nkro_none | $wake_up $module_stop" false true

check_names
exit $fail
