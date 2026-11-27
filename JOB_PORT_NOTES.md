# JOB_PORT notes

Port of this module onto Freetail `aeb5fc5b2b` (LSB YAML enums since `837015797f`). Names and casts only. Not compiled here.

## Merge

Conflicts were only in `bot_ai.cpp` (four hunks) and `bot_gear.cpp` (one hunk). Both sides had edited the same inventory checks. Ours was kept:

- Gather stops and starts go through `freeSlots()`, which returns -1 when `getStorage` is null mid zone-in. Upstream still called `GetFreeSlotsCount()` on the bag directly.
- The gather tool slot is taken from a null-checked bag. Upstream called `SearchItem` on the bag pointer with no check.
- `restock` skips the loot purge during gather, fishing, crafting, auction, and a shopping hold (`shopHoldsLoot`). Upstream only skipped it during gather.

`LOC_INVENTORY` inside that kept code was then renamed. The auto-merged files (`bot_brain.cpp`, `bot_combat.cpp`, `bot_linkshell.cpp`, `bot_module.cpp`, and the non-conflicting parts of `bot_ai.cpp` and `bot_gear.cpp`) already had Cat's renames where both sides had touched the same lines. One later `TARGET_ENEMY` test in `tryCast` was still the old name; that is updated too.

`tools/port_enums.sh` does the same rewrite. It is idempotent. Do not point it at itself. Historical `JOB_*_NOTES.md` files still use the old names on purpose; they describe the code as it was written.

## Containers

`enum CONTAINER_ID` is gone. `xi::Container` is an enum class (`uint8_t`). `MAX_CONTAINER_ID` is still a constexpr, the number of containers. `getStorage`, `heldSlots`, `MoveItem`, `DropItem`, `EquipItem`, and `EquipArmor` take `xi::Container` and must not be cast.

| Old | New |
| --- | --- |
| `LOC_INVENTORY` | `xi::Container::Inventory` |
| `LOC_MOGSAFE` | `xi::Container::MogSafe` |
| `LOC_STORAGE` | `xi::Container::Storage` |
| `LOC_TEMPITEMS` | `xi::Container::TempItems` |
| `LOC_MOGLOCKER` | `xi::Container::MogLocker` |
| `LOC_MOGSATCHEL` | `xi::Container::MogSatchel` |
| `LOC_MOGSACK` | `xi::Container::MogSack` |
| `LOC_MOGCASE` | `xi::Container::MogCase` |
| `LOC_WARDROBE` | `xi::Container::Wardrobe` |
| `LOC_MOGSAFE2` | `xi::Container::MogSafe2` |
| `LOC_WARDROBE2` | `xi::Container::Wardrobe2` |
| `LOC_WARDROBE3` | `xi::Container::Wardrobe3` |
| `LOC_WARDROBE4` | `xi::Container::Wardrobe4` |
| `LOC_WARDROBE5` | `xi::Container::Wardrobe5` |
| `LOC_WARDROBE6` | `xi::Container::Wardrobe6` |
| `LOC_WARDROBE7` | `xi::Container::Wardrobe7` |
| `LOC_WARDROBE8` | `xi::Container::Wardrobe8` |
| `LOC_RECYCLEBIN` | `xi::Container::RecycleBin` |
| `CONTAINER_ID` | `xi::Container` |

Integer uses need a cast. The underlying value is a `uint8`, so `static_cast<uint8>` assigns to a `uint8_t` or a `uint32_t` field. Cat's item-use packet uses `static_cast<uint32>` because that `Category` is `uint32_t`. The script follows that when the assignment line names `GP_CLI_COMMAND_ITEM_USE`, `GP_CLI_COMMAND_ITEM_STACK`, or `GP_CLI_COMMAND_SUBCONTAINER` (or the `0x037` / `0x03a` / `0x03b` packet names). Every other bare `Category` / `ItemCategory` assignment gets `static_cast<uint8>`. A cast that is already written is left alone.

Also cast:

