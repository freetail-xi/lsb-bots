# HELM yields for CRAFT_SUPPLY. Read-only. Standard library only.
# Drops come from scripts/globals/hobbies/helm/data.lua. Item ids are item_basic.name.
# Zone ids are zone_settings. The aggro floor is the same rule as tools/build_craft_guides.py.
#
#   python -I tools/build_helm_supply.py C:\Users\ryneb\src\freetail-server

import re
import sys
from pathlib import Path

GATED_PARTS = (
    "dynamis",
    "abyssea",
    "escha",
    "reisenjima",
    "promyvion",
    "provenance",
    "walk_of_echoes",
    "mog_garden",
    "sacrarium",
    "phomiuna",
    "altaieu",
    "huxzoi",
    "ru_hmet",
    "ruhmet",
    "lufaise",
    "misareaux",
    "tavnazian",
    "western_adoulin",
    "eastern_adoulin",
    "ceizak",
    "yahse",
    "hennetiel",
    "morimar",
    "yorcia",
    "marjami",
    "kamihr",
    "sih_gates",
    "moh_gates",
    "dho_gates",
    "woh_gates",
    "cirdas",
    "rakaznar",
)

# Same ids bot_world.cpp afterEra treats as unreachable.
ABYSSSEA = {15, 45, 132, 215, 216, 217, 218, 253, 254, 255}

# Matches scripts/enum/helm_type.lua and the point names in bot_ai.cpp kHelm.
KINDS = {
    "HARVESTING": 1,
    "EXCAVATION": 2,
    "LOGGING": 3,
    "MINING": 4,
}

WATCH = {
    640: "Chunk of Copper Ore",
    705: "Piece of Arrowwood Lumber",
    840: "Chocobo Feather",
    4098: "Wind Crystal",
    4509: "Flask of Distilled Water",
}


def aggro_floor(path: Path) -> int:
    """Lowest spawn level of a template with behaviors.aggressive true. 0 when none."""
    if not path.exists():
        return 0
    aggressive: set[str] = set()
    special: set[str] = set()
    levels: dict[str, list[int]] = {}
    section = None
    current = None
    spawn = None
    for raw in path.read_text("utf8", errors="replace").splitlines():
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        indent = len(raw) - len(raw.lstrip())
        line = raw.strip()
        if indent == 0:
            section = line.rstrip(":")
            current = spawn = None
            continue
        if section == "templates":
            if indent == 2 and line.endswith(":"):
                current = line[:-1]
            elif current and line.startswith("type:") and re.search(r"notorious|scripted|event|fished|pet|ally", line):
                special.add(current)
            elif current and line.startswith("aggressive:") and re.search(r"\btrue\b", line):
                aggressive.add(current)
        elif section == "spawns":
            if indent == 2:
                spawn = None
            elif line.startswith("template:"):
                spawn = line.split(":", 1)[1].strip().split("#")[0].strip()
            elif line.startswith("level:") and spawn:
                nums = [int(n) for n in re.findall(r"\d+", line)]
                if nums:
                    levels.setdefault(spawn, []).append(min(nums))
    floors = []
    for name in aggressive:
        base = name.split("#")[0].strip()
        if base in special or base.endswith("_fished") or base not in levels:
            continue
        floors.append(min(levels[base]))
    return min(floors) if floors else 0


def gated(token: str, folder: str) -> bool:
    if token.endswith("_S") or token.startswith("ABYSSEA"):
        return True
    low = folder.lower().replace(" ", "_")
    if low.endswith("_[s]") or "_(s)" in low:
        return True
    return any(part in low for part in GATED_PARTS)


def load_items(server: Path) -> dict[str, int]:
    items: dict[str, int] = {}
    pat = re.compile(r"INSERT INTO `item_basic` VALUES \((\d+),\d+,'((?:\\'|[^'])*)'")
    for line in (server / "sql/item_basic.sql").read_text("utf8", errors="replace").splitlines():
        match = pat.search(line)
        if not match:
            continue
        name = match.group(2).replace("\\'", "'").upper()
        items.setdefault(name, int(match.group(1)))
    return items


def load_zones(server: Path) -> dict[str, tuple[int, str]]:
    zones: dict[str, tuple[int, str]] = {}
    pat = re.compile(r"INSERT INTO `zone_settings` VALUES \((\d+),'[^']*',\d+,'([^']+)'\)")
    for line in (server / "sql/zone_settings.sql").read_text("utf8", errors="replace").splitlines():
        match = pat.search(line)
        if not match:
            continue
        folder = match.group(2)
        token = re.sub(r"[^A-Z0-9]", "", folder.upper())
        # Grauberg_[S] and GRAUBERG_S both become GRAUBERGS. The lua token is the key.
        zones[token] = (int(match.group(1)), folder)
    return zones


def parse_helm(text: str) -> list[tuple[str, str, str]]:
    rows: list[tuple[str, str, str]] = []
    kind = None
    zone = None
    in_drops = False
    for line in text.splitlines():
        helm = re.search(r"\[xi\.helmType\.(\w+)\]", line)
        if helm and line.strip().startswith("["):
            kind = helm.group(1)
            in_drops = False
            continue
        found = re.search(r"\[xi\.zone\.(\w+)\]", line)
        if found:
            zone = found.group(1)
            in_drops = False
            continue
        if re.search(r"\bdrops\s*=", line):
            in_drops = True
            continue
        if in_drops and re.search(r"\bpoints\s*=", line):
            in_drops = False
            continue
        if not in_drops or kind is None or zone is None:
            continue
        for item in re.findall(r"xi\.item\.(\w+)", line):
            rows.append((kind, zone, item))
    return rows


