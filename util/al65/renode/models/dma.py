# DMA1: registers only, no transfers of its own (the WS2812 PWM stream on
# channel 7 never completes here). adc.py does the ADC1 transfers on channel 1
# and sets their flags in ISR through a write to offset 0x00; IFCR clears them.
if request.IsInit:
    regs = {}
elif request.IsWrite:
    if request.Offset == 0x00:      # ISR: only adc.py writes it
        regs[0x00] = regs.get(0x00, 0) | request.Value
    elif request.Offset == 0x04:    # IFCR: clear flags
        regs[0x00] = regs.get(0x00, 0) & ~request.Value
    else:
        regs[request.Offset] = request.Value
elif request.IsRead:
    request.Value = regs.get(request.Offset, 0)
