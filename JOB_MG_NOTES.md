# Job MG notes

Party casting is coordinated in this worktree. `settings/bots.lua` was not touched. `HEALER_MP_RESERVE_PCT` is in `settings/bots.lua.example` (line 41) and read by `healerMpReserve()` in `bots.h` (lines 1381-1386); a missing key stays 20. Nothing was compiled here and the game was not launched. Every cast is still the same client packet as before.

## Overwrite and stacking (server, read only)

Landed effects go through `CStatusEffectContainer::CanGainStatusEffect` and, if that says yes, `OverwriteStatusEffect` (`src/map/status_effect_container.cpp:477-508`). The default when a row does not set `overwrite` is equal-or-higher (`status_effect_container.cpp:89`, applied at `413-419`). Higher means the new tier must be strictly greater when both tiers are non-zero, otherwise the new power must be greater (`421-427`). `OverwriteStatusEffect` (`443-467`) then deletes the same id, the row's `remove` id, and the row's `negative` id.

**Dia and Bio do not stack, and Bio does not always overwrite Dia.** The spell scripts decide, by tier, before they call `addStatusEffect`. A new one deletes the other only when its tier is strictly higher.

| Spell | Tier | Script |
| --- | --- | --- |
| Dia, Diaga | 1 | `scripts/actions/spells/white/dia.lua:14-25`, `diaga.lua:14-25` |
| Bio | 2 | `scripts/actions/spells/black/bio.lua:14-29` |
| Dia II, Diaga II | 3 | `dia_ii.lua:14-25`, `diaga_ii.lua:14` |
| Bio II | 4 | `bio_ii.lua:14-29` |
| Dia III, Diaga III | 5 | `dia_iii.lua:14` |
| Bio III | 6 | `bio_iii.lua:14` |
| Dia IV, Diaga IV | 7 | `dia_iv.lua:14` |
| Bio IV | 8 | `bio_iv.lua:14` |
| Dia V, Diaga V | 9 | `dia_v.lua:14` |
| Bio V | 10 | `bio_v.lua:14` |

Dia I checks Bio and only deletes it when Bio's tier is under 1, which never happens, so Dia I does not remove Bio. Bio I (tier 2) deletes Dia only when Dia's tier is under 2, so it removes Dia I and leaves Dia II. The yaml agrees they are opponents: Dia's `negative` is Dia and Bio's `negative` is Dia, both `overwrite: higher` (`data/status_effects.yaml:1294-1314`). The script is what actually crosses the two ids; the container then drops the negative on the way in (`status_effect_container.cpp:374-395` and `462-467`).

**Same-effect tiers**

- Slow, Paralyze, Blind, Gravity (effect Weight): `overwrite: higher` (`status_effects.yaml:148-171`, `53-73`). Tiers in `scripts/globals/spells/enfeebling_spell.lua`: Slow 3, Slow II 7, Slowga 8 (lines 92-94); Paralyze 1, Paralyze II 3, Paralyga 2 (86-88); Blind 1, Blind II 3, Blindga 2 (27-29); Gravity 1, Gravity II 2 (45-46). A weaker tier does not replace a stronger one.
- Poison, Silence, Addle, Bind: `overwrite: never` (`status_effects.yaml:42-51`, `75-84`, `251-261`, `136-146`). A higher tier does not replace what is already on. Poison II does not overwrite Poison.
- Elemental DoTs are six effects in a ring, not one stack. Burn blocks on Drown and removes Frost; Frost blocks on Burn and removes Choke; Choke blocks on Frost and removes Rasp; Rasp blocks on Choke and removes Shock; Shock blocks on Rasp and removes Drown; Drown blocks on Shock and removes Burn (`status_effects.yaml:1228-1292`). Burn and Shock can both sit. The party still treats the six as one slot unless a standing keep-up named one of them, so two bots don't layer DoTs.

**Buffs.** Protect, Shell, Haste, Refresh, and Regen set no `overwrite`, so they use equal-or-higher (`status_effect_container.cpp:89`). A second caster of the same tier refreshes the first one's buff. That is the waste the claim stops. Haste's `negative` is Slow and Slow's is Haste (`status_effects.yaml:161-171`, `336-344`); that pair is not what two haste casters do to each other.

## What changed

All of it is in `bot_combat.cpp`. `tryCast` is still the only way a spell is sent.

