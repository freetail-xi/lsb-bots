"""Build bot_mission_data.h from the server's nation-mission Lua.

    python -I tools/build_missions.py [--server /home/cocien/src/server-ref]

The header is facts the runner can see without executing Lua: gate-guard cutscenes,
NPC ids and positions, trade items, key items, and the one Ghelsba battlefield.
Step order is not in the header. bot_mission.cpp walks a hand-written chain of
these fact indexes. The header holds 1-1 through 5-2. The rank-6 chain is
walked only while MISSION_TO_RANK6 is on.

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


def region_camp(server: Path, folder: str, name: str) -> tuple[float, float, float]:
    """Mean of one spawn region's polygon. The NM's own row has no at: until Spawn()."""
    text = (server / "data/zones" / folder / "regions.yaml").read_text("utf8", errors="replace")
    lines = text.splitlines()
    start = None
    for index, line in enumerate(lines):
        if line == f"  {name}:":
            start = index
            break
    if start is None:
        raise SystemExit(f"no region {name} in {folder}")
    xs: list[float] = []
    ys: list[float] = []
    zs: list[float] = []
    for line in lines[start + 1 :]:
        if re.match(r"^  \S", line):
            break
        point = re.match(r"\s+- \[([-0-9.]+),\s*([-0-9.]+),\s*([-0-9.]+)\]", line)
        if point:
            xs.append(float(point.group(1)))
            ys.append(float(point.group(2)))
            zs.append(float(point.group(3)))
    if not xs:
        raise SystemExit(f"region {name} has no points")
    return sum(xs) / len(xs), sum(ys) / len(ys), sum(zs) / len(zs)


def spawn_id(server: Path, folder: str, template: str) -> int:
    text = (server / "data/zones" / folder / "mobs.yaml").read_text("utf8", errors="replace")
    current = None
    for line in text.splitlines():
        ident = re.match(r"^  (\d+):\s*$", line)
        if ident:
            current = int(ident.group(1))
            continue
        if current is not None and re.match(rf"\s+template:\s+{re.escape(template)}\s*$", line):
            return current
    raise SystemExit(f"no spawn {template} in {folder}")


def fossil_rocks(server: Path, zone: int) -> list[dict]:
    text = (server / "data/zones/maze_of_shakhrami/npcs.yaml").read_text("utf8", errors="replace")
    rows: list[dict] = []
    current = None
    for line in text.splitlines():
        ident = re.match(r"^  (\d+):\s*$", line)
        if ident:
            if current and current.get("script") == "Fossil_Rock" and "x" in current:
                rows.append(current)
            current = {"id": int(ident.group(1)), "zone": zone}
            continue
        if current is None:
            continue
        script = re.match(r"\s+script:\s+(\S+)", line)
        if script:
            current["script"] = script.group(1)
        at = re.match(r"\s+at:\s+\[\s*([-0-9.]+)\s*,\s*([-0-9.]+)\s*,\s*([-0-9.]+)", line)
        if at:
            current["x"] = float(at.group(1))
            current["y"] = float(at.group(2))
            current["z"] = float(at.group(3))
    if current and current.get("script") == "Fossil_Rock" and "x" in current:
        rows.append(current)
    rows.sort(key=lambda row: row["id"])
    # examineRock: only the first eight ids from FOSSIL_ROCK_OFFSET are the dig. 2_1 lines 46-49.
    if len(rows) < 8:
        raise SystemExit(f"expected 8 fossil rocks, found {len(rows)}")
    return rows[:8]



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
        ("Ambrotien", "Southern_San_dOria", 0, 93.419, -0.001, -57.347, 2000, 2009, 2020, 2023, 2004, 0, 1, 2005),
        ("Endracion", "Southern_San_dOria", 0, -110.0, 1.0, -34.0, 1000, 1009, 1020, 1023, 1004, 0, 0, 1005),
        ("Grilau", "Northern_San_dOria", 0, -241.987, 6.999, 57.887, 1000, 1009, 1020, 1023, 1004, 0, 0, 1005),
        ("Rashid", "Bastok_Mines", 1, -8.444, -2.0, -123.575, 1000, 1001, 0, 0, 1008, 1, 1, 0),
        ("Cleades", "Bastok_Markets", 1, -358.0, -10.0, -168.0, 1000, 1001, 0, 0, 1008, 1, 0, 0),
        ("Malduc", "Metalworks", 1, 66.200, -14.999, 4.426, 1000, 1001, 0, 0, 1008, 1, 0, 0),
        ("Argus", "Port_Bastok", 1, 132.157, 7.496, -2.187, 1000, 1001, 0, 0, 1008, 1, 0, 0),
        ("Rakoh_Buuma", "Windurst_Woods", 2, 106.0, -5.0, -23.0, 121, 114, 0, 0, 154, 0, 1, 0),
        ("Mokyokyo", "Windurst_Waters", 2, -55.0, -8.0, 227.0, 118, 111, 0, 0, 148, 0, 0, 0),
        ("Zokima-Rokima", "Windurst_Walls", 2, 0.0, -16.0, 124.0, 96, 93, 0, 0, 116, 0, 0, 0),
        ("Janshura-Rashura", "Port_Windurst", 2, -227.0, -8.0, 184.0, 83, 78, 0, 0, 114, 0, 0, 0),
    ]

    guards = []
    for name, zone_name, nation, hx, hy, hz, first, menu, trade11, trade12, finish, finish_trade, home, turnin in guards_src:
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
                "turnin": turnin,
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
    sword = item("BRONZE_SWORD")
    faded = item("FADED_CRYSTAL")
    sand = item("ONZ_OF_MYTHRIL_SAND")
    gravel = item("CHUNK_OF_MINE_GRAVEL")
    pick = item("PICKAXE")
    shield = item("PARANA_SHIELD")
    knife = item("ASPIR_KNIFE")
    ki_cert = key("rescue_training_certificate")
    ki_cl = key("c_l_report")
    ki_monocle = key("lapis_monocle")
    ki_coral = key("lapis_coral")
    ki_hideout = key("hideout_key")
    ki_shield = key("shield_offering")
    ki_sword_off = key("sword_offering")
    ki_dull = key("dull_sword")
    ki_dark = key("dark_key")
    ki_letter = key("letter_to_the_ambassador")
    ki_davoi = key("royal_knights_davoi_report")
    ki_delkfutt = key("delkfutt_key")
    ki_opti = key("magicite_optistone")
    ki_aura = key("magicite_aurastone")
    ki_ora = key("magicite_orastone")
    ki_rosary = key("coruscant_rosary")
    ki_necklace = key("black_matinee_necklace")
    ki_bell = key("silver_bell")
    qcharm = item("QUADAV_CHARM")
    qshell = item("QUADAV_AUGURY_SHELL")
    ki_burnt = key("burnt_seal")
    ki_fragment = key("shadow_fragment")
    ki_msg_w = key("message_to_jeuno_windurst")
    ki_summons = key("star_crested_summons_1")
    item_key = item("DELKFUTT_KEY")
    ki_crest = key("kindred_crest")
    ki_kindred = key("kindred_report")

    # Rank-point formula from missions.lua, printed so a later edit of the formula is visible.
    # points = floor(4000 / (rank * 12 - worth)); worth 12 elemental, 16 light/dark.
    # Not used by this stage. Rank 1 cannot donate.

    lines = []
    w = lines.append
    w("// Generated by tools/build_missions.py. Do not edit.")
    w("// Facts for nation missions 1-1 through 5-2. The chain is in bot_mission.cpp.")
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
    w(f"constexpr uint16_t kItemSword = {sword};")
    w(f"constexpr uint16_t kItemFaded = {faded};")
    w(f"constexpr uint16_t kItemSand = {sand};")
    w(f"constexpr uint16_t kItemGravel = {gravel};")
    w(f"constexpr uint16_t kItemPick = {pick};")
    w(f"constexpr uint16_t kItemShield = {shield};")
    w(f"constexpr uint16_t kItemKnife = {knife};")
    w(f"constexpr uint16_t kKiCert = {ki_cert};")
    w(f"constexpr uint16_t kKiCrystalReport = {ki_cl};")
    w(f"constexpr uint16_t kKiMonocle = {ki_monocle};")
    w(f"constexpr uint16_t kKiCoral = {ki_coral};")
    w(f"constexpr uint16_t kKiHideout = {ki_hideout};")
    w(f"constexpr uint16_t kKiShield = {ki_shield};")
    w(f"constexpr uint16_t kKiSwordOff = {ki_sword_off};")
    w(f"constexpr uint16_t kKiDull = {ki_dull};")
    w(f"constexpr uint16_t kKiDark = {ki_dark};")
    w(f"constexpr uint16_t kKiLetter = {ki_letter};")
    w(f"constexpr uint16_t kKiDavoi = {ki_davoi};")
    w(f"constexpr uint16_t kKiDelkfutt = {ki_delkfutt};")
    w(f"constexpr uint16_t kKiOpti = {ki_opti};")
    w(f"constexpr uint16_t kKiAura = {ki_aura};")
    w(f"constexpr uint16_t kKiOra = {ki_ora};")
    w(f"constexpr uint16_t kKiRosary = {ki_rosary};")
    w(f"constexpr uint16_t kKiNecklace = {ki_necklace};")
    w(f"constexpr uint16_t kKiBell = {ki_bell};")
    w(f"constexpr uint16_t kItemCharm = {qcharm};")
    w(f"constexpr uint16_t kItemShell = {qshell};")
    w("constexpr uint8_t kQuestJeuno = 3; // xi.questLog.JEUNO")
    w("constexpr uint8_t kQuestBead1 = 31; // Mysteries of Beadeaux I")
    w("constexpr uint8_t kQuestBead2 = 32; // Mysteries of Beadeaux II")
    w(f"constexpr uint16_t kKiBurnt = {ki_burnt};")
    w(f"constexpr uint16_t kKiFragment = {ki_fragment};")
    w(f"constexpr uint16_t kKiMessageWindy = {ki_msg_w};")
    w(f"constexpr uint16_t kKiSummons = {ki_summons};")
    w(f"constexpr uint16_t kItemKey = {item_key};")
    w(f"constexpr uint16_t kZonePalborough = {zone_id('Palborough_Mines')};")
    w(f"constexpr uint16_t kZoneGiddeus = {zone_id('Giddeus')};")
    w(f"constexpr uint16_t kZoneHeavens = {zone_id('Heavens_Tower')};")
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
    w("    Rock = 11,")
    w("    Crystal = 12,")
    w("    Nm = 13,")
    w("    Shop = 14,")
    w("    Wait = 15,")
    w("    Slay = 16,")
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
    w("    Turnin = 6,")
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
    w("    uint16_t    turnin;")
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
    # Eight slots. A job-door trade writes six items into the fact at runtime.
    w("    uint16_t    items[8];")
    w("    uint8_t     counts[8];")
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
    w("    uint8_t     quiet; // 1: the script may not open a cutscene")
    w("    uint8_t     gate;  // 1-5 refiner, 6 even day, 7 Qulun door, 8-10 Beadeaux quests. See bot_mission.cpp")
    w("    uint8_t     fork;  // non-zero: one of a leg choice")
    w("    uint16_t    hintZone; // fork: zone of the leg's item or fight")
    w("    uint8_t     statusGe; // 0: ignore, else status must be at least this")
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
            f"{guard['finishTrade']}, {guard['home']}, {guard['turnin']}, \"{c_string(guard['name'])}\""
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
        quiet = fact.get("quiet", 0)
        gate = fact.get("gate", 0)
        fork = fact.get("fork", 0)
        hint_zone = fact.get("hintZone", 0)
        name = fact["name"]
        item_text = items_of(fact.get("items", []))
        return (
            "    { Kind::"
            f"{kind}, {fact['nation']}, {fact['mission']}, Role::{role}, {option}u, {csid}, {zone}, {npc_id}u, "
            f"{f3(x)}, {f3(y)}, {f3(z)}, {item_text}, {need}, {lack}, {lack2}, "
            f"{status_eq}, {status_lt}, {when}, {var_text}, {var_eq}, {var_lt}, "
            f"{quiet}, {gate}, {fork}, {hint_zone}, {fact.get('statusGe', 0)}, \"{name}\" }},"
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

    sandy21 = read(server, "scripts/missions/sandoria/2_1_The_Rescue_Drill.lua")
    bastok21 = read(server, "scripts/missions/bastok/2_1_The_Crystal_Line.lua")
    windy21 = read(server, "scripts/missions/windurst/2_1_Lost_for_Words.lua")
    sandy23 = read(server, "scripts/missions/sandoria/2_3_0_Journey_Abroad.lua")
    sandy231 = read(server, "scripts/missions/sandoria/2_3_1_Journey_to_Bastok.lua")
    sandy232 = read(server, "scripts/missions/sandoria/2_3_2_Journey_to_Windurst.lua")
    sandy233 = read(server, "scripts/missions/sandoria/2_3_3_Journey_to_Bastok2.lua")
    sandy234 = read(server, "scripts/missions/sandoria/2_3_4_Journey_to_Windurst2.lua")
    bastok23 = read(server, "scripts/missions/bastok/2_3_0_The_Emissary.lua")
    bastok232 = read(server, "scripts/missions/bastok/2_3_2_The_Emissary_Windurst.lua")
    bastok233 = read(server, "scripts/missions/bastok/2_3_3_The_Emissary_Sandoria2.lua")
    bastok234 = read(server, "scripts/missions/bastok/2_3_4_The_Emissary_Windurst2.lua")
    windy23 = read(server, "scripts/missions/windurst/2_3_0_The_Three_Kingdoms.lua")
    windy233 = read(server, "scripts/missions/windurst/2_3_3_The_Three_Kingdoms_Sandoria2.lua")
    windy234 = read(server, "scripts/missions/windurst/2_3_4_The_Three_Kingdoms_Bastok2.lua")
    seam_lua = read(server, "scripts/zones/Palborough_Mines/npcs/Mythril_Seam.lua")
    lever_out_lua = read(server, "scripts/zones/Palborough_Mines/npcs/_3z9.lua")
    expect(sandy21, r"if option == 3 then", "sandy 2-1 accept")
    expect(sandy21, r"return mission:progressEvent\(110\)", "sandy 2-1 galai")
    expect(sandy21, r"return mission:progressEvent\(1\)", "sandy 2-1 ruillont")
    expect(sandy21, r"return mission:progressEvent\(2\)", "sandy 2-1 sword trade")
    expect(sandy21, r"return mission:progressEvent\(115\)", "sandy 2-1 certificate")
    expect(sandy21, r"return mission:progressEvent\(2005\)", "sandy 2-1 ambrotien")
    expect(sandy21, r"return mission:progressEvent\(1005\)", "sandy 2-1 other turnin")
    expect(bastok21, r"if option == 3 then", "bastok 2-1 accept")
    expect(bastok21, r"return mission:progressEvent\(505\)", "bastok 2-1 cid")
    expect(bastok21, r"return mission:progressEvent\(506\)", "bastok 2-1 faded")
    expect(bastok21, r"return mission:progressEvent\(712\)", "bastok 2-1 ayame")
    expect(windy21, r"if option == 3 then", "windy 2-1 accept")
    expect(windy21, r"mission:progressEvent\(165", "windy 2-1 nanaa")
    expect(windy21, r"if option ~= 1 then", "windy 2-1 nanaa option")
    expect(windy21, r"return examineRock\(player, npc\)", "windy 2-1 rock")
    expect(sandy23, r"if option == 5 then", "sandy 2-3 accept")
    expect(sandy23, r"return mission:progressEvent\(505", "sandy 2-3 halver")
    expect(sandy23, r"return mission:progressEvent\(204\)", "sandy 2-3 savae")
    expect(sandy23, r"return mission:progressEvent\(448\)", "sandy 2-3 mourices")
    expect(sandy231, r"return mission:progressEvent\(205\)", "sandy bastok sand")
    expect(sandy232, r"return 42", "sandy windurst zone-in")
    expect(sandy232, r"return mission:progressEvent\(457\)", "sandy shields")
    expect(bastok23, r"if option == 5 then", "bastok 2-3 accept")
    expect(bastok23, r"return mission:progressEvent\(581\)", "bastok baraka")
    expect(bastok23, r"if option == 0 then", "bastok helaku 537")
    expect(bastok232, r"return 42", "bastok windurst zone-in")
    expect(bastok232, r"return mission:progressEvent\(41\)", "bastok knife trade")
    expect(windy23, r"if option == 5 then", "windy 2-3 accept")
    expect(windy23, r"return mission:progressEvent\(254\)", "windy patt")
    expect(seam_lua, r"player:startEvent\(43", "mythril seam gravel")
    expect(seam_lua, r"player:startEvent\(47", "mythril seam break")
    expect(lever_out_lua, r"player:addItem\(xi.item.ONZ_OF_MYTHRIL_SAND\)", "refiner sand")
    expect(read(server, "scripts/zones/Bastok_Mines/npcs/Boytz.lua"), r"xi.item.PICKAXE,\s+200,\s+3", "boytz pickaxe")
    expect(read(server, "data/zones/giddeus/mobs.yaml"), r"item:\s+parana_shield", "zhuu shield")
    expect(read(server, "data/zones/giddeus/mobs.yaml"), r"item:\s+aspir_knife", "eyy knife")
    expect(read(server, "data/enums/drop_rate.yaml"), r"always:\s+1000", "always drop")
    expect(sandy234, r"return mission:progressEvent\(467\)", "sandy balgas mourices")
    expect(sandy233, r"return mission:progressEvent\(207\)", "sandy waughroon savae")
    expect(sandy23, r"return mission:progressEvent\(507\)", "sandy 2-3 halver done")
    expect(bastok234, r"return mission:progressEvent\(66\)", "bastok balgas melek")
    expect(bastok233, r"return mission:progressEvent\(545\)", "bastok horlais helaku")
    expect(bastok23, r"return mission:progressEvent\(714\)", "bastok 2-3 naji done")
    expect(windy233, r"return mission:progressEvent\(551\)", "windy horlais kasaroro")
    expect(windy234, r"return mission:progressEvent\(257\)", "windy waughroon patt")
    expect(windy23, r"return mission:progressEvent\(101,", "windy 2-3 kupipi done")
    sandy31 = read(server, "scripts/missions/sandoria/3_1_Infiltrate_Davoi.lua")
    bastok31 = read(server, "scripts/missions/bastok/3_1_The_Four_Musketeers.lua")
    windy51 = read(server, "scripts/missions/windurst/5_1_The_Final_Seal.lua")
    sandy52 = read(server, "scripts/missions/sandoria/5_2_The_Shadow_Lord.lua")
    expect(sandy31, r"return mission:progressEvent\(553", "sandy 3-1 door")
    expect(sandy31, r"\['Quemaricond'\]", "sandy 3-1 quemaricond")
    expect(sandy31, r"return mission:progressEvent\(117\)", "sandy 3-1 report")
    expect(read(server, "scripts/zones/Qulun_Dome/npcs/_440.lua"), r"SILVER_BELL", "qulun bell")
    expect(read(server, "scripts/zones/Qulun_Dome/npcs/_440.lua"), r"CORUSCANT_ROSARY", "qulun rosary")
    expect(read(server, "scripts/zones/Qulun_Dome/npcs/_440.lua"), r"BLACK_MATINEE_NECKLACE", "qulun necklace")
    bead1 = read(server, "scripts/quests/jeuno/Mysteries_of_Beadeaux_I.lua")
    bead2 = read(server, "scripts/quests/jeuno/Mysteries_of_Beadeaux_II.lua")
    expect(bead1, r"hasKeyItem\(xi\.keyItem\.SILVER_BELL\)", "beadeaux I needs the bell")
    expect(bead1, r"progressEvent\(89", "beadeaux I accept")
    expect(bead1, r"QUADAV_CHARM", "beadeaux I charm")
    expect(bead1, r"addKeyItem\(xi\.keyItem\.CORUSCANT_ROSARY\)", "beadeaux I rosary")
    expect(bead1, r"progressEvent\(91\)", "beadeaux I trade")
    expect(bead1, r"MYSTERIES_OF_BEADEAUX_II", "beadeaux I flags II")
    expect(bead2, r"QUADAV_AUGURY_SHELL", "beadeaux II shell")
    expect(bead2, r"addKeyItem\(xi\.keyItem\.BLACK_MATINEE_NECKLACE\)", "beadeaux II necklace")
    expect(bead2, r"progressEvent\(92\)", "beadeaux II trade")
    quests_lua = read(server, "scripts/globals/quests.lua")
    expect(quests_lua, r"MYSTERIES_OF_BEADEAUX_I\s+=\s+31", "beadeaux I id")
    expect(quests_lua, r"MYSTERIES_OF_BEADEAUX_II\s+=\s+32", "beadeaux II id")
    logs = read(server, "scripts/globals/log_ids.lua")
    expect(logs, r"JEUNO\s*=\s*\{[^}]*\['quest_log'\]\s*=\s*3", "jeuno quest log")
    # The three door key items. A new addKeyItem or giveKeyItem fails this build.
    granted = {name: [] for name in ("SILVER_BELL", "CORUSCANT_ROSARY", "BLACK_MATINEE_NECKLACE")}
    for path in (server / "scripts").rglob("*.lua"):
        text = path.read_text("utf8", errors="replace")
        rel = str(path.relative_to(server))
        for name in granted:
            if re.search(rf"(?:addKeyItem|giveKeyItem)\([^)]*{name}", text):
                granted[name].append(rel)
    bell_files = {
        "scripts/missions/sandoria/4_1_Magicite.lua",
        "scripts/missions/bastok/4_1_Magicite.lua",
        "scripts/missions/windurst/4_1_Magicite.lua",
    }
    if set(granted["SILVER_BELL"]) != bell_files:
        raise SystemExit(f"silver bell sources changed: {granted['SILVER_BELL']}")
    if granted["CORUSCANT_ROSARY"] != ["scripts/quests/jeuno/Mysteries_of_Beadeaux_I.lua"]:
        raise SystemExit(f"rosary sources changed: {granted['CORUSCANT_ROSARY']}")
    if granted["BLACK_MATINEE_NECKLACE"] != ["scripts/quests/jeuno/Mysteries_of_Beadeaux_II.lua"]:
        raise SystemExit(f"necklace sources changed: {granted['BLACK_MATINEE_NECKLACE']}")
    expect(bastok31, r"\['Copper_Quadav'\]", "bastok 3-1 quadav")
    expect(bastok31, r"if option == 0 then", "bastok 3-1 iron eater")
    expect(read(server, "scripts/missions/bastok/5_1_Darkness_Rising.lua"), r"if option == 0 then", "bastok 5-1 naji")
    expect(windy51, r"return mission:progressEvent\(166\)", "windy 5-1 door")
    expect(windy51, r"return mission:progressEvent\(190\)", "windy 5-1 retry")
    expect(windy51, r"if option == 0 then", "windy 5-1 option")
    expect(sandy52, r"return mission:progressEvent\(548\)", "sandy 5-2 halver")
    expect(sandy52, r"log_id.ZILART", "sandy 5-2 zilart added by the script")
    expect(read(server, "scripts/battlefields/QuBia_Arena/rank_5_mission.lua"), r"NEW_FEIYIN_SEAL", "qubia seal")
    expect(read(server, "scripts/battlefields/Throne_Room/shadow_lord_battle.lua"), r"requiredMissionStatus\s*=\s*3", "shadow lord status")

    def place(row: dict) -> dict:
        return {"zone": row["zone"], "npc": row["id"], "x": row["x"], "y": row["y"], "z": row["z"]}

    galai = named("La_Theine_Plateau", "Galaihaurat", -482, -7, 222)
    equeso = named("La_Theine_Plateau", "Equesobillot", -287, 9, 284)
    deauf = named("La_Theine_Plateau", "Deaufrain", -304, 28, 339)
    vico = named("La_Theine_Plateau", "Vicorpasse", -344, 37, 266)
    lauri = named("La_Theine_Plateau", "Laurisse", -292, 28, 143)
    narve = named("La_Theine_Plateau", "Narvecaint", -263, 22, 129)
    ruillont = named("Ordelles_Caves", "Ruillont", -70, 1, 607)
    tele = named("La_Theine_Plateau", "Telepoint", 420, 19, 20)
    ayame = named("Metalworks", "Ayame", 133, -19, 34)
    tosuka = named("Windurst_Waters", "Tosuka-Porika", -26, -6, 103)
    nanaa = named("Windurst_Woods", "Nanaa_Mihgo", 62, -4, 240)
    door5ca = named("Inner_Horutoto_Ruins", "_5ca", -11, 0, 20)
    door6n2 = named("Windurst_Walls", "_6n2", -26, -13, 260)
    halver = named("Chateau_dOraguille", "Halver", 2, 0.1, 0.1)
    savae = named("Metalworks", "Savae_E_Paleade", 24, -17, -43)
    pius = named("Metalworks", "Pius", 99, -21, -12)
    grohm = named("Metalworks", "Grohm", -18, -11, -27)
    mourices = named("Windurst_Woods", "Mourices", -51, -1, -28)
    kupipi = named("Heavens_Tower", "Kupipi", 2, 0.1, 30)
    uuzhou = named("Giddeus", "Uu_Zhoumo", -179, 16, 155)
    seam = named("Palborough_Mines", "Mythril_Seam", -68, -7, 173)
    lid = named("Palborough_Mines", "_3za", 180, -32, 167)
    lever_in = named("Palborough_Mines", "_3z8", 180, -32, 167)
    lever_out = named("Palborough_Mines", "_3z9", 180, -32, 167)
    boytz = named("Bastok_Mines", "Boytz", -8, -2, -120)
    baraka = named("Northern_San_dOria", "Baraka", 36, -2, -2)
    helaku = named("Northern_San_dOria", "Helaku", 49, -2, -12)
    heruze = named("Northern_San_dOria", "Heruze-Moruze", -56, -3, 36)
    kasaroro = named("Northern_San_dOria", "Kasaroro", -72, -3, 34)
    melek = named("Port_Windurst", "Melek", -80, -5, 158)
    gold = named("Port_Windurst", "Gold_Skull", -80, -5, 158)
    patt = named("Metalworks", "Patt-Pott", 23, -17, 42)
    fossils = fossil_rocks(server, zone_id("Maze_of_Shakhrami"))
    zhuu_id = spawn_id(server, "giddeus", "Zhuu_Buxu_the_Silent")
    eyy_id = spawn_id(server, "giddeus", "Eyy_Mon_the_Ironbreaker")
    vat_id = spawn_id(server, "ghelsba_outpost", "Warchief_Vatgit")
    zhuu_at = region_camp(server, "giddeus", "n_7")
    eyy_at = region_camp(server, "giddeus", "n_6")
    vat_at = region_camp(server, "ghelsba_outpost", "c_9")
    porph_id = spawn_id(server, "upper_delkfutts_tower", "Porphyrion")
    porph_at = region_camp(server, "upper_delkfutts_tower", "c_45")
    quad_at = region_camp(server, "beadeaux", "nw_1")
    pal = zone_id("Palborough_Mines")
    gid = zone_id("Giddeus")
    ghel = zone_id("Ghelsba_Outpost")

    def nm(fid: str, nation: int, mission: int, mob: int, at: tuple, status: int, item_id: int, count: int) -> dict:
        row = {
            "id": fid,
            "kind": "Nm",
            "nation": nation,
            "mission": mission,
            "npc": mob,
            "zone": gid if mob != vat_id else ghel,
            "x": at[0],
            "y": at[1],
            "z": at[2],
            "statusEq": status,
            "name": fid,
        }
        if item_id:
            row["items"] = [(item_id, count)]
        return row

    def sand_steps(prefix: str, nation: int, mission: int, trader: dict, trade_cs: int) -> list[dict]:
        # Order is the chain: turn the sand in, then pull sand out, run the machine, feed it, mine, buy a pick.
        return [
            {"id": prefix + "Sand", "kind": "Npc", "nation": nation, "mission": mission, "csid": trade_cs, "items": [(sand, 1)], "statusEq": 5, "name": prefix + " sand", **place(trader)},
            {"id": prefix + "Out", "kind": "Npc", "nation": nation, "mission": mission, "quiet": 1, "gate": 1, "statusEq": 5, "name": prefix + " lever", **place(lever_out)},
            {"id": prefix + "In", "kind": "Npc", "nation": nation, "mission": mission, "csid": 17, "gate": 2, "statusEq": 5, "name": prefix + " run", **place(lever_in)},
            {"id": prefix + "Gravel", "kind": "Npc", "nation": nation, "mission": mission, "csid": 19, "gate": 3, "items": [(gravel, 1)], "statusEq": 5, "name": prefix + " gravel", **place(lid)},
            {"id": prefix + "Seam", "kind": "Npc", "nation": nation, "mission": mission, "csid": 43, "gate": 4, "items": [(pick, 1)], "statusEq": 5, "name": prefix + " seam", **place(seam)},
            {"id": prefix + "Pick", "kind": "Shop", "nation": nation, "mission": mission, "gate": 5, "statusEq": 5, "name": prefix + " pickaxe", **place(boytz)},
        ]

    facts.extend(
        [
            {"id": "SandyAccept21", "kind": "GuardTalk", "nation": 0, "mission": 3, "role": "List", "option": 3, "name": "sandy 2-1 accept", **none},
            {"id": "SandyGalai21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 110, "statusEq": 0, "name": "sandy 2-1 galaihaurat", **place(galai)},
            {"id": "SandyEqueso21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 101, "statusEq": 2, "name": "sandy 2-1 equesobillot", **place(equeso)},
            {"id": "SandyDeauf21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 102, "statusEq": 3, "name": "sandy 2-1 deaufrain", **place(deauf)},
            {"id": "SandyVico21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 108, "statusEq": 4, "name": "sandy 2-1 vicorpasse", **place(vico)},
            {"id": "SandyLauri21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 106, "statusEq": 5, "name": "sandy 2-1 laurisse", **place(lauri)},
            {"id": "SandyNarve21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 107, "statusEq": 6, "name": "sandy 2-1 narvecaint", **place(narve)},
            {"id": "SandyRuillont21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 1, "statusEq": 7, "name": "sandy 2-1 ruillont", **place(ruillont)},
            {"id": "SandySwordG21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 114, "statusEq": 8, "var": "Option", "varEq": 1, "name": "sandy 2-1 sword 1", **place(galai)},
            {"id": "SandySwordE21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 112, "statusEq": 8, "var": "Option", "varEq": 2, "name": "sandy 2-1 sword 2", **place(equeso)},
            {"id": "SandySwordD21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 113, "statusEq": 8, "var": "Option", "varEq": 3, "name": "sandy 2-1 sword 3", **place(deauf)},
            {"id": "SandySwordTrade21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 2, "statusEq": 9, "items": [(sword, 1)], "name": "sandy 2-1 sword trade", **place(ruillont)},
            {"id": "SandyCert21", "kind": "Npc", "nation": 0, "mission": 3, "csid": 115, "statusEq": 10, "name": "sandy 2-1 certificate", **place(vico)},
            {"id": "SandyTurnin21", "kind": "GuardTalk", "nation": 0, "mission": 3, "role": "Turnin", "statusEq": 11, "needKi": ki_cert, "name": "sandy 2-1 turn in"},
            {"id": "BastokAccept21", "kind": "GuardTalk", "nation": 1, "mission": 3, "role": "List", "option": 3, "name": "bastok 2-1 accept", **none},
            {"id": "BastokCid505", "kind": "Npc", "nation": 1, "mission": 3, "csid": 505, "statusEq": 0, "name": "bastok 2-1 cid", **place(cid)},
            {"id": "BastokFade21", "kind": "Crystal", "nation": 1, "mission": 3, "statusEq": 1, "lackKi": ki_cl, "items": [(faded, 1)], "name": "bastok 2-1 telepoint", **place(tele)},
            {"id": "BastokCid506", "kind": "Npc", "nation": 1, "mission": 3, "csid": 506, "statusEq": 1, "lackKi": ki_cl, "items": [(faded, 1)], "name": "bastok 2-1 faded", **place(cid)},
            {"id": "BastokAyame21", "kind": "Npc", "nation": 1, "mission": 3, "csid": 712, "needKi": ki_cl, "name": "bastok 2-1 ayame", **place(ayame)},
            {"id": "WindyAccept21", "kind": "GuardTalk", "nation": 2, "mission": 3, "role": "List", "option": 3, "name": "windy 2-1 accept", **none},
            {"id": "WindyTosuka160", "kind": "Npc", "nation": 2, "mission": 3, "csid": 160, "statusEq": 1, "name": "windy 2-1 tosuka", **place(tosuka)},
            {"id": "WindyNanaa165", "kind": "Npc", "nation": 2, "mission": 3, "csid": 165, "option": 1, "statusEq": 2, "name": "windy 2-1 nanaa", **place(nanaa)},
            {"id": "WindyRock21", "kind": "Rock", "nation": 2, "mission": 3, "statusEq": 3, "var": "Rock", "quiet": 1, "name": "windy 2-1 rock"},
            {"id": "WindyNanaa169", "kind": "Npc", "nation": 2, "mission": 3, "csid": 169, "statusEq": 4, "needKi": ki_coral, "name": "windy 2-1 coral", **place(nanaa)},
            {"id": "WindyDoor5ca", "kind": "Npc", "nation": 2, "mission": 3, "csid": 46, "statusEq": 5, "needKi": ki_hideout, "name": "windy 2-1 door", **place(door5ca)},
            {"id": "WindyDoor6n2", "kind": "Npc", "nation": 2, "mission": 3, "csid": 337, "statusEq": 6, "name": "windy 2-1 hero", **place(door6n2)},
            {"id": "WindyTosuka168", "kind": "Npc", "nation": 2, "mission": 3, "csid": 168, "statusEq": 7, "name": "windy 2-1 done", **place(tosuka)},
            {"id": "SandyAccept23", "kind": "GuardTalk", "nation": 0, "mission": 5, "role": "List", "option": 5, "name": "sandy 2-3 accept", **none},
            {"id": "SandyHalver505", "kind": "Npc", "nation": 0, "mission": 5, "csid": 505, "statusEq": 0, "name": "sandy 2-3 halver", **place(halver)},
            {"id": "SandySavae204", "kind": "Npc", "nation": 0, "mission": 5, "csid": 204, "statusEq": 2, "fork": 1, "hintZone": pal, "items": [(sand, 1)], "name": "sandy 2-3 bastok", **place(savae)},
            {"id": "SandyMourices448", "kind": "Npc", "nation": 0, "mission": 5, "csid": 448, "statusEq": 2, "fork": 1, "hintZone": gid, "items": [(shield, 2)], "name": "sandy 2-3 windurst", **place(mourices)},
            {"id": "SandyPius355", "kind": "Npc", "nation": 0, "mission": 6, "csid": 355, "statusEq": 3, "name": "sandy bastok pius", **place(pius)},
            {"id": "SandyGrohm423", "kind": "Npc", "nation": 0, "mission": 6, "csid": 423, "statusEq": 4, "var": "Option", "varEq": 0, "name": "sandy bastok grohm", **place(grohm)},
            {"id": "SandyGrohm425", "kind": "Npc", "nation": 0, "mission": 6, "csid": 425, "statusEq": 4, "var": "Option", "varEq": 1, "name": "sandy bastok grohm retry", **place(grohm)},
            *sand_steps("Sandy", 0, 6, savae, 205),
            {"id": "SandyMourices462", "kind": "Npc", "nation": 0, "mission": 5, "csid": 462, "statusEq": 6, "name": "sandy 2-3 to windurst", **place(mourices)},
            {"id": "SandyKupipi242", "kind": "Npc", "nation": 0, "mission": 9, "csid": 242, "statusEq": 7, "name": "sandy windurst2 kupipi", **place(kupipi)},
            {"id": "SandyWaitBalgas", "kind": "Wait", "nation": 0, "mission": 9, "statusEq": 8, "name": "sandy balgas"},
            {"id": "SandyMourices467", "kind": "Npc", "nation": 0, "mission": 9, "csid": 467, "statusEq": 9, "name": "sandy balgas mourices", **place(mourices)},
            {"id": "SandyHeavens42", "kind": "ZoneIn", "nation": 0, "mission": 7, "csid": 42, "statusEq": 3, "name": "sandy windurst zone", **place(kupipi)},
            {"id": "SandyKupipi238", "kind": "Npc", "nation": 0, "mission": 7, "csid": 238, "statusEq": 4, "name": "sandy windurst kupipi", **place(kupipi)},
            {"id": "SandyUu42", "kind": "Npc", "nation": 0, "mission": 7, "csid": 42, "statusEq": 5, "needKi": ki_shield, "name": "sandy windurst uu", **place(uuzhou)},
            nm("SandyShields", 0, 7, zhuu_id, zhuu_at, 6, shield, 2),
            {"id": "SandyMourices457", "kind": "Npc", "nation": 0, "mission": 7, "csid": 457, "statusEq": 6, "items": [(shield, 2)], "name": "sandy windurst shields", **place(mourices)},
            {"id": "SandySavae206", "kind": "Npc", "nation": 0, "mission": 5, "csid": 206, "statusEq": 7, "name": "sandy 2-3 to bastok", **place(savae)},
            {"id": "SandyPius28", "kind": "Npc", "nation": 0, "mission": 8, "csid": 355, "statusEq": 8, "name": "sandy bastok2 pius", **place(pius)},
            {"id": "SandyGrohm426", "kind": "Npc", "nation": 0, "mission": 8, "csid": 426, "statusEq": 9, "name": "sandy bastok2 grohm", **place(grohm)},
            {"id": "SandyWaitWaugh", "kind": "Wait", "nation": 0, "mission": 8, "statusEq": 10, "name": "sandy waughroon"},
            {"id": "SandySavae207", "kind": "Npc", "nation": 0, "mission": 8, "csid": 207, "statusEq": 11, "name": "sandy waughroon savae", **place(savae)},
            {"id": "SandyHalver507", "kind": "Npc", "nation": 0, "mission": 5, "csid": 507, "statusEq": 11, "needKi": ki_kindred, "name": "sandy 2-3 halver done", **place(halver)},
            {"id": "BastokAccept23", "kind": "GuardTalk", "nation": 1, "mission": 5, "role": "List", "option": 5, "name": "bastok 2-3 accept", **none},
            {"id": "BastokNaji713", "kind": "Npc", "nation": 1, "mission": 5, "csid": 713, "statusEq": 0, "name": "bastok 2-3 naji", **place(naji)},
            {"id": "BastokBaraka581", "kind": "Npc", "nation": 1, "mission": 5, "csid": 581, "statusEq": 1, "fork": 2, "hintZone": ghel, "name": "bastok 2-3 sandoria", **place(baraka)},
            {"id": "BastokMelek48", "kind": "Npc", "nation": 1, "mission": 5, "csid": 48, "statusEq": 1, "fork": 2, "hintZone": gid, "items": [(knife, 1)], "name": "bastok 2-3 windurst", **place(melek)},
            {"id": "BastokHelaku536", "kind": "Npc", "nation": 1, "mission": 6, "csid": 536, "statusEq": 2, "name": "bastok sandoria helaku", **place(helaku)},
            {"id": "BastokHalver501", "kind": "Npc", "nation": 1, "mission": 6, "csid": 501, "statusEq": 3, "name": "bastok sandoria halver", **place(halver)},
            nm("BastokVatgit", 1, 6, vat_id, vat_at, 4, 0, 0),
            {"id": "BastokHelaku543", "kind": "Npc", "nation": 1, "mission": 6, "csid": 543, "statusEq": 5, "name": "bastok sandoria done", **place(helaku)},
            {"id": "BastokMelek61", "kind": "Npc", "nation": 1, "mission": 5, "csid": 61, "statusEq": 6, "name": "bastok 2-3 to windurst", **place(melek)},
            {"id": "BastokKupipi242", "kind": "Npc", "nation": 1, "mission": 9, "csid": 242, "statusEq": 7, "name": "bastok windurst2 kupipi", **place(kupipi)},
            {"id": "BastokWaitBalgas", "kind": "Wait", "nation": 1, "mission": 9, "statusEq": 8, "name": "bastok balgas"},
            {"id": "BastokMelek66", "kind": "Npc", "nation": 1, "mission": 9, "csid": 66, "needKi": ki_crest, "name": "bastok balgas melek", **place(melek)},
            {"id": "BastokHeavens42", "kind": "ZoneIn", "nation": 1, "mission": 7, "csid": 42, "statusEq": 2, "name": "bastok windurst zone", **place(kupipi)},
            {"id": "BastokKupipi239", "kind": "Npc", "nation": 1, "mission": 7, "csid": 239, "statusEq": 3, "name": "bastok windurst kupipi", **place(kupipi)},
            {"id": "BastokGold53", "kind": "Npc", "nation": 1, "mission": 7, "csid": 53, "needKi": ki_sword_off, "lackKi": ki_dull, "name": "bastok windurst skull", **place(gold)},
            {"id": "BastokUu40", "kind": "Npc", "nation": 1, "mission": 7, "csid": 40, "statusEq": 4, "name": "bastok windurst uu", **place(uuzhou)},
            nm("BastokKnife", 1, 7, eyy_id, eyy_at, 5, knife, 1),
            {"id": "BastokKnifeTrade", "kind": "Npc", "nation": 1, "mission": 7, "csid": 41, "statusEq": 5, "items": [(knife, 1)], "name": "bastok windurst knife", **place(uuzhou)},
            {"id": "BastokMelek55", "kind": "Npc", "nation": 1, "mission": 7, "csid": 55, "statusEq": 6, "name": "bastok windurst done", **place(melek)},
            {"id": "BastokHelaku537", "kind": "Npc", "nation": 1, "mission": 5, "csid": 537, "statusEq": 7, "name": "bastok 2-3 to sandoria", **place(helaku)},
            {"id": "BastokHalver503", "kind": "Npc", "nation": 1, "mission": 8, "csid": 503, "statusEq": 8, "name": "bastok sandoria2 halver", **place(halver)},
            {"id": "BastokWaitHorlais", "kind": "Wait", "nation": 1, "mission": 8, "statusEq": 9, "name": "bastok horlais"},
            {"id": "BastokHelaku545", "kind": "Npc", "nation": 1, "mission": 8, "csid": 545, "needKi": ki_crest, "name": "bastok horlais helaku", **place(helaku)},
            {"id": "BastokNaji714", "kind": "Npc", "nation": 1, "mission": 5, "csid": 714, "needKi": ki_kindred, "name": "bastok 2-3 naji done", **place(naji)},
            {"id": "WindyAccept23", "kind": "GuardTalk", "nation": 2, "mission": 5, "role": "List", "option": 5, "name": "windy 2-3 accept", **none},
            {"id": "WindyKupipi95", "kind": "Npc", "nation": 2, "mission": 5, "csid": 95, "statusEq": 0, "name": "windy 2-3 kupipi", **place(kupipi)},
            {"id": "WindyPatt254", "kind": "Npc", "nation": 2, "mission": 5, "csid": 254, "statusEq": 1, "fork": 3, "hintZone": pal, "items": [(sand, 1)], "name": "windy 2-3 bastok", **place(patt)},
            {"id": "WindyHeruze582", "kind": "Npc", "nation": 2, "mission": 5, "csid": 582, "statusEq": 1, "fork": 3, "hintZone": ghel, "name": "windy 2-3 sandoria", **place(heruze)},
            {"id": "WindyPius355", "kind": "Npc", "nation": 2, "mission": 7, "csid": 355, "statusEq": 3, "name": "windy bastok pius", **place(pius)},
            {"id": "WindyGrohm423", "kind": "Npc", "nation": 2, "mission": 7, "csid": 423, "statusEq": 4, "var": "Option", "varEq": 0, "name": "windy bastok grohm", **place(grohm)},
            {"id": "WindyGrohm425", "kind": "Npc", "nation": 2, "mission": 7, "csid": 425, "statusEq": 4, "var": "Option", "varEq": 1, "name": "windy bastok grohm retry", **place(grohm)},
            *sand_steps("Windy", 2, 7, patt, 255),
            {"id": "WindyKasaroro547", "kind": "Npc", "nation": 2, "mission": 5, "csid": 547, "statusEq": 7, "name": "windy 2-3 to sandoria", **place(kasaroro)},
            {"id": "WindyHalver504", "kind": "Npc", "nation": 2, "mission": 8, "csid": 504, "statusEq": 8, "name": "windy sandoria2 halver", **place(halver)},
            {"id": "WindyWaitHorlais", "kind": "Wait", "nation": 2, "mission": 8, "statusEq": 9, "name": "windy horlais"},
            {"id": "WindyKasaroro551", "kind": "Npc", "nation": 2, "mission": 8, "csid": 551, "statusEq": 10, "name": "windy horlais kasaroro", **place(kasaroro)},
            {"id": "WindyKasaroro546", "kind": "Npc", "nation": 2, "mission": 5, "csid": 546, "statusEq": 2, "name": "windy sandoria kasaroro", **place(kasaroro)},
            {"id": "WindyHalver502", "kind": "Npc", "nation": 2, "mission": 6, "csid": 502, "statusEq": 3, "name": "windy sandoria halver", **place(halver)},
            nm("WindyVatgit", 2, 6, vat_id, vat_at, 4, 0, 0),
            {"id": "WindyKasaroro550", "kind": "Npc", "nation": 2, "mission": 6, "csid": 550, "statusEq": 5, "name": "windy sandoria done", **place(kasaroro)},
            {"id": "WindyPatt256", "kind": "Npc", "nation": 2, "mission": 5, "csid": 256, "statusEq": 6, "name": "windy 2-3 to bastok", **place(patt)},
            {"id": "WindyPius28", "kind": "Npc", "nation": 2, "mission": 9, "csid": 355, "statusEq": 8, "name": "windy bastok2 pius", **place(pius)},
            {"id": "WindyGrohm426", "kind": "Npc", "nation": 2, "mission": 9, "csid": 426, "statusEq": 9, "name": "windy bastok2 grohm", **place(grohm)},
            {"id": "WindyWaitWaugh", "kind": "Wait", "nation": 2, "mission": 9, "statusEq": 10, "name": "windy waughroon"},
            {"id": "WindyPatt257", "kind": "Npc", "nation": 2, "mission": 9, "csid": 257, "statusEq": 11, "name": "windy waughroon patt", **place(patt)},
            {"id": "WindyKupipi101", "kind": "Npc", "nation": 2, "mission": 5, "csid": 101, "statusEq": 11, "needKi": ki_kindred, "name": "windy 2-3 kupipi done", **place(kupipi)},
        ]
    )

    door6h0 = named("Chateau_dOraguille", "_6h0", -38, -3, 73)
    quem = named("Davoi", "Quemaricond", 23, 0.1, -23)
    door6h4 = named("Chateau_dOraguille", "_6h4", 0, -1, 13)
    nelcabrit = named("RuLude_Gardens", "Nelcabrit", -32, 9, -49)
    door541 = named("Lower_Delkfutts_Tower", "_541", 636, 16, 20)
    door6r5 = named("RuLude_Gardens", "_6r5", -31.107, 7.501, -65.061)
    iron = named("Metalworks", "Iron_Eater", 92.936, -19.532, 1.814)
    lucius = named("Metalworks", "Lucius", 59.959, -17.39, -42.321)
    goggehn = named("RuLude_Gardens", "Goggehn", 3, 9, -76)
    door542 = named("Lower_Delkfutts_Tower", "_542", 596, 16, -19)
    door6r2 = named("RuLude_Gardens", "_6r2", 18, 8, -74)
    rhy = named("Heavens_Tower", "Rhy_Epocan", 2, -48, 14)
    handle = named("Castle_Oztroja", "_47b", 22.310, -1.087, -14.320)
    door6q2 = named("Heavens_Tower", "_6q2", 0.1, -49, 37)
    pakh = named("RuLude_Gardens", "Pakh_Jatalfih", 34, 8, -35)
    door540 = named("Lower_Delkfutts_Tower", "_540", 636, 16, 59)
    door6r8 = named("RuLude_Gardens", "_6r8", 31, 9, -22)
    door6r9 = named("RuLude_Gardens", "_6r9", 0, -5, 66)
    aldo = named("Lower_Jeuno", "Aldo", 20, 3, -58)
    orastone = named("Altar_Room", "Magicite", -344, 25, 43)
    optistone = named("Monastic_Cavern", "Magicite", -160, -8, 8)
    aurastone = named("Qulun_Dome", "Magicite", 11, 25, -81)
    karst = named("Metalworks", "Karst", 106, -21, 0)
    door6ld = named("Metalworks", "_6ld", 92, -19, 0.1)
    throne = named("Throne_Room", "_4l1", -111, -6, 0)
    upper = zone_id("Upper_Delkfutts_Tower")
    davoi = zone_id("Davoi")
    beadeaux = zone_id("Beadeaux")
    sattal = named("Lower_Jeuno", "Sattal-Mansal", 40, 3, -53)
    devyu_id = spawn_id(server, "beadeaux", "DeVyu_Headhunter")
    gobhu_id = spawn_id(server, "beadeaux", "GoBhu_Gascon")
    devyu_at = region_camp(server, "beadeaux", "s_269")
    gobhu_at = region_camp(server, "beadeaux", "nw_219")
    pashhow = zone_id("Pashhow_Marshlands")
    feiyin = zone_id("FeiYin")
    throne_zone = zone_id("Throne_Room")
    trap = place(handle)
    trap["x"] = 19.800
    trap["z"] = -14.000

    def key_nm(fid: str, nation: int, mission: int, status: int, label: str) -> dict:
        return {
            "id": fid,
            "kind": "Nm",
            "nation": nation,
            "mission": mission,
            "npc": porph_id,
            "zone": upper,
            "x": porph_at[0],
            "y": porph_at[1],
            "z": porph_at[2],
            "items": [(item_key, 1)],
            "lackKi": ki_delkfutt,
            "statusEq": status,
            "name": label,
        }

    def bead_steps(prefix: str, nation: int, status: int) -> list[dict]:
        # Mysteries of Beadeaux I and II. Gate 8 is quest I available, 9 is I accepted, 10 is II accepted.
        # Both camps come before either trade, so a party that holds neither item stays in Beadeaux.
        # lackKi2 is the Aurastone. A character who already holds it does not walk these steps.
        tag = prefix.lower()
        camp = {"nation": nation, "mission": 13, "statusEq": status}
        return [
            {"id": prefix + "BeadAccept", "kind": "Npc", "csid": 89, "option": 0, "gate": 8, "needKi": ki_bell, "lackKi": ki_rosary, "lackKi2": ki_aura, "name": f"{tag} beadeaux accept", **camp, **place(sattal)},
            {"id": prefix + "BeadCharm", "kind": "Nm", "npc": devyu_id, "zone": beadeaux, "x": devyu_at[0], "y": devyu_at[1], "z": devyu_at[2], "items": [(qcharm, 1)], "gate": 9, "lackKi": ki_rosary, "lackKi2": ki_aura, "name": f"{tag} beadeaux charm", **camp},
            {"id": prefix + "BeadShell", "kind": "Nm", "npc": gobhu_id, "zone": beadeaux, "x": gobhu_at[0], "y": gobhu_at[1], "z": gobhu_at[2], "items": [(qshell, 1)], "gate": 10, "lackKi": ki_necklace, "lackKi2": ki_aura, "name": f"{tag} beadeaux shell", **camp},
            {"id": prefix + "BeadCharmTrade", "kind": "Npc", "csid": 91, "gate": 9, "items": [(qcharm, 1)], "lackKi": ki_rosary, "lackKi2": ki_aura, "name": f"{tag} beadeaux charm trade", **camp, **place(sattal)},
            {"id": prefix + "BeadShellTrade", "kind": "Npc", "csid": 92, "gate": 10, "items": [(qshell, 1)], "lackKi": ki_necklace, "lackKi2": ki_aura, "name": f"{tag} beadeaux shell trade", **camp, **place(sattal)},
        ]

    def stones(prefix: str, nation: int, status: int) -> list[dict]:
        # Optistone and orastone are their own zones. Aurastone is behind the Qulun door (gate 7).
        # The Beadeaux trades sit between them, so they run only once the other two stones are held.
        return [
            {"id": prefix + "Optistone", "kind": "Npc", "nation": nation, "mission": 13, "csid": 0, "lackKi": ki_opti, "statusEq": status, "name": prefix + " optistone", **place(optistone)},
            {"id": prefix + "Orastone", "kind": "Npc", "nation": nation, "mission": 13, "csid": 44, "lackKi": ki_ora, "statusEq": status, "name": prefix + " orastone", **place(orastone)},
            *bead_steps(prefix, nation, status),
            {"id": prefix + "Aurastone", "kind": "Npc", "nation": nation, "mission": 13, "csid": 0, "gate": 7, "lackKi": ki_aura, "statusEq": status, "name": prefix + " aurastone", **place(aurastone)},
        ]

    facts.extend(
        [
            {"id": "SandyAccept31", "kind": "GuardTalk", "nation": 0, "mission": 10, "role": "List", "option": 110, "name": "sandy 3-1 accept", **none},
            {"id": "SandyDoor553", "kind": "Npc", "nation": 0, "mission": 10, "csid": 553, "statusEq": 0, "name": "sandy 3-1 chateau", **place(door6h0)},
            {"id": "SandyDavoi31", "kind": "ZoneIn", "nation": 0, "mission": 10, "csid": 116, "zone": davoi, "x": quem["x"], "y": quem["y"], "z": quem["z"], "statusEq": 2, "name": "sandy 3-1 davoi"},
            {"id": "SandyQuemaricond", "kind": "Npc", "nation": 0, "mission": 10, "csid": 117, "statusEq": 3, "name": "sandy 3-1 quemaricond", **place(quem)},
            {"id": "SandyDoor554", "kind": "Npc", "nation": 0, "mission": 10, "csid": 554, "statusEq": 4, "needKi": ki_davoi, "name": "sandy 3-1 finish", **place(door6h0)},
            {"id": "SandyAccept33", "kind": "GuardTalk", "nation": 0, "mission": 12, "role": "List", "option": 12, "name": "sandy 3-3 accept", **none},
            {"id": "SandyHalver508", "kind": "Npc", "nation": 0, "mission": 12, "csid": 508, "statusEq": 0, "name": "sandy 3-3 halver", **place(halver)},
            {"id": "SandyHall537", "kind": "Npc", "nation": 0, "mission": 12, "csid": 537, "statusEq": 2, "name": "sandy 3-3 hall", **place(door6h4)},
            {"id": "SandyNelcabrit42", "kind": "Npc", "nation": 0, "mission": 12, "csid": 42, "statusEq": 3, "needKi": ki_letter, "name": "sandy 3-3 nelcabrit", **place(nelcabrit)},
            key_nm("SandyKey33", 0, 12, 4, "sandy 3-3 key"),
            {"id": "SandyTrade541", "kind": "Npc", "nation": 0, "mission": 12, "csid": 0, "statusEq": 4, "items": [(item_key, 1)], "name": "sandy 3-3 trade", **place(door541)},
            {"id": "SandyTalk541", "kind": "Npc", "nation": 0, "mission": 12, "csid": 0, "statusEq": 4, "needKi": ki_delkfutt, "name": "sandy 3-3 door", **place(door541)},
            {"id": "SandyEmbassy39", "kind": "Npc", "nation": 0, "mission": 12, "csid": 39, "statusEq": 5, "name": "sandy 3-3 finish", **place(door6r5)},
            {"id": "BastokAccept31", "kind": "GuardTalk", "nation": 1, "mission": 10, "role": "List", "option": 10, "name": "bastok 3-1 accept", **none},
            {"id": "BastokIron715", "kind": "Npc", "nation": 1, "mission": 10, "csid": 715, "option": 0, "statusEq": 0, "name": "bastok 3-1 iron eater", **place(iron)},
            {"id": "BastokBeadeaux", "kind": "ZoneIn", "nation": 1, "mission": 10, "csid": 120, "zone": beadeaux, "x": -297.0, "y": 1.0, "z": 96.0, "statusEq": 1, "name": "bastok 3-1 beadeaux"},
            {"id": "BastokQuadav", "kind": "Slay", "nation": 1, "mission": 10, "zone": beadeaux, "x": quad_at[0], "y": quad_at[1], "z": quad_at[2], "statusGe": 2, "statusLt": 22, "name": "bastok 3-1 quadav"},
            {"id": "BastokPashhow", "kind": "ZoneIn", "nation": 1, "mission": 10, "csid": 11, "zone": pashhow, "x": 578.0, "y": 25.0, "z": -376.0, "statusEq": 22, "name": "bastok 3-1 pashhow"},
            {"id": "BastokAccept33", "kind": "GuardTalk", "nation": 1, "mission": 12, "role": "List", "option": 12, "name": "bastok 3-3 accept", **none},
            {"id": "BastokLucius322", "kind": "Npc", "nation": 1, "mission": 12, "csid": 322, "statusEq": 0, "name": "bastok 3-3 lucius", **place(lucius)},
            {"id": "BastokGoggehn41", "kind": "Npc", "nation": 1, "mission": 12, "csid": 41, "statusEq": 1, "needKi": ki_letter, "name": "bastok 3-3 goggehn", **place(goggehn)},
            key_nm("BastokKey33", 1, 12, 2, "bastok 3-3 key"),
            {"id": "BastokTrade542", "kind": "Npc", "nation": 1, "mission": 12, "csid": 1, "statusEq": 2, "items": [(item_key, 1)], "name": "bastok 3-3 trade", **place(door542)},
            {"id": "BastokTalk542", "kind": "Npc", "nation": 1, "mission": 12, "csid": 1, "statusEq": 2, "needKi": ki_delkfutt, "name": "bastok 3-3 door", **place(door542)},
            {"id": "BastokEmbassy38", "kind": "Npc", "nation": 1, "mission": 12, "csid": 38, "statusEq": 3, "name": "bastok 3-3 finish", **place(door6r2)},
            {"id": "WindyAccept31", "kind": "GuardTalk", "nation": 2, "mission": 10, "role": "List", "option": 10, "name": "windy 3-1 accept", **none},
            {"id": "WindyKupipi103", "kind": "Npc", "nation": 2, "mission": 10, "csid": 103, "statusEq": 0, "name": "windy 3-1 kupipi", **place(kupipi)},
            {"id": "WindyRhy107", "kind": "Npc", "nation": 2, "mission": 10, "csid": 107, "statusEq": 1, "name": "windy 3-1 rhy", **place(rhy)},
            {"id": "WindyHakkuru147", "kind": "Npc", "nation": 2, "mission": 10, "csid": 147, "statusEq": 2, "name": "windy 3-1 hakkuru", **place(hakkuru)},
            {"id": "WindyTrap", "kind": "Npc", "nation": 2, "mission": 10, "csid": 43, "gate": 6, "statusEq": 3, "name": "windy 3-1 trap", **trap},
            {"id": "WindyRhy114", "kind": "Npc", "nation": 2, "mission": 10, "csid": 114, "statusEq": 4, "name": "windy 3-1 finish", **place(rhy)},
            {"id": "WindyAccept33", "kind": "GuardTalk", "nation": 2, "mission": 12, "role": "List", "option": 12, "name": "windy 3-3 accept", **none},
            {"id": "WindyChambers153", "kind": "Npc", "nation": 2, "mission": 12, "csid": 153, "statusEq": 0, "needKi": ki_summons, "name": "windy 3-3 chambers", **place(door6q2)},
            {"id": "WindyPakh43", "kind": "Npc", "nation": 2, "mission": 12, "csid": 43, "statusEq": 1, "needKi": ki_letter, "name": "windy 3-3 pakh", **place(pakh)},
            key_nm("WindyKey33", 2, 12, 2, "windy 3-3 key"),
            {"id": "WindyTrade540", "kind": "Npc", "nation": 2, "mission": 12, "csid": 2, "statusEq": 2, "items": [(item_key, 1)], "name": "windy 3-3 trade", **place(door540)},
            {"id": "WindyTalk540", "kind": "Npc", "nation": 2, "mission": 12, "csid": 2, "statusEq": 2, "needKi": ki_delkfutt, "name": "windy 3-3 door", **place(door540)},
            {"id": "WindyPakh141", "kind": "Npc", "nation": 2, "mission": 12, "csid": 141, "statusEq": 3, "name": "windy 3-3 pakh done", **place(pakh)},
            {"id": "WindyEmbassy40", "kind": "Npc", "nation": 2, "mission": 12, "csid": 40, "statusEq": 4, "name": "windy 3-3 finish", **place(door6r8)},
            {"id": "SandyDoor130", "kind": "Npc", "nation": 0, "mission": 13, "csid": 130, "option": 0, "name": "sandy magicite door", **place(door6r5), **none},
            {"id": "SandyChamber128", "kind": "Npc", "nation": 0, "mission": 13, "csid": 128, "statusEq": 1, "name": "sandy magicite chamber", **place(door6r9)},
            {"id": "SandyAldo152", "kind": "Npc", "nation": 0, "mission": 13, "csid": 152, "statusEq": 2, "needKi": key("letter_to_aldo"), "name": "sandy magicite aldo", **place(aldo)},
        ]
    )
    facts.extend(stones("Sandy", 0, 3))
    facts.extend(
        [
            {"id": "SandyChamber60", "kind": "Npc", "nation": 0, "mission": 13, "csid": 60, "statusEq": 3, "name": "sandy magicite stones", **place(door6r9)},
            {"id": "SandyNelcabrit36", "kind": "Npc", "nation": 0, "mission": 13, "csid": 36, "statusEq": 4, "name": "sandy magicite finish", **place(nelcabrit)},
            {"id": "BastokDoor129", "kind": "Npc", "nation": 1, "mission": 13, "csid": 129, "option": 0, "name": "bastok magicite door", **place(door6r2), **none},
            {"id": "BastokChamber128", "kind": "Npc", "nation": 1, "mission": 13, "csid": 128, "statusEq": 0, "name": "bastok magicite chamber", **place(door6r9)},
            {"id": "BastokAldo152", "kind": "Npc", "nation": 1, "mission": 13, "csid": 152, "statusEq": 1, "needKi": key("letter_to_aldo"), "name": "bastok magicite aldo", **place(aldo)},
        ]
    )
    facts.extend(stones("Bastok", 1, 2))
    facts.extend(
        [
            {"id": "BastokChamber60", "kind": "Npc", "nation": 1, "mission": 13, "csid": 60, "statusEq": 2, "name": "bastok magicite stones", **place(door6r9)},
            {"id": "BastokGoggehn35", "kind": "Npc", "nation": 1, "mission": 13, "csid": 35, "statusEq": 3, "name": "bastok magicite finish", **place(goggehn)},
            {"id": "WindyDoor131", "kind": "Npc", "nation": 2, "mission": 13, "csid": 131, "option": 0, "name": "windy magicite door", **place(door6r8), **none},
            {"id": "WindyChamber128", "kind": "Npc", "nation": 2, "mission": 13, "csid": 128, "statusEq": 1, "name": "windy magicite chamber", **place(door6r9)},
            {"id": "WindyAldo152", "kind": "Npc", "nation": 2, "mission": 13, "csid": 152, "statusEq": 2, "needKi": key("letter_to_aldo"), "name": "windy magicite aldo", **place(aldo)},
        ]
    )
    facts.extend(stones("Windy", 2, 3))
    facts.extend(
        [
            {"id": "WindyChamber60", "kind": "Npc", "nation": 2, "mission": 13, "csid": 60, "statusEq": 3, "name": "windy magicite stones", **place(door6r9)},
            {"id": "WindyPakh37", "kind": "Npc", "nation": 2, "mission": 13, "csid": 37, "statusEq": 4, "name": "windy magicite finish", **place(pakh)},
            {"id": "SandyAccept51", "kind": "GuardTalk", "nation": 0, "mission": 14, "role": "List", "option": 14, "name": "sandy 5-1 accept", **none},
            {"id": "SandyHalver533", "kind": "Npc", "nation": 0, "mission": 14, "csid": 533, "statusEq": 9, "name": "sandy 5-1 seal", **place(halver)},
            {"id": "SandyFeiyin", "kind": "ZoneIn", "nation": 0, "mission": 14, "csid": 1, "zone": feiyin, "x": 244.965, "y": -26.953, "z": 59.998, "statusEq": 10, "name": "sandy 5-1 feiyin"},
            {"id": "SandyWaitQubia", "kind": "Wait", "nation": 0, "mission": 14, "statusEq": 11, "name": "sandy qubia"},
            {"id": "SandyHalver534", "kind": "Npc", "nation": 0, "mission": 14, "csid": 534, "statusEq": 12, "needKi": ki_burnt, "name": "sandy 5-1 finish", **place(halver)},
            {"id": "BastokNaji720", "kind": "Npc", "nation": 1, "mission": 14, "csid": 720, "option": 0, "name": "bastok 5-1 naji", **place(naji), **none},
            {"id": "BastokFeiyin", "kind": "ZoneIn", "nation": 1, "mission": 14, "csid": 1, "zone": feiyin, "x": 244.965, "y": -26.953, "z": 59.998, "statusEq": 10, "name": "bastok 5-1 feiyin"},
            {"id": "BastokWaitQubia", "kind": "Wait", "nation": 1, "mission": 14, "statusEq": 11, "name": "bastok qubia"},
            {"id": "BastokNaji722", "kind": "Npc", "nation": 1, "mission": 14, "csid": 722, "statusEq": 12, "needKi": ki_burnt, "name": "bastok 5-1 finish", **place(naji)},
            {"id": "WindySeal166", "kind": "Npc", "nation": 2, "mission": 14, "csid": 166, "option": 0, "needKi": ki_msg_w, "name": "windy 5-1 door", **place(door6q2), **none},
            {"id": "WindySeal190", "kind": "Npc", "nation": 2, "mission": 14, "csid": 190, "option": 0, "lackKi": ki_msg_w, "name": "windy 5-1 retry", **place(door6q2), **none},
            {"id": "WindyFeiyin", "kind": "ZoneIn", "nation": 2, "mission": 14, "csid": 1, "zone": feiyin, "x": 244.965, "y": -26.953, "z": 59.998, "statusEq": 10, "name": "windy 5-1 feiyin"},
            {"id": "WindyWaitQubia", "kind": "Wait", "nation": 2, "mission": 14, "statusEq": 11, "name": "windy qubia"},
            {"id": "WindySeal192", "kind": "Npc", "nation": 2, "mission": 14, "csid": 192, "statusEq": 12, "needKi": ki_burnt, "name": "windy 5-1 finish", **place(door6q2)},
            {"id": "SandyAccept52", "kind": "GuardTalk", "nation": 0, "mission": 15, "role": "List", "option": 15, "name": "sandy 5-2 accept", **none},
            {"id": "SandyHalver546", "kind": "Npc", "nation": 0, "mission": 15, "csid": 546, "statusEq": 0, "name": "sandy 5-2 halver", **place(halver)},
            {"id": "SandyPrince547", "kind": "Npc", "nation": 0, "mission": 15, "csid": 547, "statusEq": 1, "name": "sandy 5-2 prince", **place(door6h0)},
            {"id": "SandyThrone6", "kind": "Npc", "nation": 0, "mission": 15, "csid": 6, "statusEq": 2, "name": "sandy 5-2 door", **place(throne)},
            {"id": "SandyWaitLord", "kind": "Wait", "nation": 0, "mission": 15, "statusEq": 3, "var": "PostBattle", "varLt": 1, "name": "sandy shadow lord"},
            {"id": "SandyThrone7", "kind": "ZoneIn", "nation": 0, "mission": 15, "csid": 7, "zone": throne_zone, "x": 90.425, "y": -5.749, "z": 0.089, "statusEq": 3, "var": "PostBattle", "varEq": 1, "name": "sandy 5-2 fragment"},
            {"id": "SandyHalver548", "kind": "Npc", "nation": 0, "mission": 15, "csid": 548, "statusEq": 4, "needKi": ki_fragment, "name": "sandy 5-2 finish", **place(halver)},
            {"id": "BastokAccept52", "kind": "GuardTalk", "nation": 1, "mission": 15, "role": "List", "option": 15, "name": "bastok 5-2 accept", **none},
            {"id": "BastokKarst602", "kind": "Npc", "nation": 1, "mission": 15, "csid": 602, "statusEq": 0, "name": "bastok 5-2 karst", **place(karst)},
            {"id": "BastokThrone6", "kind": "Npc", "nation": 1, "mission": 15, "csid": 6, "statusEq": 2, "name": "bastok 5-2 door", **place(throne)},
            {"id": "BastokWaitLord", "kind": "Wait", "nation": 1, "mission": 15, "statusEq": 3, "var": "PostBattle", "varLt": 1, "name": "bastok shadow lord"},
            {"id": "BastokThrone7", "kind": "ZoneIn", "nation": 1, "mission": 15, "csid": 7, "zone": throne_zone, "x": 90.425, "y": -5.749, "z": 0.089, "statusEq": 3, "var": "PostBattle", "varEq": 1, "name": "bastok 5-2 fragment"},
            {"id": "BastokDoor603", "kind": "Npc", "nation": 1, "mission": 15, "csid": 603, "needKi": ki_fragment, "name": "bastok 5-2 finish", **place(door6ld)},
            {"id": "WindyAccept52", "kind": "GuardTalk", "nation": 2, "mission": 15, "role": "List", "option": 15, "name": "windy 5-2 accept", **none},
            {"id": "WindySummons214", "kind": "Npc", "nation": 2, "mission": 15, "csid": 214, "needKi": ki_summons, "name": "windy 5-2 summons", **place(door6q2)},
            {"id": "WindyThrone6", "kind": "Npc", "nation": 2, "mission": 15, "csid": 6, "statusEq": 2, "name": "windy 5-2 door", **place(throne)},
            {"id": "WindyWaitLord", "kind": "Wait", "nation": 2, "mission": 15, "statusEq": 3, "var": "PostBattle", "varLt": 1, "name": "windy shadow lord"},
            {"id": "WindyThrone7", "kind": "ZoneIn", "nation": 2, "mission": 15, "csid": 7, "zone": throne_zone, "x": 90.425, "y": -5.749, "z": 0.089, "statusEq": 3, "var": "PostBattle", "varEq": 1, "name": "windy 5-2 fragment"},
            {"id": "WindyReturn215", "kind": "ZoneIn", "nation": 2, "mission": 15, "csid": 215, "zone": zone_id("Heavens_Tower"), "x": door6q2["x"], "y": door6q2["y"], "z": door6q2["z"], "statusEq": 4, "needKi": ki_fragment, "var": "ReturnCS", "varEq": 0, "name": "windy 5-2 return"},
            {"id": "WindySeal216", "kind": "Npc", "nation": 2, "mission": 15, "csid": 216, "needKi": ki_fragment, "name": "windy 5-2 finish", **place(door6q2)},
        ]
    )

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
        fact.setdefault("quiet", 0)
        fact.setdefault("gate", 0)
        fact.setdefault("fork", 0)
        fact.setdefault("hintZone", 0)
        fact.setdefault("statusGe", 0)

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
    w("inline constexpr Gizmo kFossilRocks[] = {")
    for row in fossils:
        w(f"    {{{row['id']}u, {row['zone']}, {f3(row['x'])}, {f3(row['y'])}, {f3(row['z'])}, 0, 0}},")
    w("};")
    w("")
    w(f"constexpr uint32_t kNmZhuu = {zhuu_id}u;")
    w(f"constexpr uint32_t kNmEyy = {eyy_id}u;")
    w(f"constexpr uint32_t kNmVatgit = {vat_id}u;")
    w("")
    w("} // namespace bots::ms")
    w("")

    out = HERE / "bot_mission_data.h"
    out.write_text("\n".join(lines) + "\n", encoding="utf8")
    print(f"wrote {out} ({len(facts)} facts, {len(guards)} guards)")


if __name__ == "__main__":
    main()
