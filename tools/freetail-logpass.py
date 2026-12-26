#!/usr/bin/env python3
"""Scrubbed digest of lsb-bots lines from a LandSandBoat map log.

Cat runs this on the Freetail host and publishes the text. It never opens a
connection. Read one sample before publishing. The map log is the classic
spdlog line

    [MM/DD/YY HH:MM:SS:mmm][map][info] bots: ... (function:line)

or one JSON object per line (logging.JSON_ENABLED) with "ts", "lvl", and "msg".
Only the message is kept. The JSON source path is not copied out.

Printed free text (error samples, unblock reasons, stop reasons, the module
line, stuck names) is default-deny. A capitalised or non-ASCII word becomes
"[hidden]", unless it is in --bot-names (then bot- plus eight HMAC hex digits)
or in ALLOWLIST. Mob and zone names in the family table and in "gives up X
(no path)" stay, and they come from the parsed slot. An item name from
"granted <item> x<n> (unblock: ...)" or "needs it for <item>, no source" stays
the same way: those slots are item names (itemName / itemLabel), not a
character. Newer sections print counts and those same parsed slots (a zone, a
mob, an item, a fixed reason). A player name in an ask, a help line, or a
trade is a count only. The HMAC key is --salt-file, created mode 0600 if
missing, and never printed.

Deaths are the diary line "died in <zone>" (a zone, no killer). "dies to" is a
second list, by killer. A family row's deaths come from a line that names both
a mob and a zone. A death line with no mob is "deaths by zone", not a family
row. Full wipes are "wiped at camp in zone" and "wiped in zone over" (the
module logs those as alternate marks of one wipe). "diary: wiped at ...,
heading back" and "does not head back ... unsafe after a wipe" are follow-ups
and are not added again. A zone id is printed as its name. An id that is not
in the table is "zone <id>". "lines in window" is every log line in the
window. "bot lines" is the bots: subset.

--self-check runs scrub_secrets over the digest again and exits non-zero when
a name-shaped word is left that is not allowlisted, a bot tag, or a zone, mob,
or item word taken from a parsed slot in this window. It does not call
redact_text. Section headings are this tool's labels and are not checked.
"""

from __future__ import annotations

import argparse
import hashlib
import hmac
import json
import os
import re
import secrets
import stat
import sys
from collections import defaultdict
from dataclasses import dataclass, field
from datetime import datetime, timedelta
from pathlib import Path

# Safety cap on the digest. Each list is capped on its own (LIST_ROWS) so a
# long early section cannot cut a later one. 600 is the backstop.
MAX_LINES = 600
LIST_ROWS = 8
HOUR_DETAIL = 3
MAX_MSG = 4000
HARD_CAP = 1_000_000
# LandSandBoat's logger name is "warn" (classic %n and JSON "lvl"), not spdlog's
# "warning". norm_level accepts "warning" so a %l pattern still counts.
LEVEL_ORDER = ("critical", "error", "warn")
HIDDEN = "[hidden]"
# Set by read_report. Tests compare a seek against a full read.
last_bytes_read = 0

# One list: FFXI zone and job words the digest still has to show, English
# sentence-starters, and LSB/SQL/Lua words. Compared casefolded. A player
# whose name is exactly one of these words is not hidden.
ALLOWLIST = frozenset(
    """
    accountname aht airship al altaieu altar altepa alzadaal amphitheater and
    apollyon aqueducts arena arrapago ashu attohwa aydeewa baileys balgas bard
    basic bastok batallia battlegrounds bay beadeaux bearclaw bearer beaucedine
    begin behemoths bhaflau bibiki blm blu boneyard bostaunieux bound boyahda
    brd bst buburimu caedarva canal cannot canyon cape carpenters castle
    cauldron cavern caverns caves ceizak celennia celestial chamber champaign
    channel char charname chasm chateau chocobo circuit cirdas citadel cloister
    coast colosseum connect cor corridor corsair could court cove crawlers
    critical dais dancer dangruf davoi de debug delete delkfutts dem den desert
    desuetia dho diorama dnc dome dominion doraguille doria downs dragons
    dragoon drg drifts drk dunes dynamis east eastern echoes eldieme else
    elseif empyreal end error escha everbloom exception execution failed false
    feiyin fencer feretory fields flames for forest foret fort fountain from
    frost fulcrum full function gales gaol garden gardens garlaige gates geo
    geomancer getcharbyname getplayerbyname ghelsba ghoyus giddeus glacier gods
    grand grauberg grotto grounds gully gusgen gustaberg gustav gwora hall
    halvung hazhalm heavens henge hennetiel highlands holla hollow home horlais
    horutoto http https hunting huxzoi ifrits ilrusi info inlet inner insert
    into invalid island isle jade jeuno json jugner jungle kamihr karugo kazham
    keep king knife knight konschtat korroloka kuftal la labyrinth laloff
    landing leafallia lebros legion leujaoam library linn local lower lua
    lufaise mage mamook mamool manaclipper map maquette marjami markets
    marshlands maw maze mea meadows memorial meriphataud metalworks mhaura
    middle mine mines mire misareaux missing mnk module mog moh monarch
    monastic monk moon mordion morimar mount mountains movalpolos narugo
    nashmau navukgo necropolis nest newton nexus nil nin ninja norg north
    northern not null nyzul oldton onzozo open or oracles ordelles oubliette
    outer outpost over oztroja palace paladin palborough paradox pashhow pass
    peak peninsula periqia phanauet phomiuna pinnacle pirates plateau
    playername pld port promyvion provenance psoxja pup puppetmaster
    purgonorgo qubia qufim quicksand qulun rabao rakaznar rala rancor range
    ranger ranguemont ranperres ravine rdm read reef reisenjima remnants
    residential return reverie riverne rng rolanberry romaeve ronfaure room
    route ruaun ruavitau ruhmet ruhotz ruins rulude run sacrarium sacrificial
    safehold sam samurai san sanctorium sanctuary sanctum sarutabaruta
    sauromugue sch scholar sea sealions selbina select sepulcher serpent shaft
    shakhrami sheet ship shrine shrouded sih silver silvermines site smn
    sorrows south southern spire sql stellar storms subterrane summoner table
    tahrongi talacca talif tavnazia tavnazian temenos temple teriggan testing
    that the theine then there thf thickets thief this throne tides timeout
    tomb toraimarai tower training transference tree tremors true tunnel turris
    uggalepih uleguerand unable undersea unexpected unknown update upper urhgan
    vahzl valkurm valley varchar vaule velugannon version vunkerl wadi wajaom
    walk walls war warn warning warrior waters waterways waughroon weald west
    western where while whitegate whm windurst with without woh woodlands woods
    xarcabard yahse yhoator yorcia yughott yuhtunga zahbi zeruhn zhayolm zitah
    zvahl
    """.split()
)

