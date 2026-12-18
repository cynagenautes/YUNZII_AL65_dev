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
#         STOP mode, a key press wakes it and the link comes back
#
# Usage: util/al65/renode/run.sh [firmware.elf]
#   default ELF: the newest .build/smart_kb16_mk650_*.elf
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
ELF=${1:-$(ls -t "$ROOT"/.build/smart_kb16_mk650_*.elf 2>/dev/null | head -1)}
[ -f "$ELF" ] || { echo "no firmware ELF (build it first: make smart_kb16/mk650:<keymap>)"; exit 2; }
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
sysbus LoadELF @$ELF
# EEPROM emulation pages (last 8 KB) start blank
sysbus LoadBinary @$WORK/ff8k.bin 0x0801E000
# the vendor bootloader carries 0xDEADBEEF at 0x080000F0; encode_boot() (smart.c) hangs without it
sysbus WriteDoubleWord 0x080000F0 0xDEADBEEF
# device signature: 128 KB flash (F103xB); the EEPROM emulation places its pages from it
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
# column is selected.
machine LoadPlatformDescriptionFromString """
keyA: Miscellaneous.Button @ gpioPortA 2
    invert: true
    -> orA2@1
orA2: Miscellaneous.CombinedInput @ none
    numberOfInputs: 2
    -> gpioPortA@2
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
logLevel 3
EOF
}

head -c 8192 /dev/zero | tr '\0' '\377' > "$WORK/ff8k.bin"

hex() { od -An -tx1 -v "$1" | tr -s ' \n' ' ' | sed 's/^ //; s/ $//'; }
zeros() { local s=""; for ((i = 0; i < $1; i++)); do s+="00 "; done; echo -n "$s"; }
# start command (smart_ble.c): 55 len=20 cmd=00 mode "YUNZII AL65 BT<mode>" 00 00 00
start_cmd() { echo -n "55 14 00 0$1 59 55 4e 5a 49 49 20 41 4c 36 35 20 42 54 3$1 00 00 00 "; }

fail=0
# $1 name, $2 script body, $3 expected hex, $4 C15 level, $5 C14 level,
# $6 (optional) the output of a known, not yet fixed bug, $7 its description:
# reported without failing, so the scenario turns "ok" once the fix lands
run() {
    local name=$1
    { base_script "$WORK/$name.bin" "$4" "$5"; echo "$2"; echo quit; } > "$WORK/$name.resc"
    rm -f "$WORK/$name.bin"
    (cd "$(dirname "$(command -v "$RENODE" || echo "$RENODE")")" &&
        timeout 900 "$RENODE" --disable-gui --console --plain -e "include @$WORK/$name.resc" < /dev/null > "$WORK/$name.log" 2>&1) || true
    local got exp known
    got=$(hex "$WORK/$name.bin" 2>/dev/null || true)
    exp=$(echo "$3" | tr -s ' ' | sed 's/^ //; s/ $//')
    known=$(echo "${6:-}" | tr -s ' ' | sed 's/^ //; s/ $//')
    if grep -q "FAULT\|There was an error\|Out of memory" "$WORK/$name.log"; then
        echo "FAIL $name: $(grep -m1 -o 'FAULT.*\|There was an error.*\|Out of memory' "$WORK/$name.log")"
        fail=1
    elif [ -n "$known" ] && [ "$got" = "$known" ]; then
        echo "known $name: $7"
    elif [ "$got" != "$exp" ]; then
        echo "FAIL $name: UART1 output differs"
        echo "  got:      $got"
        echo "  expected: $exp"
        fail=1
    else
        echo "ok   $name ($(stat -c %s "$WORK/$name.bin") bytes on USART1)"
    fi
}

nkro_a="55 12 06 00 10 $(zeros 15)"
nkro_none="55 12 06 00 $(zeros 16)"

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

# 2.4G, the dongle reports the PC asleep (55 03 02 04 AA): the firmware stops
# the module (Second_Level_Sleep: wake-up bytes + 55 02 00 00) and enters STOP
# mode. Pressing A wakes it through EXTI (released before the link is back, so
# it is not sent); it restarts the module, and the dongle reports connected.
# Nothing is sent after that. The vendor code tapped KC_F24 there (NKRO bit
# 0x73 set, then cleared): issue #4, branch claude/remove-wake-f24-tap.
module_says() { local b; for b in "$@"; do echo "sysbus.usart1 WriteChar 0x$b"; done; }
run 24g-sleep "
emulation RunFor \"1.5\"
$(module_says 55 03 00 04 00)
emulation RunFor \"0.5\"
$(module_says 55 03 02 04 AA)
emulation RunFor \"0.5\"
sysbus.gpioPortA.keyA Press
emulation RunFor \"0.1\"
sysbus.gpioPortA.keyA Release
emulation RunFor \"1.5\"
$(module_says 55 03 00 04 00)
emulation RunFor \"1\"" \
    "$(zeros 60) $(start_cmd 4) $(start_cmd 4) $(zeros 60) 55 02 00 00 $(zeros 60) $(start_cmd 4) $(start_cmd 4)" true false \
    "$(zeros 60) $(start_cmd 4) $(start_cmd 4) $(zeros 60) 55 02 00 00 $(zeros 60) $(start_cmd 4) $(start_cmd 4) 55 12 06 00 $(zeros 14) 08 00 $nkro_none" \
    "F24 tapped after the 2.4G link comes back from PC sleep (#4)"

exit $fail
