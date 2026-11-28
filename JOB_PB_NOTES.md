# Job PB notes

A level 10 bot no longer opens a party in a starting zone. Party camps start at Valkurm Dunes at level 10. A bot who wants a party walks to that band's gathering spot first, and only invites from there. Below 10 is unchanged: solo in the starting area, and no full party built there.

No new switch. `settings/bots.lua` was not edited. This tree was not compiled. The client was not launched.

## Party bands

La Theine (102), Konschtat (108) and Tahrongi (117) are not party camps. They are solo rows (6–15) for a level 10–11 bot when Valkurm already has a party. `partyCampZone` skips them, and `pickTableCamp` and the `findCamps` fallback both use that, so a party is not sent there or to a starting zone.

Targets are the lists already on each row. Only `lo`/`hi` moved, except the three plateau rows, which are gone. A level only picks a row when a listed mob is alive at that level +1..+5, so a band that sits above the mobs on the row is simply not chosen.

Sources:

- [Party Areas and Levels](https://ffxi.gamerescape.com/wiki/Party_Areas_and_Levels) (FFXIclopedia, the classic page). Parties start at 10, usually Valkurm. Dunes mobs 9–19, and people leave for Qufim around 18. Buburimu 12–19. Qufim about 20–25. Yuhtunga 24–31. Garlaige from 32. Crawlers' Nest from the mid-30s, then again 40–50. Boyahda and Kuftal in the 50s.
- [Camps for Experience Points Parties](https://classicffxi.fandom.com/wiki/Camps_for_Experience_Points_Parties). Valkurm 10–13 lizards, 13–16 flies, 15–19 beaches (move to Qufim at 18). Qufim worms 18–22, greater pugils 21–24.
- [Camping Guide](https://ffxi.gamerescape.com/wiki/Camping_Guide) for the 50–75 standard camps (Boyahda spiders 50–53, Kuftal crabs 52–55, Whitegate-era ToAU from the mid-60s).
- BG-Wiki [Fantastic EXPs](https://www.bg-wiki.com/ffxi/Fantastic_EXPs_and_Where_to_Find_Them) is the current trust guide (dunes listed 12–25, Crawlers' Nest 32–42). The bands below follow the classic party pages, which match "Valkurm 10–18, then Qufim".

| Zone | Was | Now | Why |
| --- | --- | --- | --- |
| La Theine, Konschtat, Tahrongi | 6–15 | 6–15, solo only | Not a party camp. Still a solo camp when the dunes are taken |
| Valkurm Dunes (103) | 11–20 | 10–18 | First party camp. Classic beaches hold to about 18, then Qufim |
| Buburimu (118) | 10–19 | 12–19 | The Mhaura-side dunes, not the level-10 start |
| Jugner, Pashhow, Meriphataud | 13–22 | 18–25 | After the dunes, with Qufim. Batallia Downs is not a row in this table; Jugner is the Ronfaure-side forest |
| Qufim (126) | 21–30 | 18–25 | Worms from 18, gigas drop off around 24–25 |
| Korroloka (173) | 18–27 | 20–27 | The tunnel after the dunes, not instead of them |
| Yuhtunga (123) | 27–36 | 24–33 | Party Areas 24–31 |
| Yhoator (124) | 30–39 | 27–36 | Party Areas from 27 |
| Crawlers' Nest (197) | 35–44 | 32–44 | Entrance parties from the low 30s |
| Garlaige (200) | 35–44 | 32–44 | Entrance beetles from 32 |
| Onzozo (213), Eldieme (195) | 41–50 | 40–50 | The 40s dungeon band |
| Kuftal (174) | 59–68 | 52–62 | Crabs from 52, deinonychus toward 60 |
| Ifrit's Cauldron (205) | 57–66 | 55–66 | |
| Boyahda Tree (153) | 55–64 | 50–60 | Bark spiders from 50 |
| Cape Teriggan (113) | 57–66 | 55–65 | |
| Uleguerand (5) | 61–70 | 60–70 | |
| Wajaom (51) | 58–67 | 55–65 | Lesser colibri from the mid-50s |
| Caedarva (79) | 58–67 | 55–67 | Marsh murre from 55 |
| Zhayolm (61), Aydeewa (68), Halvung (62) | 66–75 | 65–75 | |
| Lufaise (24) | 74–83 | 70–75 | A 75 party never matched a row that started at 74 and ran past the cap |

Left as they were, already inside those pages or fitted to the mobs on the row: Bibiki 28–37, Eastern Altepa 30–39, Attohwa 31–40, Zi'Tah 35–44, Sea Serpent Grotto 37–46, Western Altepa 40–49, Gustav 40–48, Bostaunieux 51–60, Quicksand 56–65, Bhaflau 61–70. Gustav and Quicksand stay on the mob-fitted window; the classic pages also list higher camps in those zones whose mobs are not this row's targets.

`data/camps_curated.tsv` has the same bands. `source` `solo` marks the three plateaus, and the header keeps those rows. `tools/build_camps.py` emits `solo` and does not widen a band past the curated `lo`/`hi`. It does not overwrite `bot_camps_data.h` unless passed `--write`, because a write recomputes `lo`/`hi` and the target strings. The header bands and the plateau target lists are hand-maintained.

## Where a party forms

A pool bot at 10 or above does not recruit where it is standing. It goes to the town for its band, unless it is already in that town or in one of the entrance zones. Windurst at 12–17 uses Mhaura instead of Selbina, unless it is already in Selbina or Valkurm. From 18 up, the highest band that contains the level wins, so 18 leaves the dunes for Jeuno.

| Levels | Town (stand) | Entrance zones |
| --- | --- | --- |
| 10–18 | Selbina (248), Valgeir at (57.496, -15.273, 20.229). `selbina/npcs.yaml` | Valkurm Dunes (103). The Selbina line is `selbina/zone.yaml` `z6w0` |
| 12–18, Windurst | Mhaura (249), Pikini-Mikini at (-47.161, -4.096, 35.298) | Buburimu Peninsula (118) |
| 18–31 | Lower Jeuno (245), auction counter at (-16.089, -0.101, -32.041). `lower_jeuno/npcs.yaml` 17780847 | Qufim Island (126). Port Jeuno line `qufim_island/zone.yaml` `z3i0` |
| 32–49 | Lower Jeuno, same stand | Crawlers' Nest (197) and Garlaige Citadel (200) |
| 50–64 | Lower Jeuno, same stand | Jeuno only |
| 65–75 | Aht Urhgan Whitegate (50), auction counter at (-137.709, -6.999, 73.858) | Whitegate only |

Stands are NPCs inside the town, not the zone line, so a bot is not dropped on the boundary. The entrance counts as the whole zone: a bot already in Valkurm can recruit there, and does not walk back to Selbina first.

Invites:

- Another bot, only if it is in the town, in an entrance zone, or already walking to one of those. Not a bot idling in West Ronfaure.
- A real player on the seek flag, only if they are in the town, an entrance zone, or (once the party has picked a camp) the camp zone.
- A real player who asks in chat is still invited. That path was not gated.

Keystone, Yamato, and Famiglia still meet in their own city and can still invite an idle bot from another zone.

Below 10, `SOLO_BELOW` still keeps them out of `formParties`. They solo in the starting area. A real player's invite is still accepted. Nothing new builds a duo.

## Travel

With `MOVE_MISSIONS` on (or `FRESH_START`, which forces that walk), the trip to the gathering town is `routeToZone`, the same walker missions use. With that movement off, it is `travel()`, the same instant zone change a recruit yank already used. A walk that comes back `Failed` uses that instant change once, so a missing path does not leave the bot unable to form a party. The walker's own stuck fallback is unchanged.

One line when the destination is chosen: `bots: <name> heads to <zone> to form a party (level N)`.

A bot who is invited while still walking is brought to the leader by the existing recruit zone change. The gather walk is dropped first so the two do not both zone them.

## What changed

- `bot_camps_data.h:1-5` — bands are the party ranges above, and the file is hand-maintained. `bot_camps_data.h:22` — 37 rows. The three plateau rows are solo only (6–15). Parties skip zones 102, 108, and 117.
- `data/camps_curated.tsv:1-41` — the same bands. `solo` on the three plateaus.
- `tools/build_camps.py` — a `solo` row is emitted. The band stays inside the curated window. The script writes `bot_camps_data.h` only with `--write`.
- `bots.h:890` — `partyMeet`, the town the bot is walking to.
- `bots.h:1068-1070` — `meetTown`, `meetDoor`, `meetDoor2` on the recruit row.
- `bots.h:1704-1717` — `PartyMeet`, `partyMeetFor`, `partyMeetZone`, `setPartyMeet`, `clearPartyMeet`.
- `bot_ai.cpp:6` — includes `bot_route.h`.
- `bot_ai.cpp:1581-1588` — `partyCampZone` refuses starting areas and zones 102, 108, 117.
- `bot_ai.cpp:1596` — `pickPartyCamp` uses that. `bot_ai.cpp:1896` — `pickTableCamp` uses that.
- `bot_ai.cpp:4415-4416` — the solo comment. A fresh job under 10 still stays in a starting area.
- `bot_ai.cpp:6070-6212` — the gathering table (`6085`), `partyMeetFor` (`6110`), `setPartyMeet` (`6160`), `clearPartyMeet` (`6181`). `beginRecruit` (`6191-6212`) stores the three zones from the leader's level and nation.
- `bot_ai.cpp:7511-7556` — `onPartyMeet`. Walks when movement is on, `travel()` when it is off.
- `bot_ai.cpp:8716` — a recruit yank clears the gather walk before it zones.
- `bot_ai.cpp:8765-8768` — `think` takes the gather walk, including in an empty zone. `bot_ai.cpp:8773` — that walk is not frozen by the idle return.
- `bot_module.cpp:1465-1467` — the recruit comment.
- `bot_module.cpp:1766-1779` — a pool party's cross-zone invite is only the gathering zones, or a bot walking there. Cohort parties keep the old idle-bot invite.
- `bot_module.cpp:1876-1896` — a pool bot not already at the spot is sent there and is not seeded into a party. A fish, craft, farm, bazaar, auction, or shop trip is left alone.
- `bot_module.cpp:2122-2138` — a seek-flag player is invited only from the gathering zones or the camp zone.

## What to look for

`BOT_PARTIES` on, `SOLO_BELOW` 10, one real player in West Ronfaure, a level 10 bot in that zone.

1. The bot does not invite the player. The log is `heads to Selbina to form a party (level 10)`, not `recruiting ... in zone West Ronfaure`.
2. With `MOVE_MISSIONS` on, that trip is a zone-line walk. With it off, the bot is in Selbina on the next tick.
3. Once it is in Selbina, or already standing in Valkurm, the recruiting line names that zone. With `MOVE_MISSIONS` on, the bot walks to the Valgeir stand before that line; the zone line is not where it stops. A seek-flag player still in West Ronfaure is not invited. The same player in Selbina or Valkurm is. A player who says they want a party is still invited.
4. A second level 10 bot in Ronfaure is invited only after it is walking to Selbina or already there. A bot under 10 is not invited and stays in the starting area.
5. A full party of level 10 logs a camp in Valkurm (table 10–18), not La Theine, Konschtat, or Tahrongi. A level 18 party can log Qufim (18–25) or Jugner (18–25). It does not log a 6–15 plateau.

## Assumptions

- This tree was not compiled, and the client was not launched. `position_t`'s constructor is not `constexpr`, so the gathering table is a plain `const` array.
- Valgeir, Pikini-Mikini, and the two auction counters are standing NPCs in the current `server-ref` yaml. Their spots were not walked.
- Entrance zones are the whole zone, not a radius around the zone line. A party can start anywhere in Valkurm.
- `routeToZone` returning `Failed` falls back to `travel()`. A stuck walk still uses the walker's own fallback before that.
- Cohort parties do not use this table. A farm party's `beginRecruit` stores meet zones and then ignores them, because `formParties` still skips `farm`.
- Batallia Downs was not added. The table has Jugner for that step, and there is no curated target list for Batallia.
- Solo under `SOLO_BELOW` does not read the camp table, so a level 7 bot stays in a starting area. A level 10–11 solo reads the plateau rows when Valkurm is taken. A pool bot who is gathering does not start a solo or seeking trip outside the gathering zones.

## Review fixes

- `bot_module.cpp` gathering cluster: fixed. A pool cluster in a gathering town or entrance is seeded with no real player in that zone. Any other pool zone still waits for one.
- `bot_module.cpp` seek-flag zone check: fixed. The zone gate applies only to a pool party that has a recruit row. Cohort parties, and a pool party with no recruit row, invite with no zone check.
- `bot_ai.cpp` `onPartyMeet` busy: fixed. A shop, fish, craft, auction, bazaar, farm, or gather trip is left alone. A stale `partyMeet` on a citizen, mission, hourglass, bag, farm, or follow is cleared, so the empty-zone idle applies. A mission, hourglass, or bag clear does not call `endRoute`.
- `bot_module.cpp` solo loop: fixed. A pool bot at party level does not start solo or seeking outside its gathering zones, so the gather walk does not cancel that trip and start it again.
- `bot_ai.cpp` meet zones after head-out: fixed. `startHeadOut` recomputes `meetTown`, `meetDoor`, and `meetDoor2` from the new center and camp zone.
- `bot_camps_data.h` level 10–11 solo: fixed. La Theine, Konschtat, and Tahrongi are solo rows again (6–15). `partyCampZone` still skips them for parties.
- `bot_ai.cpp` split-mode gather: fixed. A gather town this process does not run is not `travel()`'d. `partyMeet` is cleared and not set again while the town stays remote.
- `bot_ai.cpp` zone-line arrival: fixed. In the town, `partyMeet` stays set until the bot is within 5 yalms of the stand, and `formParties` does not clear it at the zone line.
- `bot_module.cpp` level 18 band: fixed. `partyMeetFor` keeps the current zone only when that zone's band is the highest one for the level, so an 18 in Selbina or Valkurm goes to Jeuno.
- `bot_camps_data.h` hand edit: fixed. The header says it is hand-maintained. `tools/build_camps.py` writes it only with `--write`, and a write keeps `solo` rows.