# Id -> the name CZone::getName() prints after bot_combat.cpp pretty()
# (underscores to spaces, the first letter of each word capitalised, a word
# of only i/v uppercased, DOria/DOraguille rewritten d'Oria/d'Oraguille).
# Source is zone_settings.name, the table bot_pilot.cpp zoneNames() and
# CZone::LoadZoneSettings read. Regenerated at commit time. To rebuild:
#   python3 tools/freetail-logpass.py --print-zone-table path/to/zone_settings.sql
ZONE_NAMES = {
    0: 'Unknown',
    1: 'Phanauet Channel',
    2: 'Carpenters Landing',
    3: 'Manaclipper',
    4: 'Bibiki Bay',
    5: 'Uleguerand Range',
    6: 'Bearclaw Pinnacle',
    7: 'Attohwa Chasm',
    8: 'Boneyard Gully',
    9: 'PsoXja',
    10: 'The Shrouded Maw',
    11: 'Oldton Movalpolos',
    12: 'Newton Movalpolos',
    13: 'Mine Shaft 2716',
    14: 'Hall Of Transference',
    15: 'Abyssea-Konschtat',
    16: 'Promyvion-Holla',
    17: 'Spire Of Holla',
    18: 'Promyvion-Dem',
    19: 'Spire Of Dem',
    20: 'Promyvion-Mea',
    21: 'Spire Of Mea',
    22: 'Promyvion-Vahzl',
    23: 'Spire Of Vahzl',
    24: 'Lufaise Meadows',
    25: 'Misareaux Coast',
    26: 'Tavnazian Safehold',
    27: 'Phomiuna Aqueducts',
    28: 'Sacrarium',
    29: 'Riverne-Site B01',
    30: 'Riverne-Site A01',
    31: 'Monarch Linn',
    32: 'Sealions Den',
    33: 'AlTaieu',
    34: 'Grand Palace Of HuXzoi',
    35: 'The Garden Of RuHmet',
    36: 'Empyreal Paradox',
    37: 'Temenos',
    38: 'Apollyon',
    39: 'Dynamis-Valkurm',
    40: 'Dynamis-Buburimu',
    41: 'Dynamis-Qufim',
    42: 'Dynamis-Tavnazia',
    43: 'Diorama Abdhaljs-Ghelsba',
    44: 'Abdhaljs Isle-Purgonorgo',
    45: 'Abyssea-Tahrongi',
    46: 'Open Sea Route To Al Zahbi',
    47: 'Open Sea Route To Mhaura',
    48: 'Al Zahbi',
    49: 'None',
    50: 'Aht Urhgan Whitegate',
    51: 'Wajaom Woodlands',
    52: 'Bhaflau Thickets',
    53: 'Nashmau',
    54: 'Arrapago Reef',
    55: 'Ilrusi Atoll',
    56: 'Periqia',
    57: 'Talacca Cove',
    58: 'Silver Sea Route To Nashmau',
    59: 'Silver Sea Route To Al Zahbi',
    60: 'The Ashu Talif',
    61: 'Mount Zhayolm',
    62: 'Halvung',
    63: 'Lebros Cavern',
    64: 'Navukgo Execution Chamber',
    65: 'Mamook',
    66: 'Mamool Ja Training Grounds',
    67: 'Jade Sepulcher',
    68: 'Aydeewa Subterrane',
    69: 'Leujaoam Sanctum',
    70: 'Chocobo Circuit',
    71: 'The Colosseum',
    72: 'Alzadaal Undersea Ruins',
    73: 'Zhayolm Remnants',
    74: 'Arrapago Remnants',
    75: 'Bhaflau Remnants',
    76: 'Silver Sea Remnants',
    77: 'Nyzul Isle',
    78: 'Hazhalm Testing Grounds',
    79: 'Caedarva Mire',
    80: "Southern San d'Oria [S]",
    81: 'East Ronfaure [S]',
    82: 'Jugner Forest [S]',
    83: 'Vunkerl Inlet [S]',
    84: 'Batallia Downs [S]',
    85: 'La Vaule [S]',
    86: 'Everbloom Hollow',
    87: 'Bastok Markets [S]',
    88: 'North Gustaberg [S]',
    89: 'Grauberg [S]',
    90: 'Pashhow Marshlands [S]',
    91: 'Rolanberry Fields [S]',
    92: 'Beadeaux [S]',
    93: 'Ruhotz Silvermines',
    94: 'Windurst Waters [S]',
    95: 'West Sarutabaruta [S]',
    96: 'Fort Karugo-Narugo [S]',
    97: 'Meriphataud Mountains [S]',
    98: 'Sauromugue Champaign [S]',
    99: 'Castle Oztroja [S]',
    100: 'West Ronfaure',
    101: 'East Ronfaure',
    102: 'La Theine Plateau',
    103: 'Valkurm Dunes',
    104: 'Jugner Forest',
    105: 'Batallia Downs',
    106: 'North Gustaberg',
    107: 'South Gustaberg',
    108: 'Konschtat Highlands',
    109: 'Pashhow Marshlands',
    110: 'Rolanberry Fields',
    111: 'Beaucedine Glacier',
    112: 'Xarcabard',
    113: 'Cape Teriggan',
    114: 'Eastern Altepa Desert',
    115: 'West Sarutabaruta',
    116: 'East Sarutabaruta',
    117: 'Tahrongi Canyon',
    118: 'Buburimu Peninsula',
    119: 'Meriphataud Mountains',
    120: 'Sauromugue Champaign',
    121: 'The Sanctuary Of ZiTah',
    122: 'RoMaeve',
    123: 'Yuhtunga Jungle',
    124: 'Yhoator Jungle',
    125: 'Western Altepa Desert',
    126: 'Qufim Island',
    127: 'Behemoths Dominion',
    128: 'Valley Of Sorrows',
    129: 'Ghoyus Reverie',
    130: 'RuAun Gardens',
    131: 'Mordion Gaol',
    132: 'Abyssea-La Theine',
    133: 'Outer RaKaznar [U2]',
    134: 'Dynamis-Beaucedine',
    135: 'Dynamis-Xarcabard',
    136: 'Beaucedine Glacier [S]',
    137: 'Xarcabard [S]',
    138: 'Castle Zvahl Baileys [S]',
    139: 'Horlais Peak',
    140: 'Ghelsba Outpost',
    141: 'Fort Ghelsba',
    142: 'Yughott Grotto',
    143: 'Palborough Mines',
    144: 'Waughroon Shrine',
    145: 'Giddeus',
    146: 'Balgas Dais',
    147: 'Beadeaux',
    148: 'Qulun Dome',
    149: 'Davoi',
    150: 'Monastic Cavern',
    151: 'Castle Oztroja',
    152: 'Altar Room',
    153: 'The Boyahda Tree',
    154: 'Dragons Aery',
    155: 'Castle Zvahl Keep [S]',
    156: 'Throne Room [S]',
    157: 'Middle Delkfutts Tower',
    158: 'Upper Delkfutts Tower',
    159: 'Temple Of Uggalepih',
    160: 'Den Of Rancor',
    161: 'Castle Zvahl Baileys',
    162: 'Castle Zvahl Keep',
    163: 'Sacrificial Chamber',
    164: 'Garlaige Citadel [S]',
    165: 'Throne Room',
    166: 'Ranguemont Pass',
    167: 'Bostaunieux Oubliette',
    168: 'Chamber Of Oracles',
    169: 'Toraimarai Canal',
    170: 'Full Moon Fountain',
    171: 'Crawlers Nest [S]',
    172: 'Zeruhn Mines',
    173: 'Korroloka Tunnel',
    174: 'Kuftal Tunnel',
    175: 'The Eldieme Necropolis [S]',
    176: 'Sea Serpent Grotto',
    177: 'VeLugannon Palace',
    178: 'The Shrine Of RuAvitau',
    179: 'Stellar Fulcrum',
    180: 'LaLoff Amphitheater',
    181: 'The Celestial Nexus',
    182: 'Walk Of Echoes',
    183: 'Maquette Abdhaljs-Legion A',
    184: 'Lower Delkfutts Tower',
    185: "Dynamis-San d'Oria",
    186: 'Dynamis-Bastok',
    187: 'Dynamis-Windurst',
    188: 'Dynamis-Jeuno',
    189: 'Outer RaKaznar [U3]',
    190: 'King Ranperres Tomb',
    191: 'Dangruf Wadi',
    192: 'Inner Horutoto Ruins',
    193: 'Ordelles Caves',
    194: 'Outer Horutoto Ruins',
    195: 'The Eldieme Necropolis',
    196: 'Gusgen Mines',
    197: 'Crawlers Nest',
    198: 'Maze Of Shakhrami',
    199: 'Residential Area 199',
    200: 'Garlaige Citadel',
    201: 'Cloister Of Gales',
    202: 'Cloister Of Storms',
    203: 'Cloister Of Frost',
    204: 'FeiYin',
    205: 'Ifrits Cauldron',
    206: 'QuBia Arena',
    207: 'Cloister Of Flames',
    208: 'Quicksand Caves',
    209: 'Cloister Of Tremors',
    210: 'GM Home',
    211: 'Cloister Of Tides',
    212: 'Gustav Tunnel',
    213: 'Labyrinth Of Onzozo',
    214: 'Residential Area 214',
    215: 'Abyssea-Attohwa',
    216: 'Abyssea-Misareaux',
    217: 'Abyssea-Vunkerl',
    218: 'Abyssea-Altepa',
    219: 'Residential Area 219',
    220: 'Ship Bound For Selbina',
    221: 'Ship Bound For Mhaura',
    222: 'Provenance',
    223: "San d'Oria-Jeuno Airship",
    224: 'Bastok-Jeuno Airship',
    225: 'Windurst-Jeuno Airship',
    226: 'Kazham-Jeuno Airship',
    227: 'Ship Bound For Selbina Pirates',
    228: 'Ship Bound For Mhaura Pirates',
    229: 'Throne Room [V]',
    230: "Southern San d'Oria",
    231: "Northern San d'Oria",
    232: "Port San d'Oria",
    233: "Chateau d'Oraguille",
    234: 'Bastok Mines',
    235: 'Bastok Markets',
    236: 'Port Bastok',
    237: 'Metalworks',
    238: 'Windurst Waters',
    239: 'Windurst Walls',
    240: 'Port Windurst',
    241: 'Windurst Woods',
    242: 'Heavens Tower',
    243: 'RuLude Gardens',
    244: 'Upper Jeuno',
    245: 'Lower Jeuno',
    246: 'Port Jeuno',
    247: 'Rabao',
    248: 'Selbina',
    249: 'Mhaura',
    250: 'Kazham',
    251: 'Hall Of The Gods',
    252: 'Norg',
    253: 'Abyssea-Uleguerand',
    254: 'Abyssea-Grauberg',
    255: 'Abyssea-Empyreal Paradox',
    256: 'Western Adoulin',
    257: 'Eastern Adoulin',
    258: 'Rala Waterways',
    259: 'Rala Waterways U',
    260: 'Yahse Hunting Grounds',
    261: 'Ceizak Battlegrounds',
    262: 'Foret De Hennetiel',
    263: 'Yorcia Weald',
    264: 'Yorcia Weald U',
    265: 'Morimar Basalt Fields',
    266: 'Marjami Ravine',
    267: 'Kamihr Drifts',
    268: 'Sih Gates',
    269: 'Moh Gates',
    270: 'Cirdas Caverns',
    271: 'Cirdas Caverns U',
    272: 'Dho Gates',
    273: 'Woh Gates',
    274: 'Outer RaKaznar',
    275: 'Outer RaKaznar [U1]',
    276: 'RaKaznar Inner Court',
    277: 'RaKaznar Turris',
    278: 'Gwora-Corridor',
    279: 'Walk Of Echoes [P2]',
    280: 'Mog Garden',
    281: 'Leafallia',
    282: 'Mount Kamihr',
    283: 'Silver Knife',
    284: 'Celennia Memorial Library',
    285: 'Feretory',
    286: '286',
    287: 'Maquette Abdhaljs-Legion B',
    288: 'Escha ZiTah',
    289: 'Escha RuAun',
    290: 'Desuetia Empyreal Paradox',
    291: 'Reisenjima',
    292: 'Reisenjima Henge',
    293: 'Reisenjima Sanctorium',
    294: "Dynamis-San d'Oria [D]",
    295: 'Dynamis-Bastok [D]',
    296: 'Dynamis-Windurst [D]',
    297: 'Dynamis-Jeuno [D]',
    298: 'Walk Of Echoes [P1]',
    299: 'Gwora-Throne Room',
}


# A word of Unicode letters, with internal apostrophes or hyphens, and an
# optional trailing possessive. Any length. Compiled once.
# The lookbehind does not treat a quote as part of the previous word, so
# 'Realplayer' and addLinkpearl('Waypoint' are still tokens. O'Connor stays
# one token because the match starts at its first letter and consumes the rest.
WORD_RE = re.compile(
    r"(?u)(?<![\w])([^\W\d_]+(?:['’-][^\W\d_]+)*)(?!'?\w)"
)
QUOTED_NAME_RE = re.compile(
    r"(?u)(?P<q>['\"])(?P<body>[^\W\d_]+(?:['’-][^\W\d_]+)*)(?P=q)"
)
LEAD_RE = re.compile(r"(?u)^([^\W\d_]+(?:['’-][^\W\d_]+)*)")
TICK_RE = re.compile(
    r"^tick (\d+(?:\.\d+)?) ms average, (\d+(?:\.\d+)?) ms worst over (\d+) ticks, (\d+) bots online\b"
)
PULL_RE = re.compile(
    r"(?u)^[^\W\d_]+(?:['’-][^\W\d_]+)* pulled (.+?)(?:\s+lv \d+|\s*\(|$)"
)
DEATH_RE = re.compile(
    r"(?u)^[^\W\d_]+(?:['’-][^\W\d_]+)* dies to (.+?) lv \d+ "
)
# bot_ai.cpp noteEvent "died in <pretty zone>". The zone, no killer. This is the death total.
DIARY_DIED_RE = re.compile(r"diary: died in (.+)$")
# bot_gear.cpp noteEvent "reached level <n>".
DIARY_LEVEL_RE = re.compile(r"diary: reached level (\d+)\b")
# bot_ai.cpp startReturn. One line per bot that walks back, not one wipe.
DIARY_WIPE_RE = re.compile(r"diary: wiped at (.+), heading back$")
# bot_ai.cpp startReturn when the camp is still marked unsafe. A follow-up, not a new wipe.
NO_RETURN_RE = re.compile(r"does not head back to (.+?): unsafe after a wipe\b")
PARTIED_RE = re.compile(r"lost (\d+) to (.+?) \(family (\d+)\) in zone (\d+)")
WIPE_CAMP_RE = re.compile(r"wiped at camp in zone (\d+)")
WIPE_SPREAD_RE = re.compile(r"wiped in zone (\d+) over ")
WIPE_GUARD_RE = re.compile(r"wiped \d+ times in zone (\d+)")
# Substrings that mean a line might be one of the named families. A miss skips the regex pile.
# Ordered so the shapes a busy log actually prints are tested first.
_FAMILY_MARKS = (
    "takes up farm",
    "walk fallback",
    "farprobe ",
    "disbands:",
    "no puller look",
    "drops its camp",
    "camp point",
    "from the party",
    "arrived at ",
    "waiting for members",
    "is pulling for",
    "subjob",
    "lvl18",
    "levels first",
    "help with item",
    "for help with item",
    "helps ",
    "gives up:",
    "got ",
    "road cooldown",
    "takes another road",
    "now camps",
    "stops helping",
    "no one can help",
    "hunt help held",
    ", no row",
    ", row",
    "shard ",
    "survival guide",
    "home point",
    "teleporter",
    "chocobo",
    "boards the",
    "waits for the",
    "walks to the",
    "missed the",
    "is aboard",
    "rides:",
    "chat reply rejected",
    "jp reply fallback",
    "refused",
)
_CHAT_HINTS = ("says", "asks ", "answers", "no reply", "party brain", "request failed")
_LEVEL_TAGS = (b"][warn]", b"][error]", b"][critical]", b"][warning]")
STOPS_RE = re.compile(r"^stops (\w+): (.+)$")
STOPPED_RE = re.compile(r"^(.+?) stopped: (.+)$")
ROUTE_KIND_RE = re.compile(r"route failed \(([^)]+)\)")
GIVES_RE = re.compile(r"^gives up (.+?) \(no path\)")
UNBLOCK_RE = re.compile(r"\(unblock: ([^)]*)\)")
# itemName / itemLabel, never a character name. See grantSupplyGap and considerFoodGrant.
GRANTED_ITEM_RE = re.compile(r"\bgranted (.+?) x\d+ \(unblock:")
NEEDS_ITEM_RE = re.compile(r"needs it for (.+), no source")
# Lower case so the default-deny scrub does not treat the placeholder as a name.
_ITEM_MARKS = ("@@keptitemone@@", "@@keptitemtwo@@", "@@keptitemthree@@", "@@keptitemfour@@")
JSON_TS_RE = re.compile(r'"ts"\s*:\s*"([^"]+)"')
# A destination, not where the bot is standing. Numeric ids still go through zone_id_of.
DEST_ZONE_RE = re.compile(r"\b(?:heads? (?:to|out)|heading to|walks to|warps by)\b")
LANDS_RE = re.compile(r"\blands in ([A-Z][^(\n]+)$")
TAKES_AT_RE = re.compile(r"\btakes up \w+ \([^)]*\) at ([A-Z].+)$")
IN_ZONE_NAME_RE = re.compile(r"\bin zone ([A-Z][^:(\n]+)")
WARPED_TO_RE = re.compile(r"\bwarped to ([A-Z][^(\n]+?) \(unblock:")
TAKES_RE = re.compile(r"\btakes up (\w+)")
GATHERED_RE = re.compile(r"(?u)^[^\W\d_]+(?:['’-][^\W\d_]+)* gathered at\b")
ZONE_ID_RE = re.compile(r"\bzone (\d+)\b")
HERE_RE = re.compile(r"\(here (\d+)\)")
# These name a destination, a refused camp, or a zone the bot has left.
NOT_A_STAND_RE = re.compile(
    r"\b(?:to|into) zone \d+\b"
    r"|skips camp in zone"
    r"|handoff expired\s*\("
    r"|toward zone\b"
    r"|holding \(left\b"
)
ONLINE_RE = re.compile(r"(\d+) bots online")
ONLINE_PAREN_RE = re.compile(r"\((\d+) online\)")
SOURCE_RE = re.compile(r" \([A-Za-z_~][\w:()<>]*:\d+\)$")
ANSI_RE = re.compile(r"\x1b\[[0-9;]*m")
CLASSIC_RE = re.compile(
    r"^\[(\d{2}/\d{2}/\d{2}) (\d{2}:\d{2}:\d{2})(?::\d{1,6})?\]\[([^\]]+)\]\[([^\]]+)\] (.*)$"
)
VERSION_RE = re.compile(r"(?i)^bots:.*\bversion\b")
WALK_RE = re.compile(
    r"(?u)^walk fallback (?P<kind>warp|instant) (?P<frm>.+?) -> (?P<to>.+?) "
    r"\((?P<reason>.*), \d+s\)(?P<place>.*)$"
)
DISBAND_RE = re.compile(r"disbands: no camp after (\d+) minutes forming$")
DROP_LOOK_RE = re.compile(r"drops its camp in zone (.+?): no pull look for \d+ min")
IDLE_LOOK_RE = re.compile(r"no puller look \(([^)]+)\)")
CAMP_POINT_RE = re.compile(
    r"^can't reach the camp point [-+]?[\d.]+,[-+]?[\d.]+ in (.+?): (.+)$"
)
CAMP_BAN_RE = re.compile(
    r"^camp point [-+]?[\d.]+,[-+]?[\d.]+ in (.+) banned 24 h: 3 leaders can't reach it$"
)
DROP_MEMBER_RE = re.compile(r"drops .+ from the party: can't reach (.+?) \(")
ARRIVED_RE = re.compile(
    r"^party .+ arrived at (\d+) \((\d+)/(\d+) members, partyid \d+\)$"
)
ARRIVED_WAIT_RE = re.compile(r"arrived, waiting for members \((\d+) here\)")
PULLER_RE = re.compile(r"^is pulling for ")
FARM_UP_RE = re.compile(r"^takes up farm \(([^)]*)\) at (.+)$")
LEVELS_FIRST_RE = re.compile(r"^levels first: item (\d+) needs lv (\d+)$")
ASKS_HELP_RE = re.compile(r"^asks \S+ for help with item (\d+)$")
HELP_ITEM_RE = re.compile(r"^help with item (\d+): (.+)$")
HELPS_FARM_RE = re.compile(r"^helps (\d+) bots farm (.+)$")
GIVES_UP_RE = re.compile(r"^gives up: (.+)$")
GOT_WITH_RE = re.compile(r"^got (.+) with \S+$")
ROAD_DEATH_RE = re.compile(r"^road cooldown in (.+) \(60 min\)$")
ROAD_COOL_RE = re.compile(r"^takes another road: (.+) cooling$")
HELP_START_RE = re.compile(
    r"(?u)^(?:sage )?([^\W\d_]+(?:['’-][^\W\d_]+)*) helps \S+ with (.+)$"
)
NOW_CAMPS_RE = re.compile(
    r"(?u)^[^\W\d_]+(?:['’-][^\W\d_]+)* now camps (.+) for \S+$"
)
STOP_HELP_RE = re.compile(
    r"(?u)(?:^|helper )[^\W\d_]+(?:['’-][^\W\d_]+)* stops helping .+ \(([^)]+)\)\s*$"
)
NONE_FREE_RE = re.compile(r"tells \S+ no one can help$")
HELD_RE = re.compile(r"^hunt help held: (.+)$")
VERDICT_RE = re.compile(r"^shard verdict \S+ (.+)$")
STEP_DONE_RE = re.compile(r"^shard step done \S+ (.+) via (\S+)$")
WALKTHROUGH_RE = re.compile(r"^shard walkthrough (missing|loaded) \(([^)]*)\)$")
GUIDE_WARP_RE = re.compile(r"^warps by survival guide to (.+?) for \d+ gil$")
GUIDE_REG_RE = re.compile(r"^registers survival guide in (.+)$")
GUIDE_MISS_RE = re.compile(r"^(?:gives up|skips) survival guide in (.+?)(?: \(|$)")
GUIDE_WALK_RE = re.compile(r"^walks to a survival guide toward (.+)$")
HOME_WARP_RE = re.compile(r"^warps by home point \d+ to (.+?) for \d+ gil")
OUTPOST_RE = re.compile(r"^takes the (.+) teleporter$")
CHOCO_RE = re.compile(r"^rents a chocobo at (.+)$")
BOARD_RE = re.compile(r"^boards the (.+) toward (.+)$")
WAIT_RIDE_RE = re.compile(r"^(?:waits for|walks to) the (.+) toward (.+)$")
MISS_RIDE_RE = re.compile(r"^missed the (.+) \(")
ABOARD_RE = re.compile(r"^is aboard in (.+) with no ride hop \(deck crossing, counted as boarded\)$")
RIDES_RE = re.compile(r"^rides: (\d+) planned, (\d+) boarded\b")
CHAT_REJ_RE = re.compile(
    r"^chat reply rejected \([^,]+, (.+?)\)(?:, \d+ more since last)?$"
)
JP_FALLBACK_RE = re.compile(
    r"^jp reply fallback \([^)]*\): (.+?)(?: \(\d+ more since last\))?$"
)
PILOT_CHAT_RE = re.compile(
    r"^pilot \S+: (say|tell|party_chat|linkshell_chat) refused \((.*)\)\s*$"
)
LOOK_REASONS = frozenset(
    {"no puller", "dead", "zoning", "other zone", "no waiting look", "missing"}
)
_MORE_SINCE = re.compile(r", \d+ more since last$")

