"""Check the AL65 VIA definition against a firmware build.

VIA definitions are written by hand, so nothing keeps them in step with the
firmware. This compares keyboards/<keyboard>/al65_via.json with what a build
of <keyboard>:default actually contains, and fails on any mismatch. The
keyboard is the port, yunzii/al65, or the vendor firmware, smart_kb16/mk650
(--keyboard).

  - the file is ASCII: VIA's Design tab reads it byte by byte, so other
    characters must be \\uXXXX escapes or they show as mojibake
  - vendorId / productId / matrix size: the generated info_config.h
  - layout: every matrix position of the LAYOUT in info.json, once
  - customKeycodes: the custom_keycodes enum compiled into the ELF (count,
    QK_KB_0 start, order through KEYCODE_SHORT_NAMES below)
  - Lighting menus, when the VIA JSON has them: the RGBLIGHT_EFFECT_MODE and
    rgb_matrix_effects enums compiled into the ELF (one dropdown option per
    mode, labels must name the effect: the dropdown index is the mode number
    the firmware receives)

The enums come from the ELF's DWARF (readelf --debug-dump=info), so effects
switched on or off in info.json or config.h are seen exactly as built.

Usage (after `make yunzii/al65:default`), from the repository root:

    uv run --no-project python util/al65/check_via_json.py

READELF (default arm-none-eabi-readelf) picks the readelf binary.
"""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
# custom_keycodes enumerator (al65.h, or mk650.h of the vendor firmware) ->
# shortName in the VIA JSON. A new keycode goes at the end of the enum, of the
# JSON and of this table: VIA and the keymaps stored on keyboards address
# custom keycodes by their position.
KEYCODE_SHORT_NAMES = {
    "AL_24G": "2.4G",
    "AL_BT1": "BLE1",
    "AL_BT2": "BLE2",
    "AL_BT3": "BLE3",
    "AL_MCTL": "Mctl",
    "AL_LPAD": "Lpad",
    "AL_LOPT": "Lopt",
    "AL_LCMD": "Lcmd",
    "AL_RCMD": "Rcmd",
    "AL_MAC": "Mac",
    "AL_WIN": "Win",
    "AL_WLCK": "Win Lock",
    "AL_RST": "Reset",
    "AL_BATT": "Batt",
    "AL_UGMD": "Mode",
    "AL_UGVU": "Brightness+",
    "AL_UGVD": "Brightness-",
    "AL_WHTE": "Rgb White",
    "KC_24G": "2.4G",
    "KC_BLE1": "BLE1",
    "KC_BLE2": "BLE2",
    "KC_BLE3": "BLE3",
    "KC_Mctl": "Mctl",
    "KC_Lpad": "Lpad",
    "KC_Lopt": "Lopt",
    "KC_Lcmd": "Lcmd",
    "KC_Rcmd": "Rcmd",
    "KC_MAC": "Mac",
    "KC_WIN": "Win",
    "WIN_LOCK": "Win Lock",
    "KC_RESET": "Reset",
    "KC_BAT": "Batt",
    "KC_MODE": "Mode",
    "KC_VAI": "Brightness+",
    "KC_VAD": "Brightness-",
    "KC_WHITE": "Rgb White",
}
QK_KB_0 = 0x7E00

# Dropdown labels that do not spell the enumerator name.
LABEL_ALIASES = {
    "RGB_MATRIX_NONE": "All Off",
    "RGBLIGHT_MODE_zero": "All Off",
    "RGBLIGHT_MODE_STATIC_LIGHT": "Solid Color",
    "RGB_MATRIX_CUSTOM_AL65_BAND_VAL": "Band Val",  # yunzii/al65: the vendor's BAND_VAL
}


def norm(text):
    """Lower-case ASCII letters and digits only: drops the Chinese prefixes,
    spaces, dots and slashes of the labels."""
    return re.sub(r"[^a-z0-9]", "", text.lower())


