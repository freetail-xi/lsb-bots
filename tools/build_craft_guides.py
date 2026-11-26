"""Build bot_craft_guide_data.h from the bg-wiki mirror and this server's SQL.

    python -I tools/build_craft_guides.py <freetail-server> [wiki.db]

Reads the mirror read-only and the server's synth, item, and fishing SQL. A craft step is kept
only when the result is a synth_recipes row with an empty content_tag (the same rows bot_trade.cpp
loads). A fishing step is kept only when the fish, rod, bait, and zone are in the fishing SQL.
Zones that need a mission or key item are dropped. The script is deterministic and uses the
standard library only.
"""

import re
import sqlite3
import sys
import zlib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
WIKI_DEFAULT = Path(r"C:\Users\ryneb\llm-cluster\lsb-llm\wiki\bgwiki.db")

# Craft index matches synth_recipes columns and SkillType Wood..Cook.
CRAFTS = (
    "woodworking",
    "smithing",
    "goldsmithing",
    "clothcraft",
    "leathercraft",
    "bonecraft",
    "alchemy",
    "cooking",
)

# Pages that give a level-by-level path. Cooking is Cooking With Kage, the rank lists on Cooking,
# and the cooking table on the Catseye page. Desynth rows are not steps. Guild-point key items are not steps.
CRAFT_PAGES = {
    "smithing": (
        "Smithing Guide by Byrthnoth",
        "Post 70 Smithing Guide by Ohgami",
        "CatseyeXI Crafting Guide",
    ),
    "goldsmithing": (
        "Goldsmithing Guide by Gatsby",
        "Goldsmithing Guide by Byrthnoth",
        "CatseyeXI Crafting Guide",
    ),
    "clothcraft": (
        "Clothcraft Guide by Ohgami",
        "Community Clothcraft Guide",
        "CatseyeXI Crafting Guide",
    ),
    "leathercraft": (
        "Leathercraft Guide by Yeager",
        "CatseyeXI Crafting Guide",
    ),
    "bonecraft": (
        "Bonecraft Guide by Ohgami",
        "CatseyeXI Crafting Guide",
    ),
    "woodworking": (
        "Woodworking Guide by Ohgami",
        "CatseyeXI Crafting Guide",
    ),
    "alchemy": (
        "Alchemy Guide by CubsWoo",
        "Community Alchemy Guide",
        "CatseyeXI Crafting Guide",
    ),
    "cooking": (
        "Cooking With Kage",
        "Cooking",
        "CatseyeXI Crafting Guide",
    ),
}

FISH_PAGES = (
    "CatseyeXI/Fishing Guide",
    "Community Fishing Guide",
    "The Quest Completionist's Guide to Fishing",
)

GUIDE_TITLES = (
    "Smithing Guide by Byrthnoth",
    "Post 70 Smithing Guide by Ohgami",
    "Goldsmithing Guide by Gatsby",
    "Goldsmithing Guide by Byrthnoth",
    "Clothcraft Guide by Ohgami",
    "Community Clothcraft Guide",
    "Leathercraft Guide by Yeager",
    "Bonecraft Guide by Ohgami",
    "Woodworking Guide by Ohgami",
    "Alchemy Guide by CubsWoo",
    "Community Alchemy Guide",
    "CatseyeXI Crafting Guide",
    "Cooking With Kage",
    "Cooking",
    "CatseyeXI/Fishing Guide",
    "Community Fishing Guide",
    "The Quest Completionist's Guide to Fishing",
)

# A bot cannot walk into these. Substrings of the fishing_zone name, lowercased.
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


def norm(text: str) -> str:
    text = text.replace("\\'", "'").replace("’", "'").replace("'", "")
    text = text.lower().replace("_", " ").replace("-", " ").replace(".", "")
    text = re.sub(r"[^a-z0-9 ]+", " ", text)
    return re.sub(r"\s+", " ", text).strip()


def zone_key(name: str) -> str:
    name = name.strip().replace("'", "")
    name = re.sub(r"\s*\(S\)\s*$", "_[S]", name, flags=re.I)
    return name.replace(" ", "_").lower()


