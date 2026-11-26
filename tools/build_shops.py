"""Build bot_shops_data.h from the server's shop Lua and NPC positions.

    python -I tools/build_shops.py <freetail-server>

Stock is not a SQL table. Guild pattern shops live in scripts/data/guild_shops.lua,
the always-open guild material lists in scripts/globals/shop.lua (generalGuildStock),
and town vendors inline in scripts/zones/<zone>/npcs/*.lua. Positions come from
data/zones/<zone>/npcs.yaml. Item and skill ids are the server's own enums.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
NONE_HOLIDAY = 255


def snake(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "", name.lower())


def c_string(text: str) -> str:
    return text.replace("\\", "\\\\").replace('"', '\\"')


def parse_items(server: Path) -> dict[str, int]:
    text = (server / "scripts/enum/item.lua").read_text("utf8", errors="replace")
    return {name: int(num) for name, num in re.findall(r"^\s+([A-Z0-9_]+)\s*=\s*(\d+)\s*,", text, re.M)}


def parse_ranks(server: Path) -> dict[str, int]:
    text = (server / "scripts/enum/craft_rank.lua").read_text("utf8", errors="replace")
    return {name: int(num) for name, num in re.findall(r"^\s+([A-Z0-9_]+)\s*=\s*(\d+)\s*,", text, re.M)}


def parse_days(server: Path) -> dict[str, int]:
    text = (server / "scripts/enum/day.lua").read_text("utf8", errors="replace")
    return {name: int(num) for name, num in re.findall(r"^\s+([A-Z0-9_]+)\s*=\s*(\d+)\s*,", text, re.M)}


def parse_skills(server: Path) -> dict[str, int]:
    skills = {}
    text = (server / "data/enums/skill_type.yaml").read_text("utf8")
    for name, num in re.findall(r"^  ([a-z0-9_]+):\s+(\d+)", text, re.M):
        skills[name.upper()] = int(num)
    return skills


def parse_zones(server: Path) -> dict[str, int]:
    text = (server / "sql/zone_settings.sql").read_text("utf8", errors="replace")
    zones = {}
    for num, name in re.findall(r"VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", text):
        zones[snake(name)] = int(num)
    return zones


def parse_positions(server: Path, zones: dict[str, int]) -> dict[tuple[int, str], tuple[float, float, float]]:
    """(zone id, script name) -> (x, y, z). First spawn wins."""
    found: dict[tuple[int, str], tuple[float, float, float]] = {}
    root = server / "data/zones"
    for path in root.glob("*/npcs.yaml"):
        zone = zones.get(snake(path.parent.name))
        if zone is None:
            continue
        name = None
        for line in path.read_text("utf8", errors="replace").splitlines():
            script = re.match(r"\s+script:\s+['\"]?([^'\"#\n]+)", line)
            if script:
                name = script.group(1).strip()
                continue
            at = re.match(r"\s+at:\s+\[\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)", line)
            if at and name:
                key = (zone, name)
                if key not in found:
                    found[key] = (float(at.group(1)), float(at.group(2)), float(at.group(3)))
                name = None
    return found


def on_trigger(text: str) -> str:
    start = re.search(r"entity\.onTrigger\s*=\s*function", text)
    if not start:
        return ""
    lines = text[start.end() :].splitlines()
    body = []
    for line in lines:
        if re.match(r"end\b", line):
            break
        body.append(line)
    return "\n".join(body)


def parse_general_guild(server: Path, items: dict[str, int], ranks: dict[str, int], skills: dict[str, int]) -> dict[str, list[tuple[int, int, int, int]]]:
    """skill name -> [(item, price, rank, skill id)]."""
    text = (server / "scripts/globals/shop.lua").read_text("utf8", errors="replace")
    marker = text.find("xi.shop.generalGuildStock")
    if marker < 0:
        return {}
    # The next top-level assignment ends the table.
    rest = text[marker:]
    end = re.search(r"\nxi\.\w+\.\w+\s*=", rest[1:])
    block = rest[: end.start() + 1] if end else rest
    out: dict[str, list[tuple[int, int, int, int]]] = {}
    skill = None
    skill_id = 0
    for line in block.splitlines():
        named = re.search(r"\[xi\.skill\.([A-Z0-9_]+)\]", line)
        if named:
            skill = named.group(1)
            skill_id = skills.get(skill, 0)
            out.setdefault(skill, [])
            continue
        row = re.search(r"xi\.item\.([A-Z0-9_]+)\s*,\s*(\d+)\s*,\s*xi\.craftRank\.([A-Z0-9_]+)", line)
        if row and skill and skill_id:
            item = items.get(row.group(1))
            rank = ranks.get(row.group(3))
            if item is not None and rank is not None:
                out[skill].append((item, int(row.group(2)), rank, skill_id))
    return out


def parse_guild_shops(server: Path, items: dict[str, int], days: dict[str, int]) -> dict[str, dict]:
    text = (server / "scripts/data/guild_shops.lua").read_text("utf8", errors="replace")
    shops: dict[str, dict] = {}
    current = None
    for line in text.splitlines():
        named = re.match(r"\s{4}\['([^']+)'\]\s*=", line)
        if named:
            current = named.group(1)
            shops[current] = {"hours": (0, 24), "holiday": NONE_HOLIDAY, "shared": None, "stock": []}
            continue
        if current is None:
            continue
        hours = re.search(r"hours\s*=\s*\{\s*(\d+)\s*,\s*(\d+)\s*\}", line)
        if hours:
            shops[current]["hours"] = (int(hours.group(1)), int(hours.group(2)))
            continue
        holiday = re.search(r"holiday\s*=\s*xi\.day\.([A-Z0-9_]+)", line)
        if holiday:
            shops[current]["holiday"] = days.get(holiday.group(1), NONE_HOLIDAY)
            continue
        shared = re.search(r"sharedStock\s*=\s*'([^']+)'", line)
        if shared:
            shops[current]["shared"] = shared.group(1)
            continue
        if "id = xi.item." not in line or "buyMax" not in line:
            continue
        item_name = re.search(r"xi\.item\.([A-Z0-9_]+)", line)
        buy = re.search(r"buyMax\s*=\s*(\d+)", line)
        initial = re.search(r"initial\s*=\s*(\d+)", line)
        restock = re.search(r"restockRate\s*=\s*(\d+)", line)
        if not (item_name and buy and initial and restock):
            continue
        # initial 0 and no restock: the shelf never offers it (offered is locked at open).
        if int(initial.group(1)) <= 0 and int(restock.group(1)) <= 0:
            continue
        item = items.get(item_name.group(1))
        price = int(buy.group(1))
        if item and price > 0:
            shops[current]["stock"].append((item, price, 0, 0))
    for name, shop in shops.items():
        shared = shop["shared"]
        if not shared or shared not in shops:
            continue
        shop["stock"] = list(shops[shared]["stock"])
        if shop["hours"] == (0, 24):
            shop["hours"] = shops[shared]["hours"]
        if shop["holiday"] == NONE_HOLIDAY:
            shop["holiday"] = shops[shared]["holiday"]
    return shops


def parse_npc_shops(server: Path, items: dict[str, int], guild_stock: dict[str, list]) -> list[dict]:
    """Town and general-guild vendors whose onTrigger opens a shop directly."""
    vendors = []
    root = server / "scripts/zones"
    for path in root.glob("*/npcs/*.lua"):
        zone_name = path.parent.parent.name
        text = path.read_text("utf8", errors="replace")
        body = on_trigger(text)
        if not body:
            continue
        if "xi.guildShops.onTrigger" in body:
            continue
        name = path.stem
        if "generalGuildStock" in body:
            skill = re.search(r"xi\.skill\.([A-Z0-9_]+)", body)
            stock = guild_stock.get(skill.group(1), []) if skill else []
            if stock:
                vendors.append({"zone": zone_name, "name": name, "guild": 0, "hours": (0, 24), "holiday": NONE_HOLIDAY, "stock": stock})
            continue
        nation = "xi.shop.nation" in body
        if "xi.shop.general" not in body and not nation:
            continue
        stock = []
        for row in re.finditer(r"xi\.item\.([A-Z0-9_]+)\s*,\s*(\d+)(?:\s*,\s*(\d+))?", body):
            if nation and row.group(3) is not None and int(row.group(3)) != 3:
                # Place 1 and 2 depend on the nation's conquest rank. Place 3 is always on the shelf.
                continue
            item = items.get(row.group(1))
            price = int(row.group(2))
            if item and price > 0:
                stock.append((item, price, 0, 0))
        if stock:
            vendors.append({"zone": zone_name, "name": name, "guild": 0, "hours": (0, 24), "holiday": NONE_HOLIDAY, "stock": stock})
    return vendors


def main() -> int:
    if len(sys.argv) < 2:
        print("usage: python -I tools/build_shops.py <freetail-server>", file=sys.stderr)
        return 1
    server = Path(sys.argv[1])
    items = parse_items(server)
    ranks = parse_ranks(server)
    days = parse_days(server)
    skills = parse_skills(server)
    zones = parse_zones(server)
    positions = parse_positions(server, zones)
    guild_stock = parse_general_guild(server, items, ranks, skills)
    guild_shops = parse_guild_shops(server, items, days)

    vendors = parse_npc_shops(server, items, guild_stock)
    for name, shop in guild_shops.items():
        if not shop["stock"] or shop["shared"]:
            # An alias is the same shelf as its canonical NPC; the canonical row is the one we walk to.
            # Aliases still have their own NPC, so keep them: the nearest open counter can be the alias.
            pass
        if not shop["stock"]:
            continue
        # The NPC file's zone is unknown here. Every yaml spawn of this script name is a counter.
        spawns = [(zone, pos) for (zone, npc), pos in positions.items() if npc == name]
        if not spawns:
            print(f"no position for guild NPC {name}")
            continue
        for zone, pos in spawns:
            vendors.append(
                {
                    "zone_id": zone,
                    "pos": pos,
                    "name": name,
                    "guild": 1,
                    "hours": shop["hours"],
                    "holiday": shop["holiday"],
                    "stock": shop["stock"],
                }
            )

    placed = []
    missing = 0
    for vendor in vendors:
        if "zone_id" in vendor:
            placed.append(vendor)
            continue
        zone = zones.get(snake(vendor["zone"]))
        pos = positions.get((zone, vendor["name"])) if zone is not None else None
        if pos is None:
            missing += 1
            continue
        vendor["zone_id"] = zone
        vendor["pos"] = pos
        placed.append(vendor)

    # Same counter, same item: keep the lower price.
    offers: list[tuple[int, int, int, int]] = []
    rows = []
    for vendor in placed:
        seen: dict[int, tuple[int, int, int, int]] = {}
        for item, price, rank, skill in vendor["stock"]:
            prev = seen.get(item)
            if prev is None or price < prev[1]:
                seen[item] = (item, price, rank, skill)
        stock = list(seen.values())
        if not stock:
            continue
        first = len(offers)
        offers.extend(stock)
        rows.append((vendor, first, len(stock)))

    lines = [
        "// Generated by tools/build_shops.py from the server's shop Lua and data/zones/*/npcs.yaml.",
        "// Do not edit by hand. Item prices are the script's list price (guild rows use buyMax, the empty-shelf price).",
        "#pragma once",
        "",
        "#include <cstdint>",
        "",
        "namespace bots::shops",
        "{",
        "",
        "struct Offer",
        "{",
        "    uint16_t item;",
        "    uint32_t price;",
        "    uint8_t  rank;  // craft rank required by a general guild shop; 0 when the shelf has none",
        "    uint8_t  skill; // xi.skill id for that rank; 0 when rank is not checked",
        "};",
        "",
        "struct Vendor",
        "{",
        "    uint16_t    zone;",
        "    float       x;",
        "    float       y;",
        "    float       z;",
        "    uint8_t     guild; // 1: guild buy packet and shop hours. 0: the ordinary shop packet, open all day",
        "    uint8_t     openHour;",
        "    uint8_t     closeHour;",
        "    uint8_t     holiday; // vanadiel weekday the guild is shut; 255 when it has no holiday",
        "    uint16_t    first;",
        "    uint16_t    count;",
        "    const char* name;",
        "};",
        "",
        f"inline constexpr Offer kOffers[] = {{",
    ]
    for item, price, rank, skill in offers:
        lines.append(f"    Offer{{ {item}, {price}, {rank}, {skill} }},")
    lines.append("};")
    lines.append("")
    lines.append("inline constexpr Vendor kVendors[] = {")
    for vendor, first, count in rows:
        x, y, z = vendor["pos"]
        open_hour, close_hour = vendor["hours"]
        lines.append(
            "    Vendor{{ {zone}, {x:.3f}f, {y:.3f}f, {z:.3f}f, {guild}, {open}, {close}, {holiday}, {first}, {count}, \"{name}\" }},".format(
                zone=vendor["zone_id"],
                x=x,
                y=y,
                z=z,
                guild=vendor["guild"],
                open=open_hour,
                close=close_hour,
                holiday=vendor["holiday"],
                first=first,
                count=count,
                name=c_string(vendor["name"]),
            )
        )
    lines.append("};")
    lines.append("")
    lines.append("} // namespace bots::shops")
    lines.append("")

    out = HERE / "bot_shops_data.h"
    out.write_text("\n".join(lines), encoding="utf8")
    print(f"wrote {out.name}: {len(rows)} vendors, {len(offers)} offers, {missing} npc scripts with no position")

    wanted = {
        "willow rod": items.get("WILLOW_FISHING_ROD"),
        "lugworm": items.get("LUGWORM"),
        "arrowwood lumber": items.get("PIECE_OF_ARROWWOOD_LUMBER"),
        "fire crystal": items.get("FIRE_CRYSTAL"),
    }
    have = {item for item, _, _, _ in offers}
    for label, item in wanted.items():
        print(f"  {label} ({item}): {'yes' if item in have else 'NO VENDOR'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
