# Job LC — level caps past 75

Defaults stay today's behaviour. `bots.LEVEL_CAP` is 75 and `bots.CARD_BEYOND` is false, so a bot still stops at the stored card and still stops at genkai 75. Nothing is granted. The server scripts write the new cap when the bot sends the talk, the trade, and the finish option.

## Switches

`settings/bots.lua.example` only. `settings/bots.lua` was not touched.

- `bots.LEVEL_CAP` (default 75), next to `LIMIT_BREAKS` (`settings/bots.lua.example:62`). Retail steps 75, 80, 85, 90, 95, 99. Anything else rounds down to a step. A value under 75 stays 75. Never above `main.MAX_LEVEL`.
- `bots.CARD_BEYOND` (default false), `settings/bots.lua.example:69`. After the card, the home job keeps going to `LEVEL_CAP`. The subjob stays on the card. `FRESH_START` does not force either key.

`levelCap()` is declared in `bots.h:1257` and defined in `bot_goals.cpp:926` (that file already includes the logger). Each of these is logged once per process:

- `bots: LEVEL_CAP <raw> is not a step, using <step>` (`bot_goals.cpp:946`)
- `bots: LEVEL_CAP <step> clipped to <result> (server MAX_LEVEL <m>)` (`bot_goals.cpp:970`)

Once per process, the first bot to log in, timed session or stay-up (`bot_module.cpp:3908`):

- `bots: <name> level cap <n> (server MAX_LEVEL <m>)`

## The card

`bot_pool.cpp:211` is still `card_level = LEAST(level, 75)`. That SQL was not changed. The comment at `bot_pool.cpp:450` says the planner reads `LEVEL_CAP` at runtime. `loadCard` clips the in-memory home and sub levels to `min(75, levelCap())` (`bot_goals.cpp:709`). A sub level that was derived, not stored, is derived again after that clip. Only `CARD_BEYOND` raises the home target, and only after the support path (`bot_goals.cpp:802`).

## Goal ladder

`addLevelPath` (`bot_goals.cpp:484`) still does LB1 through Maat, then stops at the target when the target is 75 or under. Above that the gates are level 75 / Limit 6, 80 / 7, 85 / 8, 90 / 9, 95 / 10, then the target. A break is added only when the target is past the cap it lifts.

`limitReady` (`bot_goals.cpp:281`) runs LB6 only when `CARD_BEYOND` is on, `LEVEL_CAP` is above 75, and the job is exactly 75 with genkai exactly 75. LB7–LB10 need the same switch, the cap above 80/85/90/95, the job above the previous cap, and genkai sitting on 80/85/90/95. An accepted LB1–LB5 stays ready. An accepted LB6–LB10 stays ready only while `CARD_BEYOND` is on (`bot_goals.cpp:291`). LB10 also counts Prelude to Puissance (quest 170) as underway (`limitQuestAccepted`). A second home path does not push the same Limit or Maat step twice (`addStep`, `bot_goals.cpp:488`).

`stepDone` treats limits 6–10 as done when genkai is at least 80, 85, 90, 95, or 99. Maat is still done at 75. Jobs above 15 still cannot take Maat, so a card on one of those jobs can stall at cap 70. That is the old Maat rule, left as it is.

## Limit breaks 6–10

`higherLimit` (`bot_mission.cpp:7630`) is called from `limitBreak` once the number is 6–10 (`bot_mission.cpp:8157`). LB1–LB5 are unchanged. The break also refuses to start when `LEVEL_CAP` is not above the cap it lifts, or when `main.MAX_LEVEL` is below the cap the script writes (`bot_mission.cpp:8148`, `kNeedCap` / `kLifts`).

Nomad Moogle is NPC 17772661 in Ru'Lude Gardens at 10.012, 2.453, 121.883 (`fillMoogle`). Talks are gated on the script's quest section. The finish option is the one the script's `onEventFinish` accepts.

