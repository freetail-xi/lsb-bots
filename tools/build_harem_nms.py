#!/usr/bin/env python3
"""Build bot_harem_data.h from NM_DESIGN.md section 2 and the era king list.

The field rows are the markdown table in NM_DESIGN.md. A row whose Out or Repop
is at least 21 hours (1260 minutes) is scheduled as a long NM. Serket, the live
endgame HNMs, and the era king pairs are appended. Zone ids come from
scripts/enum/zone.codegen.lua in the server tree.
"""

import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
DESIGN = ROOT / "NM_DESIGN.md"
ZONE = Path("/home/cocien/src/server-grokbuild/scripts/enum/zone.codegen.lua")
OUT = ROOT / "bot_harem_data.h"

LONG_MIN = 21 * 60


def zones() -> dict[str, int]:
    text = ZONE.read_text()
    found = {}
    for name, num in re.findall(r"^\s+([A-Z0-9_]+)\s+=\s+(\d+),", text, re.M):
        found[name] = int(num)
    return found


def zone_key(label: str) -> str:
    return re.sub(r"[^A-Z0-9]+", "_", label.strip().upper()).strip("_")


def minutes(cell: str) -> int:
    cell = cell.strip().replace("—", "").replace("-", "")
    if not cell:
        return 0
    match = re.fullmatch(r"(\d+)m", cell)
    if not match:
        raise SystemExit(f"bad duration {cell!r}")
    return int(match.group(1))


def hours(cell: str) -> tuple[int, int]:
    cell = cell.strip()
    if cell in {"", "—", "-"}:
        return (255, 255)
    match = re.fullmatch(r"(\d+)-(\d+)", cell)
    if not match:
        raise SystemExit(f"bad hours {cell!r}")
    return (int(match.group(1)), int(match.group(2)))


def percent(cell: str) -> int:
    cell = cell.strip()
    if cell in {"", "—", "-"}:
        return 0
    return int(cell)


def cpp(text: str) -> str:
    return text.replace("\\", "\\\\").replace('"', '\\"')


def row(zone, lo, hi, hour0, hour1, out_min, repop, chance, kind, which, name, zone_name, holders, var) -> str:
    var_cpp = "nullptr" if not var else f'"{cpp(var)}"'
    return (
        f'    Nm{{ {zone}, {lo}, {hi}, {hour0}, {hour1}, {out_min}, {repop}, {chance}, '
        f'{kind}, {which}, "{cpp(name)}", "{cpp(zone_name)}", "{cpp(holders)}", {var_cpp} }},'
    )


def parse_table(ids: dict[str, int]) -> list[str]:
    lines = []
    started = False
    for raw in DESIGN.read_text().splitlines():
        if raw.startswith("| Lv | Zone |"):
            started = True
            continue
        if not started:
            continue
        if not raw.startswith("|"):
            if lines:
                break
            continue
        if raw.startswith("| ---"):
            continue
        cells = [cell.strip() for cell in raw.strip().strip("|").split("|")]
        if len(cells) != 8:
            raise SystemExit(f"expected 8 cells, got {len(cells)}: {raw}")
        lv, zone_name, name, holders, pct, out, hour, repop = cells
        lo_s, hi_s = lv.split("-")
        key = zone_key(zone_name)
        if key not in ids:
            raise SystemExit(f"unknown zone {zone_name!r} -> {key}")
        if holders.strip() in {"", "—", "-"}:
            holders = ""
        hour0, hour1 = hours(hour)
        out_min = minutes(out)
        repop_min = minutes(repop)
        kind = 1 if out_min >= LONG_MIN or repop_min >= LONG_MIN else 0
        lines.append(row(ids[key], int(lo_s), int(hi_s), hour0, hour1, out_min, repop_min, percent(pct), kind, 0, name, zone_name, holders, ""))
    if not lines:
        raise SystemExit("no NM rows")
    return lines


def extras(ids: dict[str, int]) -> list[str]:
    # Serket and the other live long HNMs. Kings follow the era module's variables.
    # which 0 is the NQ king, which 1 the HQ. The HQ row is used when the NQ streak is past 6.
    spec = [
        (200, 70, 70, 1, 0, "Serket", "garlaige citadel", "", ""),
        (7, 95, 95, 1, 0, "Tiamat", "attohwa chasm", "", ""),
        (5, 95, 95, 1, 0, "Jormungand", "uleguerand range", "", ""),
        (190, 95, 95, 1, 0, "Vrtra", "king ranperres tomb", "", ""),
        (61, 85, 85, 1, 0, "Cerberus", "mount zhayolm", "", ""),
        (51, 80, 80, 1, 0, "Hydra", "wajaom woodlands", "", ""),
        (79, 85, 85, 1, 0, "Khimaira", "caedarva mire", "", ""),
        (154, 90, 90, 2, 0, "Fafnir", "dragons aery", "", "[HNM]Fafnir"),
        (154, 90, 90, 2, 1, "Nidhogg", "dragons aery", "", "[HNM]Fafnir"),
        (128, 70, 70, 2, 0, "Adamantoise", "valley of sorrows", "", "[HNM]Adamantoise"),
        (128, 85, 85, 2, 1, "Aspidochelone", "valley of sorrows", "", "[HNM]Adamantoise"),
        (127, 70, 70, 2, 0, "Behemoth", "behemoths dominion", "", "[HNM]Behemoth"),
        (127, 85, 85, 2, 1, "King Behemoth", "behemoths dominion", "", "[HNM]Behemoth"),
    ]
    lines = []
    for zone, lo, hi, kind, which, name, zone_name, holders, var in spec:
        if zone not in ids.values():
            raise SystemExit(f"zone id {zone} missing")
        lines.append(row(zone, lo, hi, 255, 255, 0, 0, 0, kind, which, name, zone_name, holders, var))
    return lines


def main() -> None:
    ids = zones()
    body = parse_table(ids) + extras(ids)
    text = f"""#pragma once

// Generated by tools/build_harem_nms.py from NM_DESIGN.md section 2.
// Do not edit by hand. kind 0 is a field lottery, kind 1 a long-respawn NM
// scheduled as an HNM, kind 2 an era king (which 0 NQ, which 1 HQ).

#include <array>
#include <cstdint>

namespace bots::harem
{{

struct Nm
{{
    uint16_t    zone;
    uint8_t     lo;
    uint8_t     hi;
    uint8_t     hourStart; // 255: no Vana hour window
    uint8_t     hourEnd;
    uint16_t    outMin;
    uint16_t    repopMin;
    uint8_t     chance;
    uint8_t     kind;
    uint8_t     which;
    const char* name;
    const char* zoneName;
    const char* placeholders;
    const char* serverVar;
}};

inline constexpr std::array<Nm, {len(body)}> kNms{{ {{
{chr(10).join(body)}
}} }};

}} // namespace bots::harem
"""
    OUT.write_text(text)
    print(f"wrote {OUT} ({len(body)} rows)")


if __name__ == "__main__":
    sys.exit(main())
