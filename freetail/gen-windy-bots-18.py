#!/usr/bin/env python3
"""Writes new-windy-bots-18.sql and check-windy-names.sql.

18 level-75 Tarutaru (key_bot = 3), nation Windurst. Names are the
reduplicated Tarutaru style (Kotoroto, Pipiripa): letters only, 3-15
characters, first letter capital. Checked against new-bots-500.sql,
new-key-bots-25.sql, new-jp-bots-18.sql, and taken-names.txt in this
script's folder, when those files are present. The seed is fixed, so a
re-run writes the same rows. The INSERT skips names already in bot_pool.
"""
import os
import random
import re

HERE = os.path.dirname(os.path.abspath(__file__))
SEED = 18
rng = random.Random(SEED)

taken = set()
taken_path = os.path.join(HERE, "taken-names.txt")
if os.path.isfile(taken_path):
    taken.update(line.strip().lower() for line in open(taken_path) if line.strip())

for sql_name in ("new-bots-500.sql", "new-key-bots-25.sql", "new-jp-bots-18.sql"):
    path = os.path.join(HERE, sql_name)
    if not os.path.isfile(path):
        continue
    pool_sql = open(path).read()
    taken.update(m.group(1).lower() for m in re.finditer(r"\('([A-Za-z]+)'", pool_sql))

# 3 parties: a tank, a healer, and support in each, and the rest damage.
# 3 tanks (PLD/NIN/WAR), 3 WHM, 3 support (RDM/BRD/COR), 9 damage.
JOBS = (
    [7, 13, 1]
    + [3] * 3
    + [5, 10, 17]
    + [2, 4, 6, 8, 9, 11, 12, 14, 15]
)
ABBR = {
    1: "WAR", 2: "MNK", 3: "WHM", 4: "BLM", 5: "RDM", 6: "THF", 7: "PLD", 8: "DRK",
    9: "BST", 10: "BRD", 11: "RNG", 12: "SAM", 13: "NIN", 14: "DRG", 15: "SMN", 16: "BLU",
    17: "COR", 18: "PUP", 19: "DNC", 20: "SCH", 21: "GEO", 22: "RUN",
}

# Two-letter syllables. Names repeat one, the way Tarutaru names do.
SYLL = [
    "ko", "to", "ro", "pi", "ri", "pa", "mi", "mo", "ku", "pu", "lu", "ru",
    "na", "no", "ta", "te", "ki", "ka", "me", "ma", "nu", "ne", "sa", "so",
    "ya", "yo", "bu", "bi", "ba", "do", "di", "da", "gu", "gi", "ga", "zu",
    "fu", "mu", "re", "ra", "po", "pe", "su", "se", "tu", "ti", "wo", "wa",
]


def make_name():
    a, b, c = rng.choice(SYLL), rng.choice(SYLL), rng.choice(SYLL)
    style = rng.randrange(3)
    if style == 0:
        parts = (a, b, c, b)       # Kotoroto
    elif style == 1:
        parts = (a, a, b, c)       # Pipiripa
    else:
        parts = (a, b, a, b)       # Kopikopi
    name = "".join(parts)
    return name[0].upper() + name[1:]


# Windurst Woods. Every one of them is Windurst, Tarutaru, male and female mixed.
ZONE = 241
NATION = 2

races = [5, 6] * 9
faces = [(i % 16) for i in range(18)]
sizes = [(i % 3) for i in range(18)]
jobs = list(JOBS)
rng.shuffle(races)
rng.shuffle(faces)
rng.shuffle(sizes)
rng.shuffle(jobs)

rows = []
for race, face, size, job in zip(races, faces, sizes, jobs):
    for _ in range(1000):
        name = make_name()
        if 3 <= len(name) <= 15 and name.isalpha() and name.lower() not in taken:
            break
    else:
        raise SystemExit("ran out of names")
    taken.add(name.lower())
    rows.append((name, race, face, size, NATION, job, 75, ZONE))

sql_rows = [
    "('%s', 1, 0, 0, %d, %d, %d, %d, %d, %d, %d, 3)" % row
    for row in rows
]
names = [row[0] for row in rows]
quoted = ", ".join("'%s'" % name for name in names)