def dwarf_enums(elf, names):
    """{enum name: [(enumerator, value), ...]} for the named enums."""
    readelf = os.environ.get("READELF", "arm-none-eabi-readelf")
    out = subprocess.run([readelf, "--debug-dump=info", str(elf)], check=True, capture_output=True, text=True).stdout
    enums = {}
    current = None  # (name, level, list) of the enum being read
    pending = None  # enumeration_type DIE whose name is not read yet
    item = None  # enumerator being read: [name, value]
    die = re.compile(r"^\s*<(\d+)><[0-9a-f]+>: Abbrev Number: \d+(?: \((DW_TAG_\w+)\))?")
    attr = re.compile(r"^\s*<[0-9a-f]+>\s+(DW_AT_\w+)\s*:\s*(.*)$")
    for line in out.splitlines():
        m = die.match(line)
        if m:
            level, tag = int(m.group(1)), m.group(2)
            if current and item:
                current[2].append(tuple(item))
            item = None
            if current and level <= current[1]:
                enums.setdefault(current[0], current[2])
                current = None
            pending = level if tag == "DW_TAG_enumeration_type" else None
            if current and tag == "DW_TAG_enumerator":
                item = [None, None]
            continue
        m = attr.match(line)
        if not m:
            continue
        key, value = m.groups()
        value = value.split(": ")[-1].strip() if value.startswith("(") else value.strip()
        if pending is not None and key == "DW_AT_name":
            if value in names and value not in enums:
                current = (value, pending, [])
            pending = None
        elif item is not None and key == "DW_AT_name":
            item[0] = value
        elif item is not None and key == "DW_AT_const_value":
            item[1] = int(value.split()[0], 0)
    if current:
        if item:
            current[2].append(tuple(item))
        enums.setdefault(current[0], current[2])
    missing = [n for n in names if n not in enums]
    if missing:
        sys.exit(f"{elf}: no debug info for enum {', '.join(missing)}")
    return enums


def defines(header):
    return dict(re.findall(r"#\s*define\s+(\w+)\s+(\S+)", header.read_text()))


def via_positions(keymap):
    """Matrix positions in the KLE rows of the VIA JSON (labels "row,col";
    the decal and option markers VIA allows after a newline are dropped)."""
    out = []
    for row in keymap:
        for key in row:
            if isinstance(key, str):
                out.append(key.split("\n")[0])
    return out


def list_diff(what, have, want, key=lambda x: x):
    """Per-index differences of two lists, compared through key."""
    lines = []
    if len(have) != len(want):
        lines.append(f"{what}: {len(have)} in the VIA JSON, {len(want)} in the firmware")
    for i in range(max(len(have), len(want))):
        h = have[i] if i < len(have) else None
        w = want[i] if i < len(want) else None
        if h is None or w is None or key(h) != key(w):
            lines.append(f"{what} [{i}]: VIA JSON {h!r}, firmware {w!r}")
    return lines


def find_menu(menus, path):
    """The content list of the menu at path, e.g. ("Lighting", "Backlight")."""
    items = menus
    for label in path:
        items = next(m["content"] for m in items if m.get("label") == label)
    return items


def effect_options(menu, value_id):
    for control in menu:
        if control.get("type") == "dropdown" and control["content"][0] == value_id:
            return control["options"]
    sys.exit(f"no dropdown for {value_id}")


def expected_rgblight(enum):
    """Label of every rgblight mode number: "Breathing 1".."Breathing 4", ..."""
    # rgblight_modes.h: an upper-case name starts an effect (RGBLIGHT_MODE_BREATHING),
    # its further modes are lower-case (RGBLIGHT_MODE_breathing_3) or *_end.
    labels = {}
    groups = []  # (first enumerator, [mode numbers])
    for name, value in sorted(enum, key=lambda e: e[1]):
        short = name[len("RGBLIGHT_MODE_") :]
        if short == "zero":
            labels[value] = LABEL_ALIASES[name]
        elif short == "last":
            break
        elif short.isupper() and not short.endswith("_end"):
            groups.append((name, [value]))
        else:
            groups[-1][1].append(value)
    for base, values in groups:
        title = LABEL_ALIASES.get(base, base[len("RGBLIGHT_MODE_") :].replace("_", " ").title())
        for i, value in enumerate(sorted(values), 1):
            labels[value] = title if len(values) == 1 else f"{title} {i}"
    return [labels[v] for v in sorted(labels)]