def gated_zone(name: str) -> bool:
    low = name.lower()
    if low.endswith("_[s]") or "_(s)" in low:
        return True
    return any(part in low for part in GATED_PARTS)


def close_links(text: str) -> str:
    # A few guide rows leave the closing brackets off: [[Crayfish Ball]
    return re.sub(r"\[\[([^\]\n|]+)\](?!\])", r"[[\1]]", text)


def links_of(text: str) -> list[str]:
    found = []
    for raw in re.findall(r"\[\[([^\]|#]+)(?:\|[^\]]*)?\]\]", text):
        name = raw.strip()
        if not name or ":" in name:
            continue
        found.append(name)
    return found


def parse_items(server: Path) -> dict[int, tuple[str, str]]:
    items = {}
    pat = re.compile(r"INSERT INTO `item_basic` VALUES \((\d+),\d+,'((?:\\'|[^'])*)','((?:\\'|[^'])*)'")
    for line in (server / "sql/item_basic.sql").read_text("utf8", errors="replace").splitlines():
        match = pat.search(line)
        if match:
            items[int(match.group(1))] = (match.group(2).replace("\\'", "'"), match.group(3).replace("\\'", "'"))
    return items


def parse_recipes(server: Path, items: dict[int, tuple[str, str]]) -> tuple[dict[str, list[tuple]], int]:
    """name -> [(id, skills[8], result)]. Only Desynth 0 and an empty content tag."""
    by_name: dict[str, list[tuple]] = {}
    kept = 0
    tail = re.compile(r",'((?:\\'|[^'])*)'\s*,\s*(NULL|'(?:\\'|[^'])*')\s*\);\s*$")
    for line in (server / "sql/synth_recipes.sql").read_text("utf8", errors="replace").splitlines():
        if not line.startswith("INSERT INTO `synth_recipes` VALUES"):
            continue
        match = tail.search(line)
        if not match:
            continue
        tag = "" if match.group(2) == "NULL" else match.group(2)[1:-1].replace("\\'", "'")
        if tag:
            continue
        nums = [int(n) for n in re.findall(r"\d+", line[: match.start()].split("VALUES (", 1)[1])]
        if len(nums) < 22 or nums[1] != 0:
            continue
        skills = tuple(nums[3:11])
        result = nums[21]
        recipe_id = nums[0]
        result_name = match.group(1).replace("\\'", "'")
        names = {norm(result_name)}
        if result in items:
            names.add(norm(items[result][0]))
            names.add(norm(items[result][1]))
        row = (recipe_id, skills, result)
        for name in names:
            if name:
                by_name.setdefault(name, []).append(row)
        kept += 1
    for name in by_name:
        by_name[name].sort()
    return by_name, kept


def parse_fishing(server: Path, items: dict[int, tuple[str, str]]):
    fish = {}  # norm -> (id, keyitem, quest_only, disabled)
    end = re.compile(r",(\d+),'',(\d+),(\d+),(\d+),(\d+)\)\s*;")
    for line in (server / "sql/fishing_fish.sql").read_text("utf8", errors="replace").splitlines():
        if not line.startswith("INSERT INTO `fishing_fish` VALUES"):
            continue
        head = re.search(r"VALUES \((\d+),'((?:\\'|[^'])*)'", line)
        tail = end.search(line)
        if not head or not tail:
            continue
        fish_id = int(head.group(1))
        keyitem = int(tail.group(1))
        quest_only = int(tail.group(3))
        disabled = int(tail.group(5))
        names = {norm(head.group(2).replace("\\'", "'"))}
        if fish_id in items:
            names.add(norm(items[fish_id][0]))
            names.add(norm(items[fish_id][1]))
        for name in names:
            if name and (name not in fish or fish_id < fish[name][0]):
                fish[name] = (fish_id, keyitem, quest_only, disabled)

    def gear(path: Path, table: str) -> dict[str, int]:
        found = {}
        pat = re.compile(rf"INSERT INTO `{table}` VALUES \((\d+),'((?:\\'|[^'])*)'")
        for line in path.read_text("utf8", errors="replace").splitlines():
            match = pat.search(line)
            if not match:
                continue
            gear_id = int(match.group(1))
            names = {norm(match.group(2).replace("\\'", "'"))}
            if gear_id in items:
                names.add(norm(items[gear_id][0]))
                names.add(norm(items[gear_id][1]))
            for name in names:
                if name and name not in found:
                    found[name] = gear_id
        return found

    rods = gear(server / "sql/fishing_rod.sql", "fishing_rod")
    baits = gear(server / "sql/fishing_bait.sql", "fishing_bait")

    zones = {}
    for match in re.finditer(
        r"INSERT INTO `fishing_zone` VALUES \((\d+),'([^']+)'",
        (server / "sql/fishing_zone.sql").read_text("utf8", errors="replace"),
    ):
        zones[match.group(2).lower()] = int(match.group(1))
    return fish, rods, baits, zones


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


