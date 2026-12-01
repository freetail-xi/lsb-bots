# JOB PS notes

No new settings. All three items are bug fixes. `settings/bots.lua` was not edited.

## 1. Linkshell session ids

The only pearl bind is `equipPearl` (`bot_linkshell.cpp:100`). Wanderers, Keystone, Yamato, Famiglia, Harem, Sage, and `retryCohortPearl` all go through it. It already calls `linkshell::AddOnlineMember` before `bindEquip`, and `DelOnlineMember` if the bind fails. `addLinkpearl` is called with equip false, so Lua does not bind a pearl on its own. The gear plan is 16 slots and does not include `SLOT_LINK1` (`0x10`), so a gear unequip does not take a pearl off.

`AddMember` (`server-sg` `linkshell.cpp`, not edited) writes one session column, and returns without writing when that character is already in the shell's online list. The login copy ran at the start of `enterZone`, before `bot.session->PChar = std::move(PChar)`. On a zone change that move destroys the previous character. `CCharEntity::~CCharEntity` calls `DelMember`, which sets `linkshellid1/2` back to 0. The next upkeep then saw a cache hit and left `/sea` at 0. That is the post-login gap (210 wearing a pearl, 164 with a session id on the test server).

`syncSessionLinkshells` (`bot_linkshell.cpp:239`) writes both slots and both ranks in one UPDATE. It skips the write when the cached ids and ranks are unchanged. `enterZone` calls it with force after the move (`bot_module.cpp:4238`), so the destructor cannot wipe the row, including when the pearls match the previous write. `equipPearl` calls it after a successful bind and after the failed-bind unbind (`bot_linkshell.cpp:112` and `:116`). `linkshellUpkeep` calls it once per 30 second pass (`bot_linkshell.cpp:663`) so a pearl already worn, whose session was cleared, is written without waiting for another equip. A slot that holds a linkshell item but has no `PLinkshell` is joined with `AddOnlineMember` first (`alignLinkshellSlot`); if `AddMember` returns early, the pointer is set from `GetLinkshell`. Pool characters only (`isPoolChar`). A real player's row is not touched.

The first non-force call that sees a pearl logs once per bot, for the life of the process: `bots: NAME linkshell session 6/0`. Later equips update the row and do not log again.

Still missing after this is running: none of the online bots whose pearl is equipped or whose `PLinkshell` is set, once the next upkeep has run (30 seconds) or they have zoned. A pearl that is only in the inventory is not a worn pearl, so the session id stays 0. A shell that fails to load leaves that slot at 0. An offline bot has no session row until the next `enterZone`.

## 2. Always-online bots and an empty server

No code change. The three login blocks are already gated on `wanted`, the same condition as the pool:

- Sages: `bot_module.cpp:1516` (`loginSage`)
- Pilots: `bot_module.cpp:1525` (`bots: pilot NAME logs in` at `:1532`)
- Shell leaders: `bot_module.cpp:1539` (`bots: shell leader NAME logs in` at `:1546`)

`wanted` (`bot_module.cpp:1355`) is `KEEP_ONLINE`, or a real player seen within `kPresenceInterval` (5 seconds) plus `LOGOUT_GRACE`. The empty-server logout (`bot_module.cpp:1458`) queues every online bot, including Sages, pilots, and leaders, with `LogoutWhy::Empty`. `classifyLogout` for Empty (`bot_module.cpp:4604`) runs that logout when `drainTarget_` is 0. It does not exempt those three. The over-cap drop (`bot_module.cpp:1489`) and the rotation do exempt them, and both run only while `wanted` is true.

What started the ticks on the sync32 boot: `KEEP_ONLINE = true` in the test server's `settings/bots.lua` (line 144, "Test servers: keep the pool logged in with no real player on"). Map init was `[11/30/26 01:07:31]`. The first bot tick was `[11/30/26 01:08:03]`, and in that same second Adanne logged in as a pilot (`tick:1532`) and Akichi as a shell leader (`tick:1546`). Ddd's headless client retried from 01:03 and did not zone in until `[11/30/26 01:11:25]` (`Player <Ddd> logging in to zone <230>`). Ddd was not online when the ticks started. With `KEEP_ONLINE` true, `wanted` stays true, so `LogoutWhy::Empty` does not run. That is the setting. `keepOnline` is a `static const` read once (`bot_module.cpp:1354`); a settings reload does not update it. Left as it was.

