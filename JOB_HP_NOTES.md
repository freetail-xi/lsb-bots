# Job HP notes: a Harem party with a real player in it didn't fight and didn't move

Grok's first pass was cut off by the Cursor usage limit. Claude finished it after a review (2026-11-29).

## Cause
`bot_ai.cpp` think: `haremHunt` was true for any Harem bot in a party (`haremNmOn() && bot.haremBot && PChar->PParty != nullptr`). So a Harem leader with a real player went down `haremSteer` (the NM hunt), and the normal camp, fight and assist code (`!haremHunt` guards) was skipped. Members only fought a mob already swinging at someone in the party (`haremAttacked`), not the mob the player had just engaged. That's "they just watched it".

## Changes
- `haremHunt` and `haremCamp` are false while `withPlayer`: the NM hunt is for all-bot Harem parties only.
- `combatTarget`: a mob a real member is engaged on comes first. An attack order (`focusTarget`) on another mob is kept; a Harem hunt focus is cleared while a player is in the party.
- `partyFight` (the party's fight is a mob on a party member, or the real member's target) is used by the recruit yank, the walk yield and `haremAttacked`, so a walk never leaves the player's fight.
- A Harem party with a player runs ordinary camps like a pool party. A head-out the player asked for is kept; a hunt-driven walk isn't.
- A Harem leader with a player and no camp follows the player. If the player is in the zone but dead or in a cutscene, it stands with them; if the player isn't loaded here (zoning, another map), it waits. "Stay" stands.
- Removed from Grok's draft: canned "stuck"/"leave party" chat replies (they fired on unrelated lines, such as "i have to leave party in 10 min"), the "doing" line in the chat prompt, and a walk to the home city. Chat is on the back burner.

## Not here
- The tell naming the leader's zone ("east ronfaure") while the player was in West: that's the `askSeekers` zone gate, which job PB2 covers (stricter player-zone gate).

## Test
A real player joins a level-10 Harem party (`HAREM`, `HAREM_NM` on) and engages a mob. The bots engage the same mob within about 2 seconds and follow the player between fights. The log shows "bots: <leader> follows <player> (no hunt, no camp)" once, and no NM hunt or head-out lines while the player is in the party.