| Break | Quest | What the bot sends |
| --- | --- | --- |
| 6 New Worlds Await | 133 | Option 4 for the Limit Breaker KI, then option 5 to accept. Trade 5 Kindred's Seals (1127) when merits are above 2. Finish 10135 raises the cap to 80. |
| 7 Expanding Horizons | 134 | Option 7. Trade 5 Kindred's Crests (2955), merits above 3. Finish 10136 sets 85. |
| 8 Beyond the Stars | 135 | Option 9. Trade 10 crests, merits above 4. Finish 10137 sets Prog. Then 10161 option 254 sets 90. |
| 9 Dormant Powers Dislodged | 136 | Option 11. Never option 12. Trade 1 crest plus the item in `Quest[3][136]itemWanted`. Merits above 9. Finish 10191 sets Prog. Then 10192 option 600 (inside 540–659) sets 95. |
| Prelude | 170 | Event 10194, option 0, begins it. Trade the Seasoning Stone (3541). Finish option 13 completes it and starts Beyond Infinity. Option 14 is the same and warps, so it is not sent. |
| 10 Beyond Infinity | 137 | If it was not started, option 13 starts it and does not warp. With the Soul Gem Clasp (2053), option 16 warps the leader to Horlais. The leader registers battlefield 20. After the win, event 10139 sets the cap to 99. A lost clasp comes back for 1 merit point (event 10045, update 9, then finish 9) or for 5 High Kindred's Crests (2956, event 10195, finish 0). Neither talk warps. Option 17 and the crest option 16 are not sent. Martial Mastery is not walked. |

Merits, while short (`bot_mission.cpp:7690`):

- `bots: <name> limit break <N> blocked (merits)`

That one is not an hour block. The trip is dropped, and while the reason stays `merits` the steered bot sets `goalLeveling` on the capped job (`bot_goals.cpp:1100`, and the same tick in `meritsShort`) so the exp bar can fill. The break number is `lbBlockLogged` and the job is `lbMeritJob`. A different Limit step does not camp on the old wait. If no camp row covers that job's level, the Limit step is hour-blocked with `no camp` instead. The other block lines are the same shape as LB1–LB5 (`starts limit break N`, `limit break N done (cap X)`, `limit break N blocked (reason)`).

Kindred's Seals (1127) are still only the seal roll. A seal with no mob logs `blocked (no source)` immediately. Crests and high crests try that hunt first. With ABYSSEA off, `sealMob` finds nothing and the crest falls through to the normal item fetch (`bot_mission.cpp:7418`). That fetch logs `blocked (no source)` only when it also has nowhere to look. The Seasoning Stone and the LB9 items go through the normal item hunt. Nothing is added to the bag from C++. The seal-mob cache is keyed by the item (`lbMobItem`, `bot_mission.cpp:7322`) and is reused only when `sealDrop` still matches.

Beyond Infinity waits for a party the way LB2 does. Alone, the leader logs `blocked (party)` for an hour so party forming can run. Only the party leader takes the option-16 warp. A member whose leader is already on break 10 waits, then follows. `followLimitParty` follows a leader whose break is 10 and whose trip or body is in zone 139. Quest 137 is not required for the walk. A member the server will let in (quest accepted or completed) is walked to the burning circle. Once the leader is inside and the Battlefield effect is on this bot, the function returns false so `followIn` talks the door. Anyone else stands at the door so the leader can register. The 15-minute door clock starts only once that bot is in zone 139 and within 20 yalms of the door. While a member's trip is a follow toward 139, the leader's clock stays open (`memberFollowingIn`). A follow that times out at the door drops the trip and sets `lbFollowUntil` for an hour. That does not set `lbBlockUntil` and it is not logged as that bot's limit break. A member who is actually on break 10 then takes the hour block. Dropping the limit-break trip clears the door clock. A non-leader with no follow, no battlefield, and a leader who is not on break 10 logs `blocked (party)` so Limit 10 does not stay current with no line. Inside the arena the clasp is already gone, so the bot stays on the burning-circle fact until `PBattlefield` is clear. The circle is battlefield 20, menu 20, zone 139, entry 17347120. The name is the static literal `beyond infinity`. `mayEnter` for that circle is quest 137 accepted or completed.

