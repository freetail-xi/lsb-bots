"""Build bot_camps_data.h: party camps by level, checked against the server's own mob data.

    python -I tools/build_camps.py <freetail-server> [--report] [--write]

Input: data/camps_curated.tsv (zone name, lo, hi, source, optional comma list of mob template names).
A camp is kept only when its zone has at least two normal (not NM, not scripted) mob templates whose
spawn levels overlap lo-1..hi+3. Those templates become the camp's targets; positions are left to the
module (the live spawn points of those mobs), so the table never carries coordinates.

bot_camps_data.h is hand-maintained (Job PB bands and the solo plateau rows). This script does not
overwrite it unless --write is passed. A write recomputes lo/hi and the target lists.
"""
import re
import sys
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent


def parse_zone_ids(server: Path) -> dict[str, int]:
    ids = {}
    for m in re.finditer(r"VALUES \((\d+),'[^']*',\d+,'([^']+)'\)", (server / "sql/zone_settings.sql").read_text("utf8")):
        ids[m.group(2)] = int(m.group(1))
    return ids


def parse_mobs(path: Path) -> dict[str, dict]:
    """template name -> {species, special, levels:[(lo,hi)], loot:[items]}"""
    mobs: dict[str, dict] = {}
    section = cur = None
    in_drops = False
    spawn_tpl = None
    for raw in path.read_text("utf8", errors="replace").splitlines():
        if not raw.strip() or raw.lstrip().startswith("#"):
            continue
        ind = len(raw) - len(raw.lstrip())
        line = raw.strip()
        if ind == 0:
            section = line.rstrip(":")
            cur = spawn_tpl = None
            continue
        if section == "templates":
            if ind == 2 and line.endswith(":"):
                cur = mobs.setdefault(line[:-1], {"species": "", "special": False, "levels": [], "loot": []})
                in_drops = False
            elif cur is not None:
                if line.startswith("species:"):
                    cur["species"] = line.split(":", 1)[1].strip()
                elif line.startswith("type:") and re.search(r"notorious|event|nm\b|fished|pet|ally", line):
                    cur["special"] = True
                elif line.startswith("type:") and "scripted" in line:
                    cur["special"] = True
                elif line.startswith("drops:"):
                    in_drops = True
                elif in_drops and line.startswith("item:"):
                    cur["loot"].append(line.split(":", 1)[1].strip())
                elif in_drops and ind <= 6 and not line.startswith("-") and not line.startswith("chance"):
                    in_drops = False
        elif section == "spawns":
            if ind == 2:
                spawn_tpl = None
            elif line.startswith("template:"):
                spawn_tpl = line.split(":", 1)[1].strip()
            elif line.startswith("level:") and spawn_tpl:
                nums = [int(n) for n in re.findall(r"\d+", line)]
                if nums:
                    mobs.setdefault(spawn_tpl, {"species": "", "special": False, "levels": [], "loot": []})["levels"].append(
                        (min(nums), max(nums)))
    return mobs


def main() -> int:
    server = Path(sys.argv[1])
    report = "--report" in sys.argv
    zone_ids = parse_zone_ids(server)
    camps = []
    dropped = []
    for raw in (HERE / "data/camps_curated.tsv").read_text("utf-8-sig").splitlines():
        if not raw.strip() or raw.startswith("#"):
            continue
        cols = raw.split("\t")
        zone, lo, hi, source = cols[0], int(cols[1]), int(cols[2]), cols[3]
        want = [w.strip() for w in cols[4].split(",")] if len(cols) > 4 and cols[4].strip() else []
        # "solo" rows are still emitted. Parties skip those zones in partyCampZone.
        zid = zone_ids.get(zone)
        mobs_file = server / "data/zones" / zone / "mobs.yaml"
        if zid is None or not mobs_file.exists():
            dropped.append(f"{zone} {lo}-{hi}: no such zone on this server")
            continue
        mobs = parse_mobs(mobs_file)
        pool = []
        for name, m in sorted(mobs.items()):
            name = name.split("#")[0].strip()
            if m["special"] or not m["levels"] or name.endswith("_fished") or "Elemental" in name:
                continue
            if m["species"] in ("elemental",) or (want and not any(name.startswith(w) for w in want)):
                continue
            mlo = min(a for a, _ in m["levels"])
            mhi = max(b for _, b in m["levels"])
            if mhi - mlo > 12:  # spans like 10-36 or 43-86: not a real camp target
                continue
            pool.append((name, mlo, mhi))

        # A party of level L gets good exp from mobs a few levels above it: span overlapping L+1..L+5.
        # The curated lo/hi is the party band. Do not widen past it: that is what sent 6-15 to the plateaus.
        def fits(level: int):
            return [t for t in pool if t[1] <= level + 5 and t[2] >= level + 1]

        good = [L for L in range(lo, hi + 1) if len(fits(L)) >= 2]
        if not good:
            dropped.append(f"{zone} {lo}-{hi}: no level has two fitting mob types")
            continue
        # longest run inside the curated band
        runs, run = [], [good[0]]
        for L in good[1:]:
            if L == run[-1] + 1:
                run.append(L)
            else:
                runs.append(run)
                run = [L]
        runs.append(run)
        best = max(runs, key=len)
        clo, chi = best[0], best[-1]
        targets = sorted({t for L in range(clo, chi + 1) for t in fits(L)})
        camps.append((zid, zone, clo, chi, source, targets))

    out = ["// Generated by tools/build_camps.py from data/camps_curated.tsv and freetail-server data/zones.",
           "// Targets are mob template names (spaces as '_'). lo/hi stay inside the curated party band.",
           "// Solo rows are included. partyCampZone skips La Theine, Konschtat, and Tahrongi.",
           "#pragma once", "", "#include <array>", "#include <cstdint>", "#include <string_view>", "",
           "namespace bots::camps", "{", "",
           "struct Camp", "{", "    uint16_t zone;", "    uint8_t  lo;", "    uint8_t  hi;",
           "    std::string_view targets; // comma separated template names", "};", "",
           f"inline constexpr std::array<Camp, {len(camps)}> kCamps{{ {{"]
    for zid, zone, lo, hi, source, targets in camps:
        names = ",".join(t[0] for t in targets)
        out.append(f'    Camp{{ {zid}, {lo}, {hi}, "{names}" }}, // {zone} ({source})')
    out += ["} };", "", "} // namespace bots::camps", ""]
    print(f"{len(camps)} camps kept, {len(dropped)} dropped")
    if report:
        for zid, zone, lo, hi, source, targets in camps:
            print(f"  {lo:2}-{hi:2} {zone} [{source}]: " + ", ".join(f"{n}({a}-{b})" for n, a, b in targets))
        for d in dropped:
            print("  DROPPED", d)
    if "--write" not in sys.argv:
        print("bot_camps_data.h is hand-maintained; not writing. Pass --write to overwrite it.")
        return 0
    (HERE / "bot_camps_data.h").write_text("\n".join(out), "utf8")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())