- an array index: `slots[static_cast<uint8>(xi::Container::Inventory)]`
- `changeContainerSize(...)`, whose Lua binding is still `uint8`
- a `fmt::format` argument (the lua `changeContainerSize` number)
- `==` / `!=` against an integer literal

`CItemState`'s constructor still takes `uint8 loc` and casts to `xi::Container` inside. The script does not rewrite that call. This module does not construct a `CItemState`.

This module's container uses were `getStorage(LOC_INVENTORY)`, `static_cast<uint8>(LOC_INVENTORY)` on equip `Category`, and a bare item-stack `Category`. Those are now `xi::Container::Inventory` with the casts above.

## Target type

`enum TARGETTYPE` is gone. `xi::TargetType` is a flag enum (`uint16_t`). Including the generated header pulls in `magic_enum` bitwise operators, so `&` and `|` work. The result does not convert to `bool` and does not compare with `0`. `!=` binds tighter than `&`, so the parentheses stay.

| Old | New |
| --- | --- |
| `TARGET_NONE` | `xi::TargetType::None` |
| `TARGET_SELF` | `xi::TargetType::Self` |
| `TARGET_PLAYER_PARTY` | `xi::TargetType::PlayerParty` |
| `TARGET_ENEMY` | `xi::TargetType::Enemy` |
| `TARGET_PLAYER_ALLIANCE` | `xi::TargetType::PlayerAlliance` |
| `TARGET_PLAYER` | `xi::TargetType::Player` |
| `TARGET_PLAYER_DEAD` | `xi::TargetType::PlayerDead` |
| `TARGET_NPC` | `xi::TargetType::Npc` |
| `TARGET_PLAYER_PARTY_PIANISSIMO` | `xi::TargetType::PlayerPartyPianissimo` |
| `TARGET_PET` | `xi::TargetType::Pet` |
| `TARGET_PLAYER_PARTY_ENTRUST` | `xi::TargetType::PlayerPartyEntrust` |
| `TARGET_IGNORE_BATTLEID` | `xi::TargetType::IgnoreBattleid` |
| `TARGET_ANY_ALLEGIANCE` | `xi::TargetType::AnyAllegiance` |
| `TARGETTYPE` | `xi::TargetType` |

The yaml key `ignore_battleid` becomes `IgnoreBattleid`, not `IgnoreBattleId`.

Cat's form, which the script writes:

```cpp
(PSpell->getValidTarget() & xi::TargetType::Enemy) != xi::TargetType::None
(PSpell->getValidTarget() & (xi::TargetType::PlayerParty | xi::TargetType::PlayerPartyPianissimo)) == xi::TargetType::None
```

A bare `if (expr & TARGET_ENEMY)` becomes `if ((expr & xi::TargetType::Enemy) != xi::TargetType::None)`. The same `!= xi::TargetType::None` is added when the `&` is the condition of `?`, `&&`, `||`, or a parenthesized boolean. `getValidTarget() != 0` becomes `!= xi::TargetType::None`.

`ValidTarget`, `IsValidTarget`, and `targetfind`'s find helpers take `xi::TargetType` instead of `uint16`. This module only tests spell and ability masks.

## Mounts

`enum MOUNTTYPE` is gone. `CCharEntity::m_mountId` is `xi::Mount`. This module does not set it.

