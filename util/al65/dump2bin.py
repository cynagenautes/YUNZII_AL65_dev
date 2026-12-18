"""Rebuild the AL65 bootloader and option bytes from a smart_kb16/mk650:dump log.

The dump firmware (keyboards/smart_kb16/mk650/keymaps/dump) prints, over the
QMK console and again every few seconds:

    #BEGIN AL65DUMP 1
    #OBR 00000000 / #WRPR FFFFFFFF / #FSIZE 0080 / #IDCODE 20036410
    #R B 08000000 2000 1234ABCD     region tag, address, length, CRC-32
    !B0000:0011223344556677:CS      8 bytes at an offset, with a checksum
    ...
    #END

Lines can be lost (the console drops output nobody is reading) or cut in two
by the console tool, so this reads any number of logs, keeps every line whose
checksum is right wherever it appears in a log line (console prefixes are
ignored), and fills each region from all cycles. A region is written only when
every byte is present and its CRC-32 matches what the keyboard computed.

Usage, from the repository root:

    qmk console > dump.log        # leave it for a minute or so, then Ctrl-C
    uv run --no-project python util/al65/dump2bin.py dump.log

Output (in --out, default the current directory):
    al65_bootloader_08000000.bin   8 KB, region B
    al65_option_bytes.bin          16 bytes, region O
"""

import argparse
import pathlib
import re
import sys
import zlib

DATA_RE = re.compile(r"!([A-Z])([0-9A-F]{4}):([0-9A-F]{16}):([0-9A-F]{2})")
REGION_RE = re.compile(r"#R ([A-Z]) ([0-9A-F]{8}) ([0-9A-F]{4}) ([0-9A-F]{8})(?![0-9A-F])")
REG_RE = re.compile(r"#(OBR|WRPR|FSIZE|IDCODE) ([0-9A-F]{4,8})(?![0-9A-F])")
REG_DIGITS = {"OBR": 8, "WRPR": 8, "FSIZE": 4, "IDCODE": 8}

FILE_NAMES = {"B": "al65_bootloader_{base:08X}.bin", "O": "al65_option_bytes.bin"}
BYTES_PER_LINE = 8


def line_ok(tag: str, off: int, data: bytes, cs: int) -> bool:
    return (ord(tag) + (off >> 8) + (off & 0xFF) + sum(data) + cs) & 0xFF == 0


def parse(texts):
    chunks = {}  # tag -> off -> bytes
    regions = {}  # tag -> set of (base, length, crc)
    regs = {}  # name -> set of values
    bad = conflicts = 0
    for text in texts:
        for m in DATA_RE.finditer(text):
            tag, off, data, cs = m[1], int(m[2], 16), bytes.fromhex(m[3]), int(m[4], 16)
            if not line_ok(tag, off, data, cs):
                bad += 1
                continue
            seen = chunks.setdefault(tag, {})
            if off in seen and seen[off] != data:
                conflicts += 1
                print(f"conflict: {tag} offset {off:04X} read as {seen[off].hex()} and {data.hex()}",
                      file=sys.stderr)
                continue
            seen[off] = data
        for m in REGION_RE.finditer(text):
            regions.setdefault(m[1], set()).add((int(m[2], 16), int(m[3], 16), int(m[4], 16)))
        for m in REG_RE.finditer(text):
            if len(m[2]) == REG_DIGITS[m[1]]:
                regs.setdefault(m[1], set()).add(int(m[2], 16))
    return chunks, regions, regs, bad, conflicts


def report_registers(regs):
    def one(name):
        vals = regs.get(name, set())
        if len(vals) > 1:
            print(f"  {name}: differs between cycles: {sorted(hex(v) for v in vals)}")
        return next(iter(vals)) if len(vals) == 1 else None

    obr, wrpr, fsize, idcode = (one(n) for n in ("OBR", "WRPR", "FSIZE", "IDCODE"))
    print("Device registers:")
    if obr is not None:
        rdp = bool(obr & 0b10)
        print(f"  FLASH_OBR   {obr:08X}  read protection {'ON (RDP level 1)' if rdp else 'off'}"
              f"{', option byte error' if obr & 1 else ''}")
    if wrpr is not None:
        # STM32F103 up to 128 KB: one WRPR bit per 4 pages of 1 KB, 0 = protected.
        prot = [i for i in range(32) if not (wrpr >> i) & 1]
        ranges = ", ".join(f"{0x08000000 + i * 0x1000:08X}-{0x08000000 + i * 0x1000 + 0xFFF:08X}"
                           for i in prot)
        print(f"  FLASH_WRPR  {wrpr:08X}  write protection {'on for ' + ranges if prot else 'off'}")
    if fsize is not None:
        print(f"  Flash size  {fsize} KB")
    if idcode is not None:
        print(f"  IDCODE      {idcode:08X}" + ("  (0: unreadable without a debugger on some F103)"
                                               if idcode == 0 else ""))


