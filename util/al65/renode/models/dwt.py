# DWT: CTRL (0x0) is kept, CYCCNT (0x4) moves forward 720 cycles (10 us at 72 MHz) on every read,
# so ChibiOS's polled delays (chSysPolledDelayX, QMK wait_us) end.
if request.IsInit:
    ctrl = 0
    cyc = 0
elif request.IsWrite:
    if request.Offset == 0:
        ctrl = request.Value
    elif request.Offset == 4:
        cyc = request.Value
elif request.IsRead:
    if request.Offset == 0:
        request.Value = ctrl
    elif request.Offset == 4:
        cyc = (cyc + 720) & 0xFFFFFFFF
        request.Value = cyc
    else:
        request.Value = 0