**One claim per party.** `castClaims` is keyed by party id, target, and effect family. A debuff claim lasts 6 seconds (`kClaimHold`), long enough for the cast to land. A cure claim lasts the spell's cast time plus one second (`kCureHold`), and a waltz claim lasts the ability's cast and animation plus that same second. Entries are dropped once the map passes 64 and the time is up. The same check reads a party member's current `CMagicState`, so a cast already in the air counts too, including a cure. Dia and Bio share a family. The six elemental DoTs share a family. Poison and Poisonga share Poison.

**Debuffs.** Before Dia, Bio, Slow, Paralyze, Blind, Silence, Gravity, Poison, Addle, Bind, an elemental DoT, Elegy, or Requiem, the bot reads the mob's effect container. On its own it skips when any tier of that family is already on: the cheap tier already did the job, and a stronger one would only spend more MP. `keep_up` may still raise a weaker tier to the tier it was told to keep, and it will not cast one the server would refuse (equal or higher already on, or `overwrite: never`). A spell `enfeeble` does not have a family for (Sleep, Distract, Break) is not recast while its effect is still on. The ladder it picks for itself is cheapest first (`castCheapest`). A pull opens with Dia, then Dia II. A skip logs at most once per 30 seconds per bot, family, and target, and only when another member has claimed the debuff or is casting it: `bots: <name> skips <spell> on <mob> (<who> has it)`. It does not log when the mob already has the effect.

**Cures.** `partyHealer` is still the main healer (white mage, else red mage or scholar, else geomancer / white mage). Other bots cure their own party only when that healer is dead, can't afford its cheapest cure, already casting, or unable to act, or when someone in the party is under 35% (`kDangerHPP`). Being under the 20% reserve is not "can't cure": that reserve is what the healer spends on cures. A passer-by is still cured below 50%, and that line does not drop to 35% just because this bot is not its party's healer. Two heals on the same person do not go out together: the claim lasts the cast (or the waltz animation) plus a second, and a cure already in the air counts. The cure tier is still the cheapest that covers the missing HP.

**Buffs.** Protect, Shell, Haste, Refresh, and Regen each have one owner. A living player or trust white mage in this zone owns a buff when they can cast it. Otherwise a bot does: white mage, then scholar, then red mage, except Refresh (red mage, then scholar) and Regen (white mage, then scholar). The owner refreshes them in the last 20 seconds (`kBuffLead`). Another bot casts one only when the owner cannot (dead, silenced, under the MP reserve, or short the MP). A second caster in the same few seconds is claimed and dropped. `keep_up`, and a chat order to cast, still let the named bot do it. The owner is computed once per party, effect, and tick.

**MP and nukes.** White mage, red mage, scholar, and a geomancer with white mage or red mage subbed stop other spells under `HEALER_MP_RESERVE_PCT` (`keepsCureMp`). Cures, -na, and Raise still spend that MP, and so do a Refresh or Reraise on the caster and a Sleep when the caster is under 40% and the mob is hitting them. Nukes stay the strongest tier that stays under the hate margin. They wait until the tank is who the mob is hitting (`tankHoldsHate`), and a mob still above 95% waits a beat after that. Black mage, scholar, and geomancer are the damage casters. A red mage nukes only when nobody like that is in this zone and actually casting damage: a bot of those jobs, or anyone else mid-spell on a damage spell. A member in another zone, a player who is not nuking, or a support geomancer does not count. The red mage still waits until the tank has hate. Blue magic damage and Drain wait for the same hate check. Weapon skills are unchanged.

**Standing instructions.** `keep_up` sets `directed`, which is ahead of the owner pick, the cheapest-tier default, and the MP reserve. A chat order to cast does the same for that one spell. Neither gets ahead of a debuff that is already on at the same or a stronger tier, or of another member already casting it. `stop_using` is the existing `restrained` check and still runs first, so a stopped spell is not cast unless the bot is doing what it was just told.

## Test plan

`HEALER_MP_RESERVE_PCT` 20. A party with two bots who can Dia (white mage and red mage, or two red mages), a tank, and a black mage. Map log at info.