| Old | New |
| --- | --- |
| `MOUNT_CHOCOBO` | `xi::Mount::Chocobo` |
| `MOUNT_QUEST_RAPTOR` | `xi::Mount::QuestRaptor` |
| `MOUNT_RAPTOR` | `xi::Mount::Raptor` |
| `MOUNT_TIGER` | `xi::Mount::Tiger` |
| `MOUNT_CRAB` | `xi::Mount::Crab` |
| `MOUNT_RED_CRAB` | `xi::Mount::RedCrab` |
| `MOUNT_BOMB` | `xi::Mount::Bomb` |
| `MOUNT_RAM` | `xi::Mount::Sheep` |
| `MOUNT_MORBOL` | `xi::Mount::Morbol` |
| `MOUNT_CRAWLER` | `xi::Mount::Crawler` |
| `MOUNT_FENRIR` | `xi::Mount::Fenrir` |
| `MOUNT_BEETLE` | `xi::Mount::Beetle` |
| `MOUNT_MOOGLE` | `xi::Mount::Moogle` |
| `MOUNT_MAGIC_POT` | `xi::Mount::MagicPot` |
| `MOUNT_TULFAIRE` | `xi::Mount::Tulfaire` |
| `MOUNT_WARMACHINE` | `xi::Mount::Warmachine` |
| `MOUNT_XZOMIT` | `xi::Mount::Xzomit` |
| `MOUNT_HIPPOGRYPH` | `xi::Mount::Hippogryph` |
| `MOUNT_SPECTRAL_CHAIR` | `xi::Mount::SpectralChair` |
| `MOUNT_SPHEROID` | `xi::Mount::Spheroid` |
| `MOUNT_OMEGA` | `xi::Mount::Omega` |
| `MOUNT_COEURL` | `xi::Mount::Coeurl` |
| `MOUNT_GOOBBUE` | `xi::Mount::Goobbue` |
| `MOUNT_RAAZ` | `xi::Mount::Raaz` |
| `MOUNT_LEVITUS` | `xi::Mount::Levitus` |
| `MOUNT_ADAMANTOISE` | `xi::Mount::Adamantoise` |
| `MOUNT_DHAMEL` | `xi::Mount::Dhalmel` |
| `MOUNT_DOLL` | `xi::Mount::Doll` |
| `MOUNT_GOLDEN_BOMB` | `xi::Mount::GoldenBomb` |
| `MOUNT_BUFFALO` | `xi::Mount::Buffalo` |
| `MOUNT_WIVRE` | `xi::Mount::Wivre` |
| `MOUNT_RED_RAPTOR` | `xi::Mount::RedRaptor` |
| `MOUNT_IRON_GIANT` | `xi::Mount::IronGiant` |
| `MOUNT_BYAKKO` | `xi::Mount::Byakko` |
| `MOUNT_NOBLE_CHOCOBO` | `xi::Mount::NobleChocobo` |
| `MOUNT_IXION` | `xi::Mount::Ixion` |
| `MOUNT_PHUABO` | `xi::Mount::Phuabo` |
| `MOUNT_CRACKLAW` | `xi::Mount::Craklaw` |
| `MOUNTTYPE` | `xi::Mount` |

Three old names are not a mechanical PascalCase of the macro:

- `MOUNT_RAM` (7) is `xi::Mount::Sheep`. The yaml key is `sheep`.
- `MOUNT_DHAMEL` (26) is `xi::Mount::Dhalmel`.
- `MOUNT_CRACKLAW` (37) is `xi::Mount::Craklaw`.

`MOUNT_MAX` was 38 and was a count, not a mount. It is not renamed. 38 is now `xi::Mount::Alicorn`, and 39 is `xi::Mount::BubbleCrab`. Those two did not exist in the old enum.

## Titles

There were no `TITLE_*` macros. Titles were `uint16`. `profile_t::title` is `xi::Title`, and `hasTitle` / `addTitle` / `delTitle` / `setTitle` take `xi::Title`. `m_TitleList` is `uint8 m_TitleList[kTitleListSize]` instead of `[143]`.

The only title in this module is the merge's `kNewAdventurer`, which is `xi::Title::NewAdventurer` (yaml `new_adventurer`, value 206). The script does not rewrite a bare integer. A later job that still passes `206` to `addTitle` will not compile; the enumerator is `xi::Title::NewAdventurer`.

## MsgBasic

`enum class MsgBasic` moved from the global namespace to `xi::MsgBasic`. Values were not renumbered. 188 enumerators kept their names. The 81 below changed name (often `HP`/`MP`/`TP` to `Hp`/`Mp`/`Tp`, sometimes a different word for the same id). The script maps these by old enumerator, then prefixes a remaining `MsgBasic` with `xi::`. This module does not mention `MsgBasic`.

