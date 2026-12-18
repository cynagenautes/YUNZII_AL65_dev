# ADC1: calibration and conversions finish at once. DR returns a fixed reading per channel:
# channel 9 (PB1, battery divider) and 17 (VREFINT 1.2 V) give battery_value = DR9 * 1764 / DR17
# = 3292 * 1764 / 1489 = 3899 (about 78 % in battery.c).
if request.IsInit:
    regs = {}
elif request.IsWrite:
    regs[request.Offset] = request.Value
elif request.IsRead:
    if request.Offset == 0x00:      # SR: EOC
        request.Value = 0x2
    elif request.Offset == 0x08:    # CR2: CAL, RSTCAL and SWSTART read back as done
        request.Value = regs.get(0x08, 0) & ~((1 << 2) | (1 << 3) | (1 << 22))
    elif request.Offset == 0x4C:    # DR
        ch = regs.get(0x34, 0) & 0x1F
        request.Value = 3292 if ch == 9 else (1489 if ch == 17 else 2048)
    else:
        request.Value = regs.get(request.Offset, 0)