def main():
    parser = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    parser.add_argument("--keyboard", default="yunzii/al65", help="keyboard folder, built with the default keymap")
    parser.add_argument("--json", type=Path, help="default: keyboards/<keyboard>/al65_via.json")
    parser.add_argument("--elf", type=Path, help="default: .build/<keyboard>_default.elf")
    parser.add_argument("--info-config", type=Path, help="default: the info_config.h of that build")
    parser.add_argument("--info-json", type=Path, help="default: keyboards/<keyboard>/keyboard.json, or info.json")
    args = parser.parse_args()
    kb_dir = ROOT / "keyboards" / args.keyboard
    target = args.keyboard.replace("/", "_") + "_default"
    args.json = args.json or kb_dir / "al65_via.json"
    args.elf = args.elf or ROOT / f".build/{target}.elf"
    args.info_config = args.info_config or ROOT / f".build/obj_{target}/src/info_config.h"
    args.info_json = args.info_json or next((kb_dir / n for n in ("keyboard.json", "info.json") if (kb_dir / n).exists()), kb_dir / "keyboard.json")

    via = json.loads(args.json.read_text(encoding="utf-8"))
    info = json.loads(args.info_json.read_text(encoding="utf-8"))
    config = defines(args.info_config)
    lighting = any(m.get("label") == "Lighting" for m in via.get("menus", []))
    enums = dwarf_enums(args.elf, {"custom_keycodes"} | ({"RGBLIGHT_EFFECT_MODE", "rgb_matrix_effects"} if lighting else set()))
    errors = []

    def check(ok, message):
        if not ok:
            errors.append(message)

    # VIA's Design tab reads the file with FileReader.readAsBinaryString, one
    # character per byte, so raw UTF-8 shows as mojibake: write \uXXXX.
    raw = args.json.read_bytes()
    bad = sorted({i for i, b in enumerate(raw) if b >= 0x80})
    if bad:
        line = raw[: bad[0]].count(b"\n") + 1
        check(False, f"non-ASCII bytes (first on line {line}): VIA reads the file byte by byte, write non-ASCII characters as \\uXXXX escapes")

    # USB IDs and matrix size
    check(int(via["vendorId"], 16) == int(config["VENDOR_ID"], 16), f"vendorId {via['vendorId']} != firmware {config['VENDOR_ID']}")
    check(int(via["productId"], 16) == int(config["PRODUCT_ID"], 16), f"productId {via['productId']} != firmware {config['PRODUCT_ID']}")
    check(via["matrix"] == {"rows": int(config["MATRIX_ROWS"]), "cols": int(config["MATRIX_COLS"])}, f"matrix {via['matrix']} != firmware {config['MATRIX_ROWS']}x{config['MATRIX_COLS']}")

    # Layout: the same matrix positions, each once
    layout = next(iter(info["layouts"].values()))["layout"]
    firmware_keys = sorted(f"{k['matrix'][0]},{k['matrix'][1]}" for k in layout)
    via_keys = via_positions(via["layouts"]["keymap"])
    dupes = sorted({k for k in via_keys if via_keys.count(k) > 1})
    check(not dupes, f"layout: matrix positions twice in the VIA JSON: {dupes}")
    check(sorted(set(via_keys)) == sorted(set(firmware_keys)), f"layout: only in VIA JSON {sorted(set(via_keys) - set(firmware_keys))}, only in firmware {sorted(set(firmware_keys) - set(via_keys))}")

    # Custom keycodes
    keycodes = enums["custom_keycodes"]
    check(keycodes and keycodes[0][1] == QK_KB_0, f"custom_keycodes must start at QK_KB_0 (0x{QK_KB_0:04X}), got {keycodes[:1]}")
    check([v for _, v in keycodes] == list(range(QK_KB_0, QK_KB_0 + len(keycodes))), "custom_keycodes values are not consecutive")
    unknown = [n for n, _ in keycodes if n not in KEYCODE_SHORT_NAMES]
    check(not unknown, f"custom_keycodes {unknown} missing from KEYCODE_SHORT_NAMES in {Path(__file__).name}")
    want = [KEYCODE_SHORT_NAMES.get(n, n) for n, _ in keycodes]
    have = [k.get("shortName") for k in via["customKeycodes"]]
    errors += list_diff("customKeycodes shortName", have, want)

    # Lighting effects: dropdown index == mode number in the firmware
    underglow = backlight = []
    if lighting:
        menus = via["menus"]
        underglow = effect_options(find_menu(menus, ("Lighting", "Underglow")), "id_qmk_rgblight_effect")
        want = expected_rgblight(enums["RGBLIGHT_EFFECT_MODE"])
        errors += list_diff("Underglow effect", underglow, want, norm)

        backlight = effect_options(find_menu(menus, ("Lighting", "Backlight")), "id_qmk_rgb_matrix_effect")
        matrix = [n for n, _ in sorted(enums["rgb_matrix_effects"], key=lambda e: e[1]) if n != "RGB_MATRIX_EFFECT_MAX"]
        want = [LABEL_ALIASES.get(n, n[len("RGB_MATRIX_") :]) for n in matrix]
        errors += list_diff("Backlight effect", backlight, want, norm)

    if errors:
        print(f"{args.json.relative_to(ROOT) if args.json.is_relative_to(ROOT) else args.json} does not match the firmware:", file=sys.stderr)
        for e in errors:
            print(f"  - {e}", file=sys.stderr)
        sys.exit(1)
    lights = f", {len(underglow)} underglow and {len(backlight)} backlight effects" if lighting else ", no lighting menus"
    print(f"OK: {len(via_keys)} keys, {len(have)} custom keycodes{lights} match the firmware")


if __name__ == "__main__":
    main()