| Old | New | Value |
| --- | --- | --- |
| `MsgBasic::AttackHits` | `xi::MsgBasic::HitDmg` | 1 |
| `MsgBasic::MagicDamage` | `xi::MsgBasic::MagicDmg` | 2 |
| `MsgBasic::MagicRecoversHP` | `xi::MsgBasic::MagicRecoversHp` | 7 |
| `MsgBasic::FallsToGround` | `xi::MsgBasic::FallToGround` | 20 |
| `MsgBasic::TargetRecoversHPSimple` | `xi::MsgBasic::RecoversHp` | 24 |
| `MsgBasic::ItemUse` | `xi::MsgBasic::ItemUses` | 28 |
| `MsgBasic::NotEnoughMP` | `xi::MsgBasic::NotEnoughMp` | 34 |
| `MsgBasic::ReadiesWeaponskill` | `xi::MsgBasic::ReadiesWs` | 43 |
| `MsgBasic::UnableToUseItem` | `xi::MsgBasic::ItemUnableToUse2` | 56 |
| `MsgBasic::CannotPerformAction` | `xi::MsgBasic::CannotPerform` | 71 |
| `MsgBasic::MagicResisted` | `xi::MsgBasic::MagicResist` | 85 |
| `MsgBasic::UnableToUseJobAbility` | `xi::MsgBasic::UnableToUseJa` | 87 |
| `MsgBasic::UnableToUseJobAbility2` | `xi::MsgBasic::UnableToUseJa2` | 88 |
| `MsgBasic::CannotUseItemOn` | `xi::MsgBasic::ItemCannotUseOn` | 92 |
| `MsgBasic::UsesJobAbility` | `xi::MsgBasic::UsesJa` | 100 |
| `MsgBasic::UsesJobAbility2` | `xi::MsgBasic::Uses` | 101 |
| `MsgBasic::UsesRecoversHP` | `xi::MsgBasic::JaRecoversHp` | 102 |
| `MsgBasic::SkillRecoversHP` | `xi::MsgBasic::SkillRecoversHp` | 103 |
| `MsgBasic::UsesAbilityTakesDamage` | `xi::MsgBasic::JaDamage` | 110 |
| `MsgBasic::SpikesEffectHPDrain` | `xi::MsgBasic::SpikesEffectHpDrain` | 132 |
| `MsgBasic::CannotOnThatTarget` | `xi::MsgBasic::CannotOnThatTarg` | 155 |
| `MsgBasic::AbilityMisses` | `xi::MsgBasic::JaMiss` | 158 |
| `MsgBasic::AddEffectHPDrained` | `xi::MsgBasic::AddEffectHpDrain` | 161 |
| `MsgBasic::AddEffectMPDrained` | `xi::MsgBasic::AddEffectMpDrain` | 162 |
| `MsgBasic::UsesSkillTakesDamage` | `xi::MsgBasic::Damage` | 185 |
| `MsgBasic::UsesSkillGainsEffect` | `xi::MsgBasic::SkillGainEffect` | 186 |
| `MsgBasic::UsesSkillHPDrained` | `xi::MsgBasic::UsesSkillHpDrained` | 187 |
| `MsgBasic::UsesSkillMisses` | `xi::MsgBasic::SkillMiss` | 188 |
| `MsgBasic::UsesSkillNoEffect` | `xi::MsgBasic::SkillNoEffect` | 189 |
| `MsgBasic::NotEnoughTP` | `xi::MsgBasic::NotEnoughTp` | 192 |
| `MsgBasic::UsesSkillRecoversMP` | `xi::MsgBasic::SkillRecoversMp` | 224 |
| `MsgBasic::UsesSkillMPDrained` | `xi::MsgBasic::SkillDrainMp` | 225 |
| `MsgBasic::UsesSkillTPDrained` | `xi::MsgBasic::UsesSkillTpDrained` | 226 |
| `MsgBasic::MagicDrainsHP` | `xi::MsgBasic::MagicDrainsHp` | 227 |
| `MsgBasic::MagicGainsEffect` | `xi::MsgBasic::MagicGainEffect` | 230 |
| `MsgBasic::MagicStatus` | `xi::MsgBasic::MagicEnfeebIs` | 236 |
| `MsgBasic::MagicReceivesEffect` | `xi::MsgBasic::MagicEnfeeb` | 237 |
| `MsgBasic::UsesSkillRecoversHPAreaOfEffect` | `xi::MsgBasic::UsesSkillRecoversHpAreaOfEffect` | 238 |
| `MsgBasic::UsesSkillStatus` | `xi::MsgBasic::SkillEnfeebIs` | 242 |
| `MsgBasic::UsesSkillReceivesEffect` | `xi::MsgBasic::SkillEnfeeb` | 243 |
| `MsgBasic::TargetRecoversHP2` | `xi::MsgBasic::SelfHealSecondary` | 263 |
| `MsgBasic::TargetGainsEffect` | `xi::MsgBasic::JaGainEffect` | 266 |
| `MsgBasic::TargetReceivesEffectAbility` | `xi::MsgBasic::JaReceivesEffect` | 267 |
| `MsgBasic::MagicBurstDrainsHP` | `xi::MsgBasic::MagicBurstDrainsHp` | 274 |
| `MsgBasic::TargetRecoversMP` | `xi::MsgBasic::TargetRecoversMp` | 276 |
| `MsgBasic::TargetHPDrained` | `xi::MsgBasic::TargetHpDrained` | 281 |
| `MsgBasic::TargetNoEffect` | `xi::MsgBasic::NoEffect` | 283 |
| `MsgBasic::UsesItemRecoversHPAreaOfEffect` | `xi::MsgBasic::UsesItemRecoversHpAreaOfEffect` | 306 |
| `MsgBasic::Needs2HWeapon` | `xi::MsgBasic::Needs2hWeapon` | 307 |
| `MsgBasic::CannotUseInArea` | `xi::MsgBasic::CantBeUsedInArea` | 316 |
| `MsgBasic::UsesJobAbilityTakeDamage` | `xi::MsgBasic::UsesJaTakeDamage` | 317 |
| `MsgBasic::UsesItemRecoversHPAreaOfEffect2` | `xi::MsgBasic::JaRecoversHp2` | 318 |
| `MsgBasic::UsesAbilityReceivesEffect` | `xi::MsgBasic::JaReceivesEffect2` | 320 |
| `MsgBasic::UsesAbilityNoEffect` | `xi::MsgBasic::JaNoEffect2` | 323 |
| `MsgBasic::UsesButMisses` | `xi::MsgBasic::JaMiss2` | 324 |
| `MsgBasic::ReadiesSkill` | `xi::MsgBasic::ReadiesSkill2` | 326 |
| `MsgBasic::StartsCastingTarget` | `xi::MsgBasic::MagicStartsCastingTarget` | 327 |
| `MsgBasic::TooFarAwayRed` | `xi::MsgBasic::TooFarAway2` | 328 |
| `MsgBasic::UsesSkillTPReduced` | `xi::MsgBasic::TpReduced` | 362 |
| `MsgBasic::TargetTPReduced` | `xi::MsgBasic::TargetTpReduced` | 363 |
| `MsgBasic::TargetMPDrained` | `xi::MsgBasic::TargetMpDrained` | 366 |
| `MsgBasic::TargetRecoversHP` | `xi::MsgBasic::TargetRecoversHp` | 367 |
| `MsgBasic::UsesSkillEffectDrained` | `xi::MsgBasic::EffectDrained` | 370 |
| `MsgBasic::UsesAbilityDispel` | `xi::MsgBasic::ItemEffectDisappears` | 378 |
| `MsgBasic::AddEffectRecoversHP` | `xi::MsgBasic::AddEffectRecoversHp` | 384 |
| `MsgBasic::UsesAbilityRechargeTP` | `xi::MsgBasic::UsesAbilityRechargeTp` | 437 |
| `MsgBasic::TargetRechargedTP` | `xi::MsgBasic::TargetRechargedTp` | 438 |
| `MsgBasic::UsesAbilityRechargeMP` | `xi::MsgBasic::UsesAbilityRechargeMp` | 439 |
| `MsgBasic::TargetRechargedMP` | `xi::MsgBasic::TargetRechargedMp` | 440 |
| `MsgBasic::NoFinishingMoves` | `xi::MsgBasic::NoFinishingmoves` | 524 |
| `MsgBasic::PetNotEnoughTP` | `xi::MsgBasic::PetNotEnoughTp` | 575 |
| `MsgBasic::TargetRegainsHP` | `xi::MsgBasic::TargetRegainsHp` | 587 |
| `MsgBasic::TargetRegainsMP` | `xi::MsgBasic::TargetRegainsMp` | 588 |
| `MsgBasic::LuopanHPRateDown` | `xi::MsgBasic::LuopanHpRateDown` | 663 |
| `MsgBasic::LuopanHPRateUp` | `xi::MsgBasic::LuopanHpRateUp` | 664 |
| `MsgBasic::ROERecord` | `xi::MsgBasic::RoeRecord` | 697 |
| `MsgBasic::ROEProgress` | `xi::MsgBasic::RoeProgress` | 698 |
| `MsgBasic::ROEStart` | `xi::MsgBasic::RoeStart` | 704 |
| `MsgBasic::ROETimed` | `xi::MsgBasic::RoeTimed` | 705 |
| `MsgBasic::TrustNoCallAlterEgos` | `xi::MsgBasic::TrustNoCallAe` | 717 |
| `MsgBasic::ROEUnable` | `xi::MsgBasic::RoeUnable` | 742 |

