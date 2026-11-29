# Job HH: hunt members answer a player's call for help in shout or say (2026-11-28)

The owner, playing on the test server, shouted for help farming **Valkurm Emperor** in Valkurm Dunes, and nobody came: **"if there's a hunt member in a zone and a player asks for help in shout or say they should help"**.

Log (sync16):
```
22:25:15 bots: Popobeto may reply to Cocien (shout) by optional (respond:2491)
22:25:15 bots: Popobeto passes on an optional reply to Cocien (ask:1380)
```
The chat path classified it as optional chat and dropped it; nothing in the code turns a help request into action. Also, all day:
```
bots: Geoffroy wants Emperor Hairpin, no player source yet (no vendor, can't craft, no gather, no drop) (noteNoSource:11461)
```
Valkurm Emperor (a lottery NM in Valkurm Dunes, spawned from Crawler placeholders) drops Emperor Hairpin, so the drop index misses NM and lottery-NM drops (check `data/zones/valkurm_dunes/mobs.yaml` and the NM spawn rules in the server's data and `scripts/zones/Valkurm_Dunes/mobs/`).

## Fix
1. **Read help requests:** a real player's `/say`, `/shout` or `/yell` (and a tell to a bot) asking for help: "help farm Valkurm Emperor", "anyone help with Leaping Lizzy?", "need help killing X", "lf help NM". Parse the target (NM name, mob, or "this"), the zone, and the ask. Use plain pattern matching first; the chat model only as a fallback. Not every line with "help" (no "help me find the guild", no idle chat).
2. **Who answers:** a **hunt member** (the Harem hunt crew, HAREM bots, and other city-group members whose next event isn't now) in the same zone, or for a shout in a neighbouring zone, who's free (not in an event, a mission cutscene, a real player's party already, or mid-fight), alive, and of a useful level (the NM's level or above, or within the band for a lottery NM). One to three helpers, not a crowd. If none fits, one bot may answer "sorry, no one around" (once).
3. **What they do:** a tell or say back ("I can help with Valkurm Emperor, inviting you" or "on my way"), then party with the player (the player leads if already in a party; otherwise the bot invites), walk there with the normal movement, and **camp the placeholders with the player**: kill PHs, wait for the pop, fight the NM with the player. The player gets the drop: bots pass everything the player could want, and lot nothing from the NM while the player is in the pool. They stay until the player says "thanks", "done", leaves the party, or 90 minutes pass; then they say goodbye and leave the party politely.
4. **Real players first:** they never claim the NM or a PH another real player is camping; they never pull away a real player's other party members.
5. **The drop index:** NM and lottery-NM drops count as a drop source (with the NM, its zone and its placeholders), so "no drop" stops for Emperor Hairpin and the like. A bot that wants such an item may camp the NM itself, but never when a real player is already camping it.
6. **Switch:** `HUNT_HELP` (default **false** in `settings/bots.lua.example`, documented in `BOTS_GUIDE.md`). The drop-index fix is a bug fix and has no switch.
7. Don't touch party forming in `askSeekers`, the camp bands (job PB2), Harem party fight logic (job HP), or the event schedule (job ES), all running now. If you need a hook in those, keep it to a small function call and note it.

Write `JOB_HH_NOTES.md`: the request parser (patterns and examples), who's picked and why, each change with `file:line`, the drop-index cause and fix, and a test (a real player shouts "help farm Valkurm Emperor" in Valkurm; a hunt member there tells back, invites, walks to a PH, and fights).
House rules apply: `build_worktree` until BUILD OK, then both self-reviews.