URL_RE = re.compile(r"\b[A-Za-z][A-Za-z0-9+.-]*://\S+")
# user:password@host, including localhost. A schemed URL is removed first.
USERINFO_RE = re.compile(
    r"(?<![A-Za-z0-9_])[A-Za-z0-9._%+-]{1,64}:[^\s@]{1,80}@[A-Za-z0-9._:-]{1,253}"
)
IPV4_PORT_RE = re.compile(
    r"(?<![\d.])(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d):\d{1,5}(?![\d.])"
)
IPV4_RE = re.compile(
    r"(?<![\d.])(?:(?:25[0-5]|2[0-4]\d|1?\d?\d)\.){3}(?:25[0-5]|2[0-4]\d|1?\d?\d)(?![\d.])"
)
# Compressed IPv6 needs the "::" to sit on a hex boundary. The lookbehind
# keeps C++ "::" inside an identifier (std::abort, xi::db::query) unmatched.
IPV6_RE = re.compile(
    r"(?<![A-Za-z0-9_:])(?:"
    r"(?:[0-9a-fA-F]{1,4}:){7}[0-9a-fA-F]{1,4}|"
    r"(?:[0-9a-fA-F]{1,4}:){1,7}:|"
    r"(?:[0-9a-fA-F]{1,4}:){1,6}:[0-9a-fA-F]{1,4}|"
    r"(?:[0-9a-fA-F]{1,4}:){1,5}(?::[0-9a-fA-F]{1,4}){1,2}|"
    r"(?:[0-9a-fA-F]{1,4}:){1,4}(?::[0-9a-fA-F]{1,4}){1,3}|"
    r"(?:[0-9a-fA-F]{1,4}:){1,3}(?::[0-9a-fA-F]{1,4}){1,4}|"
    r"(?:[0-9a-fA-F]{1,4}:){1,2}(?::[0-9a-fA-F]{1,4}){1,5}|"
    r"[0-9a-fA-F]{1,4}:(?:(?::[0-9a-fA-F]{1,4}){1,6})|"
    r":(?:(?::[0-9a-fA-F]{1,4}){1,7})|"
    r"::"
    r")(?:%[A-Za-z0-9._-]+)?(?![A-Za-z0-9_:])",
    re.IGNORECASE,
)
IPV6_BRACKET_RE = re.compile(
    r"\[[0-9a-fA-F:.%]+:[0-9a-fA-F:.%]+\](?::\d{1,5})?"
)
HOSTPORT_RE = re.compile(
    r"(?<![A-Za-z0-9_@./-])(?:localhost|(?:[A-Za-z0-9-]+\.)+[A-Za-z]{2,}|[A-Za-z][A-Za-z0-9-]*)"
    r":\d{2,5}(?![A-Za-z0-9_])"
)
UNC_RE = re.compile(r"\\\\[^\s\\]+\\(?:[^\s'\"<>|;()]| (?=[^\s'\"<>|;()]{0,80}\\)){1,200}")
WINPATH_RE = re.compile(
    r"(?<![A-Za-z0-9_])[A-Za-z]:[\\/](?:[^\s'\"<>|;()]| (?=[^\s'\"<>|;()]{0,80}[\\/])){1,200}"
)
UNIXPATH_RE = re.compile(
    r"(?<![A-Za-z0-9_])/(?:[^\s'\"<>|;()]| (?=[^\s'\"<>|;()]{0,80}/)){1,400}"
)
DOTPATH_RE = re.compile(r"(?<![A-Za-z0-9_])(?:\./|\.\./|~/)\S+")
RELPATH_RE = re.compile(
    r"(?<![A-Za-z0-9_])(?:scripts|modules|log|settings|data|src|home)[/\\]\S+"
)
QUOTED_PATH_RE = re.compile(
    r"""(?P<q>['"])(?:[A-Za-z]:[\\/]|\\\\|\.{1,2}[/\\]|~/|/)(?:(?!(?P=q)).){1,400}(?P=q)"""
)
EMAIL_RE = re.compile(
    r"\b(?:mailto:)?[A-Za-z0-9._%+-]+@[A-Za-z0-9.-]+\.[A-Za-z]{2,}\b",
    re.IGNORECASE,
)
ACCOUNT_PAREN_RE = re.compile(r"(?i)\(account\b[^)]*\)")
ACCOUNT_WORD_RE = re.compile(
    r"(?i)\b(?:account(?:[_ -]?(?:name|id))?|accid|acct)\s*(?:[:=]\s*|\s+)(?!#)['\"]?[A-Za-z0-9_.@+-]+['\"]?"
)
# A following secret-word is its own keyword, not this keyword's value.
# "# word" is a value an earlier pass already cut in half (a path became "#").
_SECRET_WORD = r"api[_ -]?key|token|password|passwd|secret|bearer|authorization"
SECRET_RE = re.compile(
    rf"(?i)(?<![A-Za-z0-9])([A-Za-z0-9_-]*(?:{_SECRET_WORD}))"
    rf"\s*[:=]?\s*(?:(?:Basic|Bearer|is)\s+)?"
    rf"(?:#(?:\s+\S+)?|(?!(?:{_SECRET_WORD})\b)\S+)"
)
TOKEN_SHAPE_RE = re.compile(
    r"(?<![A-Za-z0-9_-])(?:sk-[A-Za-z0-9_-]{12,}|gh[pousr]_[A-Za-z0-9]{20,})(?![A-Za-z0-9_-])"
)
GETNAME_RE = re.compile(
    r"(?i)\b(Get(?:Player|Char)ByName)\(\s*(['\"])[^'\"]*\2\s*\)"
)
ADDLINK_RE = re.compile(r"(?i)\b(addLinkpearl)\(\s*(['\"])[^'\"]*\2")
SQL_NAME_RE = re.compile(
    r"(?i)\b((?:char_?name|player_?name|account_?name))\s*=\s*(['\"])[^'\"]*\2"
)

# Chat bodies, including a model reply after "request failed:". DOTALL so a
# decoded JSON newline cannot skip the rest of the line.
_CHAT_SUBS: tuple[tuple[re.Pattern[str], str], ...] = (
    (re.compile(r"(?is)(\bsays\b(?:\s*\((?:[^()]|\([^()]*\))*\))?\s*:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\(citizen\)\s*says\s*:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\basks\s+[^:]+:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\banswers\b[^:]*:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\bno reply from the chat model\b[^:]*:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\b(?:the )?party brain got no usable answer\b[^:]*:).*"), r"\1 [chat]"),
    (re.compile(r"(?is)(\brequest failed:).*"), r"\1 [chat]"),
    # Player text quoted by the party brain, through the end of the line.
    # A missing closer (a classic line split on a newline inside the quote)
    # still has to count as chat, or "version" in the quote becomes the module line.
    (re.compile(r'(?is)(\bparty brain\b.*?\bon ").*'), r"\1[chat]"),
    (re.compile(r"(?is)(\bparty brain named something unknown:).*"), r"\1 [chat]"),
)


@dataclass
class Tally:
    total: int = 0
    hours: dict[str, int] = field(default_factory=dict)

    def add(self, hour: str, n: int = 1) -> None:
        self.total += n
        self.hours[hour] = self.hours.get(hour, 0) + n


@dataclass
class Family:
    """Named counts. notes are printed and are not part of total (a subset, or a census)."""

    rows: dict[str, Tally] = field(default_factory=dict)
    notes: dict[str, Tally] = field(default_factory=dict)

    def add(self, label: str, hour: str, n: int = 1) -> None:
        row = self.rows.get(label)
        if row is None:
            row = Tally()
            self.rows[label] = row
        row.add(hour, n)

    def note(self, label: str, hour: str, n: int = 1) -> None:
        row = self.notes.get(label)
        if row is None:
            row = Tally()
            self.notes[label] = row
        row.add(hour, n)

    def empty(self) -> bool:
        return not self.rows and not self.notes

    def total(self) -> int:
        return sum(row.total for row in self.rows.values())