With GOALS off, the same gates pick a number from the live level and genkai, and LB6–LB10 also require `CARD_BEYOND` (`bot_mission.cpp:8253`).

## What still stops at 75

These were left on 75. They are the endgame, a grant, or a party-meet band, not the working cap.

- `kEndgameLevel` is 75 (`bots.h:1160`). Sky, sea, Dynamis, the hourglass, and the key alliance still want six members at 75 (`bot_eg.cpp` duty checks, `bot_hourglass.cpp:54` `kLevel`, `bot_keyalliance.cpp`).
- Endgame farm still wants level exactly 75 (`bot_eg.cpp:640`, `partyJob(..., 75, 75, 75)` at `bot_eg.cpp:652`).
- Offline catch-up still stops at 75 (`bot_pool.cpp:2002`). That path is an exp grant, and `FRESH_START` forces it off.
- Harem HNM reach stays 75 (`bot_harem.cpp:47`, camp average clamp `bot_harem.cpp:1578`).
- Merit mode in gear is the server rule: job at least 75 and the Limit Breaker key item (`bot_gear.cpp:1097`).
- Party meet bands end at Whitegate 65–75 (`bot_ai.cpp:9869`). The meet lookup stays clamped (`bot_ai.cpp:6366`, `bot_ai.cpp:9890`, `bot_ai.cpp:10003`, `bot_module.cpp:3270`, `bot_module.cpp:3321`). Camp rows for levelling do not. See Review fixes.

These two did follow `LEVEL_CAP`, because a party whose center is 80 would otherwise advertise and recruit inside a band that ends at 75:

- Looking-for-members high end (`bot_module.cpp:839`).
- Recruiting log high end, and the recruit center (`bot_module.cpp:3391`, `bot_ai.cpp:3983`).

Shop prices, coordinates, HP thresholds, craft steps, and quest numbers that happen to be 75 were left alone. `lbSlot(75)` is still LB5's done-cutscene slot, not a level.

## How to test one bot at a time

1. Set `main.MAX_LEVEL` to at least 80. Set `bots.LEVEL_CAP` to 80, `bots.CARD_BEYOND` to true, and `bots.LIMIT_BREAKS` to true. Leave `FRESH_START` and `GOALS` off for this pass. Leave every other bot logged out. With the planner off, LB6 still requires `CARD_BEYOND`.
2. Use one pool bot whose main job is an old job, level exactly 75, genkai exactly 75. The Limit Breaker key item can already be held, or the bot asks the Nomad Moogle for it (option 4). Five Kindred's Seals can already be in the bag, or the bot hunts them. Three merits can already be held. If they are not, the log line is `blocked (merits)` and the bot keeps camping that job.
3. Watch the map log for that one name. You should see `level cap 80` once for the process, then `starts limit break 6`, then either `limit break 6 done (cap 80)` or `limit break 6 blocked (...)`.
4. A second pass with `bots.LEVEL_CAP` set back to 75, or with `CARD_BEYOND` left false, same bot, prints none of the limit break 6 lines. The cap line prints again only in a new process.

`JOB_LC_TEST.json` is that one bot. Later breaks are the same shape: LB7 needs level above 75, genkai exactly 80, `LEVEL_CAP` above 80, and `CARD_BEYOND` on. Crests try the seal hunt, then the normal item fetch, and log `no source` only when that fetch also has nowhere to look. Beyond Infinity needs a second bot in the party. The leader is the one who warps and registers.

## Self-review

The first compile of this job failed in `BotModule::formParties`: that method is not inside namespace `bots`, so `levelCap()` did not resolve. It now calls `bots::levelCap()` (`bot_module.cpp:3391`).