def build_region(tag, chunks, region_set):
    if not region_set:
        print(f"Region {tag}: no '#R {tag}' header in the log")
        return None
    if len(region_set) > 1:
        print(f"Region {tag}: headers differ between cycles: {sorted(region_set)}")
        return None
    base, length, crc = next(iter(region_set))
    have = chunks.get(tag, {})
    missing = [off for off in range(0, length, BYTES_PER_LINE) if off not in have]
    if missing:
        shown = ", ".join(f"{o:04X}" for o in missing[:8]) + (" ..." if len(missing) > 8 else "")
        print(f"Region {tag} ({base:08X}, {length} bytes): {len(missing)} of "
              f"{length // BYTES_PER_LINE} lines missing ({shown}); log more cycles")
        return None
    data = b"".join(have[off] for off in range(0, length, BYTES_PER_LINE))
    got = zlib.crc32(data)
    if got != crc:
        print(f"Region {tag}: CRC-32 {got:08X} does not match the keyboard's {crc:08X}")
        return None
    print(f"Region {tag} ({base:08X}, {length} bytes): complete, CRC-32 {crc:08X} matches")
    return base, data


def report_bootloader(data):
    sp, reset = int.from_bytes(data[0:4], "little"), int.from_bytes(data[4:8], "little")
    magic = int.from_bytes(data[0xF0:0xF4], "little")
    print(f"  initial SP {sp:08X}, reset vector {reset:08X}")
    print(f"  word at 080000F0: {magic:08X}"
          f"{' (the 0xDEADBEEF that encode_boot() checks)' if magic == 0xDEADBEEF else ''}")
    if all(b == 0xFF for b in data):
        print("  all 0xFF: the region is empty (or read protection hid it)")


def report_option_bytes(data):
    rdp = data[0]
    print(f"  RDP byte {rdp:02X} (complement {data[1]:02X}): "
          f"{'no read protection' if rdp == 0xA5 else 'read protection level 1'}")
    print(f"  USER {data[2]:02X}, Data0 {data[4]:02X}, Data1 {data[6]:02X}, "
          f"WRP0-3 {data[8]:02X} {data[10]:02X} {data[12]:02X} {data[14]:02X}")


def read_log(path: pathlib.Path) -> str:
    # Windows PowerShell 5.1 writes `>` redirections as UTF-16 with a BOM;
    # anything else (PowerShell 7, cmd, MSYS, Notepad) is UTF-8 or ASCII.
    raw = path.read_bytes()
    if raw.startswith((b"\xff\xfe", b"\xfe\xff")):
        return raw.decode("utf-16", errors="replace")
    return raw.decode("utf-8-sig", errors="replace")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    ap.add_argument("logs", nargs="+", type=pathlib.Path, help="console logs (any number)")
    ap.add_argument("--out", type=pathlib.Path, default=pathlib.Path("."), help="output folder")
    args = ap.parse_args()

    texts = [read_log(p) for p in args.logs]
    chunks, regions, regs, bad, conflicts = parse(texts)
    good = sum(len(v) for v in chunks.values())
    print(f"{good} distinct data lines, {bad} with a bad checksum skipped")
    report_registers(regs)

    ok = conflicts == 0
    if conflicts:
        print(f"{conflicts} offsets were read with different contents: not writing anything")
    for tag in ("B", "O"):
        result = build_region(tag, chunks, regions.get(tag, set()))
        if result is None:
            ok = False
            continue
        base, data = result
        (report_bootloader if tag == "B" else report_option_bytes)(data)
        if conflicts:
            continue
        args.out.mkdir(parents=True, exist_ok=True)
        path = args.out / FILE_NAMES[tag].format(base=base)
        path.write_bytes(data)
        print(f"  wrote {path}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