def recipes_for(server: Path, item_id: int) -> list[str]:
    found = []
    pat = re.compile(r"INSERT INTO `synth_recipes` VALUES \(([^;]+)\);")
    text = (server / "sql/synth_recipes.sql").read_text("utf8", errors="replace")
    for match in pat.finditer(text):
        body = match.group(1)
        if body.startswith("--"):
            continue
        parts = [part.strip() for part in body.split(",")]
        if len(parts) < 30:
            continue
        try:
            desynth = int(parts[1])
            result = int(parts[21])
        except ValueError:
            continue
        if desynth != 0 or result != item_id:
            continue
        tag = parts[-1]
        if tag not in {"NULL", "null"}:
            continue
        found.append(
            f"id {parts[0]} wood {parts[3]} smith {parts[4]} gold {parts[5]} cloth {parts[6]} "
            f"leather {parts[7]} bone {parts[8]} alchemy {parts[9]} cook {parts[10]} "
            f"crystal {parts[11]} ing {parts[13]} name {parts[29]}"
        )
    return found


def main() -> None:
    server = Path(sys.argv[1] if len(sys.argv) > 1 else r"C:\Users\ryneb\src\freetail-server")
    out = Path(__file__).resolve().parent.parent / "bot_helm_data.h"
    items = load_items(server)
    zones = load_zones(server)
    folders = {path.name.lower(): path for path in (server / "data/zones").iterdir() if path.is_dir()}
    raw = parse_helm((server / "scripts/globals/hobbies/helm/data.lua").read_text("utf8", errors="replace"))

    kept: dict[tuple[int, int, int], int] = {}
    dropped = {"item": 0, "zone": 0, "gated": 0, "era": 0, "kind": 0}
    floors: dict[int, int] = {}
    unresolved: set[str] = set()

    for kind_name, zone_token, item_name in raw:
        kind = KINDS.get(kind_name)
        if kind is None:
            dropped["kind"] += 1
            continue
        item_id = items.get(item_name)
        if item_id is None:
            dropped["item"] += 1
            unresolved.add(item_name)
            continue
        zone = zones.get(re.sub(r"[^A-Z0-9]", "", zone_token))
        if zone is None:
            dropped["zone"] += 1
            unresolved.add(zone_token)
            continue
        zone_id, folder = zone
        if zone_id >= 256 or zone_id in ABYSSSEA:
            dropped["era"] += 1
            continue
        if gated(zone_token, folder):
            dropped["gated"] += 1
            continue
        if zone_id not in floors:
            folder_path = folders.get(folder.lower())
            floors[zone_id] = aggro_floor(folder_path / "mobs.yaml") if folder_path else 0
        floor = min(floors[zone_id], 255)
        kept[(item_id, zone_id, kind)] = floor

    rows = sorted(kept.items())
    lines = [
        "// Generated by tools/build_helm_supply.py. Do not edit by hand.",
        "// Drops: scripts/globals/hobbies/helm/data.lua (weight, xi.item).",
        "// Item ids: sql/item_basic.sql name column. Zone ids: sql/zone_settings.sql.",
        "// floor is the lowest aggressive-mob level in that zone (0 means none), same rule as the craft guides.",
        "// Gated, (S), Abyssea, and zone ids 256 and up are left out.",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "",
        "namespace bots::helmdata",
        "{",
        "",
        "constexpr uint8_t kHarvest  = 1; // Harvesting Point, sickle",
        "constexpr uint8_t kExcavate = 2; // Excavation Point, pickaxe",
        "constexpr uint8_t kLogging  = 3; // Logging Point, hatchet",
        "constexpr uint8_t kMining   = 4; // Mining Point, pickaxe",
        "",
        "struct Drop",
        "{",
        "    uint16_t item;",
        "    uint16_t zone;",
        "    uint8_t  kind;",
        "    uint8_t  floor;",
        "};",
        "",
        f"inline constexpr std::array<Drop, {len(rows)}> kDrops{{{{",
    ]
    for (item_id, zone_id, kind), floor in rows:
        lines.append(f"    Drop{{ {item_id}, {zone_id}, {kind}, {floor} }},")
    lines += [
        "}};",
        "",
        "} // namespace bots::helmdata",
        "",
    ]
    out.write_text("\n".join(lines), encoding="utf-8")
    print(f"wrote {out} rows {len(rows)} dropped {dropped}")
    if unresolved:
        print("unresolved", ", ".join(sorted(unresolved)[:40]))

    shop_ids: set[int] = set()
    shop = Path(__file__).resolve().parent.parent / "bot_shops_data.h"
    if shop.exists():
        for match in re.finditer(r"Offer\{\s*(\d+),", shop.read_text("utf8", errors="replace")):
            shop_ids.add(int(match.group(1)))
    by_item: dict[int, list[tuple[int, int, int]]] = {}
    for (item_id, zone_id, kind), floor in rows:
        by_item.setdefault(item_id, []).append((zone_id, kind, floor))
    for item_id, name in WATCH.items():
        print(f"--- {item_id} {name} shop {item_id in shop_ids}")
        for zone_id, kind, floor in by_item.get(item_id, []):
            print(f"  helm zone {zone_id} kind {kind} floor {floor}")
        for line in recipes_for(server, item_id):
            print(" ", line)


if __name__ == "__main__":
    main()