@dataclass
class Spot:
    pulls: int = 0
    deaths: int = 0
    wipes: int = 0
    partied: int = 0
    family: str = ""
    mob: str = ""
    zone: str = ""


@dataclass
class Report:
    start: datetime
    end: datetime
    since_label: str
    until_label: str = ""
    line_count: int = 0
    window_lines: int = 0
    truncated: int = 0
    unparseable: int = 0
    online_peak: int | None = None
    module: str = ""
    shapes: dict[str, list] = field(default_factory=dict)
    tick_avg: list[float] = field(default_factory=list)
    tick_worst: list[float] = field(default_factory=list)
    pulls: int = 0
    # Diary "died in <zone>". Not the "dies to" killer line.
    deaths: int = 0
    killers: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    death_zones: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    wipes: int = 0
    wipe_zones: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    wipe_follow: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    wipe_guards: int = 0
    partied: int = 0
    level_ups: Tally = field(default_factory=Tally)
    level_bands: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    spots: dict[tuple[str, str], Spot] = field(default_factory=dict)
    starts: int = 0
    resumes: int = 0
    stops: int = 0
    stop_reasons: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    backoffs: int = 0
    gate: int = 0
    gate_open: int = 0
    groups: int = 0
    completions: int = 0
    path_kinds: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    gathered: int = 0
    synths: int = 0
    caught: int = 0
    takes: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    stop_lines: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    stuck: dict[str, list] = field(default_factory=dict)
    grant_kinds: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    grant_samples: list[str] = field(default_factory=list)
    known: set[str] = field(default_factory=set)
    # Every warn/error/critical line in the window, bots and the rest of the map.
    level_counts: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    other_modules: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    unparse_shapes: dict[str, int] = field(default_factory=lambda: defaultdict(int))
    walks: Family = field(default_factory=Family)
    party_form: Family = field(default_factory=Family)
    subjob: Family = field(default_factory=Family)
    road: Family = field(default_factory=Family)
    hunthelp: Family = field(default_factory=Family)
    shard: Family = field(default_factory=Family)
    travel: Family = field(default_factory=Family)
    chatguard: Family = field(default_factory=Family)
    farprobe: Family = field(default_factory=Family)


def name_token(name: str, salt: bytes) -> str:
    """HMAC-SHA256 of the casefolded name, first eight hex digits. Salt never printed."""
    digest = hmac.new(salt, name.casefold().encode("utf-8"), hashlib.sha256).hexdigest()[:8]
    return f"bot-{digest}"


def is_name_like(token: str) -> bool:
    for ch in token:
        if ch.isalpha() and (ch.isupper() or not ch.isascii()):
            return True
    return False


def split_possessive(token: str) -> tuple[str, str]:
    if len(token) > 2 and token[-2:] in ("'s", "’s"):
        return token[:-2], "'s"
    if len(token) > 1 and token[-1] in ("'", "’"):
        return token[:-1], "'"
    return token, ""


def scrub_secrets(text: str) -> str:
    text = QUOTED_PATH_RE.sub("#", text)
    text = URL_RE.sub("#", text)
    text = USERINFO_RE.sub("#", text)
    text = UNC_RE.sub("#", text)
    text = WINPATH_RE.sub("#", text)
    text = DOTPATH_RE.sub("#", text)
    text = UNIXPATH_RE.sub("#", text)
    text = RELPATH_RE.sub("#", text)
    text = EMAIL_RE.sub("#", text)
    text = IPV6_BRACKET_RE.sub("#", text)
    text = IPV4_PORT_RE.sub("#", text)
    text = IPV4_RE.sub("#", text)
    text = IPV6_RE.sub("#", text)
    text = HOSTPORT_RE.sub("#", text)
    text = ACCOUNT_PAREN_RE.sub("(account #)", text)
    text = ACCOUNT_WORD_RE.sub("account #", text)
    # Token shapes before the secret-word pass, so "sk-...secret..." is one token.
    text = TOKEN_SHAPE_RE.sub("#", text)
    text = SECRET_RE.sub(r"\1 #", text)
    text = GETNAME_RE.sub(lambda match: f"{match.group(1)}('#')", text)
    text = ADDLINK_RE.sub(lambda match: f"{match.group(1)}('#')", text)
    text = SQL_NAME_RE.sub(r"\1='#'", text)
    return text


def redact_text(text: str, bot_names: set[str] | None, salt: bytes, *, collapse: bool = False) -> str:
    """Default-deny name-like words. collapse=True maps every such word to [hidden] (error shapes)."""
    text = scrub_secrets(text)

    def repl(match: re.Match[str]) -> str:
        token = match.group(1)
        core, poss = split_possessive(token)
        if not core or not is_name_like(core):
            return token
        if core.casefold() in ALLOWLIST:
            return token
        if collapse or bot_names is None or core.casefold() not in bot_names:
            return HIDDEN + poss
        return name_token(core, salt) + poss

    text = WORD_RE.sub(repl, text)

    def quoted(match: re.Match[str]) -> str:
        # A home or linkshell name can be all lowercase. Quotes still hide it.
        body = match.group("body")
        quote = match.group("q")
        if body.casefold() in ALLOWLIST:
            return match.group(0)
        if collapse or bot_names is None or body.casefold() not in bot_names:
            return f"{quote}{HIDDEN}{quote}"
        return f"{quote}{name_token(body, salt)}{quote}"

    return QUOTED_NAME_RE.sub(quoted, text)


def redact_chat(message: str) -> tuple[str, bool]:
    chat = False
    for pattern, repl in _CHAT_SUBS:
        message, count = pattern.subn(repl, message)
        if count:
            chat = True
    return message, chat


def strip_source(message: str) -> str:
    if len(message) < 6 or not message.endswith(")"):
        return message
    paren = message.rfind(" (")
    if paren < 0:
        return message
    tail = message[paren + 2 : -1]
    colon = tail.rfind(":")
    if colon < 1 or not tail[colon + 1 :].isdigit():
        return SOURCE_RE.sub("", message)
    head = tail[:colon]
    if not head or not (head[0].isalpha() or head[0] in "_~"):
        return SOURCE_RE.sub("", message)
    for ch in head:
        if not (ch.isalnum() or ch in "_:~()<>"):
            return SOURCE_RE.sub("", message)
    return message[:paren]


# One entry per distinct second. A busy second is thousands of lines.
_STAMP_CACHE: dict[tuple[str, str], datetime | None] = {}


def classic_stamp(date_s: str, time_s: str) -> datetime | None:
    key = (date_s, time_s)
    if key in _STAMP_CACHE:
        return _STAMP_CACHE[key]
    try:
        month, day, year = (int(part) for part in date_s.split("/"))
        year += 2000 if year < 70 else 1900
        hour, minute, second = (int(part) for part in time_s.split(":"))
        stamp = datetime(year, month, day, hour, minute, second)
    except ValueError:
        stamp = None
    _STAMP_CACHE[key] = stamp
    return stamp


def pretty_zone(name: str) -> str:
    """bot_combat.cpp pretty(): the form diary lines and campZoneText print."""
    chars = list(name)
    start = True
    index = 0
    size = len(chars)
    while index < size:
        if chars[index] == "_":
            chars[index] = " "
            start = True
            index += 1
            continue
        if start:
            end = name.find("_", index)
            word = name[index:] if end < 0 else name[index:end]
            roman = bool(word) and all(ch in "iv" for ch in word)
            limit = index + len(word)
            cursor = index
            while cursor < limit and cursor < len(chars):
                if roman or cursor == index:
                    chars[cursor] = chars[cursor].upper()
                cursor += 1
            start = False
        index += 1
    out = "".join(chars)
    for src in ("DOria", "DOraguille"):
        at = out.find(src)
        if at >= 0:
            out = out[:at] + "d'" + out[at + 1 :]
    return out


def zone_names_from_sql(path: Path) -> dict[int, str]:
    """zone_settings.name rows, pretty()'d. The developer flag prints this dict."""
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError as err:
        raise SystemExit(f"cannot read zone table: {err.strerror}") from err
    found: dict[int, str] = {}
    for match in re.finditer(
        r"INSERT INTO `zone_settings` VALUES \((\d+),'[^']*',\d+,'([^']*)'\)",
        text,
    ):
        found[int(match.group(1))] = pretty_zone(match.group(2))
    if not found:
        raise SystemExit("no zone_settings rows in that file")
    return found


def format_zone_table(names: dict[int, str]) -> str:
    lines = ["ZONE_NAMES = {"]
    for zid in sorted(names):
        lines.append(f"    {zid}: {names[zid]!r},")
    lines.append("}")
    return "\n".join(lines) + "\n"


def zone_phrase(zone: str) -> str:
    """A numeric id becomes its pretty name. An id not in ZONE_NAMES stays 'zone <id>'."""
    text = zone.strip()
    if not text:
        return ""
    if text.isdigit():
        name = ZONE_NAMES.get(int(text))
        if name:
            return f"zone {name}"
        return f"zone {text}"
    if text.startswith("zone "):
        return text
    return f"zone {text}"


def zone_name(zone: str) -> str:
    """The name only, for a sentence that already says 'zone'."""
    phrase = zone_phrase(zone)
    if phrase.startswith("zone "):
        return phrase[5:]
    return phrase