class Builder:
    def __init__(self, recipes, fish, rods, baits, zones, server: Path):
        self.recipes = recipes
        self.fish = fish
        self.rods = rods
        self.baits = baits
        self.zones = zones
        self.server = server
        self.steps: dict[str, dict[tuple, None]] = {craft: {} for craft in CRAFTS}
        self.dropped: dict[str, list[str]] = {craft: [] for craft in CRAFTS}
        self.fish_steps: dict[tuple, None] = {}
        self.fish_dropped: list[str] = []
        self.floors: dict[int, int] = {}

    def add_craft(self, craft: str, lo: int, hi: int, item: str, source: str) -> None:
        item = re.sub(r"\s+", " ", item).strip()
        if not item or item.lower() in {"etc", "item"} or "etc" in item.lower():
            self.dropped[craft].append(f"{source}: {item or '?'} is not one item")
            return
        lo = max(0, min(255, lo))
        hi = max(0, min(255, hi))
        if lo == 1:
            lo = 0
        if lo > hi:
            lo, hi = hi, lo
        name = norm(item)
        rows = self.recipes.get(name, [])
        best = None
        for recipe_id, skills, _result in rows:
            mine = skills[CRAFTS.index(craft)]
            if mine <= 0 or any(other > mine for other in skills):
                continue
            dist = abs(mine - hi)
            if best is None or dist < best[0] or (dist == best[0] and recipe_id < best[1]):
                best = (dist, recipe_id)
        if best is None:
            self.dropped[craft].append(f"{source}: {item} ({lo}-{hi}) has no {craft} recipe")
            return
        self.steps[craft][(lo, hi, best[1])] = None

    def add_fish(self, lo: int, hi: int, fish: str, zones: list[str], baits: list[str], rod: str, source: str) -> None:
        lo = max(0, min(255, lo))
        hi = max(0, min(255, hi if hi else lo))
        if lo == 1:
            lo = 0
        if lo > hi:
            lo, hi = hi, lo
        info = self.fish.get(norm(fish))
        if info is None or info[3] != 0:
            self.fish_dropped.append(f"{source}: fish {fish} is not on this server")
            return
        if info[1] != 0 or info[2] != 0:
            self.fish_dropped.append(f"{source}: {fish} needs a key item or quest")
            return
        fish_id = info[0]
        rod_id = self.rods.get(norm(rod)) if rod else None
        if rod_id is None:
            self.fish_dropped.append(f"{source}: rod {rod or '?'} for {fish} is not on this server")
            return
        bait_ids = []
        for bait in baits:
            bait_id = self.baits.get(norm(bait))
            if bait_id is None:
                self.fish_dropped.append(f"{source}: bait {bait} for {fish} is not on this server")
            elif bait_id not in bait_ids:
                bait_ids.append(bait_id)
        if not bait_ids:
            if not baits:
                self.fish_dropped.append(f"{source}: {fish} names no bait")
            return
        zone_ids = []
        for zone in zones:
            key = zone_key(zone)
            zone_id = self.zones.get(key)
            if zone_id is None:
                self.fish_dropped.append(f"{source}: zone {zone} for {fish} is not on this server")
                continue
            if gated_zone(key):
                self.fish_dropped.append(f"{source}: {zone} for {fish} needs a mission or key item")
                continue
            if zone_id not in zone_ids:
                zone_ids.append(zone_id)
        if not zone_ids:
            if not zones:
                self.fish_dropped.append(f"{source}: {fish} names no zone")
            return
        for zone_id in zone_ids:
            if zone_id not in self.floors:
                folder = next((name for name in self.zones if self.zones[name] == zone_id), "")
                self.floors[zone_id] = aggro_floor(self.server / "data/zones" / folder / "mobs.yaml")
            for bait_id in bait_ids:
                self.fish_steps[(lo, hi, zone_id, fish_id, bait_id, rod_id)] = None