Bugbot reviewed the uncommitted diff for this fix round. It reported one finding, and the findings validator removed it. bot-reviewer reported two Horlais bugs, both fixed: only the leader takes the option-16 warp, and a member whose leader is on break 10 waits on the 15-minute door hold instead of hour-blocking on the first tick (`bot_mission.cpp:8010`, `bot_mission.cpp:8049`). Dropping a limit-break trip clears `lbDoorAt` (`bot_mission.cpp:358`), so a later door wait does not inherit an already-expired clock.

Checked by hand: the merit wait does not hour-block, and the steered bot sets `goalLeveling` on the capped job. The Horlais wait is in the LB10 code, because the battlefield walker does not wait for a party when the circle has no registrant rules. Option 12 and Martial Mastery are not sent. (Round 2: the failed-fight merit re-entry is now sent. See below.) The stored card SQL is still `LEAST(level, 75)`. The rebuild after these fixes compiled 26 bot objects and linked `xi_map` (BUILD OK).

## Review fixes

All ten findings in `REVIEW_FINDINGS.md` were real. Defaults are unchanged: `LEVEL_CAP` 75, `CARD_BEYOND` false.

1. Ladder order (`bot_goals.cpp:795`). `buildGoals` adds the home path to the card level, then the support path, then, only when `CARD_BEYOND` is on and `levelCap()` is above the card, a second home path up to `LEVEL_CAP`. `addStep` dedupes Limit and Maat as well as Level (`bot_goals.cpp:488`), so the early gates are not pushed twice. A 75 DRK / 37 SAM card with the switch on finishes DRK through 75, then SAM to 37, then DRK from 75 to the cap.

2. Door hold (`bot_mission.cpp:8081`). The leader no longer waits at the Horlais door forever. After 15 minutes without a party mate within 30 yalms the break logs `blocked (party)`. Members follow a leader on break 10 whose body or trip is in zone 139 without requiring quest 137. Completed 137 can enter. `mayEnter` for this circle is quest 137 at accepted or completed (`bot_mission.cpp:2261`).

3. Member entry (`bot_mission.cpp:7611`). A member the server will let in is walked to the burning circle, and `followIn` talks the door once the leader is inside and the Battlefield effect is on the member. Returning true from the follow used to skip `followIn`, because `onLimitBreak` returns out of the tick. Anyone who cannot enter still stands at the door so the leader can register. A non-leader does not take the warp (`bot_mission.cpp:8010`). A non-leader already in Horlais whose leader is on break 10 uses the same 15-minute door hold (`bot_mission.cpp:8049`). A non-leader with no follow and a leader who is not on the break logs `blocked (party)`.

4. Crests (`bot_mission.cpp:7418`). Seals with no mob still log `blocked (no source)`. Crests and high crests fall through to `seekPlayerItem`. That path logs `blocked (no source)` when it also has nowhere to look.

5. Planner off (`bot_mission.cpp:8253` and `bot_goals.cpp:291`). LB6–LB10 on the unsteered path and in `limitReady`, including an already accepted quest, require `CARD_BEYOND`. With the switch off, nothing goes past the card.

6. Camps past 75. `startHeadOut` asks up to `levelCap()` instead of clamping the party to 75 (`bot_ai.cpp:3924`). Twenty-eight rows cover party levels 76–99 in `bot_camps_data.h` (the table is 65 rows) and `data/camps_curated.tsv`, from this server's normal mob templates in era zones and the ToAU zones the old rows already used. No Abyssea or Adoulin rows. A Level step at 76 or higher with no covering row, and a merit wait on break 6–10 with no covering row, logs `bots: <name> goal blocked: <goal> (no camp)` and hour-blocks (`bot_goals.cpp:916`). A row that exists but has nothing spawned retries. It does not fall back to the level-75 band.

7. Merit wait (`bot_mission.cpp:7690`, `bot_goals.cpp:1094`). The break stays current and is not hour-blocked. `goalLeveling` is set on the capped job so it camps and earns limit points. No covering camp hour-blocks that Limit step with `no camp`, and the planner can move on.

8. Uncopied card (`bot_goals.cpp:709`). Home and sub clip to `min(75, levelCap())`. Only `CARD_BEYOND` raises the home target, after the support path.

