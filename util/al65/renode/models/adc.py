# ADC1: calibration and conversions finish at once. DR returns a fixed reading per channel:
# channel 9 (PB1, battery divider) and 17 (VREFINT 1.2 V) give battery_value = DR9 * 1764 / DR17
# = 3292 * 1764 / 1489 = 3899 (76 %).
#
# Polled, as the vendor firmware reads it: SQR3 picks the channel, SR says done, DR has the reading.
# Through DMA, as ChibiOS reads it (the port): when the conversion starts (the second write of CR2
# with ADON and DMA), the readings of the whole sequence (SQR1 L, SQR3) go straight to the memory
# DMA1 channel 1 points at (CMAR1, CNDTR1 transfers of 16 bits), its transfer-complete flags are
# set (dma.py) and its interrupt (IRQ 11) raised.
#
# A scenario sets another battery reading by writing it to offset 0x3FC (0x400127FC), which is
# no register of the ADC: 2617 gives battery_value 3100 (0 %).
# (No functions: the script's names are not visible inside them.)
if request.IsInit:
    regs = {}
    READING = {9: 3292, 17: 1489}
elif request.IsWrite and request.Offset == 0x3FC:
    READING[9] = request.Value
elif request.IsWrite:
    before = regs.get(request.Offset, 0)
    regs[request.Offset] = request.Value
    on = 1 | (1 << 8)
    if request.Offset == 0x08 and (request.Value & on) == on and (before & on) == on:
        from Antmicro.Renode.Core import EmulationManager
        machine = list(EmulationManager.Instance.CurrentEmulation.Machines)[0]
        sysbus = machine.SystemBus
        length = sysbus.ReadDoubleWord(0x4002000C)      # CNDTR1
        memory = sysbus.ReadDoubleWord(0x40020014)      # CMAR1
        n = ((regs.get(0x2C, 0) >> 20) & 0xF) + 1      # SQR1 L: channels in the sequence
        sqr3 = regs.get(0x34, 0)
        for i in range(length):
            ch = (sqr3 >> (5 * (i % n))) & 0x1F
            sysbus.WriteWord(memory + 2 * i, READING.get(ch, 2048))
        sysbus.WriteDoubleWord(0x40020000, 0x7)         # ISR: GIF1 TCIF1 HTIF1
        machine["sysbus.nvic"].OnGPIO(11, True)
        machine["sysbus.nvic"].OnGPIO(11, False)
elif request.IsRead:
    if request.Offset == 0x00:      # SR: EOC
        request.Value = 0x2
    elif request.Offset == 0x08:    # CR2: CAL, RSTCAL and SWSTART read back as done
        request.Value = regs.get(0x08, 0) & ~((1 << 2) | (1 << 3) | (1 << 22))
    elif request.Offset == 0x4C:    # DR
        request.Value = READING.get(regs.get(0x34, 0) & 0x1F, 2048)
    else:
        request.Value = regs.get(request.Offset, 0)