def page_text(cur, title: str) -> str:
    row = cur.execute("SELECT text FROM pages WHERE title = ?", (title,)).fetchone()
    if row is None:
        raise SystemExit(f"wiki page missing: {title}")
    return zlib.decompress(row[0]).decode("utf-8", "replace")


def parse_range_label(label: str) -> tuple[int, int] | None:
    match = re.search(r"(\d+)\s*-\s*(\d+)", label)
    if match:
        return int(match.group(1)), int(match.group(2))
    test = re.search(r"test item level\s*(\d+)", label, re.I)
    if test:
        level = int(test.group(1))
        return level, level + 2
    one = re.search(r"(\d+)", label)
    if one and "level" not in label.lower():
        level = int(one.group(1))
        return level, level
    return None


def parse_ohgami(text: str, craft: str, builder: Builder, source: str) -> None:
    for match in re.finditer(r"'''([^']+)'''", text):
        band = parse_range_label(match.group(1))
        if band is None:
            continue
        chunk = text[match.end() : match.end() + 700]
        item = re.search(r"\|NQ=\s*\*?\s*\[\[([^\]|#]+)", chunk)
        if not item:
            continue
        builder.add_craft(craft, band[0], band[1], item.group(1), source)


def parse_linked_ranges(text: str, craft: str, builder: Builder, source: str) -> None:
    # '''1-4''': [[Bronze Sheet]]   '''0-12''' - [[Sheep Leather]]   '''91''' : [[Cursed Breeches]]
    for match in re.finditer(
        r"'''(\d+)(?:\s*-\s*(\d+))?'''\s*[-:]?\s*(?:[^'\n]{0,40}?)\[\[([^\]|#]+)",
        text,
    ):
        lo = int(match.group(1))
        hi = int(match.group(2)) if match.group(2) else lo
        builder.add_craft(craft, lo, hi, match.group(3), source)


def parse_gatsby(text: str, builder: Builder) -> None:
    for match in re.finditer(r";Level\s+(\d+)\s*-\s*(\d+)\s*\n;\[\[([^\]|#]+)", text):
        builder.add_craft("goldsmithing", int(match.group(1)), int(match.group(2)), match.group(3), "Goldsmithing Guide by Gatsby")


def parse_tooltip_ranges(text: str, craft: str, builder: Builder, source: str) -> None:
    for match in re.finditer(
        r"(\d+|\?\?)\s*-\s*(\d+)\s*:\s*\{\{Item Tooltip\s*\|+\s*([^}|]+)",
        text,
    ):
        hi = int(match.group(2))
        lo = 0 if match.group(1) == "??" else int(match.group(1))
        if match.group(1) == "??":
            lo = max(0, hi - 16)
        builder.add_craft(craft, lo, hi, match.group(3), source)


def parse_community_alchemy(text: str, builder: Builder) -> None:
    for table in text.split("{|")[1:]:
        levels = re.search(r"Levels\s+(\d+)\s*-\s*(\d+)", table)
        item = re.search(r"Item Tooltip\s*\|+\s*([^}|]+)", table)
        if levels and item:
            builder.add_craft("alchemy", int(levels.group(1)), int(levels.group(2)), item.group(1), "Community Alchemy Guide")