## 3. Seeking (town) that stood in the field

`runSeeking` (`bot_ai.cpp:8155`) calls `goToSpot` when the bot is outside a city and the spot is in another zone or far away. `goToSpot` (`bot_ai.cpp:6284`) returned false while a hop-cap hold was active, and did not call `routeFree`. `runSeeking` treated that false as failure, cleared `activitySpot`, and left Seeking up. The bot then stood until `kActivityFor` (30 minutes) and logged `stops seeking: time`, with no zone-line line and no route-failed line.

On the Nov 29 log that is Popobe in South Gustaberg (`takes up seeking (town) at Bastok Markets` at 00:12, `stops seeking: time` at 00:42), and the same shape for Vermund, Helane, Lorienne, Fayette, Rosia, Krogan, and others. The level-5 case no longer starts: seeking weight is 0 under level 10. After the sync32 start, the field stands of that shape were not in the log. The 10+ path can still set a spot in another zone.

`goToSpot` now returns true during a hop-cap hold, which matches its comment (true means still on the way; false means standing on the spot, or the zone is not loaded). The walk is still `routeFree` / `routeToZone` when `MOVE_FREE` is on, or the existing `travel()` when it is off. No new path. If `goToSpot` returns false and the bot is still in the other zone, `runSeeking` calls `stopActivity` with `no route` (`bot_ai.cpp:8172`) instead of clearing the spot and waiting out the timer. Same-zone arrival does not stop the activity.

Empty-zone idle does not stop Seeking, and it does not run while `activityOwns` is true. It was not the reason those bots stood. The starter yank (`goes to X to level`) pulls a bot under `SOLO_BELOW` back out of town after they have already arrived. It does not apply at level 10 or above. `soloOutsideGather` still refuses a nation-town spot for many bots at or above `SOLO_BELOW`, so `startSeeking` logs `staying put` and does not set a cross-zone spot. That path was left alone. Party meet still stops Seeking with `party`.

## What could not be verified

The test server was not restarted on this build, and the client was not launched. The 210/164 counts are the ones in the job; the live database was not queried again. The Nov 29 stands and the sync32 boot order are from `map-server.log` and the ddd-stay journal on the test host. A seeking walk and an empty-server logout (`KEEP_ONLINE` false) were not watched live. `KEEP_ONLINE` is true on that server, so Empty does not run there.

## Check

From the server log, not a client script. `JOB_PS_TEST.json` waits for the linkshell line. Seeking and the empty logout are not something a client can set up on the current test server.

- `bots: NAME linkshell session ID/ID` once per bot, the first time after `enterZone`, when a pearl is worn. Slot 2 empty looks like `6/0`.
- `bots: NAME takes up seeking (town) at ZONE`, then either a zone-line walk (`bots: NAME walks to zone line ...`) or `bots: NAME stops seeking: no route`. Not a 30 minute stand that ends only with `stops seeking: time`.
- `bots: pilot NAME logs in`, `bots: shell leader NAME logs in`, and `bots: sage NAME logs in at ZONE` only while `wanted` is true. With `KEEP_ONLINE` false and no real player, those lines should not appear, and Sages, pilots, and leaders are in the Empty logout with everyone else.

## Self-review

Bugbot, on the uncommitted diff: no bugs.

bot-reviewer: one real finding. The session write ran before `bot.session->PChar = std::move(PChar)`, so the old character's destructor cleared `linkshellid1/2` after the write, and the cache then skipped the repair. Fixed by moving the call to after that move and forcing the write on every `enterZone`. The `isPoolChar` guard, the unchanged-id skip on later upkeep, the one log line, the hop-hold return, and `stops seeking: no route` were checked and left as they are. No `stand` local, no `optional` compared with `nullptr`, no missing include, no dangling pointer, no real-player row, no party leave.

Rebuilt after that fix: `BUILD OK (lsb-bots-job-ps): 33 bot objects compiled`. `bot_linkshell.cpp`, `bot_ai.cpp`, and `bot_module.cpp` compiled, and `xi_map` linked, with no `error:` lines.