def level_band(level: int) -> str:
    if level < 1:
        return "0"
    lo = ((level - 1) // 10) * 10 + 1
    return f"{lo}-{lo + 9}"


def fast_classic_stamp(raw: bytes) -> datetime | None:
    """[MM/DD/YY HH:MM:SS] at a fixed offset. No regex and no full decode."""
    if len(raw) < 18 or raw[0] != 0x5B:
        return None
    if raw[3] != 0x2F or raw[6] != 0x2F or raw[9] != 0x20 or raw[12] != 0x3A or raw[15] != 0x3A:
        return None
    try:
        date_s = raw[1:9].decode("ascii")
        time_s = raw[10:18].decode("ascii")
    except UnicodeDecodeError:
        return None
    return classic_stamp(date_s, time_s)


def fast_json_stamp(raw: bytes) -> datetime | None:
    key = raw.find(b'"ts"')
    if key < 0:
        return None
    colon = raw.find(b":", key + 4, key + 16)
    if colon < 0:
        return None
    quote = raw.find(b'"', colon + 1, colon + 8)
    if quote < 0:
        return None
    end = raw.find(b'"', quote + 1, quote + 48)
    if end < 0:
        return None
    return parse_iso_stamp(raw[quote + 1 : end].decode("ascii", "replace"))


def stamp_bytes(raw: bytes) -> datetime | None:
    if raw.startswith(b"["):
        return fast_classic_stamp(raw)
    if raw.startswith(b"{"):
        return fast_json_stamp(raw)
    return None


def wants_body(raw: bytes) -> bool:
    """True when the line can change the digest. Info lines that are not bots are skipped."""
    # "bots: ... version" already contains bots:. The module banner does not.
    if b"bots:" in raw or b"=== Module:" in raw:
        return True
    for tag in _LEVEL_TAGS:
        if tag in raw:
            return True
    if raw.startswith(b"{") and b'"lvl"' in raw:
        return (
            b'"warn"' in raw
            or b'"error"' in raw
            or b'"critical"' in raw
            or b'"warning"' in raw
            or b"bots:" in raw
        )
    return False


def maybe_chat(message: str) -> bool:
    return any(hint in message for hint in _CHAT_HINTS)


def family_line(body: str) -> bool:
    if "diary:" in body:
        return False
    return any(mark in body for mark in _FAMILY_MARKS)


def parse_iso_stamp(text: str) -> datetime | None:
    raw = text.strip()
    if raw.endswith("Z"):
        raw = raw[:-1] + "+00:00"
    try:
        stamp = datetime.fromisoformat(raw)
    except ValueError:
        return None
    if stamp.tzinfo is not None:
        stamp = stamp.astimezone().replace(tzinfo=None)
    return stamp.replace(microsecond=0)


def parse_classic_fast(line: str) -> tuple[datetime, str, str, bool] | None:
    """The common spdlog shape, without CLASSIC_RE. None sends the caller to the regex."""
    if len(line) < 24 or line[0] != "[":
        return None
    if line[3] != "/" or line[6] != "/" or line[9] != " " or line[12] != ":" or line[15] != ":":
        return None
    stamp = classic_stamp(line[1:9], line[10:18])
    if stamp is None:
        return None
    end = line.find("]", 18)
    if end < 0:
        return None
    level_open = line.find("[", end + 1)
    if level_open < 0:
        return None
    level_at = line.find("[", level_open + 1)
    if level_at < 0:
        return None
    level_end = line.find("]", level_at + 1)
    if level_end < 0:
        return None
    level = line[level_at + 1 : level_end].strip().lower()
    if not level:
        return None
    message = strip_source(line[level_end + 1 :].lstrip())
    return stamp, level, message, len(message) > MAX_MSG


def parse_line(line: str) -> tuple[datetime, str, str, bool] | None:
    if "\x1b" in line:
        line = ANSI_RE.sub("", line)
    line = line.strip()
    if not line:
        return None
    if line.startswith("{") and '"msg"' in line:
        try:
            obj = json.loads(line)
        except json.JSONDecodeError:
            return None
        if not isinstance(obj, dict):
            return None
        msg = obj.get("msg")
        ts = obj.get("ts")
        if not isinstance(msg, str) or not isinstance(ts, str):
            return None
        stamp = parse_iso_stamp(ts)
        if stamp is None:
            return None
        msg = re.sub(r"[\r\n]+", " ", msg)
        level = str(obj.get("lvl") or "info").lower()
        return stamp, level, strip_source(msg), len(msg) > MAX_MSG
    fast = parse_classic_fast(line)
    if fast is not None:
        return fast
    match = CLASSIC_RE.match(line)
    if match is None:
        return None
    stamp = classic_stamp(match.group(1), match.group(2))
    if stamp is None:
        return None
    message = strip_source(match.group(5))
    return stamp, match.group(4).strip().lower(), message, len(message) > MAX_MSG


def parse_since(text: str, now: datetime) -> tuple[datetime, bool]:
    spec = text.strip()
    hours = re.fullmatch(r"(\d+)h", spec)
    minutes = re.fullmatch(r"(\d+)m", spec)
    try:
        if hours:
            return now - timedelta(hours=int(hours.group(1))), True
        if minutes:
            return now - timedelta(minutes=int(minutes.group(1))), True
    except OverflowError:
        raise SystemExit(f"bad time {text!r} (use 1h, 2h, 24h, or an ISO time)") from None
    stamp = parse_iso_stamp(spec)
    if stamp is None:
        raise SystemExit(f"bad time {text!r} (use 1h, 2h, 24h, or an ISO time)")
    return stamp, False


def looks_like_log(raw: str) -> bool:
    text = raw.strip()
    return text.startswith("[") or text.startswith("{")


def split_subject(body: str) -> tuple[str | None, str]:
    if not body:
        return None, body
    first = body[0]
    # A bots line with no character name starts in lower case ("tick", "party", "idle").
    if first.isascii() and (first.islower() or first.isdigit()):
        return None, body
    match = LEAD_RE.match(body)
    if match is None:
        return None, body
    raw = match.group(1)
    name, _poss = split_possessive(raw)
    if not name or not is_name_like(name):
        return None, body
    return name, body[match.end() :].lstrip()


def subject_name(body: str) -> str | None:
    name, _rest = split_subject(body)
    return name


def strip_subject(body: str) -> str:
    name, rest = split_subject(body)
    if name is None:
        return body
    return rest


def flatten_numbers(text: str) -> str:
    text = re.sub(r"\d+(?:\.\d+)?", "#", text)
    return re.sub(r"\s+", " ", text).strip()


def norm_mob(name: str) -> str:
    return re.sub(r"\s+", " ", name.replace("_", " ")).strip()


def version_rank(message: str) -> int:
    if message.startswith("=== Module:"):
        return 1
    # An open quote is player text (party brain, a split classic line), not the banner.
    if '"' in message or message.count("'") % 2 == 1:
        return 0
    if VERSION_RE.match(message):
        return 2
    return 0


def load_bot_names(path: str | None) -> set[str] | None:
    if path is None:
        return None
    file = Path(path)
    try:
        raw = file.read_text(encoding="utf-8", errors="replace")
    except OSError as err:
        raise SystemExit(f"cannot read bot names: {err.strerror}") from err
    names: set[str] = set()
    for line in raw.splitlines():
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        names.add(line.casefold())
    return names


def _read_salt(path: Path) -> bytes:
    try:
        os.chmod(path, 0o600)
    except OSError:
        pass
    try:
        mode = stat.S_IMODE(path.stat().st_mode)
        raw = path.read_text(encoding="utf-8", errors="replace").strip()
    except OSError as err:
        raise SystemExit(f"cannot read salt: {err.strerror}") from err
    if mode & (stat.S_IRGRP | stat.S_IROTH | stat.S_IWGRP | stat.S_IWOTH):
        raise SystemExit("salt file is not private")
    if not raw:
        raise SystemExit("salt file is empty")
    return raw.encode("utf-8")


def ensure_salt(path: Path) -> bytes:
    flags = os.O_CREAT | os.O_EXCL | os.O_WRONLY
    if hasattr(os, "O_NOFOLLOW"):
        flags |= os.O_NOFOLLOW
    try:
        fd = os.open(path, flags, 0o600)
    except FileExistsError:
        return _read_salt(path)
    except OSError as err:
        raise SystemExit(f"cannot create salt: {err.strerror}") from err
    try:
        salt = secrets.token_hex(32)
        os.write(fd, (salt + "\n").encode("ascii"))
    finally:
        os.close(fd)
    try:
        os.chmod(path, 0o600)
    except OSError as err:
        raise SystemExit(f"cannot protect salt: {err.strerror}") from err
    return salt.encode("ascii")


def no_path_kind(body: str, show) -> str | None:
    if "no path" not in body:
        return None
    route = ROUTE_KIND_RE.search(body)
    if route:
        return show(route.group(1).strip())
    rest = strip_subject(body)
    gives = GIVES_RE.match(rest)
    if gives:
        # Parsed mob slot: keep the name. Secrets still drop.
        return scrub_secrets(norm_mob(gives.group(1)))
    stops = STOPS_RE.match(rest)
    if stops:
        return show(stops.group(1))
    stopped = STOPPED_RE.match(rest)
    if stopped:
        return show(stopped.group(1).strip())
    return "other"


def is_completion(rest: str) -> bool:
    low = rest.lower()
    if "mission complete" in low or "bag quest complete" in low:
        return True
    if re.search(r"limit break \d+ done", low):
        return True
    return low.startswith("unlocks ")


def zone_id_of(body: str) -> str | None:
    # "(here N)" is where the bot stands. A wipe's ", here N" is the camp average
    # level (bot_pull.cpp), not a zone. Taking it would name that level as a zone.
    if "wiped" not in body:
        here = HERE_RE.search(body)
        if here:
            return here.group(1)
    if NOT_A_STAND_RE.search(body):
        return None
    # "Name zone A -> zone B" is a hop. B is the goal. A, when it is an id, is where they stand.
    arrow = body.find("->")
    region = body[:arrow] if arrow >= 0 else body
    match = ZONE_ID_RE.search(region)
    if match:
        return match.group(1)
    return None


def spot_label(spot: Spot) -> str:
    fam = f"family {spot.family} " if spot.family else ""
    who = f"{fam}{spot.mob}".strip()
    # A death or a pull names the mob and not the zone. No "@ zone unknown".
    if not spot.zone:
        return who or "unknown"
    where = zone_phrase(spot.zone)
    if not who:
        return f"@ {where}"
    return f"{who} @ {where}"


def stand_zone(body: str) -> str | None:
    """Where this line says the bot is. A numeric id wins; otherwise a zone name.

    The solo death line (`dies to`) and the pull line (`pulled`) carry no zone.
    Callers remember this and reuse it. Destination lines (heads to, toward, a
    refused hop) are not a stand: zone_id_of already drops those, and a name is
    not taken from them either.
    """
    found = zone_id_of(body)
    if found:
        return found
    if NOT_A_STAND_RE.search(body) or DEST_ZONE_RE.search(body):
        return None
    for pattern in (LANDS_RE, TAKES_AT_RE, WARPED_TO_RE, IN_ZONE_NAME_RE):
        match = pattern.search(body)
        if match:
            name = re.sub(r"\s+", " ", match.group(1)).strip(" .")
            if name:
                return name
    return None


def protect_item_slots(body: str) -> tuple[str, list[str]]:
    """Lift item-name slots out of the default-deny scrub. The words come back after it."""
    kept: list[str] = []

    def take(raw: str) -> str:
        if len(kept) >= len(_ITEM_MARKS):
            return slot_text(raw)
        kept.append(slot_text(raw))
        return _ITEM_MARKS[len(kept) - 1]

    granted = GRANTED_ITEM_RE.search(body)
    if granted:
        body = body[: granted.start(1)] + take(granted.group(1)) + body[granted.end(1) :]
    needs = NEEDS_ITEM_RE.search(body)
    if needs:
        body = body[: needs.start(1)] + take(needs.group(1)) + body[needs.end(1) :]
    return body, kept


def restore_items(text: str, kept: list[str]) -> str:
    for mark, item in zip(_ITEM_MARKS, kept):
        text = text.replace(mark, item)
    return text


def norm_level(level: str) -> str | None:
    """LSB prints warn / error / critical (logger name and JSON lvl)."""
    name = level.strip().lower()
    if name == "warning":
        name = "warn"
    if name in {"warn", "error", "critical"}:
        return name
    return None


def other_module(message: str) -> str:
    """A non-bots line counted by its leading tag. The message itself is not kept."""
    if ":" not in message:
        return "other"
    head = message.split(":", 1)[0].strip()
    if not head or len(head) > 32 or not re.fullmatch(r"[A-Za-z_][\w.]*", head):
        return "other"
    if is_name_like(head) and head.casefold() not in ALLOWLIST:
        return HIDDEN
    return head


def line_timestamp(text: str) -> datetime | None:
    """Timestamp of one log line, or None. JSON uses "ts". No timestamp: the caller skips on."""
    raw = ANSI_RE.sub("", text).strip()
    if not raw:
        return None
    if raw.startswith("{"):
        found = JSON_TS_RE.search(raw)
        if found is None:
            return None
        return parse_iso_stamp(found.group(1))
    match = CLASSIC_RE.match(raw)
    if match is None:
        return None
    return classic_stamp(match.group(1), match.group(2))


class _CountFile:
    """Binary file that counts bytes actually read. Seeks are free."""

    def __init__(self, raw) -> None:
        self.raw = raw
        self.n = 0

    def seek(self, offset: int, whence: int = 0) -> int:
        return self.raw.seek(offset, whence)

    def tell(self) -> int:
        return self.raw.tell()

    def read(self, n: int) -> bytes:
        data = self.raw.read(n)
        self.n += len(data)
        return data

    def readline(self) -> bytes:
        data = self.raw.readline()
        self.n += len(data)
        return data

    def size(self) -> int:
        self.raw.seek(0, os.SEEK_END)
        return self.raw.tell()


def _stamp_at(fh: _CountFile, mid: int, size: int) -> tuple[int, datetime | None, int]:
    """First timestamped line at or after the line that contains `mid`.

    Returns (line_start, stamp, offset_after). stamp is None when nothing
    timestamped remains. A line with no timestamp is skipped forward.
    """
    if size <= 0 or mid >= size:
        return size, None, size
    if mid <= 0:
        fh.seek(0)
    else:
        # A newline just before mid means mid is already a line start. Consuming
        # that newline with readline() would skip the whole next line.
        fh.seek(mid - 1)
        if fh.read(1) != b"\n":
            fh.readline()
    while True:
        pos = fh.tell()
        if pos >= size:
            return size, None, size
        raw = fh.readline()
        if not raw:
            return size, None, size
        stamp = line_timestamp(raw.decode("utf-8", "replace"))
        if stamp is not None:
            return pos, stamp, fh.tell()


def _probes_ordered(samples: list[tuple[int, datetime]]) -> bool:
    ordered = sorted(samples)
    for earlier, later in zip(ordered, ordered[1:]):
        if later[0] > earlier[0] and later[1] < earlier[1]:
            return False
    return True


def locate_start(fh: _CountFile, size: int, target: datetime) -> int | None:
    """Byte offset to start reading. None when a probe shows the log is not time-ordered."""
    if size <= 0:
        return 0
    samples: list[tuple[int, datetime]] = []
    for mid in (0, size // 4, size // 2, (3 * size) // 4, max(0, size - 1)):
        pos, stamp, _after = _stamp_at(fh, mid, size)
        if stamp is not None:
            samples.append((pos, stamp))
    if not _probes_ordered(samples):
        return None
    lo = 0
    hi = size
    for _step in range(80):
        if lo >= hi:
            break
        mid = (lo + hi) // 2
        pos, stamp, after = _stamp_at(fh, mid, size)
        if stamp is not None:
            samples.append((pos, stamp))
        if stamp is None:
            if mid <= lo:
                break
            hi = mid
            continue
        if stamp < target:
            lo = after if after > lo else lo + 1
        elif pos >= hi:
            if mid <= lo:
                break
            hi = mid
        else:
            hi = pos
    if not _probes_ordered(samples):
        return None
    return lo


def hour_brief(hours: dict[str, int]) -> str:
    """One line: '11h 29, 12h 29'. The day is added when the row spans two dates."""
    if len(hours) <= 1:
        return ""
    keys = sorted(hours)
    days = {key[:10] for key in keys}
    parts: list[str] = []
    for key in keys:
        day, clock = key.split()
        hh = str(int(clock))
        if len(days) > 1:
            parts.append(f"{int(day[8:10])}d {hh}h {hours[key]}")
        else:
            parts.append(f"{hh}h {hours[key]}")
    return ", ".join(parts)


def row_deaths(row: Spot) -> int:
    """Solo 'dies to' plus the count on 'lost N to'. The partied figure is the second of those."""
    return row.deaths + row.partied


def row_first(row: Spot) -> int:
    # partied is inside row_deaths, so it is not added again.
    return row.pulls + row_deaths(row) + row.wipes


def remember_words(report: Report, text: str) -> None:
    """Zone and mob words taken from a parsed slot. Self-check may keep them."""
    for match in WORD_RE.finditer(text):
        core, _poss = split_possessive(match.group(1))
        if core:
            report.known.add(core.casefold())


def note_zone_words(report: Report, zone: str) -> None:
    """A zone id or a zone name that will be printed. An unknown id has no words."""
    phrase = zone_phrase(zone)
    if phrase.startswith("zone "):
        rest = phrase[5:]
        if rest.isdigit():
            return
        remember_words(report, rest)
        return
    if phrase:
        remember_words(report, phrase)


def slot_text(text: str) -> str:
    """A parsed zone, mob, or ship name. Secrets drop. The words stay for the digest."""
    return scrub_secrets(re.sub(r"\s+", " ", text).strip())


def reason_text(text: str, show) -> str:
    shown = show(re.sub(r"\s+", " ", text).strip())
    shown = shown if shown else "other"
    return shown[:80]


def _stem_label(kind: str, stem: str, show) -> str:
    cleaned = scrub_secrets(stem.strip())
    if not cleaned or cleaned == "#" or (is_name_like(cleaned) and cleaned.casefold() not in ALLOWLIST):
        return f"walkthrough {kind}"
    shown = show(cleaned)
    if shown.casefold() != cleaned.casefold():
        return f"walkthrough {kind}"
    return f"walkthrough {kind}: {shown}"


def _verdict_kind(rest: str) -> str | None:
    for kind in ("not stuck", "attach", "cap"):
        if rest == kind or rest.endswith(" " + kind):
            return kind
    mark = rest.rfind(" excluded:")
    if mark >= 0:
        return "excluded:" + rest[mark + len(" excluded:") :]
    if rest.startswith("excluded:"):
        return rest
    # Newer builds say which cap: "cap:attached cap" or "cap:hourly cap".
    mark = rest.rfind(" cap:")
    if mark >= 0:
        return "cap:" + rest[mark + len(" cap:") :]
    if rest.startswith("cap:"):
        return rest
    return None


def note_new_families(report: Report, body: str, hour: str, show) -> None:
    """Counts added after the Dec 9 digest. Free text stays out of the buckets."""
    if not family_line(body):
        return
    rest = strip_subject(body)

    walk = WALK_RE.match(rest)
    if walk:
        frm = slot_text(walk.group("frm"))
        to = slot_text(walk.group("to"))
        why = reason_text(walk.group("reason"), show)
        remember_words(report, frm)
        remember_words(report, to)
        report.walks.add(f"{walk.group('kind')} {frm} -> {to} ({why})", hour)
        if walk.group("place").lstrip().startswith("pos "):
            report.walks.note("place suffix", hour)
        return

    disband = DISBAND_RE.search(rest)
    if disband:
        report.party_form.add(f"disbands: no camp after {disband.group(1)} minutes forming", hour)
        return
    dropped = DROP_LOOK_RE.search(rest)
    if dropped:
        zone = slot_text(dropped.group(1))
        remember_words(report, zone)
        report.party_form.add(f"camp dropped: no pull look in {zone}", hour)
        return
    if body.startswith("idle party:") and "no puller look" in body:
        found = IDLE_LOOK_RE.search(body)
        why = found.group(1).strip().casefold() if found else ""
        if why in LOOK_REASONS:
            report.party_form.add(f"camp dropped: no puller look ({why})", hour)
        else:
            report.party_form.add("camp dropped: no puller look", hour)
        return
    point = CAMP_POINT_RE.match(rest)
    if point:
        zone = slot_text(point.group(1))
        remember_words(report, zone)
        outcome = "no other point" if "no other" in point.group(2) else "next point"
        report.party_form.add(f"can't reach camp point in {zone}: {outcome}", hour)
        return
    ban = CAMP_BAN_RE.match(body)
    if ban:
        zone = slot_text(ban.group(1))
        remember_words(report, zone)
        report.party_form.add(f"can't reach camp point in {zone}: banned 24 h", hour)
        return
    member = DROP_MEMBER_RE.search(rest)
    if member:
        zone = slot_text(member.group(1))
        remember_words(report, zone)
        report.party_form.add(f"can't reach camp in {zone}: member dropped", hour)
        return
    arrived = ARRIVED_RE.match(body)
    if arrived:
        note_zone_words(report, arrived.group(1))
        report.party_form.add(
            f"arrived zone {zone_name(arrived.group(1))}: {arrived.group(2)} of {arrived.group(3)} present",
            hour,
        )
        return
    waiting = ARRIVED_WAIT_RE.search(body)
    if waiting:
        report.party_form.add(f"arrived, waiting for members ({waiting.group(1)} here)", hour)
        return
    if PULLER_RE.match(rest):
        report.party_form.add("puller named", hour)
        return

    farm = FARM_UP_RE.match(rest)
    if farm:
        where = slot_text(farm.group(2))
        remember_words(report, where)
        report.subjob.add(f"takes up farm ({reason_text(farm.group(1), show)}) at {where}", hour)
        return
    if "(kept: subjob errand)" in body:
        report.subjob.add("kept: subjob errand", hour)
        return
    if "(kept: lvl18)" in body:
        report.road.add("kept: lvl18", hour)
        return
    if re.search(r"drops its subjob trip: party camp\b", rest):
        report.subjob.add("dropped subjob trip: party camp", hour)
        return
    if re.search(r"drops its subjob trip: leads a party\b", rest):
        report.subjob.add("dropped subjob trip: leads a party", hour)
        return
    if re.search(r"\bskips .+ \(subjob farm\)$", rest) or ", subjob farm)" in rest:
        report.subjob.add("dropped fight: subjob farm", hour)
        return
    levels = LEVELS_FIRST_RE.match(rest)
    if levels:
        report.subjob.add(f"levels first: item {levels.group(1)} needs lv {levels.group(2)}", hour)
        return
    asked = ASKS_HELP_RE.match(rest)
    if asked:
        report.subjob.add(f"asks a player for help with item {asked.group(1)}", hour)
        return
    item_help = HELP_ITEM_RE.match(rest)
    if item_help:
        tail = item_help.group(2).strip()
        if tail.endswith(" said yes"):
            outcome = "said yes"
        else:
            outcome = reason_text(tail, show)
        report.subjob.add(f"help with item {item_help.group(1)}: {outcome}", hour)
        return
    helps_farm = HELPS_FARM_RE.match(rest)
    if helps_farm:
        label = slot_text(helps_farm.group(2))
        remember_words(report, label)
        report.subjob.add(f"helper farms {label} for {helps_farm.group(1)} bots", hour)
        return
    gives = GIVES_UP_RE.match(rest)
    if gives:
        report.subjob.add(f"helper gives up: {reason_text(gives.group(1), show)}", hour)
        return
    got = GOT_WITH_RE.match(rest)
    if got:
        label = slot_text(got.group(1))
        remember_words(report, label)
        report.subjob.add(f"helper got {label}", hour)
        return

    death = ROAD_DEATH_RE.match(rest)
    if death:
        zone = slot_text(death.group(1))
        remember_words(report, zone)
        report.road.add(f"road death: {zone}", hour)
        return
    cool = ROAD_COOL_RE.match(rest)
    if cool:
        zone = slot_text(cool.group(1))
        remember_words(report, zone)
        report.road.add(f"zone cooled: {zone}", hour)
        return

    started = HELP_START_RE.match(body)
    if started:
        nm = slot_text(started.group(2))
        remember_words(report, nm)
        report.hunthelp.add(f"offer/start: {nm}", hour)
        return
    camps = NOW_CAMPS_RE.match(body)
    if camps:
        nm = slot_text(camps.group(1))
        remember_words(report, nm)
        report.hunthelp.add(f"start camp: {nm}", hour)
        return
    stopped = STOP_HELP_RE.search(body)
    if stopped:
        report.hunthelp.add(f"end: {reason_text(stopped.group(1), show)}", hour)
        return
    if NONE_FREE_RE.search(body):
        report.hunthelp.add("offer: none free", hour)
        return
    held = HELD_RE.match(rest)
    if held:
        report.hunthelp.add(f"held: {reason_text(held.group(1), show)}", hour)
        return

    if body.endswith(", no row"):
        report.shard.add("no row", hour)
        return
    if body.endswith(", row"):
        report.shard.add("row written", hour)
        return
    if "shard attaches (rescue:" in body:
        report.shard.add("attaches", hour)
        return
    verdict = VERDICT_RE.match(body)
    if verdict:
        kind = _verdict_kind(verdict.group(1))
        if kind is not None:
            if kind.startswith("excluded:"):
                why = reason_text(kind[len("excluded:") :], show)
                report.shard.add(f"verdict: excluded: {why}", hour)
            else:
                report.shard.add(f"verdict: {kind}", hour)
            return
    done = STEP_DONE_RE.match(body)
    if done:
        report.shard.add(f"step done via {reason_text(done.group(2), show)}", hour)
        return
    walkthrough = WALKTHROUGH_RE.match(body)
    if walkthrough:
        label = _stem_label(walkthrough.group(1), walkthrough.group(2), show)
        if ": " in label:
            remember_words(report, label.split(": ", 1)[1])
        report.shard.add(label, hour)
        return
    if body == "shard record could not be written":
        report.shard.add("record not written", hour)
        return

    guide_warp = GUIDE_WARP_RE.match(rest)
    if guide_warp:
        zone = slot_text(guide_warp.group(1))
        remember_words(report, zone)
        report.travel.add(f"survival guide warp to {zone}", hour)
        return
    guide_reg = GUIDE_REG_RE.match(rest)
    if guide_reg:
        zone = slot_text(guide_reg.group(1))
        remember_words(report, zone)
        report.travel.add(f"survival guide register in {zone}", hour)
        return
    guide_miss = GUIDE_MISS_RE.match(rest)
    if guide_miss:
        zone = slot_text(guide_miss.group(1))
        remember_words(report, zone)
        report.travel.add(f"survival guide miss in {zone}", hour)
        return
    guide_walk = GUIDE_WALK_RE.match(rest)
    if guide_walk:
        zone = slot_text(guide_walk.group(1))
        remember_words(report, zone)
        report.travel.add(f"survival guide walk toward {zone}", hour)
        return
    home = HOME_WARP_RE.match(rest)
    if home:
        zone = slot_text(home.group(1))
        remember_words(report, zone)
        report.travel.add(f"home point warp to {zone}", hour)
        return
    outpost = OUTPOST_RE.match(rest)
    if outpost:
        name = slot_text(outpost.group(1))
        remember_words(report, name)
        report.travel.add(f"outpost warp: {name}", hour)
        return
    choco = CHOCO_RE.match(rest)
    if choco:
        zone = slot_text(choco.group(1))
        remember_words(report, zone)
        report.travel.add(f"chocobo at {zone}", hour)
        return
    board = BOARD_RE.match(rest)
    if board:
        ship = slot_text(board.group(1))
        dest = slot_text(board.group(2))
        remember_words(report, ship)
        remember_words(report, dest)
        report.travel.add(f"boarded {ship} toward {dest}", hour)
        return
    waiting_ride = WAIT_RIDE_RE.match(rest)
    if waiting_ride:
        ship = slot_text(waiting_ride.group(1))
        dest = slot_text(waiting_ride.group(2))
        # "walks to the <name> toward <zone>" is also a dungeon exit (delkfutt door,
        # spire exit, heavens tower). A ferry, airship, or ship is the ride.
        ride = rest.startswith("waits for ") or re.search(r"\b(?:ferry|airship|ship)\b", ship, re.IGNORECASE)
        if ride:
            remember_words(report, ship)
            remember_words(report, dest)
            report.travel.add(f"planned {ship} toward {dest}", hour)
            return
    missed = MISS_RIDE_RE.match(rest)
    if missed:
        ship = slot_text(missed.group(1))
        remember_words(report, ship)
        report.travel.add(f"missed {ship}", hour)
        return
    aboard = ABOARD_RE.match(rest)
    if aboard:
        zone = slot_text(aboard.group(1))
        remember_words(report, zone)
        report.travel.add(f"boarded by deck in {zone}", hour)
        return
    rides = RIDES_RE.match(body)
    if rides:
        report.travel.note("census planned", hour, int(rides.group(1)))
        report.travel.note("census boarded", hour, int(rides.group(2)))
        return

    chat = CHAT_REJ_RE.match(body)
    if chat:
        report.chatguard.add(f"reply: {reason_text(chat.group(1), show)}", hour)
        return
    jp = JP_FALLBACK_RE.match(body)
    if jp:
        report.chatguard.add(f"jp fallback: {reason_text(jp.group(1), show)}", hour)
        return
    pilot = PILOT_CHAT_RE.match(body)
    if pilot:
        why = _MORE_SINCE.sub("", pilot.group(2).strip())
        report.chatguard.add(f"pilot {pilot.group(1)}: {reason_text(why, show)}", hour)
        return

    if body.startswith("farprobe "):
        report.farprobe.add("farprobe", hour)


def self_check_digest(text: str, known: set[str] | None = None) -> list[str]:
    """Name-shaped words still in the digest after a second scrub. Empty means clean.

    Heading lines are the tool's own labels. They are not log text, so a capital
    there is not a name. The check does not call redact_text: that would turn a
    leak into "[hidden]" and hide it.
    """
    allowed = known or set()
    body = "\n".join(line for line in text.splitlines() if not line.startswith("##"))
    cleaned = scrub_secrets(body)
    bad: list[str] = []
    seen: set[str] = set()
    for match in WORD_RE.finditer(cleaned):
        core, _poss = split_possessive(match.group(1))
        if not core or not is_name_like(core):
            continue
        folded = core.casefold()
        if folded in ALLOWLIST or folded in allowed or folded in seen:
            continue
        if re.fullmatch(r"bot-[0-9a-f]{8}", core):
            continue
        seen.add(folded)
        bad.append(core)
    return bad


def read_report(
    log_path: Path,
    start: datetime,
    end: datetime | None,
    now: datetime,
    relative: bool,
    since_label: str,
    until_label: str,
    bot_names: set[str] | None,
    salt: bytes,
    *,
    force_full: bool = False,
) -> Report:
    # The map log is time-ordered. Seek to the window; if a probe timestamp
    # goes backwards, read from the start. Stop at the first line after the end.
    global last_bytes_read
    if until_label:
        display_end = end if end is not None else start
    elif relative:
        display_end = now
    else:
        display_end = start
    report = Report(start=start, end=display_end, since_label=since_label, until_label=until_label)
    module_rank = 0
    zone_hist: dict[str, list[tuple[datetime, str]]] = defaultdict(list)
    in_window_seen = False

    def show(text: str) -> str:
        return redact_text(text, bot_names, salt, collapse=False)

    def shape_key(text: str) -> str:
        return flatten_numbers(redact_text(text, bot_names, salt, collapse=True))[:180]

    def note_unparse(text: str) -> None:
        report.unparseable += 1
        cleaned = ANSI_RE.sub("", text).strip()
        cleaned = re.sub(r"\s+", " ", cleaned)
        # The classic header is not the message. Leave it out of the prefix.
        cleaned = re.sub(r"^(?:\[[^\]]*\]\s*){1,3}", "", cleaned)
        cleaned = redact_text(cleaned[:500], bot_names, salt, collapse=True)
        report.unparse_shapes[cleaned[:60]] += 1

    try:
        raw_fh = log_path.open("rb")
    except OSError as err:
        raise SystemExit(f"cannot read log: {err.strerror}") from err
    with raw_fh:
        counted = _CountFile(raw_fh)
        size = counted.size()
        offset = 0
        # A trusted seek can stop at the first line past the window. A full read
        # cannot: a backwards log has to keep going after a future stamp.
        stop_at_end = False
        if not force_full and size:
            found = locate_start(counted, size, start)
            if found is not None:
                offset = found
                stop_at_end = True
        counted.seek(offset)
        while True:
            blob = counted.readline()
            if not blob:
                break
            if len(blob) > HARD_CAP:
                report.truncated += 1
                if in_window_seen:
                    note_unparse(blob[:500].decode("utf-8", "replace"))
                continue
            # Most lines are not bots and not warn/error/critical. The timestamp is
            # the only thing those lines need, and it sits at a fixed offset.
            if not wants_body(blob):
                stamp = stamp_bytes(blob)
                if stamp is None:
                    raw = blob.decode("utf-8", "replace")
                    parsed = parse_line(raw)
                    if parsed is None:
                        if in_window_seen and looks_like_log(raw):
                            note_unparse(raw)
                        continue
                    stamp = parsed[0]
                if stamp < start:
                    continue
                if end is not None and stamp > end:
                    if stop_at_end:
                        break
                    continue
                in_window_seen = True
                report.window_lines += 1
                if not relative and not until_label and stamp > report.end:
                    report.end = stamp
                continue
            raw = blob.decode("utf-8", "replace")
            parsed = parse_line(raw)
            if parsed is None:
                if in_window_seen and looks_like_log(raw):
                    note_unparse(raw)
                continue
            stamp, level, message, truncated = parsed
            if stamp < start:
                continue
            if end is not None and stamp > end:
                if stop_at_end:
                    break
                continue
            in_window_seen = True
            report.window_lines += 1
            if truncated:
                report.truncated += 1
            if not relative and not until_label and stamp > report.end:
                report.end = stamp
            if maybe_chat(message):
                message, chat = redact_chat(message)
            else:
                chat = False
            if "Module" in message or "version" in message:
                rank = 0 if chat else version_rank(message)
                if rank > 0 and rank >= module_rank:
                    module_rank = rank
                    report.module = show(message)[:180]
            # Every warn / error / critical line, not only bots:. LSB's tag is "warn".
            level_name = norm_level(level)
            if level_name is not None:
                report.level_counts[level_name] += 1
                if message.startswith("bots:"):
                    sample = show(message)[:200]
                    key = shape_key(message)
                    slot = report.shapes.get(key)
                    if slot is None:
                        report.shapes[key] = [1, sample]
                    else:
                        slot[0] += 1
                else:
                    report.other_modules[other_module(message)] += 1
            if not message.startswith("bots:"):
                continue
            body = message[len("bots:") :].strip()
            report.line_count += 1
            if chat:
                continue
            if "online" in message:
                for match in ONLINE_RE.finditer(message):
                    count = int(match.group(1))
                    if report.online_peak is None or count > report.online_peak:
                        report.online_peak = count
                for match in ONLINE_PAREN_RE.finditer(message):
                    count = int(match.group(1))
                    if report.online_peak is None or count > report.online_peak:
                        report.online_peak = count

            who = subject_name(body)
            if who and (
                "zone" in body or " at " in body or "lands in" in body or "warped to" in body or "(here " in body
            ):
                found = stand_zone(body)
                if found:
                    hist = zone_hist[who.casefold()]
                    if not hist or hist[-1][1] != found:
                        hist.append((stamp, found))

            if body.startswith("tick "):
                match = TICK_RE.match(body)
                if match:
                    report.tick_avg.append(float(match.group(1)))
                    report.tick_worst.append(float(match.group(2)))

            # "dies to" and "pulled" carry the mob and not the zone. Use the stand
            # zone already seen for this bot. A later line in the same second is not it.
            here = ""
            if who:
                hist = zone_hist.get(who.casefold(), [])
                if hist:
                    here = hist[-1][1]
            if here and not here.isdigit():
                remember_words(report, here)
            if " pulled " in body:
                pull = PULL_RE.match(body)
                if pull:
                    report.pulls += 1
                    mob = norm_mob(pull.group(1))
                    remember_words(report, mob)
                    _spot(report, mob, here).pulls += 1
            # Killer, no zone. The family row gets it only when a stand zone is already known.
            if " dies to " in body:
                death = DEATH_RE.match(body)
                if death:
                    mob = norm_mob(death.group(1))
                    remember_words(report, mob)
                    report.killers[mob] += 1
                    _spot(report, mob, here).deaths += 1
            if "diary:" in body:
                died = DIARY_DIED_RE.search(body)
                if died:
                    # The death total. No mob on this line, so it is not a family row.
                    report.deaths += 1
                    zone = slot_text(died.group(1))
                    remember_words(report, zone)
                    report.death_zones[zone_phrase(zone)] += 1
                else:
                    reached = DIARY_LEVEL_RE.search(body)
                    if reached:
                        level = int(reached.group(1))
                        report.level_ups.add(f"{stamp:%Y-%m-%d %H}")
                        report.level_bands[level_band(level)] += 1
                    else:
                        heading = DIARY_WIPE_RE.search(body)
                        if heading:
                            zone = slot_text(heading.group(1))
                            remember_words(report, zone)
                            report.wipe_follow[f"heading back: {zone_phrase(zone)}"] += 1
            elif "head back" in body:
                missed = NO_RETURN_RE.search(body)
                if missed:
                    zone = slot_text(missed.group(1))
                    remember_words(report, zone)
                    report.wipe_follow[f"does not head back: {zone_phrase(zone)}"] += 1
            # Camp wipe and the 15-minute spread wipe are alternate marks of one wipe
            # (spreadWipeMarks is false once watchWipe has marked that pull). Diary
            # "heading back" is a follow-up and is not added here.
            if "wiped" in body and "diary:" not in body:
                if WIPE_GUARD_RE.search(body):
                    report.wipe_guards += 1
                else:
                    camp = WIPE_CAMP_RE.search(body)
                    spread = None if camp else WIPE_SPREAD_RE.search(body)
                    wipe_zone = camp.group(1) if camp else spread.group(1) if spread else None
                    if wipe_zone is not None:
                        report.wipes += 1
                        note_zone_words(report, wipe_zone)
                        report.wipe_zones[zone_phrase(wipe_zone)] += 1
            if "family" in body and " lost " in body:
                lost = PARTIED_RE.search(body)
                if lost:
                    count = int(lost.group(1))
                    report.partied += count
                    mob = norm_mob(lost.group(2))
                    remember_words(report, mob)
                    row = _spot(report, mob, lost.group(4))
                    row.partied += count
                    if not row.family:
                        row.family = lost.group(3)

            rest = strip_subject(body)
            if (
                rest.startswith("(pool) starts")
                or rest.startswith("mission accepted")
                or rest.startswith("bag quest accepted")
                or rest.startswith("starts ")
            ):
                report.starts += 1
            elif rest.startswith("mission trip started"):
                report.resumes += 1
            stopped = STOPPED_RE.match(rest) if "stopped:" in rest else None
            if stopped:
                report.stops += 1
                report.stop_reasons[flatten_numbers(show(stopped.group(2).strip()))] += 1
            if "backoff" in body:
                report.backoffs += 1
            if "quest gate open" in body:
                report.gate_open += 1
            elif "quest gate" in body:
                report.gate += 1
            if "quest group" in body:
                report.groups += 1
            if ("complete" in rest or "limit break" in rest or rest.startswith("unlocks ")) and is_completion(rest):
                report.completions += 1
            kind = no_path_kind(body, show) if "no path" in body else None
            if kind is not None:
                report.path_kinds[kind] += 1
                if GIVES_RE.match(rest):
                    remember_words(report, kind)
            if "gathered at" in body and GATHERED_RE.match(body):
                report.gathered += 1
            # "synth recipes did not load" has no character subject. A synth is "Name synth ...".
            if who is not None and (rest.startswith("synth ") or rest == "synth"):
                report.synths += 1
            if rest.startswith("caught ") and not rest.startswith("caught up"):
                report.caught += 1
            elif rest == "caught":
                report.caught += 1
            taken = TAKES_RE.search(body) if "takes up " in body else None
            if taken:
                report.takes[taken.group(1)] += 1
            stopping = STOPS_RE.match(rest) if rest.startswith("stops ") else None
            signature = None
            if stopping:
                reason = flatten_numbers(show(stopping.group(2).strip()))
                label = f"{stopping.group(1)}: {reason}"
                report.stop_lines[label] += 1
                signature = f"stops {label}"
            elif stopped:
                signature = flatten_numbers(show(rest))
            if signature and who:
                key_who = who.casefold()
                entry = report.stuck.get(key_who)
                if entry is None:
                    entry = [show(who), defaultdict(int)]
                    report.stuck[key_who] = entry
                entry[1][signature] += 1
            grant = UNBLOCK_RE.search(body) if "(unblock:" in body else None
            if grant:
                # The granted x<n> slot and "needs it for <item>, no source" are item
                # names (bot_trade.cpp grantSupplyGap, bot_shop.cpp considerFoodGrant).
                marked, kept = protect_item_slots(body)
                for item in kept:
                    remember_words(report, item)
                reason_match = UNBLOCK_RE.search(marked)
                reason = reason_match.group(1).strip() if reason_match else grant.group(1).strip()
                label = flatten_numbers(restore_items(show(reason), kept))
                report.grant_kinds[label if label else "other"] += 1
                sample = restore_items(show(f"bots: {marked}"), kept)[:200]
                if len(report.grant_samples) < 5 and sample not in report.grant_samples:
                    report.grant_samples.append(sample)
            if family_line(body):
                note_new_families(report, body, f"{stamp:%Y-%m-%d %H}", show)
        last_bytes_read = counted.n
    return report


def _spot(report: Report, mob: str, zone: str) -> Spot:
    key = (mob, zone or "")
    row = report.spots.get(key)
    if row is None:
        row = Spot(mob=mob, zone=key[1])
        report.spots[key] = row
        if key[1]:
            note_zone_words(report, key[1])
    return row


def render(report: Report) -> str:
    lines: list[str] = [
        "freetail logpass",
        f"window: {report.start:%Y-%m-%d %H:%M:%S} .. {report.end:%Y-%m-%d %H:%M:%S}",
        f"since: {report.since_label}",
    ]
    if report.until_label:
        lines.append(f"until: {report.until_label}")
    lines.append(f"lines in window: {report.window_lines}")
    lines.append(f"bot lines: {report.line_count}")
    lines.append(f"truncated: {report.truncated}")
    lines.append(f"unparseable: {report.unparseable}")
    for prefix, count in sorted(report.unparse_shapes.items(), key=lambda item: (-item[1], item[0]))[:3]:
        lines.append(f"{count:4d}  {prefix}")
    if report.online_peak is not None:
        lines.append(f"bots online peak: {report.online_peak}")
    if report.module:
        lines.append("module: " + report.module)

    lines.append("")
    lines.append("## Errors and warnings")
    if not report.level_counts:
        lines.append("none")
    else:
        for level in LEVEL_ORDER:
            count = report.level_counts.get(level, 0)
            if count:
                lines.append(f"{count:4d}  {level}")
        if report.shapes:
            lines.append("bots:")
            ranked = sorted(report.shapes.items(), key=lambda item: (-item[1][0], item[0]))[:5]
            for key, slot in ranked:
                lines.append(f"{slot[0]:4d}  {key[:160]}")
                lines.append(f"      e.g. {slot[1][:160]}")
        if report.other_modules:
            lines.append("other modules:")
            emit_counts(lines, report.other_modules)

    lines.append("")
    lines.append("## Ticks")
    lines.append(f"minutes: {len(report.tick_avg)}")
    if report.tick_avg:
        lines.append(f"average: {sum(report.tick_avg) / len(report.tick_avg):.1f} ms")
        lines.append(f"worst: {max(report.tick_worst):.1f} ms")
    else:
        lines.append("average: n/a")
        lines.append("worst: n/a")

    lines.append("")
    lines.append("## Pulls / deaths / wipes")
    lines.append(f"pulls: {report.pulls}")
    # Diary "died in <zone>". "dies to" is by killer, not this total.
    lines.append(f"deaths: {report.deaths}")
    if report.killers:
        lines.append("by killer:")
        emit_counts(lines, report.killers)
    if report.death_zones:
        lines.append("deaths by zone:")
        emit_counts(lines, report.death_zones)
    lines.append(f"full wipes: {report.wipes}")
    if report.wipe_zones:
        lines.append("wipes by zone:")
        emit_counts(lines, report.wipe_zones)
    if report.wipe_follow:
        lines.append("wipe follow-ups:")
        emit_counts(lines, report.wipe_follow)
    lines.append(f"wipe guard: {report.wipe_guards}")
    lines.append(f"partied deaths: {report.partied}")
    lines.append("by family x zone:")
    # A wipe has no mob, so it is not a row here. Deaths on a row come from a
    # line that names the mob and the zone (a partied death, or "dies to" plus
    # a stand zone already seen). A diary death names no mob.
    shown_spots, hidden_spots = select_spots(report.spots)
    if not shown_spots:
        lines.append("none")
    else:
        for row in shown_spots:
            # Mob and zone come from the parsed slot, not from free-text deny.
            label = scrub_secrets(spot_label(row))
            # deaths includes the partied-death line. partied is that subset, not a second event.
            lines.append(
                f"{row_first(row):4d}  {label}"
                f"  pulls {row.pulls}  deaths {row_deaths(row)}  wipes {row.wipes}  partied {row.partied}"
            )
        if hidden_spots:
            extra = sum(row_first(row) for row in hidden_spots)
            lines.append(f"  ... and {len(hidden_spots)} more ({extra} lines)")

    render_levels(lines, report)

    lines.append("")
    lines.append("## Quests")
    lines.append(f"starts: {report.starts}")
    lines.append(f"trip resumes: {report.resumes}")
    lines.append(f"stops: {report.stops}")
    emit_counts(lines, report.stop_reasons)
    lines.append(f"back-offs: {report.backoffs}")
    lines.append(f"quest gate: {report.gate}")
    lines.append(f"quest gate open: {report.gate_open}")
    lines.append(f"quest group: {report.groups}")
    lines.append(f"completions: {report.completions}")
    lines.append("no path by kind:")
    emit_counts(lines, report.path_kinds)

    lines.append("")
    lines.append("## Gather / craft / fish")
    lines.append(f"gathered at: {report.gathered}")
    lines.append(f"synths: {report.synths}")
    lines.append(f"caught: {report.caught}")
    lines.append("takes up:")
    emit_counts(lines, report.takes)
    lines.append("stops:")
    emit_counts(lines, report.stop_lines)

    lines.append("")
    lines.append("## Grants and warps")
    if not report.grant_kinds:
        lines.append("none")
    else:
        emit_counts(lines, report.grant_kinds)
        for sample in report.grant_samples:
            lines.append(f"      e.g. {sample[:160]}")

    lines.append("")
    lines.append("## Stuck")
    ranked_stuck: list[tuple[int, str, str]] = []
    for _key, entry in report.stuck.items():
        label, signatures = entry
        signature, count = max(signatures.items(), key=lambda item: (item[1], item[0]))
        if count < 2:
            continue
        ranked_stuck.append((count, label, signature))
    ranked_stuck.sort(key=lambda item: (-item[0], item[1].casefold()))
    if not ranked_stuck:
        lines.append("none")
    else:
        shown_stuck = ranked_stuck[:LIST_ROWS]
        for count, who, signature in shown_stuck:
            lines.append(f"{count:4d}  {who}  {signature[:140]}")
        hidden_stuck = ranked_stuck[LIST_ROWS:]
        if hidden_stuck:
            extra = sum(count for count, _who, _signature in hidden_stuck)
            lines.append(f"  ... and {len(hidden_stuck)} more ({extra} lines)")

    render_family(lines, "Walk fallbacks", report.walks)
    render_family(lines, "Party forming and camp", report.party_form)
    render_family(lines, "Subjob errands", report.subjob)
    render_family(lines, "Road hunt", report.road)
    render_family(lines, "Hunt help", report.hunthelp)
    render_family(lines, "Rescue shard", report.shard)
    render_family(lines, "Travel services", report.travel)
    render_family(lines, "Chat guard", report.chatguard)
    render_family(lines, "Far-route probes", report.farprobe)

    if len(lines) > MAX_LINES:
        lines = lines[: MAX_LINES - 1]
        lines.append("... truncated")
    return "\n".join(lines) + "\n"


def select_spots(spots: dict[tuple[str, str], Spot]) -> tuple[list[Spot], list[Spot]]:
    # A wipe has no mob. Those counts are "wipes by zone", never an empty-name row.
    rows = [row for row in spots.values() if row.mob]
    rows.sort(key=lambda row: (-row_deaths(row), -row_first(row), spot_label(row)))
    return rows[:LIST_ROWS], rows[LIST_ROWS:]


def render_levels(lines: list[str], report: Report) -> None:
    if report.level_ups.total == 0:
        return
    lines.append("")
    lines.append("## Level-ups")
    lines.append(f"total: {report.level_ups.total}")
    if report.level_ups.hours:
        lines.append("by hour:")
        emit_counts(lines, report.level_ups.hours)
    if report.level_bands:
        lines.append("by band:")
        ranked = sorted(report.level_bands.items(), key=lambda item: int(item[0].split("-", 1)[0]))
        for label, count in ranked:
            lines.append(f"{count:4d}  {label}")


def render_family(lines: list[str], title: str, family: Family, limit: int = LIST_ROWS) -> None:
    if family.empty():
        return
    lines.append("")
    lines.append(f"## {title}")
    hours: dict[str, int] = defaultdict(int)
    for row in family.rows.values():
        for hour, count in row.hours.items():
            hours[hour] += count
    if family.rows:
        lines.append(f"total: {family.total()}")
    if hours:
        lines.append("by hour:")
        emit_counts(lines, dict(hours))
    ranked = sorted(family.rows.items(), key=lambda item: (-item[1].total, item[0]))
    for index, (label, row) in enumerate(ranked[:limit]):
        brief = hour_brief(row.hours) if index < HOUR_DETAIL else ""
        suffix = f"  {brief}" if brief else ""
        lines.append(f"{row.total:4d}  {label[:140]}{suffix}")
    hidden = ranked[limit:]
    if hidden:
        extra = sum(row.total for _label, row in hidden)
        lines.append(f"  ... and {len(hidden)} more ({extra} lines)")
    for label, row in sorted(family.notes.items()):
        brief = hour_brief(row.hours)
        suffix = f"  {brief}" if brief else ""
        lines.append(f"{label}: {row.total}{suffix}")


def emit_counts(lines: list[str], counts: dict[str, int], limit: int = LIST_ROWS) -> None:
    if not counts:
        lines.append("none")
        return
    ranked = sorted(counts.items(), key=lambda item: (-item[1], item[0]))
    for label, count in ranked[:limit]:
        lines.append(f"{count:4d}  {label[:140]}")
    hidden = ranked[limit:]
    if hidden:
        extra = sum(count for _label, count in hidden)
        lines.append(f"  ... and {len(hidden)} more ({extra} lines)")


def build_argparser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(
        description="Scrubbed digest of lsb-bots lines from a map log. Read a sample before publishing."
    )
    parser.add_argument("--log", default="log/map-server.log", help="map log (default log/map-server.log)")
    parser.add_argument("--since", default="1h", help='window start: "1h", "2h", "24h", or an ISO time')
    parser.add_argument("--until", default=None, help="window end: an ISO time (or 1h, 2h, 24h)")
    parser.add_argument("--out", default="-", help="output file, or - for stdout")
    parser.add_argument("--bot-names", default=None, help="file of bot character names, one per line")
    parser.add_argument(
        "--salt-file",
        default=None,
        help="HMAC salt file (created mode 0600 if missing; never printed). Default: ~/.freetail-logpass-salt",
    )
    parser.add_argument(
        "--self-check",
        action="store_true",
        help="exit non-zero if a name-shaped word in the digest is not allowlisted, a bot tag, or a parsed zone, mob, or item word",
    )
    parser.add_argument(
        "--print-zone-table",
        nargs="?",
        const="",
        default=None,
        metavar="ZONE_SETTINGS_SQL",
        help="print the zone id to name dict and exit. Pass zone_settings.sql to regenerate it",
    )
    return parser


def main(argv: list[str] | None = None) -> int:
    args = build_argparser().parse_args(argv)
    if args.print_zone_table is not None:
        names = ZONE_NAMES if args.print_zone_table == "" else zone_names_from_sql(Path(args.print_zone_table))
        sys.stdout.write(format_zone_table(names))
        return 0
    now = datetime.now().replace(microsecond=0)
    start, relative = parse_since(args.since, now)
    until = None
    until_label = ""
    if args.until:
        until, _until_relative = parse_since(args.until, now)
        until_label = args.until.strip()
    if until is not None:
        end = until
    else:
        end = now + timedelta(minutes=5) if relative else None
    salt_path = Path(args.salt_file) if args.salt_file else Path.home() / ".freetail-logpass-salt"
    salt = ensure_salt(salt_path)
    bot_names = load_bot_names(args.bot_names)
    report = read_report(
        Path(args.log),
        start,
        end,
        now,
        relative,
        args.since.strip(),
        until_label,
        bot_names,
        salt,
    )
    text = render(report)
    code = 0
    if args.self_check:
        leaked = self_check_digest(text, report.known)
        if leaked:
            sys.stderr.write(f"self-check: {len(leaked)} name-shaped word(s) left\n")
            for word in leaked[:20]:
                sys.stderr.write(f"self-check: {word}\n")
            code = 1
    if args.out in ("", "-"):
        sys.stdout.write(text)
    else:
        try:
            Path(args.out).write_text(text, encoding="utf-8")
        except OSError as err:
            raise SystemExit(f"cannot write output: {err.strerror}") from err
    return code


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except BrokenPipeError:
        sys.stdout = None  # type: ignore[assignment]
        raise SystemExit(0)