out = os.path.join(HERE, "new-windy-bots-18.sql")
with open(out, "w") as f:
    f.write("-- 18 Famiglia bots (key_bot = 3), level 75 Tarutaru of Windurst.\n")
    f.write("-- key_bot is a cohort: 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia.\n")
    f.write("-- Jobs: 3 tanks (PLD/NIN/WAR), 3 WHM, 3 support (RDM/BRD/COR), 9 damage.\n")
    f.write("-- Names are reduplicated Tarutaru style, not in the pool, Keystone, or Yamato lists.\n")
    f.write("-- Personality is filled in on first use; characters are made at the next map server start.\n")
    f.write("--\n")
    f.write("-- freetail: safe to re-run. dbtool applies this file on every database update, so:\n")
    f.write("--  * the table is created here if the map server hasn't created it yet;\n")
    f.write("--  * key_bot is added if an older bot_pool is missing it;\n")
    f.write("--  * bots that already exist are skipped and left untouched, because the server fills in\n")
    f.write("--    charid/accid/personality after the first insert and those must not be reset.\n")
    f.write("CREATE TABLE IF NOT EXISTS bot_pool (\n")
    f.write("    name        varchar(15)          NOT NULL,\n")
    f.write("    enabled     tinyint(1) unsigned  NOT NULL DEFAULT 1,\n")
    f.write("    charid      int(10) unsigned     NOT NULL DEFAULT 0,\n")
    f.write("    accid       int(10) unsigned     NOT NULL DEFAULT 0,\n")
    f.write("    race        tinyint(2) unsigned  NOT NULL DEFAULT 1,\n")
    f.write("    face        tinyint(2) unsigned  NOT NULL DEFAULT 0,\n")
    f.write("    size        tinyint(1) unsigned  NOT NULL DEFAULT 0,\n")
    f.write("    nation      tinyint(1) unsigned  NOT NULL DEFAULT 0,\n")
    f.write("    job         tinyint(2) unsigned  NOT NULL DEFAULT 1,\n")
    f.write("    level       tinyint(2) unsigned  NOT NULL DEFAULT 1,\n")
    f.write("    subjob      tinyint(2) unsigned  NULL,\n")
    f.write("    key_bot     tinyint(1) unsigned  NOT NULL DEFAULT 0,\n")
    f.write("    zone        smallint(3) unsigned NOT NULL DEFAULT 230,\n")
    f.write("    pos_x       float                NOT NULL DEFAULT 0,\n")
    f.write("    pos_y       float                NOT NULL DEFAULT 0,\n")
    f.write("    pos_z       float                NOT NULL DEFAULT 0,\n")
    f.write("    pos_rot     tinyint(3) unsigned  NOT NULL DEFAULT 0,\n")
    f.write("    personality text                 NULL,\n")
    f.write("    chattiness  tinyint(3) unsigned  NULL,\n")
    f.write("    PRIMARY KEY (name)\n")
    f.write(") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci;\n")
    f.write("\n")
    f.write("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS subjob tinyint(2) unsigned NULL AFTER level;\n")
    f.write("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS key_bot tinyint(1) unsigned NOT NULL DEFAULT 0 AFTER subjob;\n")
    f.write("\n")
    f.write("INSERT INTO bot_pool (name, enabled, charid, accid, race, face, size, nation, job, level, zone, key_bot) VALUES\n")
    f.write(",\n".join(sql_rows) + "\n")
    f.write("ON DUPLICATE KEY UPDATE name = name; -- already in the pool: leave it alone\n")

check = os.path.join(HERE, "check-windy-names.sql")
with open(check, "w") as f:
    f.write("-- Read-only. Run on the test database before applying new-windy-bots-18.sql.\n")
    f.write("-- Any row is one of the 18 Famiglia names already used in chars or bot_pool.\n")
    f.write("-- An empty result is safe to apply.\n")
    f.write("SELECT 'chars' AS source, charname AS name FROM chars WHERE charname IN (%s)\n" % quoted)
    f.write("UNION ALL\n")
    f.write("SELECT 'bot_pool', name FROM bot_pool WHERE name IN (%s)\n" % quoted)
    f.write("ORDER BY name;\n")

print(len(rows), "rows")
for name, race, face, size, nation, job, level, zone in rows:
    print("%s %s %d race %d" % (name, ABBR[job], level, race))
