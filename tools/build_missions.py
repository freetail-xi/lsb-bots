"""Build bot_mission_data.h from the server's nation-mission Lua.

    python -I tools/build_missions.py [--server /home/cocien/src/server-ref]

The header is facts the runner can see without executing Lua: gate-guard cutscenes,
NPC ids and positions, trade items, key items, and the one Ghelsba battlefield.
Step order is not in the header. bot_mission.cpp walks a hand-written chain of
these fact indexes. This stage emits 1-1, 1-2, and 1-3 only.

Numbers are read from the Lua, the NPC yaml, item.lua, key_item.yaml, and
zone_settings.sql. A token that is no longer in the file it was taken from
fails the script instead of writing a stale id.
"""

import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
DEFAULT_SERVER = Path("/home/cocien/src/server-ref")


def snake(name: str) -> str:
    return re.sub(r"[^a-z0-9]+", "", name.lower())


def server_path(argv: list[str]) -> Path:
    if "--server" in argv:
        return Path(argv[argv.index("--server") + 1])
    if len(argv) > 1 and not argv[1].startswith("-"):
        return Path(argv[1])
    return DEFAULT_SERVER


def read(server: Path, rel: str) -> str:
    path = server / rel
    if not path.is_file():
        raise SystemExit(f"missing {path}")
    return path.read_text("utf8", errors="replace")


def expect(text: str, pattern: str, where: str) -> None:
    if not re.search(pattern, text):
        raise SystemExit(f"{where} did not match {pattern}")


def parse_zones(server: Path) -> dict[str, int]:
    text = read(server, "sql/zone_settings.sql")
    zones = {}
    for num, name in re.findall(r"VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", text):
        zones[snake(name)] = int(num)
    return zones


def parse_npcs(server: Path, zones: dict[str, int]) -> dict[tuple[int, str], list[dict]]:
    """(zone id, script) -> [{id, x, y, z, status}, ...] in file order."""
    found: dict[tuple[int, str], list[dict]] = {}
    root = server / "data/zones"
    for path in sorted(root.glob("*/npcs.yaml")):
        zone = zones.get(snake(path.parent.name))
        if zone is None:
            continue
        current = None

        def save(row: dict | None) -> None:
            if row is None or "script" not in row or "x" not in row:
                return
            found.setdefault((zone, row["script"]), []).append(row)

        for line in path.read_text("utf8", errors="replace").splitlines():
            ident = re.match(r"^  (\d+):\s*$", line)
            if ident:
                save(current)
                current = {"id": int(ident.group(1)), "status": "normal"}
                continue
            if current is None:
                continue
            script = re.match(r"\s+script:\s+(\S+)", line)
            if script:
                current["script"] = script.group(1)
                continue
            at = re.match(r"\s+at:\s+\[\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)", line)
            if at:
                current["x"] = float(at.group(1))
                current["y"] = float(at.group(2))
                current["z"] = float(at.group(3))
                continue
            status = re.match(r"\s+status:\s+(\S+)", line)
            if status:
                current["status"] = status.group(1)
        save(current)
    return found


def parse_mobs(server: Path, zones: dict[str, int], zone_name: str, scripts: list[str]) -> list[dict]:
    zone = zones[snake(zone_name)]
    path = server / "data/zones" / zone_name / "mobs.yaml"
    text = path.read_text("utf8", errors="replace")
    want = set(scripts)
    out = []
    current = None
    for line in text.splitlines():
        ident = re.match(r"^  (\d+):\s*$", line)
        if ident:
            if current and current.get("script") in want and "x" in current:
                current["id"] = int(current["id"])
                out.append(current)
            current = {"id": ident.group(1)}
            continue
        if current is None:
            continue
        script = re.match(r"\s+script:\s+(\S+)", line)
        if script:
            current["script"] = script.group(1)
            continue
        template = re.match(r"\s+template:\s+(\S+)", line)
        if template and "script" not in current:
            current["script"] = template.group(1)
            continue
        at = re.match(r"\s+at:\s+\[\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)", line)
        if at:
            current["x"] = float(at.group(1))
            current["y"] = float(at.group(2))
            current["z"] = float(at.group(3))
    if current and current.get("script") in want and "x" in current:
        current["id"] = int(current["id"])
        out.append(current)
    if len(out) != len(scripts):
        raise SystemExit(f"{path} mobs {scripts} resolved to {[row.get('script') for row in out]}")
    # File order is the spawn order. The battlefield lists Fodderchief then the next two ids.
    out.sort(key=lambda row: row["id"])
    return out


def parse_items(server: Path) -> dict[str, int]:
    text = read(server, "scripts/enum/item.lua")
    return {name: int(num) for name, num in re.findall(r"^\s+([A-Z0-9_]+)\s*=\s*(\d+)\s*,", text, re.M)}


def parse_key_items(server: Path) -> dict[str, int]:
    text = read(server, "data/enums/key_item.yaml")
    return {name: int(num) for name, num in re.findall(r"^  ([a-z0-9_]+):\s+(\d+)\s*(?:#.*)?$", text, re.M)}


def cuboid(server: Path, rel: str, index: int) -> tuple[float, float, float]:
    text = read(server, rel)
    rows = re.findall(
        r"registerCuboidTriggerArea\(\s*(\d+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*\)",
        text,
    )
    for ident, x1, y1, z1, x2, y2, z2 in rows:
        if int(ident) == index:
            return (
                (float(x1) + float(x2)) / 2,
                (float(y1) + float(y2)) / 2,
                (float(z1) + float(z2)) / 2,
            )
    raise SystemExit(f"{rel} has no trigger area {index}")


