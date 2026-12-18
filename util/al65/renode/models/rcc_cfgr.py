# RCC_CFGR: SWS (bits 3:2) follows SW (bits 1:0) at once, as when the clock switch completes
if request.IsInit:
    cfgr = 0
elif request.IsWrite:
    cfgr = request.Value
elif request.IsRead:
    request.Value = (cfgr & ~0xC) | ((cfgr & 0x3) << 2)
