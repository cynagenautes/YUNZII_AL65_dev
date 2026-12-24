# RTC_CRL: RTOFF (bit 5) always set, the flags in bits 0-3 cleared by writing 0
# to them, as on the MCU; RSF (bit 3) is back at once. A scenario raises the
# alarm flag ALRF (bit 1) by writing 0x10000, which the MCU does not have.
if request.IsInit:
    crl = 0x28
elif request.IsWrite:
    if request.Value & 0x10000:
        crl |= 0x2
    else:
        crl = (crl & request.Value & 0x7) | (request.Value & 0x10) | 0x28
elif request.IsRead:
    request.Value = crl