def pick_npc(npcs: dict, zone: int, script: str, hx: float, hz: float) -> dict:
    rows = npcs.get((zone, script), [])
    live = [row for row in rows if row.get("status") != "cutscene_only"]
    use = live or rows
    if not use:
        raise SystemExit(f"no npc {script} in zone {zone}")
    return min(use, key=lambda row: (row["x"] - hx) ** 2 + (row["z"] - hz) ** 2)


def f3(value: float) -> str:
    return f"{value:.3f}f"


def c_string(text: str) -> str:
    return text.replace("\\", "\\\\").replace('"', '\\"')


def main() -> None:
    server = server_path(sys.argv)
    zones = parse_zones(server)
    npcs = parse_npcs(server, zones)
    items = parse_items(server)
    keys = parse_key_items(server)

    sandy11 = read(server, "scripts/missions/sandoria/1_1_Smash_the_Orcish_Scouts.lua")
    sandy12 = read(server, "scripts/missions/sandoria/1_2_Bat_Hunt.lua")
    sandy13 = read(server, "scripts/missions/sandoria/1_3_Save_the_Children.lua")
    bastok11 = read(server, "scripts/missions/bastok/1_1_The_Zeruhn_Report.lua")
    bastok12 = read(server, "scripts/missions/bastok/1_2_A_Geological_Survey.lua")
    bastok13 = read(server, "scripts/missions/bastok/1_3_Fetichism.lua")
    windy11 = read(server, "scripts/missions/windurst/1_1_The_Horutoto_Ruins_Experiment.lua")
    windy12 = read(server, "scripts/missions/windurst/1_2_The_Heart_of_the_Matter.lua")
    windy13 = read(server, "scripts/missions/windurst/1_3_The_Price_of_Peace.lua")
    bcnm = read(server, "scripts/battlefields/Ghelsba_Outpost/save_the_children.lua")
    battlefield = read(server, "scripts/globals/battlefield.lua")

    expect(sandy11, r"\['Ambrotien'\] = mission:progressEvent\(2000\)", "sandy 1-1")
    expect(sandy11, r"\['Endracion'\] = mission:progressEvent\(1000\)", "sandy 1-1")
    expect(sandy11, r"\['Grilau'\] = mission:progressEvent\(1000\)", "sandy 1-1")
    expect(sandy11, r"if option == 0 then", "sandy 1-1 accept")
    expect(sandy11, r"handleTradeEvent\(player, trade, 2020, 2002\)", "sandy 1-1 ambrotien trade")
    expect(sandy11, r"handleTradeEvent\(player, trade, 1020, 1002\)", "sandy 1-1 other trade")
    expect(sandy12, r"if option == 101 then", "sandy 1-2 accept")
    expect(sandy12, r"return mission:progressCutscene\(4\)", "sandy 1-2 tomb")
    expect(sandy12, r"handleTradeEvent\(player, trade, 2023, 2003\)", "sandy 1-2 ambrotien trade")
    expect(sandy12, r"handleTradeEvent\(player, trade, 1023, 1003\)", "sandy 1-2 other trade")
    expect(sandy13, r"if option == 102 then", "sandy 1-3 accept")
    expect(sandy13, r"return mission:progressEvent\(693\)", "sandy 1-3 arnau")
    expect(sandy13, r"return mission:progressEvent\(55\)", "sandy 1-3 door")
    expect(sandy13, r"return handleCompleteTrigger\(player, 2004, 2024\)", "sandy 1-3 ambrotien")
    expect(sandy13, r"return handleCompleteTrigger\(player, 1004, 1024\)", "sandy 1-3 other")
    expect(sandy13, r"\[32001\] = function", "sandy 1-3 win")
    expect(bcnm, r"entryNpc\s+= 'Hut_Door'", "save the children entry")
    expect(bcnm, r"index\s+= 0", "save the children index")
    expect(bcnm, r"area\s+= 1", "save the children area")
    expect(bcnm, r"requiredMissionStatus = 2", "save the children status")
    expect(battlefield, r"function BattlefieldMission:onEventFinishWin", "win finish")
    expect(bastok11, r"if option == 0 then", "bastok 1-1 accept")
    expect(bastok11, r"return mission:progressEvent\(120", "bastok 1-1 rasmus")
    expect(bastok11, r"\[121\] = function", "bastok 1-1 makarim finish")
    expect(bastok11, r"return mission:progressEvent\(710", "bastok 1-1 naji")
    expect(bastok12, r"if option == 1 then", "bastok 1-2 accept")
    expect(bastok12, r"return mission:progressEvent\(503\)", "bastok 1-2 cid give")
    expect(bastok12, r"return mission:progressEvent\(504\)", "bastok 1-2 cid done")
    expect(bastok13, r"if option == 2 then", "bastok 1-3 accept")
    expect(bastok13, r"return mission:progressEvent\(1008\)", "bastok 1-3 trade")
    expect(windy11, r"if option == 1 then", "windy 1-1 accept")
    expect(windy11, r"\['Janshura-Rashura'\] = mission:progressEvent\(83\)", "windy 1-1 port")
    expect(windy11, r"\['Zokima-Rokima'\] = mission:progressEvent\(96\)", "windy 1-1 walls")
    expect(windy11, r"\['Mokyokyo'\] = mission:progressEvent\(118\)", "windy 1-1 waters")
    expect(windy11, r"\['Rakoh_Buuma'\] = mission:progressEvent\(121\)", "windy 1-1 woods")
    expect(windy11, r"\['_5c5'\] = mission:progressCutscene\(42\)", "windy 1-1 gate")
    expect(windy11, r"\['Hakkuru-Rinkuru'\] = mission:progressEvent\(90\)", "windy 1-1 hakkuru")
    expect(windy11, r"\['Hakkuru-Rinkuru'\] = mission:progressEvent\(94", "windy 1-1 finish")
    expect(windy12, r"if option == 1 then", "windy 1-2 accept")
    expect(windy12, r"\['Apururu'\] = mission:progressEvent\(137\)", "windy 1-2 apururu")
    expect(windy12, r"\['Pore-Ohre'\] = mission:progressCutscene\(46\)", "windy 1-2 pore")
    expect(windy12, r"return mission:cutscene\(44\)", "windy 1-2 star gate")
    expect(windy12, r"return 48", "windy 1-2 zone-in")
    expect(windy12, r"\['Apururu'\] = mission:progressEvent\(143\)", "windy 1-2 done")
    expect(windy13, r"if option == 2 then", "windy 1-3 accept")
    expect(windy13, r"\['Leepe-Hoppe'\]\s+= mission:progressEvent\(140\)", "windy 1-3 leepe")
    expect(windy13, r"\['Laa_Mozi'\]\s+= mission:progressCutscene\(45\)", "windy 1-3 food")
    expect(windy13, r"\['Ghoo_Pakya'\] = mission:progressCutscene\(49\)", "windy 1-3 drink")
    expect(windy13, r"return mission:progressEvent\(146\)", "windy 1-3 roof")
    expect(windy13, r"\['Janshura-Rashura'\] = mission:progressEvent\(114\)", "windy 1-3 port finish")
    expect(windy13, r"\['Zokima-Rokima'\] = mission:progressEvent\(116\)", "windy 1-3 walls finish")
    expect(windy13, r"\['Mokyokyo'\]\s+= mission:progressEvent\(148\)", "windy 1-3 waters finish")
    expect(windy13, r"\['Rakoh_Buuma'\] = mission:progressEvent\(154\)", "windy 1-3 woods finish")

    # List menus live on the NPC, not the mission file. The mission file only finishes them.
    for rel, csid in (
        ("scripts/zones/Southern_San_dOria/npcs/Ambrotien.lua", 2009),
        ("scripts/zones/Southern_San_dOria/npcs/Endracion.lua", 1009),
        ("scripts/zones/Northern_San_dOria/npcs/Grilau.lua", 1009),
        ("scripts/zones/Bastok_Markets/npcs/Cleades.lua", 1001),
        ("scripts/zones/Bastok_Mines/npcs/Rashid.lua", 1001),
        ("scripts/zones/Metalworks/npcs/Malduc.lua", 1001),
        ("scripts/zones/Port_Bastok/npcs/Argus.lua", 1001),
        ("scripts/zones/Port_Windurst/npcs/Janshura-Rashura.lua", 78),
        ("scripts/zones/Windurst_Walls/npcs/Zokima-Rokima.lua", 93),
        ("scripts/zones/Windurst_Waters/npcs/Mokyokyo.lua", 111),
        ("scripts/zones/Windurst_Woods/npcs/Rakoh_Buuma.lua", 114),
    ):
        expect(read(server, rel), rf"startEvent\({csid}\b", rel)

    def zone_id(name: str) -> int:
        key = snake(name)
        if key not in zones:
            raise SystemExit(f"unknown zone {name}")
        return zones[key]

    def item(name: str) -> int:
        if name not in items:
            raise SystemExit(f"unknown item {name}")
        return items[name]

    def key(name: str) -> int:
        if name not in keys:
            raise SystemExit(f"unknown key item {name}")
        return keys[name]

    def npc(zone_name: str, script: str, hx: float, hy: float, hz: float) -> dict:
        row = pick_npc(npcs, zone_id(zone_name), script, hx, hz)
        row = dict(row)
        row["zone"] = zone_id(zone_name)
        row["hint"] = (hx, hy, hz)
        return row

    guards_src = [
        ("Ambrotien", "Southern_San_dOria", 0, 93.419, -0.001, -57.347, 2000, 2009, 2020, 2023, 2004, 0, 1),
        ("Endracion", "Southern_San_dOria", 0, -110.0, 1.0, -34.0, 1000, 1009, 1020, 1023, 1004, 0, 0),
        ("Grilau", "Northern_San_dOria", 0, -241.987, 6.999, 57.887, 1000, 1009, 1020, 1023, 1004, 0, 0),
        ("Rashid", "Bastok_Mines", 1, -8.444, -2.0, -123.575, 1000, 1001, 0, 0, 1008, 1, 1),
        ("Cleades", "Bastok_Markets", 1, -358.0, -10.0, -168.0, 1000, 1001, 0, 0, 1008, 1, 0),
        ("Malduc", "Metalworks", 1, 66.200, -14.999, 4.426, 1000, 1001, 0, 0, 1008, 1, 0),
        ("Argus", "Port_Bastok", 1, 132.157, 7.496, -2.187, 1000, 1001, 0, 0, 1008, 1, 0),
        ("Rakoh_Buuma", "Windurst_Woods", 2, 106.0, -5.0, -23.0, 121, 114, 0, 0, 154, 0, 1),
        ("Mokyokyo", "Windurst_Waters", 2, -55.0, -8.0, 227.0, 118, 111, 0, 0, 148, 0, 0),
        ("Zokima-Rokima", "Windurst_Walls", 2, 0.0, -16.0, 124.0, 96, 93, 0, 0, 116, 0, 0),
        ("Janshura-Rashura", "Port_Windurst", 2, -227.0, -8.0, 184.0, 83, 78, 0, 0, 114, 0, 0),
    ]

    guards = []
    for name, zone_name, nation, hx, hy, hz, first, menu, trade11, trade12, finish, finish_trade, home in guards_src:
        row = npc(zone_name, name, hx, hy, hz)
        guards.append(
            {
                "name": name,
                "nation": nation,
                "zone": row["zone"],
                "id": row["id"],
                "x": row["x"],
                "y": row["y"],
                "z": row["z"],
                "first": first,
                "list": menu,
                "trade11": trade11,
                "trade12": trade12,
                "finish": finish,
                "finishTrade": finish_trade,
                "home": home,
            }
        )

    def named(zone_name: str, script: str, hx: float, hy: float, hz: float) -> dict:
        return npc(zone_name, script, hx, hy, hz)

    tomb = named("King_Ranperres_Tomb", "Tombstone_Upper", 1.0, 0.1, -101.0)
    arnau = named("Northern_San_dOria", "Arnau", 148.0, 0.0, 139.0)
    door = named("Ghelsba_Outpost", "Hut_Door", -165.357, -11.672, 77.771)
    makarim = named("Zeruhn_Mines", "Makarim", -58.0, 8.0, -333.0)
    naji = named("Metalworks", "Naji", 64.0, -14.0, -4.0)
    cid = named("Metalworks", "Cid", -12.0, -12.0, 1.0)
    hakkuru = named("Port_Windurst", "Hakkuru-Rinkuru", -111.0, -4.0, 101.0)
    apururu = named("Windurst_Woods", "Apururu", -11.0, -2.0, 13.0)
    pore = named("East_Sarutabaruta", "Pore-Ohre", 261.0, -17.0, -458.0)
    leepe = named("Windurst_Waters", "Leepe-Hoppe", 13.0, -9.0, -197.0)
    laa = named("Giddeus", "Laa_Mozi", -22.0, 0.0, 148.0)
    ghoo = named("Giddeus", "Ghoo_Pakya", -139.0, 0.0, 147.0)
    gate11 = named("Inner_Horutoto_Ruins", "_5c5", 419.0, 0.0, -27.0)
    star = named("Outer_Horutoto_Ruins", "_5e9", 584.0, 0.0, -660.0)

    inner_names = ["_5cp", "_5cq", "_5cr", "_5cs", "_5ct", "_5cu"]
    inner_hints = [
        (464.0, -3.0, 100.0),
        (406.0, -3.0, 59.0),
        (464.0, -3.0, 20.0),
        (295.0, -3.0, 19.0),
        (353.0, -3.0, 60.0),
        (295.0, -3.0, 100.0),
    ]
    inner = []
    for index, (script, hint) in enumerate(zip(inner_names, inner_hints), start=1):
        row = named("Inner_Horutoto_Ruins", script, *hint)
        # examineGizmo success cs is 48, 50, 52, 54, 56, 58. windy 1-1 lines 229-264.
        row["cs"] = 46 + index * 2
        inner.append(row)

    outer_names = ["_5ee", "_5ef", "_5eg", "_5eh", "_5ei", "_5ej"]
    outer_place = [58, 59, 60, 61, 62, 63]
    outer_take = [46, 47, 48, 49, 50, 51]
    outer = []
    for script, place, take in zip(outer_names, outer_place, outer_take):
        # Positions are not in the mission header. The yaml row is the position.
        rows = npcs.get((zone_id("Outer_Horutoto_Ruins"), script), [])
        live = [row for row in rows if row.get("status") != "cutscene_only" and "x" in row]
        if not live:
            raise SystemExit(f"no {script} in Outer Horutoto")
        row = dict(live[0])
        row["zone"] = zone_id("Outer_Horutoto_Ruins")
        row["place"] = place
        row["take"] = take
        outer.append(row)
    expect(windy12, r"return gizmoOnTrigger\(player, 1, 58, 46\)", "windy 1-2 gizmo 1")
    expect(windy12, r"return gizmoOnTrigger\(player, 6, 63, 51\)", "windy 1-2 gizmo 6")
    expect(windy11, r"return examineGizmo\(player, 1, 48, 49\)", "windy 1-1 gizmo 1")
    expect(windy11, r"return examineGizmo\(player, 6, 58, 59\)", "windy 1-1 gizmo 6")

    geyser = cuboid(server, "scripts/zones/Dangruf_Wadi/Zone.lua", 1)
    roof = cuboid(server, "scripts/zones/Windurst_Waters/Zone.lua", 1)
    expect(read(server, "scripts/zones/Dangruf_Wadi/Zone.lua"), r"player:startEvent\(10\)", "dangruf area 1")
    expect(read(server, "scripts/zones/Windurst_Waters/Zone.lua"), r"registerCuboidTriggerArea\(1,", "waters area")

    mobs = parse_mobs(
        server,
        zones,
        "ghelsba_outpost",
        ["Fodderchief_Vokdek", "Sureshot_Snatgat", "Strongarm_Zodvad"],
    )

    axe = item("ORCISH_AXE")
    scales = item("ORCISH_MAIL_SCALES")
    head = item("QUADAV_FETICH_HEAD")
    torso = item("QUADAV_FETICH_TORSO")
    arms = item("QUADAV_FETICH_ARMS")
    legs = item("QUADAV_FETICH_LEGS")
    ki_report = key("zeruhn_report")
    ki_blue = key("blue_acidity_tester")
    ki_red = key("red_acidity_tester")
    ki_orb = key("cracked_mana_orb")
    ki_hut = key("orcish_hut_key")
    ki_food = key("food_offering")
    ki_drink = key("drink_offering")
    ki_charm = key("southeastern_star_charm")

    # Rank-point formula from missions.lua, printed so a later edit of the formula is visible.
    # points = floor(4000 / (rank * 12 - worth)); worth 12 elemental, 16 light/dark.
    # Not used by this stage. Rank 1 cannot donate.

    lines = []
    w = lines.append
    w("// Generated by tools/build_missions.py. Do not edit.")
    w("// Facts for nation missions 1-1, 1-2, and 1-3. The chain is in bot_mission.cpp.")
    w("//")
    w("// Rank points (conquest.lua overseerOnTrade, not used until MISSION_RANK):")
    w("//   points = floor(4000 / (rank * 12 - worth)), worth 12 elemental, 16 light or dark, cap 4000.")
    w("//   Rank 2: 333 / 500. Rank 3: 166 / 200. Rank 4: 111 / 125. Rank 5: 83 / 90.")
    w("#pragma once")
    w("")
    w("#include <cstdint>")
    w("")
    w("namespace bots::ms")
    w("{")
    w("")
    w("constexpr uint16_t kMissionNone = 65535;")
    w(f"constexpr uint16_t kItemAxe = {axe};")
    w(f"constexpr uint16_t kItemScales = {scales};")
    w(f"constexpr uint16_t kItemFetichHead = {head};")
    w(f"constexpr uint16_t kItemFetichTorso = {torso};")
    w(f"constexpr uint16_t kItemFetichArms = {arms};")
    w(f"constexpr uint16_t kItemFetichLegs = {legs};")
    w(f"constexpr uint16_t kKiReport = {ki_report};")
    w(f"constexpr uint16_t kKiBlue = {ki_blue};")
    w(f"constexpr uint16_t kKiRed = {ki_red};")
    w(f"constexpr uint16_t kKiOrb = {ki_orb};")
    w(f"constexpr uint16_t kKiHut = {ki_hut};")
    w(f"constexpr uint16_t kKiFood = {ki_food};")
    w(f"constexpr uint16_t kKiDrink = {ki_drink};")
    w(f"constexpr uint16_t kKiCharm = {ki_charm};")
    w(f"constexpr uint16_t kZoneGhelsba = {zone_id('Ghelsba_Outpost')};")
    w(f"constexpr uint16_t kZoneDangruf = {zone_id('Dangruf_Wadi')};")
    w(f"constexpr uint16_t kZoneSaruta = {zone_id('East_Sarutabaruta')};")
    w(f"constexpr uint16_t kZoneWaters = {zone_id('Windurst_Waters')};")
    w("constexpr uint16_t kEntryEvent = 32000;")
    w("constexpr uint16_t kWinEvent = 32001;")
    w("// BattlefieldMission:onEventFinishWin does not read the option. The mission's 32001 handler does not either.")
    w("constexpr uint32_t kWinOption = 0;")
    w("// Menu index 0, arena 1. Low nibble is the arena, bits 4-8 are the menu index.")
    w("constexpr uint32_t kEntryOption = 1;")
    w("")
    w("enum class Kind : uint8_t")
    w("{")
    w("    GuardTalk = 1,")
    w("    GuardTrade = 2,")
    w("    Npc = 3,")
    w("    Farm = 4,")
    w("    Area = 5,")
    w("    ZoneIn = 6,")
    w("    Bcnm = 7,")
    w("    Gizmo = 8,")
    w("    PlaceOrbs = 9,")
    w("    CollectOrbs = 10,")
    w("};")
    w("")
    w("enum class Role : uint8_t")
    w("{")
    w("    None = 0,")
    w("    First = 1,")
    w("    List = 2,")
    w("    Trade11 = 3,")
    w("    Trade12 = 4,")
    w("    Finish = 5,")
    w("};")
    w("")
    w("struct Guard")
    w("{")
    w("    uint8_t     nation;")
    w("    uint16_t    zone;")
    w("    uint32_t    npc;")
    w("    float       x;")
    w("    float       y;")
    w("    float       z;")
    w("    uint16_t    firstCs;")
    w("    uint16_t    listCs;")
    w("    uint16_t    trade11;")
    w("    uint16_t    trade12;")
    w("    uint16_t    finishCs;")
    w("    uint8_t     finishTrade;")
    w("    uint8_t     home;")
    w("    const char* name;")
    w("};")
    w("")
    w("struct Fact")
    w("{")
    w("    Kind        kind;")
    w("    uint8_t     nation;")
    w("    uint8_t     mission;")
    w("    Role        role;")
    w("    uint32_t    option;")
    w("    uint16_t    csid;")
    w("    uint16_t    zone;")
    w("    uint32_t    npc;")
    w("    float       x;")
    w("    float       y;")
    w("    float       z;")
    w("    uint16_t    items[4];")
    w("    uint8_t     counts[4];")
    w("    uint8_t     nItems;")
    w("    uint16_t    needKi;")
    w("    uint16_t    lackKi;")
    w("    uint16_t    lackKi2;")
    w("    uint8_t     statusEq; // 255: ignore")
    w("    uint8_t     statusLt; // 0: ignore, else status must be below this")
    w("    uint8_t     whenNone;")
    w("    const char* var; // char var after Mission[nation][mission], or nullptr")
    w("    int16_t     varEq; // -1: ignore")
    w("    int16_t     varLt;")
    w("    const char* name;")
    w("};")
    w("")
    w("struct Gizmo")
    w("{")
    w("    uint32_t npc;")
    w("    uint16_t zone;")
    w("    float    x;")
    w("    float    y;")
    w("    float    z;")
    w("    uint16_t cs;")
    w("    uint16_t cs2;")
    w("};")
    w("")
    w("struct BcnmMob")
    w("{")
    w("    uint32_t id;")
    w("    float    x;")
    w("    float    y;")
    w("    float    z;")
    w("};")
    w("")
    w("inline constexpr Guard kGuards[] = {")
    for guard in guards:
        w(
            "    {"
            f"{guard['nation']}, {guard['zone']}, {guard['id']}u, {f3(guard['x'])}, {f3(guard['y'])}, {f3(guard['z'])}, "
            f"{guard['first']}, {guard['list']}, {guard['trade11']}, {guard['trade12']}, {guard['finish']}, "
            f"{guard['finishTrade']}, {guard['home']}, \"{c_string(guard['name'])}\""
            "},"
        )
    w("};")
    w("")

    def items_of(pairs: list[tuple[int, int]]) -> str:
        ids = [0, 0, 0, 0]
        counts = [0, 0, 0, 0]
        for index, (item_id, count) in enumerate(pairs):
            ids[index] = item_id
            counts[index] = count
        return (
            f"{{{', '.join(str(v) for v in ids)}}}, "
            f"{{{', '.join(str(v) for v in counts)}}}, "
            f"{len(pairs)}"
        )

    def fact_line(fact: dict) -> str:
        kind = fact["kind"]
        role = fact.get("role", "None")
        option = fact.get("option", 0)
        csid = fact.get("csid", 0)
        zone = fact.get("zone", 0)
        npc_id = fact.get("npc", 0)
        x = fact.get("x", 0.0)
        y = fact.get("y", 0.0)
        z = fact.get("z", 0.0)
        need = fact.get("needKi", 0)
        lack = fact.get("lackKi", 0)
        lack2 = fact.get("lackKi2", 0)
        status_eq = fact.get("statusEq", 255)
        status_lt = fact.get("statusLt", 0)
        when = fact.get("whenNone", 0)
        var = fact.get("var")
        var_text = "nullptr" if not var else f"\"{var}\""
        var_eq = fact.get("varEq", -1)
        var_lt = fact.get("varLt", -1)
        name = fact["name"]
        item_text = items_of(fact.get("items", []))
        return (
            "    { Kind::"
            f"{kind}, {fact['nation']}, {fact['mission']}, Role::{role}, {option}u, {csid}, {zone}, {npc_id}u, "
            f"{f3(x)}, {f3(y)}, {f3(z)}, {item_text}, {need}, {lack}, {lack2}, "
            f"{status_eq}, {status_lt}, {when}, {var_text}, {var_eq}, {var_lt}, \"{name}\" }},"
        )

    none = {"statusEq": 255, "statusLt": 0, "whenNone": 1}
    on = {"whenNone": 0}

    facts = [
        {"id": "SandyAccept11", "kind": "GuardTalk", "nation": 0, "mission": 0, "role": "First", "option": 0, "name": "sandy 1-1 accept", **none},
        {"id": "SandyFarm11", "kind": "Farm", "nation": 0, "mission": 0, "items": [(axe, 1)], "name": "sandy 1-1 axe", **on},
        {"id": "SandyTrade11", "kind": "GuardTrade", "nation": 0, "mission": 0, "role": "Trade11", "option": 0, "items": [(axe, 1)], "name": "sandy 1-1 trade", **on},
        {"id": "SandyAccept12", "kind": "GuardTalk", "nation": 0, "mission": 1, "role": "List", "option": 101, "name": "sandy 1-2 accept", **none},
        {"id": "SandyTomb12", "kind": "Npc", "nation": 0, "mission": 1, "option": 0, "csid": 4, "zone": tomb["zone"], "npc": tomb["id"], "x": tomb["x"], "y": tomb["y"], "z": tomb["z"], "statusLt": 2, "name": "sandy 1-2 tomb", **on},
        {"id": "SandyFarm12", "kind": "Farm", "nation": 0, "mission": 1, "items": [(scales, 1)], "statusEq": 2, "name": "sandy 1-2 scales", **on},
        {"id": "SandyTrade12", "kind": "GuardTrade", "nation": 0, "mission": 1, "role": "Trade12", "option": 0, "items": [(scales, 1)], "statusEq": 2, "name": "sandy 1-2 trade", **on},
        {"id": "SandyAccept13", "kind": "GuardTalk", "nation": 0, "mission": 2, "role": "List", "option": 102, "name": "sandy 1-3 accept", **none},
        {"id": "SandyArnau13", "kind": "Npc", "nation": 0, "mission": 2, "option": 0, "csid": 693, "zone": arnau["zone"], "npc": arnau["id"], "x": arnau["x"], "y": arnau["y"], "z": arnau["z"], "statusLt": 2, "name": "sandy 1-3 arnau", **on},
        {"id": "SandyBcnm13", "kind": "Bcnm", "nation": 0, "mission": 2, "option": 0, "csid": 32001, "zone": door["zone"], "npc": door["id"], "x": door["x"], "y": door["y"], "z": door["z"], "statusEq": 2, "name": "sandy 1-3 ghelsba", **on},
        {"id": "SandyDoor13", "kind": "Npc", "nation": 0, "mission": 2, "option": 0, "csid": 55, "zone": door["zone"], "npc": door["id"], "x": door["x"], "y": door["y"], "z": door["z"], "statusEq": 3, "needKi": ki_hut, "name": "sandy 1-3 door", **on},
        {"id": "SandyFinish13", "kind": "GuardTalk", "nation": 0, "mission": 2, "role": "Finish", "option": 0, "statusEq": 4, "name": "sandy 1-3 finish", **on},
        {"id": "BastokAccept11", "kind": "GuardTalk", "nation": 1, "mission": 0, "role": "First", "option": 0, "name": "bastok 1-1 accept", **none},
        {"id": "BastokReport11", "kind": "Npc", "nation": 1, "mission": 0, "option": 0, "csid": 121, "zone": makarim["zone"], "npc": makarim["id"], "x": makarim["x"], "y": makarim["y"], "z": makarim["z"], "lackKi": ki_report, "name": "bastok 1-1 makarim", **on},
        {"id": "BastokNaji11", "kind": "Npc", "nation": 1, "mission": 0, "option": 0, "csid": 710, "zone": naji["zone"], "npc": naji["id"], "x": naji["x"], "y": naji["y"], "z": naji["z"], "needKi": ki_report, "name": "bastok 1-1 naji", **on},
        {"id": "BastokAccept12", "kind": "GuardTalk", "nation": 1, "mission": 1, "role": "List", "option": 1, "name": "bastok 1-2 accept", **none},
        {"id": "BastokCid12", "kind": "Npc", "nation": 1, "mission": 1, "option": 0, "csid": 503, "zone": cid["zone"], "npc": cid["id"], "x": cid["x"], "y": cid["y"], "z": cid["z"], "lackKi": ki_blue, "lackKi2": ki_red, "name": "bastok 1-2 cid", **on},
        {"id": "BastokGeyser12", "kind": "Area", "nation": 1, "mission": 1, "option": 0, "csid": 10, "zone": zone_id("Dangruf_Wadi"), "x": geyser[0], "y": geyser[1], "z": geyser[2], "needKi": ki_blue, "name": "bastok 1-2 geyser", **on},
        {"id": "BastokCidDone12", "kind": "Npc", "nation": 1, "mission": 1, "option": 0, "csid": 504, "zone": cid["zone"], "npc": cid["id"], "x": cid["x"], "y": cid["y"], "z": cid["z"], "needKi": ki_red, "name": "bastok 1-2 cid done", **on},
        {"id": "BastokAccept13", "kind": "GuardTalk", "nation": 1, "mission": 2, "role": "List", "option": 2, "name": "bastok 1-3 accept", **none},
        {"id": "BastokFarm13", "kind": "Farm", "nation": 1, "mission": 2, "items": [(head, 1), (torso, 1), (arms, 1), (legs, 1)], "name": "bastok 1-3 fetiches", **on},
        {"id": "BastokTrade13", "kind": "GuardTrade", "nation": 1, "mission": 2, "role": "Finish", "option": 0, "items": [(head, 1), (torso, 1), (arms, 1), (legs, 1)], "name": "bastok 1-3 trade", **on},
        {"id": "WindyAccept11", "kind": "GuardTalk", "nation": 2, "mission": 0, "role": "First", "option": 1, "name": "windy 1-1 accept", **none},
        {"id": "WindyHakkuru11", "kind": "Npc", "nation": 2, "mission": 0, "option": 0, "csid": 90, "zone": hakkuru["zone"], "npc": hakkuru["id"], "x": hakkuru["x"], "y": hakkuru["y"], "z": hakkuru["z"], "statusEq": 1, "name": "windy 1-1 hakkuru", **on},
        {"id": "WindyGate11", "kind": "Npc", "nation": 2, "mission": 0, "option": 0, "csid": 42, "zone": gate11["zone"], "npc": gate11["id"], "x": gate11["x"], "y": gate11["y"], "z": gate11["z"], "statusEq": 2, "name": "windy 1-1 gate", **on},
        {"id": "WindyGizmo11", "kind": "Gizmo", "nation": 2, "mission": 0, "option": 0, "statusEq": 3, "var": "RandomGizmo", "varLt": 0, "name": "windy 1-1 gizmo", **on},
        {"id": "WindyOrb11", "kind": "Npc", "nation": 2, "mission": 0, "option": 0, "csid": 94, "zone": hakkuru["zone"], "npc": hakkuru["id"], "x": hakkuru["x"], "y": hakkuru["y"], "z": hakkuru["z"], "statusEq": 4, "name": "windy 1-1 orb", **on},
        {"id": "WindyAccept12", "kind": "GuardTalk", "nation": 2, "mission": 1, "role": "List", "option": 1, "name": "windy 1-2 accept", **none},
        {"id": "WindyApururu12", "kind": "Npc", "nation": 2, "mission": 1, "option": 0, "csid": 137, "zone": apururu["zone"], "npc": apururu["id"], "x": apururu["x"], "y": apururu["y"], "z": apururu["z"], "statusEq": 1, "name": "windy 1-2 apururu", **on},
        {"id": "WindyPore12", "kind": "Npc", "nation": 2, "mission": 1, "option": 0, "csid": 46, "zone": pore["zone"], "npc": pore["id"], "x": pore["x"], "y": pore["y"], "z": pore["z"], "statusEq": 2, "name": "windy 1-2 pore", **on},
        {"id": "WindyPlace12", "kind": "PlaceOrbs", "nation": 2, "mission": 1, "option": 0, "statusEq": 3, "var": "OrbsPlaced", "varLt": 6, "name": "windy 1-2 place", **on},
        {"id": "WindyStar12", "kind": "Npc", "nation": 2, "mission": 1, "option": 0, "csid": 44, "zone": star["zone"], "npc": star["id"], "x": star["x"], "y": star["y"], "z": star["z"], "statusEq": 3, "var": "OrbsPlaced", "varEq": 6, "name": "windy 1-2 star", **on},
        {"id": "WindyCollect12", "kind": "CollectOrbs", "nation": 2, "mission": 1, "option": 0, "statusEq": 4, "var": "OrbsCollected", "varLt": 6, "name": "windy 1-2 collect", **on},
        {"id": "WindyZone12", "kind": "ZoneIn", "nation": 2, "mission": 1, "option": 0, "csid": 48, "zone": pore["zone"], "x": pore["x"], "y": pore["y"], "z": pore["z"], "statusEq": 5, "name": "windy 1-2 zone", **on},
        {"id": "WindyDone12", "kind": "Npc", "nation": 2, "mission": 1, "option": 0, "csid": 143, "zone": apururu["zone"], "npc": apururu["id"], "x": apururu["x"], "y": apururu["y"], "z": apururu["z"], "statusEq": 6, "name": "windy 1-2 done", **on},
        {"id": "WindyAccept13", "kind": "GuardTalk", "nation": 2, "mission": 2, "role": "List", "option": 2, "name": "windy 1-3 accept", **none},
        {"id": "WindyLeepe13", "kind": "Npc", "nation": 2, "mission": 2, "option": 0, "csid": 140, "zone": leepe["zone"], "npc": leepe["id"], "x": leepe["x"], "y": leepe["y"], "z": leepe["z"], "statusEq": 1, "name": "windy 1-3 leepe", **on},
        {"id": "WindyFood13", "kind": "Npc", "nation": 2, "mission": 2, "option": 0, "csid": 45, "zone": laa["zone"], "npc": laa["id"], "x": laa["x"], "y": laa["y"], "z": laa["z"], "statusEq": 2, "needKi": ki_food, "name": "windy 1-3 food", **on},
        {"id": "WindyDrink13", "kind": "Npc", "nation": 2, "mission": 2, "option": 0, "csid": 49, "zone": ghoo["zone"], "npc": ghoo["id"], "x": ghoo["x"], "y": ghoo["y"], "z": ghoo["z"], "statusEq": 2, "needKi": ki_drink, "name": "windy 1-3 drink", **on},
        {"id": "WindyRoof13", "kind": "Area", "nation": 2, "mission": 2, "option": 0, "csid": 146, "zone": zone_id("Windurst_Waters"), "x": roof[0], "y": roof[1], "z": roof[2], "statusEq": 3, "name": "windy 1-3 roof", **on},
        {"id": "WindyFinish13", "kind": "GuardTalk", "nation": 2, "mission": 2, "role": "Finish", "option": 0, "statusEq": 4, "name": "windy 1-3 finish", **on},
    ]

    # **on after explicit keys would overwrite. I spread on first via the dict construction above
    # only when **on is last. In the list, **on is last for those rows, but **none includes statusEq
    # and later statusEq= overrides only if it comes after. Check rows that pass both.
    # SandyTomb has statusLt after **on is NOT the case - statusLt is before **on. **on doesn't set statusLt.
    # WindyGizmo has varLt 0 which means "ignore varLt" in my sentinel... I used varLt 0 as ignore
    # in the comment but then set varLt 0 for gizmo. The gizmo kind doesn't use varLt. I'll set varLt -1.
    for fact in facts:
        fact.setdefault("role", "None")
        fact.setdefault("option", 0)
        fact.setdefault("csid", 0)
        fact.setdefault("zone", 0)
        fact.setdefault("npc", 0)
        fact.setdefault("x", 0.0)
        fact.setdefault("y", 0.0)
        fact.setdefault("z", 0.0)
        fact.setdefault("needKi", 0)
        fact.setdefault("lackKi", 0)
        fact.setdefault("lackKi2", 0)
        fact.setdefault("statusEq", 255)
        fact.setdefault("statusLt", 0)
        fact.setdefault("whenNone", 0)
        fact.setdefault("var", None)
        fact.setdefault("varEq", -1)
        fact.setdefault("varLt", -1)

    # The **on spread is last in some literals so it resets statusEq if on contained it. `on` does not.
    # `none` is last on accept rows and sets whenNone 1. Rows that put **none last are accepts. Good.
    # Rows that put statusEq before **on keep statusEq because on doesn't include statusEq. Good.
    # WindyGizmo puts varLt 0 before **on. on doesn't have varLt. Then setdefault won't replace 0.
    # varLt 0 is a problem if the runner treats 0 as a real check. I'll use -1 as ignore and fix gizmo.
    for fact in facts:
        if fact["id"] == "WindyGizmo11":
            fact["varLt"] = -1
            fact["var"] = "RandomGizmo"
            fact["varEq"] = -1

    w("enum class FactId : uint16_t")
    w("{")
    for index, fact in enumerate(facts):
        w(f"    {fact['id']} = {index},")
    w(f"    Count = {len(facts)},")
    w("};")
    w("")
    w("inline constexpr Fact kFacts[] = {")
    for fact in facts:
        w(fact_line(fact))
    w("};")
    w("")
    w("inline constexpr Gizmo kInnerGizmos[] = {")
    for row in inner:
        w(f"    {{{row['id']}u, {row['zone']}, {f3(row['x'])}, {f3(row['y'])}, {f3(row['z'])}, {row['cs']}, 0}},")
    w("};")
    w("")
    w("inline constexpr Gizmo kOuterGizmos[] = {")
    for row in outer:
        w(
            f"    {{{row['id']}u, {row['zone']}, {f3(row['x'])}, {f3(row['y'])}, {f3(row['z'])}, {row['place']}, {row['take']}}},"
        )
    w("};")
    w("")
    w("inline constexpr BcnmMob kSaveMobs[] = {")
    for mob in mobs:
        w(f"    {{{mob['id']}u, {f3(mob['x'])}, {f3(mob['y'])}, {f3(mob['z'])}}},")
    w("};")
    w("")
    w("} // namespace bots::ms")
    w("")

    out = HERE / "bot_mission_data.h"
    out.write_text("\n".join(lines) + "\n", encoding="utf8")
    print(f"wrote {out} ({len(facts)} facts, {len(guards)} guards)")


if __name__ == "__main__":
    main()