def parse_community_cloth(text: str, builder: Builder) -> None:
    for match in re.finditer(
        r"Item Tooltip\s*\|+\s*([^}|]+?)\}\}\s*\((\d+)(?:\s*-\s*(\d+))?\)",
        text,
    ):
        lo = int(match.group(2))
        hi = int(match.group(3)) if match.group(3) else lo
        builder.add_craft("clothcraft", lo, hi, match.group(1), "Community Clothcraft Guide")


def parse_catseye_crafts(text: str, builder: Builder) -> None:
    parts = re.split(r"! colspan=\"6\"[^|\n]*\|\s*\[\[([A-Za-z]+)\]\]", text)
    # parts[0] is the preamble, then (name, body) pairs.
    for index in range(1, len(parts), 2):
        craft = parts[index].lower()
        if craft not in CRAFTS:
            continue
        body = parts[index + 1]
        rows = re.findall(r"\|\s*(\d+)\s*\n\|\s*\[\[([^\]|#]+)", body)
        prev = 0
        at = 0
        while at < len(rows):
            cap = int(rows[at][0])
            nxt = at + 1
            while nxt < len(rows) and int(rows[nxt][0]) == cap:
                nxt += 1
            lo, hi = (min(prev, cap), max(prev, cap))
            for row in rows[at:nxt]:
                builder.add_craft(craft, lo, hi, row[1], "CatseyeXI Crafting Guide")
            prev = cap
            at = nxt


def link_name(raw: str) -> str:
    # [[Page|shown]] keeps the shown item name. A bare link is the page title.
    raw = raw.strip()
    if "|" in raw:
        _target, shown = raw.split("|", 1)
        shown = shown.strip()
        if shown:
            return shown
    return raw.strip()


def parse_cooking_ranks(text: str, builder: Builder, source: str) -> None:
    # |8-10 \n | [[Recruit]] \n | [[Salmon Sub Sandwich]]
    for match in re.finditer(
        r"\|(\d+)\s*-\s*(\d+)\s*\n\|\s*\[\[[^\]]+\]\]\s*\n\|\s*\[\[([^\]|#]+)",
        text,
    ):
        builder.add_craft("cooking", int(match.group(1)), int(match.group(2)), match.group(3).strip(), source)


def parse_kage(text: str, builder: Builder) -> None:
    source = "Cooking With Kage"
    parse_cooking_ranks(text.split("==Crafts By Level==", 1)[0], builder, source)
    parts = re.split(r"===Levels\s+(\d+)\s*-\s*(\d+)\s*===", text)
    for index in range(1, len(parts), 3):
        lo = int(parts[index])
        hi = int(parts[index + 1])
        body = parts[index + 2]
        for match in re.finditer(r'colspan="3"\|(?:\[\[[^\]]+\]\])*\[\[([^\]|#]+)', body):
            name = match.group(1).strip()
            if ":" in name:
                continue
            builder.add_craft("cooking", lo, hi, name, source)


def parse_cooking_catalog(text: str, builder: Builder) -> None:
    source = "Cooking"
    preamble, _, rest = text.partition("= Cooking Crafted Items =")
    parse_cooking_ranks(preamble, builder, source)
    for section in re.finditer(r"==\s*[A-Za-z]+\s*\((\d+)\s*-\s*(\d+)\)\s*==(.*?)(?=\n== |\Z)", rest, re.S):
        lo = int(section.group(1))
        hi = int(section.group(2))
        for block in re.findall(r"\{\{Item Synth\b(.*?)\n\}\}", section.group(3), re.S):
            if re.search(r"desynth", block, re.I):
                builder.dropped["cooking"].append(f"{source}: {lo}-{hi} is a desynthesis")
                continue
            craft = re.search(r"\|Craft Name=\s*([A-Za-z]+)", block)
            if craft is None or craft.group(1).lower() != "cooking":
                builder.dropped["cooking"].append(f"{source}: {lo}-{hi} is not a cooking synth")
                continue
            item = re.search(r"\|NQ=\s*\[\[([^\]#]+)", block)
            if item is None:
                builder.dropped["cooking"].append(f"{source}: {lo}-{hi} names no result")
                continue
            builder.add_craft("cooking", lo, hi, link_name(item.group(1)), source)