1. Pull one mob. One Dia goes out. The other bot logs `bots: <name> skips Dia on <mob> (<other> has it)` once, not every tick, while the other is casting or the claim is up. Once Dia is on the mob, that line stops. Nobody follows it with Bio, and nobody recasts Dia II over it unless they were told to keep Dia II up.
2. Tell them `keep Dia II on it` while Dia I is on. The bot who was told casts Dia II. A second bot told the same thing does not start one in the same few seconds. `keep Sleep on it` (or Distract, or Break) does not recast while that effect is still on.
3. Two white mages, or a white mage and a red mage. The higher white mage cures above 35% even under 20% MP, as long as it can afford Cure. The other cures only when the first is casting, can't afford Cure, or when someone is under 35%. They do not both cure the same person while the first cast is still in the air.
4. Protect, Shell, Haste, Refresh, and Regen each come from one bot. The second does not cast the same one. With about 20 seconds left they are refreshed once, not by both. A player or trust white mage in the zone is the one who keeps Protect and Shell; the red mage does not.
5. On a fresh pull the black mage does not nuke until the tank is the mob's target, and not while the mob is still above 95%. The red mage does not nuke while a black mage bot is in this zone. A black mage in another zone, or a player black mage who is not casting a damage spell, does not stop it. The white mage stops Dia and Haste once under 20% MP and still cures. The red mage can still Refresh itself under that line.
6. `don't nuke` / `no enfeebles` still stops those. `keep haste on me` still hastes even under the reserve. `cast Protect on me` to the red mage still goes out, even when a white mage bot would normally own Protect.

## Assumptions

- `CMagicState::GetSpell` and `CState::target` are the cast in the air. The claim covers the gap before that state exists, which is the same tick both bots used to Dia.
- The tier on a landed Dia or Bio is the tier the spell script passed in. Something else that lands Dia with tier 0 is treated as already covering the slot.
- `GetPartyID()` is stable for the life of the party. Solo bots do not share a claim map.
- Nukes stay on the strongest tier that does not pull hate. A weaker nuke does not do that job. The new gate is when they start, and who is allowed to.
- Sleep's shared resist counter is unchanged. Under the MP reserve, a Sleep still goes out when this bot is under 40% and the mob is hitting it.
- A one-shot "cast Dia" is not `keep_up`. It still will not go out over a Dia that is already on. `keep Dia II` will raise Dia I. A chat `cast` is `directed` for that spell, same as `keep_up`, so the owner and the reserve don't swallow it.

## Review fixes

1. **Chat cast orders were refused.** `followOrder`'s cast case now sets `Directed` around `castAny`, as the ability order already did. A "cast Haste on me" or "Protect me" is not dropped by the buff owner or the MP reserve. A debuff already on at the same or a stronger tier is still not recast.
2. **keep_up enfeebles with no family were recast.** `enfeeble` returns while `HasStatusEffect` is set, unless a directed keep_up is raising a weaker tier of a family `tryCast` already knows (Dia, Bio, the elemental DoTs, Slow, Paralyze, Blind, Silence, Gravity, Poison, Addle, Bind, Elegy, Requiem). Sleep, Distract, and Break are not in that list, so they are not sent again every 8 seconds while the effect is up. Three casts of a real upgrade still stop.
3. **Two bots could cure one target.** A cure claim now lasts `getCastTime()` plus one second, and a waltz claim lasts the ability's cast and animation plus one second. `cureIncoming` also treats a party member whose `CMagicState` is a cure on that target as already spoken for, which covers a player healer who never writes a claim.
4. **An RDM under the reserve could not Refresh itself.** `reserveAllows` lets a Refresh or Reraise through when the target is the caster, and a Sleep when the caster is under 40% HP and the mob is hitting them. Cures, -na, and Raise were already allowed. Other spells still wait.
5. **An RDM or SCH buffed over a player or trust WHM.** `chooseBuffOwner` treats a living player or trust white mage in this zone as the owner when `ownerCanBuff` says they can cast that buff. Bots keep the old ranking only when no such mage can. A white mage who does not know Refresh does not take Refresh away from the red mage.
6. **Other bots cured while the main healer still could.** `healerUnavailable` is true when the healer is dead, can't afford its cheapest Cure, is already casting, or can't act. It is not true merely because MP is under `HEALER_MP_RESERVE_PCT`.
7. **Strangers were cured only under 35%.** `heal` applies the party healer and the 35% danger line only when `ownParty` is set. `helpStrangers` passes false and keeps its 50% line.
8. **A red mage never nuked if any BLM, SCH, or GEO existed.** `partyMagicDamage` counts a same-zone member of those jobs only when it is a bot, or when it is casting a spell that `dealsDamage()`. Another zone, a player who is not nuking, and a support geomancer do not count.
9. **Skip lines for the bot's own debuff.** `tryCast` calls `noteSkip` only when the debuff is claimed or being cast by someone else. `who == "mob"` is not logged.
10. **Buff owner was recomputed every tier, every tick.** `buffOwner` caches one answer per party, effect, and tick. `buff` (and the Regen cast) records a `BuffChecked`, and `tryCast` does not call `ownsBuff` again for that effect. `healerMpReserve` rereads the setting at most once a second.
