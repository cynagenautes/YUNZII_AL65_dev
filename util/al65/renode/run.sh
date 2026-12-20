#!/usr/bin/env bash
# Boot the AL65 firmware ELF in Renode (STM32F103 platform) and check what it
# sends to the wireless module on USART1 in three scenarios:
#
#   bt    BT switch position: module wake-up and "BT1" start command; the
#         module then reports "connected", the firmware sends the battery
#         level, and pressing / releasing A (matrix [2,1]) sends NKRO frames
#   24g   2.4G switch position: start command for mode 4
#   usb   USB switch position: module stop command
#   24g-sleep  2.4G: the PC sleeps, the keyboard stops the module and enters
#         STOP mode; a key bounce does not wake it, a key press does, and the
#         link comes back
#   bt-idle-sleep  Bluetooth, connected and idle: first-level sleep (STOP
#         mode, module left on); a key press wakes it; idle again, the RTC
#         alarm wakes it instead and it goes on to the second-level sleep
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
#   leds-idle  the port only: with the underglow still, one frame per key
#         frame (16 ms); with the key lighting off as well, a frame every
#         32 ms all the same, which shows an indicator switched on then
#
# The expected output is what the vendor firmware (keyboards/smart_kb16) does.
# The port to current QMK (keyboards/yunzii/al65, issue #13) is checked
# against the same expectations, one scenario at a time as it gets there.
#
# Usage: util/al65/renode/run.sh [firmware.elf]
#   default ELF: the newest .build/yunzii_al65_*.elf or .build/smart_kb16_mk650_*.elf
#   SCENARIOS="boot usb"     run only these scenarios (default: all)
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
ELF=${1:-$(ls -t "$ROOT"/.build/yunzii_al65_*.elf "$ROOT"/.build/smart_kb16_mk650_*.elf 2>/dev/null | head -1)}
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
sysbus.gpioPortA OnGPIO 1 true
sysbus.gpioPortA OnGPIO 3 true
sysbus.gpioPortA OnGPIO 4 true
# Key A = matrix [2,1]: row PA2, column PB2. PA2 = PB2 OR keyA, keyA an inverted
# button (high while released): PA2 goes low only while the key is held and its
# column is selected. The GPIO port model does not pass its inputs on to EXTI,
# so the row is wired to EXTI line 2 as well (AFIO_EXTICR selects port A for
# it in set_row_and_col_when_sleep()): a key edge ends STOP mode.
machine LoadPlatformDescriptionFromString """
keyA: Miscellaneous.Button @ gpioPortA 2
    invert: true
    -> orA2@1
orA2: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> gpioPortA@2 | exti@2
gpioPortB:
    2 -> orA2@0
"""
sysbus.gpioPortA.keyA Release
# mode switch: BT_MODE (PC15) low = Bluetooth, PRF_MODE (PC14) low = 2.4G, both high = USB
sysbus.gpioPortC OnGPIO 15 $2
sysbus.gpioPortC OnGPIO 14 $3
sysbus.usart1 CreateFileBackend @$1 true
cpu AddHook \`sysbus GetSymbolAddress "_unhandled_exception"\` "self.Log(LogLevel.Error, 'FAULT unhandled exception')"
cpu AddHook \`sysbus GetSymbolAddress "chSysHalt"\` "self.Log(LogLevel.Error, 'FAULT chSysHalt')"
$report_hooks
logLevel 3
EOF
}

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
# And each key frame RGB Matrix finishes (keys_flush, the colours it drew in
# keys_drawing: red, green, blue), as "KEYS <instructions> <hex>". Builds
# from before issue #39 drew straight into keys.
frame_hook() {
    local flush leds size keys_flush keys keys_size
    flush=$("$NM" "$ELF" | awk '$3 == "ws2812_flush" {print $1}')
    read -r leds size < <("$NM" -S "$ELF" | awk '$4 == "ws2812_leds" {print $1, $2}')
    [ -n "$flush" ] && [ -n "$leds" ] || return 0
    echo "cpu AddHook 0x$flush \"self.Log(LogLevel.Error, 'FRAME %d %d ' % ((self.Bus.ReadDoubleWord(0x4001080C) >> 7) & 1, self.ExecutedInstructions) + ''.join('%02x' % self.Bus.ReadByte(0x$leds + i) for i in range(0x$size)))\""
    keys_flush=$("$NM" "$ELF" | awk '$3 == "keys_flush" {print $1}')
    read -r keys keys_size < <("$NM" -S "$ELF" | awk '$4 == "keys_drawing" {print $1, $2}')
    [ -n "$keys" ] || read -r keys keys_size < <("$NM" -S "$ELF" | awk '$4 == "keys" {print $1, $2}')
    [ -n "$keys_flush" ] && [ -n "$keys" ] || return 0
    echo "cpu AddHook 0x$keys_flush \"self.Log(LogLevel.Error, 'KEYS %d ' % self.ExecutedInstructions + ''.join('%02x' % self.Bus.ReadByte(0x$keys + i) for i in range(0x$keys_size)))\""
}
report_hooks+=$'\n'"$(frame_hook)"

# leds: the last frame logged. 153 LEDs of 3 bytes: keys 0-67, underglow 68-152.
leds_check() { # $1 log; prints what is wrong, nothing if all is well
    grep -o 'FRAME .*' "$1" | tail -1 | awk '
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

# The LED scenarios below turn the instructions executed, logged with each
# frame, into milliseconds (at the scenario's MIPS). That clock runs behind
# the emulation's (the CPU waits while booting), so a scenario marks its
# steps in the log with the same count ("MARK <name> <instructions>") and
# the checks go by those.
mark() { echo "python \"print('MARK $1 %d' % self.Machine['sysbus.cpu'].ExecutedInstructions)\""; }
led_events() { grep -o 'MARK [a-z_]* [0-9]*\|FRAME [01] [0-9]* [0-9a-f]*\|KEYS [0-9]* [0-9a-f]*' "$1"; }

# leds-timing: the underglow steps are checked from the mark "steady" to
# the mark "shift" (where the scenario starts moving its animation), the
# keys of every frame from "steady" on.
LEDS_TIMING_MIPS=36
leds_timing_check() { # $1 log; prints what is wrong, nothing if all is well
    led_events "$1" | awk -v mips=$LEDS_TIMING_MIPS '
        function rgb(hex, i) { # LED i of a frame (green, red, blue) as red, green, blue
            return substr(hex, i * 6 + 3, 2) substr(hex, i * 6 + 1, 2) substr(hex, i * 6 + 5, 2)
        }
        $1 == "MARK" { m[$2] = $3; next }
        { kind[++n] = $1; at[n] = $1 == "FRAME" ? $3 : $2; hex[n] = $1 == "FRAME" ? $4 : $3 }
        END {
            if (!("steady" in m) || !("shift" in m)) { print "marks missing in the log"; exit }
            for (e = 1; e <= n; e++) {
                if (kind[e] == "KEYS") { keys = hex[e]; continue }
                frames++
                if (at[e] < m["steady"]) continue
                # the keys of the frame are the last key frame RGB Matrix finished
                # (LED 0, the space bar, also shows the charge state: left out)
                if (keys != "") {
                    for (i = 1; i < 68; i++) if (rgb(hex[e], i) != substr(keys, i * 6 + 1, 6)) { torn++; break }
                }
                under = substr(hex[e], 68 * 6 + 1, 80 * 6)
                if (prev_under != "" && under != prev_under && at[e] < m["shift"]) {
                    if (last_change != "") {
                        d = (at[e] - last_change) / (mips * 1000)
                        if (d < 18 || d > 22) bad = bad sprintf(" %.1f", d)
                        steps++
                    }
                    last_change = at[e]
                }
                prev_under = under
            }
            if (!frames) { print "no LED frame sent"; exit }
            if (keys == "") print "no key frame finished (keys_flush / keys_drawing not found?)"
            if (steps < 10) print "the underglow changed " steps + 0 " times only"
            if (bad != "") print "underglow steps of" bad " ms, not 20"
            if (torn) print torn " frames with half-drawn keys"
        }'
}

# leds-idle: from the mark "keys" to "keys_end" only RGB Matrix draws (a
# frame every 16 ms, none in between); from "idle" to "idle_end" nothing
# does (a frame every 32 ms); the last frame is AL_WHTE's.
LEDS_IDLE_MIPS=72
leds_idle_check() { # $1 log; prints what is wrong, nothing if all is well
    led_events "$1" | awk -v mips=$LEDS_IDLE_MIPS '
        function gaps(from, to, lo, hi, what,    e, last, d, count, bad) {
            if (!(from in m) || !(to in m)) { print "marks missing in the log"; return }
            for (e = 1; e <= n; e++) {
                if (at[e] < m[from] || at[e] >= m[to]) continue
                if (last != "") {
                    d = (at[e] - last) / (mips * 1000); count++
                    if (d < lo || d > hi) bad = bad sprintf(" %.1f", d)
                }
                last = at[e]
            }
            if (count < 6) print count + 0 " frames only while " what
            if (bad != "") print "frames" bad " ms apart while " what
        }
        $1 == "MARK" { m[$2] = $3; next }
        $1 == "FRAME" { at[++n] = $3; pwr = $2; hex = $4 }
        END {
            if (!n) { print "no LED frame sent"; exit }
            gaps("keys", "keys_end", 14, 18.5, "the keys alone are drawn (16 ms)")
            gaps("idle", "idle_end", 31, 35, "nothing is drawn (32 ms)")
            for (i = 0; i < 68; i++) if (substr(hex, i * 6 + 1, 6) != "3c3c3c") { print "key LED " i " not white (60) in the last frame"; break }
            for (i = 68; i < 153; i++) if (substr(hex, i * 6 + 1, 6) != "1c1c1c") { print "underglow LED " i - 68 " not white (28) in the last frame"; break }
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
want() { [ -z "${SCENARIOS:-}" ] || [[ " $SCENARIOS " == *" $1 "* ]]; }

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
    { base_script "$WORK/$name.0.bin" "$4" "$5"; echo -n "$body"; echo quit; } > "$WORK/$name.resc"
    (cd "$(dirname "$(command -v "$RENODE" || echo "$RENODE")")" &&
        timeout 900 "$RENODE" --disable-gui --console --plain -e "include @$WORK/$name.resc" < /dev/null > "$WORK/$name.log" 2>&1) || true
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
    elif [ -n "${leds_timing:-}" ] && [ -n "$(leds_timing_check "$WORK/$name.log")" ]; then
        echo "FAIL $name: LED frames: $(leds_timing_check "$WORK/$name.log" | paste -sd';' | sed 's/;/; /g')"
        fail=1
    elif [ -n "${leds_idle:-}" ] && [ -n "$(leds_idle_check "$WORK/$name.log")" ]; then
        echo "FAIL $name: LED frames: $(leds_idle_check "$WORK/$name.log" | paste -sd';' | sed 's/;/; /g')"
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

# USB position, the default effects, the CPU at half speed so that RGB Matrix
# takes more than a millisecond to draw the keys (over several passes of the
# main loop). For 0.3 s the underglow (rainbow swirl, 20 ms) changes every
# 20 ms. Then the underglow animation is moved 1 ms earlier
# every 0.1 s (its last_timer, the first field of animation_status): over
# the 8 steps its frames are sent at every point of the key drawing, and
# none may carry half-drawn keys.
anim=$("$NM" "$ELF" | awk '$3 == "animation_status" {print "0x"$1}' | head -1)
shift_underglow="python \"b = self.Machine.SystemBus; b.WriteWord(${anim:-0}, (b.ReadWord(${anim:-0}) - 1) & 0xFFFF)\""
leds_timing=1 run leds-timing "
cpu PerformanceInMips $LEDS_TIMING_MIPS
emulation RunFor \"1\"
$(mark steady)
emulation RunFor \"0.3\"
$(mark shift)
$(for i in $(seq 8); do echo "$shift_underglow"; echo 'emulation RunFor "0.1"'; done)" - true true

# USB position. The settings are changed in the firmware's memory, as its
# keys would: the underglow animation stopped (rgblight_status.timer_enabled,
# its second byte), so only RGB Matrix draws: a frame per key frame. Then the
# key lighting off too (rgb_matrix_config.enable, the low two bits): nothing
# draws, and a frame still goes every 32 ms. Then AL_WHTE (al65_led_white),
# an indicator: the next frame is all white.
sym_addr() { "$NM" "$ELF" | awk -v s="$1" '$3 == s {print "0x"$1}' | head -1; }
poke() { # $1 symbol, $2 offset, $3 Python expression of the byte v
    local a; a=$(sym_addr "$1")
    echo "python \"b = self.Machine.SystemBus; v = b.ReadByte($((${a:-0} + $2))); b.WriteByte($((${a:-0} + $2)), $3)\""
}
leds_idle=1 run leds-idle "
cpu PerformanceInMips $LEDS_IDLE_MIPS
emulation RunFor \"1\"
$(poke rgblight_status 1 0)
emulation RunFor \"0.05\"
$(mark keys)
emulation RunFor \"0.25\"
$(mark keys_end)
$(poke rgb_matrix_config 0 'v & 0xFC')
emulation RunFor \"0.1\"
$(mark idle)
emulation RunFor \"0.3\"
$(mark idle_end)
$(poke al65_led_white 0 1)
emulation RunFor \"0.1\"" - true true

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

exit $fail