def named(text: str, table: dict[str, object]) -> list[str]:
    found = []
    for name in links_of(text):
        if norm(name) in table and name not in found:
            found.append(name)
    return found


def parse_catseye_fish(text: str, builder: Builder) -> None:
    # The recommendation table is one row per fish: cap, rod, bait, locations.
    rows = re.findall(
        r"\|\s*\{\{ItemIcon\|([^|}]+)\|.*?\|\|\s*(\d+)\s*\|\|(.+?)\|\|(.+?)\|\|\s*(.+)",
        text,
    )
    prev = 0
    for fish, cap_s, rod_cell, bait_cell, where_cell in rows:
        cap = int(cap_s)
        lo, hi = min(prev, cap), max(prev, cap)
        prev = cap
        rods = named(rod_cell, builder.rods)
        baits = named(bait_cell, builder.baits)
        zones = []
        for name in links_of(where_cell):
            if zone_key(name) in builder.zones and name not in zones:
                zones.append(name)
        rod = rods[0] if rods else ""
        builder.add_fish(lo, hi, fish.strip(), zones, baits, rod, "CatseyeXI/Fishing Guide")


def parse_community_fish(text: str, builder: Builder) -> None:
    for match in re.finditer(r"===(\d+)-(\d+|Onward)===(.*?)(?====|\Z)", text, re.S):
        lo = int(match.group(1))
        hi = 110 if match.group(2) == "Onward" else int(match.group(2))
        body = close_links(re.sub(r"\{\{[A-Za-z][^}\n]*\}\}", "", match.group(3)))
        for block in re.findall(r"\{\{Fishing Row 2\b(.*?)\n\}\}", body, re.S):
            fish = re.search(r"\|Fish Name=([^\n|]+)", block)
            if not fish:
                continue
            zones = []
            for name in links_of(block[block.find("|Zone=") : block.find("|Rod=")] if "|Zone=" in block else ""):
                if zone_key(name) in builder.zones and name not in zones:
                    zones.append(name)
            rod_at = block.find("|Rod=")
            break_at = block.find("|May Break")
            bait_at = block.find("|Bait=")
            rod_cell = block[rod_at:break_at] if rod_at >= 0 and break_at > rod_at else ""
            break_cell = block[break_at:bait_at] if break_at >= 0 and bait_at > break_at else ""
            bait_cell = block[bait_at:] if bait_at >= 0 else ""
            rods = named(rod_cell, builder.rods) or named(break_cell, builder.rods)
            baits = named(bait_cell, builder.baits)
            # Bold links are the recommended ones. Fall back to every named link.
            bold_rods = named("\n".join(re.findall(r"'''(.*?)'''", rod_cell + "\n" + break_cell, re.S)), builder.rods)
            bold_baits = named("\n".join(re.findall(r"'''(.*?)'''", bait_cell, re.S)), builder.baits)
            bold_zones = []
            zone_src = block[block.find("|Zone=") : block.find("|Rod=")] if "|Zone=" in block else ""
            for name in links_of("\n".join(re.findall(r"'''(.*?)'''", zone_src, re.S))):
                if zone_key(name) in builder.zones and name not in bold_zones:
                    bold_zones.append(name)
            builder.add_fish(
                lo,
                hi,
                fish.group(1).strip(),
                bold_zones or zones,
                bold_baits or baits,
                (bold_rods or rods or [""])[0],
                "Community Fishing Guide",
            )