9. Seal cache (`bot_mission.cpp:7322`). `lbMobItem` is stored with the mob. A different item does not reuse it, and a reuse still has to pass `sealDrop`.

10. Cap line (`bot_module.cpp:3908`). One line per process, the first bot's name: `bots: <name> level cap <n> (server MAX_LEVEL <m>)`.

## Review fixes, round 2

All eight findings were real. Defaults are unchanged: `LEVEL_CAP` 75, `CARD_BEYOND` false. With the cap at 75, camp choice is the classic table. A first pass on this round had already fixed 1–4 and 6–8 in the tree. This pass checked each one against the code and the server scripts (`LB10_Beyond_Infinity.lua`, `LB09_2_Prelude_to_Puissance.lua`), and redid 5.

1. Arena (`bot_mission.cpp:8055`). Real: `onBattlefieldEnter` deletes key item 2053. While `PBattlefield` is set in zone 139, LB10 stays on the burning-circle fact (`beyond infinity`, slot 95) through `walkLimit`, before the clasp check, the door hold, and the win talk. Prog 1 (set by the arena's 32001 finish) is read only once the bot is outside.

2. Camps past 75, while the cap is 75. Real. `levelcapRow` (`bot_camps_data.h:27`) is every band that starts at 76 or higher. `campRowSeen` (`bot_ai.cpp:3194`) hides those rows while `levelCap()` is 75 or less. Every loop over `kCamps` checks it: `listedCamp` (`bot_ai.cpp:3202`), `bestRemoteCamp`, `localRowCovers` (`bot_ai.cpp:3340`), `pickTableCamp`, `freeSoloCamp`, `pickSoloCamp`, and `highCamp` (`bot_goals.cpp:825`). The index users (`activityCamp`, `stay.index`) only hold a row one of those picks returned, and the 28 new rows are appended after the 37 classic ones, so no classic index moved. With the cap at 75 every check sees exactly the old table. Above 75, `localRowCovers` and `listedCamp` (when given a level) still ignore a 76+ row for a party under 76, so a level-25 camp in Gusgen stays local.

3. Door clock (`bot_mission.cpp:7705`, `bot_mission.cpp:8195`). Real. A follower's 15 minutes start only in zone 139 and within 20 yalms of the door. Anywhere else the clock is cleared. While `memberFollowingIn` (`bot_mission.cpp:7552`) sees a party member on a Follow trip whose trip or body is in 139, the leader's clock is pushed to the current tick, so the 15 minutes start when that walk ends.

4. Follow timeout (`bot_mission.cpp:7723`, `bots.h:2229`). Real. The follower drops the Follow trip and sets `lbFollowUntil` for an hour. `lbBlockUntil`, `lbReason`, and the limit-break log are not touched. The cooldown is checked before the follow takes over a trip, so a bot on its own break keeps that walk. Only a bot actually on break 10 whose leader is still on it takes `blocked (party)` after that (`bot_mission.cpp:8153`).

5. Lost clasp (`bot_mission.cpp:8074`). Real. The first pass sent event 10045 option 17. That gave the clasp back, but it had two problems. It skipped the merit charge, because the script takes the point only on event update 9, and bg-wiki says re-entry costs 1 merit point or 5 High Kindred's Crests. It also warped whoever talked, which is finding 6's member-lands-first case. Now:
   - Five crests in the bag: trade at event 10195 with finish 0 (`lb10 crests`, slot 93). The script takes the crests and gives the clasp for any option. 0 does not warp (16 did).
   - ABYSSEA on and no merit point: the crest hunt (`fetch(2956, 5)`), then that trade.
   - Otherwise, the merit re-entry (`lb10 clasp`, new slot 96, `kLbFactCount` 97 at `bot_mission.cpp:98`): event 10045 with update 9 then finish 9. Update 9 spends 1 merit. Finish 9 is not 0, so it gives the clasp, and it is not a warp option (17/25/26/27). `walkLimit` and `moogleTalk` take an `update` flag that sets the trip's existing `jobUpdate` (`bot_mission.cpp:7217`, handled at `bot_mission.cpp:2857`). Every other limit-break talk passes false. The clasp talk has its own slot because `retarget` resets the trip only when the fact index changes, and slot 92 is the leader's warp talk.
   - No merit point yet: `meritsShort(bot, PChar, 10, 0)` logs `limit break 10 blocked (merits)` and camps the capped job. It does not hour-block.
   With the clasp back, the leader takes option 16 (`lb10 warp`, `bot_mission.cpp:8124`), and a member waits on its leader as before.
   LB7–LB9 have no such path: their trades need Kindred's Crests (2955), and the scripts take nothing else. With ABYSSEA off those breaks keep logging `blocked (no source)` every hour. That is correct: no crest source and no grants.

6. Prelude warp (`bot_mission.cpp:8034`, `bot_mission.cpp:8041`, `bot_mission.cpp:8051`). Real. The stone trade, the prelude finish, and the Beyond Infinity accept all send option 13. On the prelude script, 13 completes quest 170 (reward: the Soul Gem Clasp) and adds Beyond Infinity without `setPos`. Only 14, 19, 20, and 21 warp. On the Beyond Infinity "available" section, 13 begins the quest and does not warp. Option 16 is the leader's warp once the clasp is in hand.

7. Stale merits (`bot_goals.cpp:931`, `bot_goals.cpp:1110`). Real. `meritsShort` stores the break in `lbBlockLogged` and the job in `lbMeritJob` (`bots.h:2230`). `chooseGoal` and `prepareGoals` turn on the camp only when the current Limit step is that break on that job. Every exit (`walkLimit`, `noteLimitBlock`, `noteLimitDone`, a met merit count) clears `lbMeritJob`.

8. Recruit band (`bot_module.cpp:839`, `bot_module.cpp:3394`). Real, pre-existing. The center is clamped to `levelCap()` before the spread is applied, and the high end is never below the low end. A leader at 90 with `LEVEL_CAP` 75 and spread 5 advertises 70-75. A center already inside the cap is unchanged.

Checked and left alone: `levelCap()` now runs once per camp row in those loops. `settings::get` reads a per-thread cache that a reload invalidates (`settings.h:174`), so no extra cache was added.

## Self-review, round 2

Bugbot found no bugs. bot-reviewer found two, both fixed.

The ladder was built once per login (`goalReady`). A settings reload left `LEVEL_CAP` and `CARD_BEYOND` stale, so a live bot kept the old list. `prepareGoals` now rebuilds when `settings::detail::generation` changes (`bot_goals.cpp`, `goalGen` on the bot) and prints the list again.

`listedCamp` with the cap above 75 treated a zone whose only row is 76+ as a camp handoff. A level-25 member in Gusgen waited out the leader-away window instead of leaving. The arrival check and the remote-party log pass the character's level. A 76+ row does not list the zone for a character under 76 (`bot_ai.cpp` `listedCamp`). With `LEVEL_CAP` 75 those rows stay hidden, so the old arrival check is unchanged.

Second pass on the lost-clasp rework (two diff reviews by hand, no Bugbot or bot-reviewer in this run):

- A `jobUpdate` left on after the merit talk could send an update on a later limit-break event that does not go through `walkLimit`, such as a door or follow path. `armLimit` now clears it (`bot_mission.cpp:7204`), and `walkLimit` sets it again right after, so only slot 96 sends one.
- Update 9 spends the merit before finish 9 is sent. With exactly one merit, a `meritsShort` check between the two would see 0 and drop the trip. That can't happen: while `isInEvent`, `think` returns from the event branch (`bot_ai.cpp:13856`) before `onLimitBreak`. The order is talk, then update on the next tick, then finish on the one after. If the event is cut off after the update, `jobUpdated` stays set, and the retry on the same trip sends only the finish, so the point is not charged twice.
- Rebuilt after both edits: BUILD OK, 26 bot objects.