`getMessage()` on spells and abilities, and the mob/pet skill message accessors, return `xi::MsgBasic`.

## Other server changes in this range

Checked the headers this module includes, diff `837015797f..aeb5fc5b2b`.

Signature changes we do not call, so no edit here:

- `CBattleEntity::OnAttack(CAttackState&, action_t&)` is now `OnAttack(CBattleEntity* PTarget, action_t&)`. Same change on the mob and char overrides.
- `fishingutils::CanFishMob` was removed.
- `fishresponse_t::nm` and `nmFlags` were removed. Fishing code here uses `successtype`, `catchid`, `hooked`, and `reelFor`'s other fields, which are still there.
- `OnCastInterrupted` takes `xi::MsgBasic` instead of `MsgBasic`.

Not signature changes. Left alone, because this job is names and casts:

- `isWithinDistance` in Lua was relaxed (`dddffe66dd`).
- Each equipment mod id is applied once (`16bad21104`), inside `battle_entity.cpp`.
- An off-hand weapon stays equipped across a subjob change when Dual Wield remains (`168e69f85e`).

`party.h`, `itemutils.h`, and `battlefield.h` did not change in this range.

## Not sure

- A `Category` assignment on its own line, with the packet type on an earlier line, is cast to `uint8`. That assigns to the `uint32_t` item-use field without a narrowing warning. Cat wrote `static_cast<uint32>` on that field. The one item-use site in this tree already had his `uint32` cast, so it was left as he wrote it. The item-stack site names the packet on the same line and got `uint32`.
- Comparing `xi::Container` to a `uint8` variable (not an integer literal) is not rewritten. This tree does not do that. A literal (`== 0`) is cast.
- `CItemState(badge, entity, target, loc, slot)` still wants a `uint8` loc. Passing `xi::Container::Inventory` there will not compile until it is `static_cast<uint8>(...)`.
- `MOUNT_MAX` left in source will not compile. There is no replacement count. Do not map it to `Alicorn`.
- The script rewrites comments that contain the old tokens. One comment in `tryCast` now says `xi::TargetType::Enemy`.