def parse_quest_fish(text: str, builder: Builder) -> None:
    for match in re.finditer(r"=== Level (\d+)-(\d+) ===(.*?)(?====|\Z)", text, re.S):
        lo = int(match.group(1))
        hi = int(match.group(2))
        for line in match.group(3).splitlines():
            if "TEST ITEM" in line:
                continue
            fish_m = re.search(r"'''\[\[([^\]|#]+)", line)
            if not fish_m:
                continue
            fish = fish_m.group(1)
            if norm(fish) not in builder.fish:
                continue
            line = close_links(line)
            zones = [name for name in links_of(line) if zone_key(name) in builder.zones]
            if re.search(r"selbina\s*-\s*mhaura ferry", line, re.I):
                for ferry in ("Ship bound for Selbina", "Ship bound for Mhaura"):
                    if ferry not in zones:
                        zones.append(ferry)
            baits = [name for name in links_of(line) if norm(name) in builder.baits]
            rods = [name for name in links_of(line) if norm(name) in builder.rods]
            rod = rods[0] if rods else ("Halcyon Rod" if lo < 50 else "Lu Shang's Fishing Rod")
            builder.add_fish(lo, hi, fish, zones, baits, rod, "The Quest Completionist's Guide to Fishing")


def main() -> int:
    args = [arg for arg in sys.argv[1:] if not arg.startswith("--")]
    if not args:
        print("usage: python -I tools/build_craft_guides.py <freetail-server> [wiki.db]", file=sys.stderr)
        return 2
    server = Path(args[0])
    wiki = Path(args[1]) if len(args) > 1 else WIKI_DEFAULT
    items = parse_items(server)
    recipes, recipe_rows = parse_recipes(server, items)
    fish, rods, baits, zones = parse_fishing(server, items)
    builder = Builder(recipes, fish, rods, baits, zones, server)

    uri = f"file:{wiki.as_posix()}?mode=ro"
    con = sqlite3.connect(uri, uri=True)
    cur = con.cursor()
    mirror = cur.execute("SELECT value FROM meta WHERE key = 'last_update'").fetchone()
    mirror_date = mirror[0] if mirror else "unknown"

    pages = {}
    for title in GUIDE_TITLES:
        pages[title] = page_text(cur, title)

    parse_linked_ranges(pages["Smithing Guide by Byrthnoth"], "smithing", builder, "Smithing Guide by Byrthnoth")
    parse_ohgami(pages["Post 70 Smithing Guide by Ohgami"], "smithing", builder, "Post 70 Smithing Guide by Ohgami")
    parse_gatsby(pages["Goldsmithing Guide by Gatsby"], builder)
    parse_linked_ranges(pages["Goldsmithing Guide by Byrthnoth"], "goldsmithing", builder, "Goldsmithing Guide by Byrthnoth")
    parse_ohgami(pages["Clothcraft Guide by Ohgami"], "clothcraft", builder, "Clothcraft Guide by Ohgami")
    parse_community_cloth(pages["Community Clothcraft Guide"], builder)
    parse_linked_ranges(pages["Leathercraft Guide by Yeager"], "leathercraft", builder, "Leathercraft Guide by Yeager")
    parse_ohgami(pages["Bonecraft Guide by Ohgami"], "bonecraft", builder, "Bonecraft Guide by Ohgami")
    parse_ohgami(pages["Woodworking Guide by Ohgami"], "woodworking", builder, "Woodworking Guide by Ohgami")
    parse_tooltip_ranges(pages["Alchemy Guide by CubsWoo"], "alchemy", builder, "Alchemy Guide by CubsWoo")
    parse_community_alchemy(pages["Community Alchemy Guide"], builder)
    parse_catseye_crafts(pages["CatseyeXI Crafting Guide"], builder)
    parse_kage(pages["Cooking With Kage"], builder)
    parse_cooking_catalog(pages["Cooking"], builder)
    parse_catseye_fish(pages["CatseyeXI/Fishing Guide"], builder)
    parse_community_fish(pages["Community Fishing Guide"], builder)
    parse_quest_fish(pages["The Quest Completionist's Guide to Fishing"], builder)

    titles = ", ".join(GUIDE_TITLES)
    out = [
        "// Generated by tools/build_craft_guides.py. Do not edit by hand.",
        f"// Mirror last_update: {mirror_date}.",
        f"// Guides: {titles}.",
        "// Cooking steps are Cooking With Kage, the Cooking rank lists, and the CatseyeXI cooking table.",
        "// Desynth rows (Desynth != 0) are not steps. Guild-point key items are not steps.",
        "// A craft step is synth_recipes.ID with an empty content_tag. A fish step names a fish, rod,",
        "// bait, and zone from the fishing SQL. Dropped counts are steps the server does not have,",
        "// plus fishing spots that need a mission or key item.",
        "#pragma once",
        "",
        "#include <array>",
        "#include <cstdint>",
        "",
        "namespace bots::craftguide",
        "{",
        "",
        "struct Step",
        "{",
        "    uint8_t  fromLevel;",
        "    uint8_t  toLevel;",
        "    uint32_t recipeId;",
        "};",
        "",
        "struct FishStep",
        "{",
        "    uint8_t  fromLevel;",
        "    uint8_t  toLevel;",
        "    uint16_t zone;",
        "    uint16_t fishId;",
        "    uint16_t baitId;",
        "    uint16_t rodId;",
        "};",
        "",
        "// Lowest level of a mob with behaviors.aggressive in that zone. 0 means no aggro mob.",
        "struct ZoneFloor",
        "{",
        "    uint16_t zone;",
        "    uint8_t  floor;",
        "};",
        "",
    ]

    arrays = {
        "woodworking": "kWood",
        "smithing": "kSmith",
        "goldsmithing": "kGold",
        "clothcraft": "kCloth",
        "leathercraft": "kLeather",
        "bonecraft": "kBone",
        "alchemy": "kAlchemy",
        "cooking": "kCook",
    }
    for craft, symbol in arrays.items():
        rows = sorted(builder.steps[craft])
        dropped = len(builder.dropped[craft])
        out.append(f"inline constexpr uint16_t {symbol}Dropped = {dropped};")
        if not rows:
            out.append(f"inline constexpr std::array<Step, 0> {symbol}{{}};")
        else:
            out.append(f"inline constexpr std::array<Step, {len(rows)}> {symbol}{{ {{")
            for lo, hi, recipe_id in rows:
                out.append(f"    Step{{ {lo}, {hi}, {recipe_id} }},")
            out.append("} };")
        out.append("")

    fish_rows = sorted(builder.fish_steps)
    out.append(f"inline constexpr uint16_t kFishDropped = {len(builder.fish_dropped)};")
    if not fish_rows:
        out.append("inline constexpr std::array<FishStep, 0> kFish{};")
    else:
        out.append(f"inline constexpr std::array<FishStep, {len(fish_rows)}> kFish{{ {{")
        for lo, hi, zone, fish_id, bait_id, rod_id in fish_rows:
            out.append(f"    FishStep{{ {lo}, {hi}, {zone}, {fish_id}, {bait_id}, {rod_id} }},")
        out.append("} };")
    out.append("")

    floors = sorted(builder.floors.items())
    if not floors:
        out.append("inline constexpr std::array<ZoneFloor, 0> kZoneFloor{};")
    else:
        out.append(f"inline constexpr std::array<ZoneFloor, {len(floors)}> kZoneFloor{{ {{")
        for zone_id, floor in floors:
            floor = max(0, min(255, floor))
            out.append(f"    ZoneFloor{{ {zone_id}, {floor} }},")
        out.append("} };")
    out += ["", "} // namespace bots::craftguide", ""]
    (HERE / "bot_craft_guide_data.h").write_text("\n".join(out), encoding="utf-8", newline="\n")

    print(f"mirror {mirror_date}")
    print(f"recipes with an empty content tag: {recipe_rows}")
    for craft, symbol in arrays.items():
        print(f"  {craft}: {len(builder.steps[craft])} kept, {len(builder.dropped[craft])} dropped")
    print(f"  fishing: {len(fish_rows)} kept, {len(builder.fish_dropped)} dropped, {len(floors)} zone floors")
    if "--report" in sys.argv:
        for craft in CRAFTS:
            for line in builder.dropped[craft]:
                print(f"  DROP {craft}: {line}")
        for line in builder.fish_dropped:
            print(f"  DROP fishing: {line}")
        for zone_id, floor in floors:
            name = next(n for n, z in zones.items() if z == zone_id)
            print(f"  floor {floor:3} {name}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
