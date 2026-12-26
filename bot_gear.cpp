//
// Bot preparation: gear, and unless NATURAL_MAGIC is on, capped skills and every spell the job knows.
//
//   Run at login and whenever the bot's level changes. Gear is the highest-level
//   item each slot can take for the job and race, biased toward that job's stats;
//   weapons by damage per delay, with the same bias.
//

#include "bots.h"
#include "bot_kazham_ride.h"
#include "bot_filler.h"
#include "bot_trip_time.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "data/enums/key_item.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/ai/states/item_state.h"
#include "map/ai/states/magic_state.h"
#include "map/blue_spell.h"
#include "map/entities/char_entity.h"
#include "map/items.h"
#include "map/items/item_equipment.h"
#include "map/items/item_weapon.h"
#include "map/job_points.h"
#include "map/latent_effect_container.h"
#include "map/lua/luautils.h"
#include "map/packets/char_status.h"
#include "map/packets/char_sync.h"
#include "map/packets/c2s/0x050_equip_set.h"
#include "map/packets/s2c/0x01b_job_info.h"
#include "map/packets/s2c/0x01d_item_same.h"
#include "map/packets/s2c/0x01e_item_num.h"
#include "map/packets/s2c/0x020_item_attr.h"
#include "map/packets/s2c/0x061_clistatus.h"
#include "map/packets/s2c/0x062_clistatus2.h"
#include "map/packets/s2c/0x063_miscdata_merits.h"
#include "map/packets/s2c/0x063_miscdata_monstrosity.h"
#include "map/packets/s2c/0x0ac_command_data.h"
#include "map/packets/s2c/0x119_abil_recast.h"
#include "map/recast_container.h"
#include "map/spell.h"
#include "map/status_effect_container.h"
#include "map/utils/battleutils.h"
#include "map/utils/blueutils.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/puppetutils.h"
#include "map/utils/petutils.h"
#include "map/zone.h"

#include <array>
#include <cctype>
#include <map>
#include <set>
#include <tuple>
#include <vector>

namespace bots
{

namespace
{

using xi::SkillType;

constexpr int32 kToolStock     = 10; // ninja tools kept on hand
constexpr int32 kMedicineStock = 3;  // Echo Drops, Silent Oil and Prism Powder
constexpr uint16 kAnimator     = 17859;
constexpr uint16 kAutomatonOil = 18731; // Repair takes it from the ammo slot
constexpr uint8  kBagSize      = 80;    // the most a player's inventory holds
constexpr uint8  kBagSpare     = 5;     // loot goes once fewer slots than this are free
constexpr uint8       kSortMoves    = 8;   // merges one upkeep pass writes. The rest wait for the next pass
constexpr uint8       kSortPerTick  = 4;   // sort commits one logic tick may run. The rest of the bots wait for the next pass
constexpr uint8       kSortFailStop = 4;   // failed commits in a row, then the stamp is kept until the bag changes
constexpr std::size_t kSortSlots    = 121; // inventory slots, plus the unused 0. A bag never grows past this

// Blue magic worth setting, most wanted first, with the level it comes at.
constexpr std::array<std::pair<xi::Spell, uint8>, 19> kBlueSpells = { {
    { xi::Spell::Pollen, 1 },         { xi::Spell::PowerAttack, 4 },   { xi::Spell::Cocoon, 8 },          { xi::Spell::MetallicBody, 8 },
    { xi::Spell::HeadButt, 12 },     { xi::Spell::HealingBreeze, 16 }, { xi::Spell::Bludgeon, 18 },      { xi::Spell::ClawCyclone, 20 },
    { xi::Spell::Screwdriver, 26 },   { xi::Spell::WildCarrot, 30 },   { xi::Spell::SoundBlast, 32 },    { xi::Spell::DeathRay, 34 },
    { xi::Spell::JetStream, 38 },    { xi::Spell::SickleSlash, 48 },  { xi::Spell::Refueling, 48 },      { xi::Spell::MagicFruit, 58 },
    { xi::Spell::HystericBarrage, 69 }, { xi::Spell::Disseverment, 72 }, { xi::Spell::SheepSong, 16 },
} };

// Rolls a Corsair would have bought the dice for.
constexpr std::array<uint16, 8> kRolls = { ABILITY_CORSAIRS_ROLL, ABILITY_HUNTERS_ROLL, ABILITY_CHAOS_ROLL, ABILITY_HEALERS_ROLL,
                                           ABILITY_SAMURAI_ROLL,  ABILITY_EVOKERS_ROLL, ABILITY_WARLOCKS_ROLL, ABILITY_FIGHTERS_ROLL };

// One full stack: 99 arrows, 12 jugs.
auto stackOf(const uint16 id) -> int32
{
    const auto* PItem = xi::items::lookup<CItem>(id);
    return PItem != nullptr ? std::max<int32>(1, PItem->getStackSize()) : 1;
}

// Weapon skills each job fights with, best first.
auto preferredSkills(const xi::Job job) -> std::vector<SkillType>
{
    switch (job)
    {
        case xi::Job::WAR: return { SkillType::GreatAxe, SkillType::Axe };
        case xi::Job::MNK: return { SkillType::HandToHand };
        case xi::Job::WHM: return { SkillType::Club };
        case xi::Job::BLM: return { SkillType::Staff };
        case xi::Job::RDM: return { SkillType::Sword };
        case xi::Job::THF: return { SkillType::Dagger };
        case xi::Job::PLD: return { SkillType::Sword };
        case xi::Job::DRK: return { SkillType::Scythe, SkillType::GreatSword };
        case xi::Job::BST: return { SkillType::Axe };
        case xi::Job::BRD: return { SkillType::Dagger };
        case xi::Job::RNG: return { SkillType::Dagger, SkillType::Axe };
        case xi::Job::SAM: return { SkillType::GreatKatana };
        case xi::Job::NIN: return { SkillType::Katana };
        case xi::Job::DRG: return { SkillType::Polearm };
        case xi::Job::SMN: return { SkillType::Staff };
        case xi::Job::BLU: return { SkillType::Sword };
        case xi::Job::COR: return { SkillType::Dagger };
        case xi::Job::PUP: return { SkillType::HandToHand };
        case xi::Job::DNC: return { SkillType::Dagger };
        case xi::Job::SCH: return { SkillType::Staff };
        case xi::Job::GEO: return { SkillType::Club };
        case xi::Job::RUN: return { SkillType::GreatSword, SkillType::Sword };
        default: return {};
    }
}

// Ranged weapon skills, best first. Jobs that don't fight with one still carry one to pull with, by their best ranged skill.
auto rangedSkills(const xi::Job job, const uint8 level) -> std::vector<SkillType>
{
    switch (job)
    {
        case xi::Job::RNG: return { SkillType::Archery, SkillType::Marksmanship };
        case xi::Job::COR: return { SkillType::Marksmanship };
        case xi::Job::BRD:
        case xi::Job::BST:
        case xi::Job::PUP: return {}; // the slots hold an instrument, a jug or the animator
        default: break;
    }

    std::vector<SkillType> skills;
    for (const auto skill : { SkillType::Archery, SkillType::Marksmanship, SkillType::Throwing })
    {
        if (battleutils::GetMaxSkill(skill, job, level) > 0)
        {
            skills.push_back(skill);
        }
    }
    std::ranges::stable_sort(skills, std::greater{}, [&](const SkillType skill) { return battleutils::GetMaxSkill(skill, job, level); });
    return skills;
}

// What an instrument adds to the songs bots sing; all songs counts for each.
auto songBonus(const CItemWeapon* PInstrument) -> int32
{
    int32 bonus = PInstrument->getModifier(xi::Mod::ALL_SONGS_EFFECT) * 6;
    for (const auto mod : { xi::Mod::MINUET_EFFECT, xi::Mod::MARCH_EFFECT, xi::Mod::BALLAD_EFFECT, xi::Mod::PAEON_EFFECT, xi::Mod::ELEGY_EFFECT, xi::Mod::LULLABY_EFFECT })
    {
        bonus += PInstrument->getModifier(mod);
    }
    return bonus;
}

auto usable(const CItemEquipment* PItem, const xi::Job job, const uint8 level, const uint8 race) -> bool
{
    // GmOnly is GM gear like the Judge's set; players can't get it.
    return !PItem->hasFlag(xi::ItemFlag::GmOnly) && PItem->getReqLvl() <= level && PItem->getILvl() == 0 && PItem->getRemoveSlotId() == 0 &&
           (PItem->getJobs() & (1u << (static_cast<uint8>(job) - 1))) != 0 && PItem->isEquippableByRace(race);
}

// Added on top of the old score. Never negative, so a slot the old score would fill still fills.
auto jobBias(const CItemEquipment* PItem, const xi::Job job) -> int32
{
    const auto mod = [&](const xi::Mod id) -> int32
    {
        const auto amount = PItem->getModifier(id);
        return amount > 0 ? amount : 0;
    };

    // Accuracy and gear haste, on every job, when the piece actually has them.
    int32 bias = mod(xi::Mod::ACC) * 25 + mod(xi::Mod::RACC) * 25 + mod(xi::Mod::HASTE_GEAR);

    switch (job)
    {
        case xi::Job::WHM:
        case xi::Job::RDM:
        case xi::Job::BRD:
        case xi::Job::SMN:
            bias += mod(xi::Mod::MND) * 50 + mod(xi::Mod::CHR) * 50;
            bias += mod(xi::Mod::CURE_POTENCY) * 80 + mod(xi::Mod::HEALING) * 15 + mod(xi::Mod::MACC) * 25;
            break;
        case xi::Job::BLM:
            bias += mod(xi::Mod::INT) * 50 + mod(xi::Mod::MACC) * 25;
            break;
        case xi::Job::WAR:
        case xi::Job::PLD:
        case xi::Job::DRK:
            bias += mod(xi::Mod::STR) * 50 + mod(xi::Mod::VIT) * 50 + mod(xi::Mod::DEF) * 6;
            break;
        default:
            break;
    }
    return bias;
}

auto armourScore(const CItemEquipment* PItem, const xi::Job job) -> int32
{
    return PItem->getReqLvl() * 1000 + PItem->getModifier(xi::Mod::DEF) * 10 + PItem->getModifier(xi::Mod::HP) + PItem->getModifier(xi::Mod::MP) + jobBias(PItem, job);
}

// Every piece of equipment, gathered once rather than scanning every item id at each level-up.
auto allEquipment() -> const std::vector<std::pair<uint16, const CItemEquipment*>>&
{
    static const auto items = []
    {
        std::vector<std::pair<uint16, const CItemEquipment*>> found;
        for (uint16 id = 1; id < MAX_ITEMID; ++id)
        {
            if (const auto* PItem = xi::items::lookup<CItemEquipment>(id))
            {
                found.emplace_back(id, PItem);
            }
        }
        return found;
    }();
    return items;
}

// Item id per equipment slot, 0 for none.
// skip is ids the plan must not choose (PLAYER_ITEMS passed a piece with no source). Null, or a count of 0, skips nothing.
// bareRanged drops bows and guns, so the slot can hold a throwing weapon that needs no ammunition.
auto planGearFresh(const xi::Job job, const uint8 level, const uint8 race, const uint16* skip, const std::size_t skipCount, const bool bareRanged) -> std::array<uint16, 16>
{
    std::array<uint16, 16> plan{};
    std::array<int32, 16>  best{};
    best.fill(-1);

    // Rings and earrings take the best two distinct items.
    std::vector<std::pair<int32, uint16>> rings;
    std::vector<std::pair<int32, uint16>> earrings;

    const auto skills      = preferredSkills(job);
    int32      bestWeapon  = -1;
    bool       twoHanded   = false;
    std::size_t bestSkill  = skills.size();

    const auto  ranged          = rangedSkills(job, level);
    int32       bestRanged      = -1;
    std::size_t bestRangedSkill = ranged.size();
    int32       bestInstrument  = -1;
    std::vector<const CItemWeapon*> ammo;

    for (const auto& [id, PItem] : allEquipment())
    {
        if (!usable(PItem, job, level, race))
        {
            continue;
        }
        if (skip != nullptr)
        {
            bool dropped = false;
            for (std::size_t n = 0; n < skipCount && !dropped; ++n)
            {
                dropped = skip[n] == id;
            }
            if (dropped)
            {
                continue;
            }
        }

        const auto slots = PItem->getEquipSlotId();

        if (const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem); PWeapon && (slots & (1 << SLOT_MAIN)))
        {
            const auto rank = static_cast<std::size_t>(std::ranges::find(skills, PWeapon->getSkillType()) - skills.begin());
            if (rank == skills.size() || PWeapon->getDelay() == 0)
            {
                continue;
            }

            const auto score = static_cast<int32>(PWeapon->getDamage() * 100000 / PWeapon->getDelay()) + jobBias(PWeapon, job);
            if (rank < bestSkill || (rank == bestSkill && score > bestWeapon))
            {
                bestSkill          = rank;
                bestWeapon         = score;
                plan[SLOT_MAIN]    = id;
                twoHanded          = PWeapon->isTwoHanded() || PWeapon->isHandToHand();
            }
            continue;
        }

        if (const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem); PWeapon && (slots & (1 << SLOT_RANGED)))
        {
            // Without an instrument a bard holds one song instead of two. The one that boosts its songs most.
            if (job == xi::Job::BRD && (PWeapon->getSkillType() == SkillType::StringInstrument || PWeapon->getSkillType() == SkillType::WindInstrument))
            {
                const auto score = songBonus(PWeapon) * 1000 + PWeapon->getReqLvl();
                if (score > bestInstrument)
                {
                    bestInstrument    = score;
                    plan[SLOT_RANGED] = id;
                }
                continue;
            }

            // Arrows and bullets are the only ammunition this switch refuses. A throwing weapon stays.
            if (bareRanged && (PWeapon->getSkillType() == SkillType::Archery || PWeapon->getSkillType() == SkillType::Marksmanship))
            {
                continue;
            }

            const auto rank = static_cast<std::size_t>(std::ranges::find(ranged, PWeapon->getSkillType()) - ranged.begin());
            const auto score = PWeapon->getDelay() > 0 ? static_cast<int32>(PWeapon->getDamage() * 100000 / PWeapon->getDelay()) + jobBias(PWeapon, job) : -1;
            if (rank < ranged.size() && score >= 0 && (rank < bestRangedSkill || (rank == bestRangedSkill && score > bestRanged)))
            {
                bestRangedSkill   = rank;
                bestRanged        = score;
                plan[SLOT_RANGED] = id;
            }
            continue;
        }

        if (const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem); PWeapon && (slots & (1 << SLOT_AMMO)))
        {
            // Only ammunition that comes in stacks, so it can be restocked.
            if ((!ranged.empty() || job == xi::Job::BST) && PWeapon->getStackSize() > 1)
            {
                ammo.push_back(PWeapon);
            }
            continue;
        }

        if (slots & (1 << SLOT_SUB))
        {
            if (job != xi::Job::MNK && PItem->IsShield() && armourScore(PItem, job) > best[SLOT_SUB])
            {
                best[SLOT_SUB] = armourScore(PItem, job);
                plan[SLOT_SUB] = id;
            }
            continue;
        }

        if (slots & (1 << SLOT_RING1))
        {
            rings.emplace_back(armourScore(PItem, job), id);
            continue;
        }

        if (slots & (1 << SLOT_EAR1))
        {
            earrings.emplace_back(armourScore(PItem, job), id);
            continue;
        }

        for (const auto slot : { SLOT_HEAD, SLOT_BODY, SLOT_HANDS, SLOT_LEGS, SLOT_FEET, SLOT_NECK, SLOT_WAIST, SLOT_BACK })
        {
            if ((slots & (1 << slot)) && armourScore(PItem, job) > best[slot])
            {
                best[slot] = armourScore(PItem, job);
                plan[slot] = id;
            }
        }
    }

    // A shield does not stay on with a two-handed weapon, hand-to-hand, or an empty main hand.
    if (twoHanded || plan[SLOT_MAIN] == 0)
    {
        plan[SLOT_SUB] = 0;
    }

    // Ammunition the ranged weapon fires (bows of either kind share arrows), hardest hitting first; a thrown weapon needs none.
    if (const auto* PRanged = xi::items::lookup<CItemWeapon>(plan[SLOT_RANGED]); PRanged != nullptr && !ranged.empty() &&
                                                                                 PRanged->getSkillType() != SkillType::Throwing)
    {
        int32 bestAmmo = -1;
        for (const auto* PAmmo : ammo)
        {
            const bool fits = PAmmo->getSkillType() == PRanged->getSkillType() &&
                              (PRanged->getSkillType() == SkillType::Archery || PAmmo->getSubSkillType() == PRanged->getSubSkillType());
            if (fits && PAmmo->getDamage() > bestAmmo)
            {
                bestAmmo        = PAmmo->getDamage();
                plan[SLOT_AMMO] = PAmmo->getID();
            }
        }
        if (plan[SLOT_AMMO] == 0)
        {
            plan[SLOT_RANGED] = 0;
        }
    }

    // A beastmaster's ammo slot holds the jug its pet comes from: the highest level one.
    // BST_SOLO with PLAYER_ITEMS buys that jug, so the plan is one a vendor sells at this level.
    if (job == xi::Job::BST)
    {
        uint8 bestJug = 0;
        for (const auto* PJug : ammo)
        {
            // Only jugs (subskill 21+). Pet food shares the slot with skill 0 and would be sent to Call Beast.
            if (PJug->getSkillType() != xi::SkillType::None || PJug->getSubSkillType() < 21)
            {
                continue;
            }
            if (bstSoloOn() && playerItemsOn() && !shopSells(PJug->getID()))
            {
                continue;
            }
            if (PJug->getReqLvl() > bestJug)
            {
                bestJug         = PJug->getReqLvl();
                plan[SLOT_AMMO] = PJug->getID();
            }
        }
    }

    const auto takeTwo = [&](auto& items, const SLOTTYPE first, const SLOTTYPE second)
    {
        std::ranges::sort(items, std::greater{});
        if (!items.empty())
        {
            plan[first] = items[0].second;
        }
        if (items.size() > 1)
        {
            plan[second] = items[1].second;
        }
    };
    takeTwo(rings, SLOT_RING1, SLOT_RING2);
    takeTwo(earrings, SLOT_EAR1, SLOT_EAR2);

    return plan;
}

// planGearFresh walks every equipment item in the game, and one idle check asks for the same plan up to ten times.
// The answer depends only on these arguments, the static item and shop tables, and BST_SOLO / PLAYER_ITEMS (the jug
// filter). Settings are fixed within a module tick, so the memo is dropped whenever gSettingTick changes, and it is not
// used outside a tick (gSettingTick 0). The skip list is part of the key as given, order included.
auto planGear(const xi::Job job, const uint8 level, const uint8 race, const uint16* skip = nullptr, const std::size_t skipCount = 0, const bool bareRanged = false) -> std::array<uint16, 16>
{
    if (gSettingTick == 0)
    {
        return planGearFresh(job, level, race, skip, skipCount, bareRanged);
    }
    using Key = std::tuple<uint8, uint8, uint8, bool, bool, std::vector<uint16>>;
    static thread_local uint32                                  memoTick = 0;
    static thread_local std::map<Key, std::array<uint16, 16>> memo;
    if (memoTick != gSettingTick)
    {
        memoTick = gSettingTick;
        memo.clear();
    }
    const bool jugsFromShops = job == xi::Job::BST && bstSoloOn() && playerItemsOn();
    Key        key{ static_cast<uint8>(job), level, race, bareRanged, jugsFromShops,
                    skip != nullptr ? std::vector<uint16>(skip, skip + skipCount) : std::vector<uint16>{} };
    if (const auto it = memo.find(key); it != memo.end())
    {
        return it->second;
    }
    const auto plan = planGearFresh(job, level, race, skip, skipCount, bareRanged);
    memo.emplace(std::move(key), plan);
    return plan;
}

// Main and sub job spells, at each job's level.
void learnSpells(CCharEntity* PChar)
{
    const auto known = [&](const xi::Job job, const uint8 level, CSpell* PSpell)
    {
        const auto required = PSpell->getJob(job);
        return job != xi::Job::NONE && required > 0 && required <= level;
    };

    for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
    {
        auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id));
        if (PSpell == nullptr || PSpell->getSpellGroup() == xi::SpellGroup::Trust || PSpell->getSpellGroup() == xi::SpellGroup::Blue)
        {
            continue;
        }

        if ((known(PChar->GetMJob(), PChar->GetMLevel(), PSpell) || known(PChar->GetSJob(), PChar->GetSLevel(), PSpell)) && !charutils::hasSpell(PChar, id))
        {
            charutils::addSpell(PChar, id);
            charutils::SaveSpell(PChar, id);
        }
    }
}

// A player who sets blue spells waits 60s, and the client is told the new set and the new max HP.
void settleBlueSet(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    PChar->pushPacket<GP_SERV_COMMAND_COMMAND_DATA>(PChar);
    charutils::SendExtendedJobPackets(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_CLISTATUS>(PChar);
    PChar->UpdateHealth();
    if (PChar->PRecastContainer == nullptr)
    {
        return;
    }
    for (uint8 slot = 0; slot < 20; ++slot)
    {
        if (PChar->m_SetBlueSpells[slot] == 0)
        {
            continue;
        }
        const auto id = static_cast<xi::Spell>(PChar->m_SetBlueSpells[slot] + 0x200);
        if (auto* PBlue = dynamic_cast<CBlueSpell*>(spell::GetSpell(id)))
        {
            PChar->PRecastContainer->Add(xi::RecastType::Magic, static_cast<xi::Recast>(PBlue->getID()), std::chrono::seconds(60));
        }
    }
}

// A Blue Mage learns the spells on its list up to its level and sets as many as its slots and points allow, in list order.
void setBlueMagic(CCharEntity* PChar)
{
    if (PChar->GetMJob() != xi::Job::BLU)
    {
        return;
    }

    bool setAny = false;
    for (const auto& [id, level] : kBlueSpells)
    {
        auto* PSpell = dynamic_cast<CBlueSpell*>(spell::GetSpell(id));
        if (PSpell == nullptr || level > PChar->GetMLevel())
        {
            continue;
        }
        if (!charutils::hasSpell(PChar, static_cast<uint16>(id)))
        {
            charutils::addSpell(PChar, static_cast<uint16>(id));
            charutils::SaveSpell(PChar, static_cast<uint16>(id));
        }
        if (blueutils::IsSpellSet(PChar, PSpell))
        {
            continue;
        }
        for (uint8 slot = 0; slot < blueutils::GetTotalSlots(PChar); ++slot)
        {
            if (PChar->m_SetBlueSpells[slot] == 0)
            {
                if (blueutils::HasEnoughSetPoints(PChar, PSpell, slot))
                {
                    blueutils::SetBlueSpell(PChar, PSpell, slot, true);
                    setAny = true;
                }
                break;
            }
        }
    }
    blueutils::CalculateTraits(PChar);
    charutils::BuildingCharTraitsTable(PChar);
    if (setAny)
    {
        settleBlueSet(PChar);
    }
}

// The usual early pairing for each job, all from the six starting jobs so no advanced-job unlock is needed.
auto defaultSubJob(const xi::Job job) -> xi::Job
{
    switch (job)
    {
        case xi::Job::WAR: return xi::Job::MNK;
        case xi::Job::WHM: return xi::Job::BLM;
        case xi::Job::BLM:
        case xi::Job::RDM:
        case xi::Job::BST:
        case xi::Job::BRD:
        case xi::Job::SMN:
        case xi::Job::GEO: return xi::Job::WHM;
        case xi::Job::SCH: return xi::Job::RDM;
        default: return xi::Job::WAR;
    }
}

// From the subjob quest level on, a subjob at half the main level; bot_pool.subjob overrides the pairing.
// JOB_CHANGE keeps each job's own level instead, and reviewJob sets the sub.
auto subJobScript(const Bot& bot, CCharEntity* PChar) -> std::string
{
    // JOB_CHANGE sets the sub in takeJob. SUBJOB_QUEST does not unlock here: Vera or Isacio does.
    // Once that script has set bit 0, and JOB_CHANGE is off, this is the only assign. It does not
    // setsLevel the sub up to the main. That grant stays the switch-off path.
    if (settingOr<bool>("bots.JOB_CHANGE", false))
    {
        return {};
    }
    if (subjobQuestOn() && (PChar->jobs.unlocked & 1u) == 0)
    {
        return {};
    }

    const auto unlockLevel = settings::get<uint8>("main.SUBJOB_QUEST_LEVEL");
    if (PChar->GetMLevel() < unlockLevel)
    {
        return {};
    }

    auto sub = defaultSubJob(PChar->GetMJob());
    if (const auto* row = poolRowOf(bot.charId))
    {
        if (!row->subjobNull)
        {
            sub = static_cast<xi::Job>(row->subjob);
        }
    }
    else if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT subjob FROM bot_pool WHERE charid = ?", bot.charId);
    }()); rset && rset->next() && !rset->isNull("subjob"))
    {
        sub = static_cast<xi::Job>(rset->get<uint8>("subjob"));
    }
    if (sub == PChar->GetMJob() || sub == xi::Job::NONE)
    {
        return {};
    }

    // The sub job's own level is set to the main level; the game runs it at half that.
    // With the quest switch on, the bit is already set. Assign the sub and leave its level.
    if (subjobQuestOn())
    {
        return fmt::format("if p:getSubJob() ~= {0} then p:changesJob({0}) end\n", static_cast<uint8>(sub));
    }
    return fmt::format("p:unlockJob(0)\nif p:getSubJob() ~= {0} then p:changesJob({0}) end\np:setsLevel({1})\n", static_cast<uint8>(sub), PChar->GetMLevel());
}

// Classic subjobs, then the extra-job weights. Parties run short of healers, tanks and bards, so those weigh more.
// A race that favours a job doubles its extra-job weight and, three times in four, tips the support pick toward it.
// Hume has no favourite. About one changer in five (hash / 100 % 5 == 0) gets two extras; the rest get one.
// JOB_NEVER_CHANGE_SHARE is the percent who get none and never leave the home job.
// Tanks: WAR and NIN. Melee: WAR, THF, NIN, SAM. Mages: RDM, or WHM and BLM. RDM: WHM, BLM, NIN. BRD: WHM.
constexpr std::array<std::pair<uint8, uint8>, 22> kExtraWeights = { {
    { static_cast<uint8>(xi::Job::WHM), 8 }, { static_cast<uint8>(xi::Job::RDM), 8 }, { static_cast<uint8>(xi::Job::PLD), 8 },
    { static_cast<uint8>(xi::Job::BRD), 6 }, { static_cast<uint8>(xi::Job::NIN), 6 }, { static_cast<uint8>(xi::Job::WAR), 2 },
    { static_cast<uint8>(xi::Job::BLM), 2 }, { static_cast<uint8>(xi::Job::THF), 2 }, { static_cast<uint8>(xi::Job::SAM), 2 },
    { static_cast<uint8>(xi::Job::MNK), 1 }, { static_cast<uint8>(xi::Job::DRK), 1 }, { static_cast<uint8>(xi::Job::BST), 1 },
    { static_cast<uint8>(xi::Job::RNG), 1 }, { static_cast<uint8>(xi::Job::DRG), 1 }, { static_cast<uint8>(xi::Job::SMN), 1 },
    { static_cast<uint8>(xi::Job::BLU), 1 }, { static_cast<uint8>(xi::Job::COR), 1 }, { static_cast<uint8>(xi::Job::PUP), 1 },
    { static_cast<uint8>(xi::Job::DNC), 1 }, { static_cast<uint8>(xi::Job::SCH), 1 }, { static_cast<uint8>(xi::Job::GEO), 1 },
    { static_cast<uint8>(xi::Job::RUN), 1 },
} };

struct SupportOptions
{
    uint8 job[3]{};
    uint8 count{};
};

auto supportRow(const xi::Job a, const xi::Job b = xi::Job::NONE, const xi::Job c = xi::Job::NONE) -> SupportOptions
{
    SupportOptions out;
    out.job[out.count++] = static_cast<uint8>(a);
    if (b != xi::Job::NONE)
    {
        out.job[out.count++] = static_cast<uint8>(b);
    }
    if (c != xi::Job::NONE)
    {
        out.job[out.count++] = static_cast<uint8>(c);
    }
    return out;
}

auto supportOptions(const uint8 home) -> SupportOptions
{
    switch (static_cast<xi::Job>(home))
    {
        case xi::Job::WAR: return supportRow(xi::Job::NIN, xi::Job::SAM, xi::Job::THF);
        case xi::Job::MNK: return supportRow(xi::Job::WAR, xi::Job::NIN, xi::Job::THF);
        case xi::Job::WHM: return supportRow(xi::Job::BLM, xi::Job::RDM);
        case xi::Job::BLM: return supportRow(xi::Job::RDM, xi::Job::WHM);
        case xi::Job::RDM: return supportRow(xi::Job::WHM, xi::Job::BLM, xi::Job::NIN);
        case xi::Job::THF: return supportRow(xi::Job::NIN, xi::Job::WAR);
        case xi::Job::PLD: return supportRow(xi::Job::WAR, xi::Job::NIN);
        case xi::Job::DRK: return supportRow(xi::Job::SAM, xi::Job::WAR);
        case xi::Job::BST: return supportRow(xi::Job::NIN, xi::Job::WAR);
        case xi::Job::BRD: return supportRow(xi::Job::WHM);
        case xi::Job::RNG: return supportRow(xi::Job::NIN, xi::Job::SAM, xi::Job::WAR);
        case xi::Job::SAM: return supportRow(xi::Job::WAR, xi::Job::THF, xi::Job::NIN);
        case xi::Job::NIN: return supportRow(xi::Job::WAR, xi::Job::THF);
        case xi::Job::DRG: return supportRow(xi::Job::SAM, xi::Job::WAR);
        case xi::Job::SMN: return supportRow(xi::Job::RDM, xi::Job::WHM);
        case xi::Job::BLU: return supportRow(xi::Job::NIN, xi::Job::WAR);
        case xi::Job::COR: return supportRow(xi::Job::NIN, xi::Job::WHM);
        case xi::Job::PUP: return supportRow(xi::Job::WAR, xi::Job::WHM);
        case xi::Job::DNC: return supportRow(xi::Job::NIN, xi::Job::WAR);
        case xi::Job::SCH: return supportRow(xi::Job::RDM, xi::Job::WHM);
        case xi::Job::GEO: return supportRow(xi::Job::WHM, xi::Job::RDM);
        case xi::Job::RUN: return supportRow(xi::Job::WAR, xi::Job::SAM);
        default: return supportRow(xi::Job::WAR);
    }
}

// Elvaan like knights and white magic, Tarutaru mages, Mithra scouts, Galka front-liners.
auto raceFavors(const uint8 race, const uint8 job) -> bool
{
    const auto id = static_cast<xi::Job>(job);
    switch (race)
    {
        case 3:
        case 4: return id == xi::Job::WAR || id == xi::Job::PLD || id == xi::Job::DRG || id == xi::Job::WHM || id == xi::Job::RDM;
        case 5:
        case 6: return id == xi::Job::BLM || id == xi::Job::WHM || id == xi::Job::RDM || id == xi::Job::SMN;
        case 7: return id == xi::Job::THF || id == xi::Job::NIN || id == xi::Job::RNG || id == xi::Job::WAR;
        case 8: return id == xi::Job::WAR || id == xi::Job::MNK || id == xi::Job::DRK || id == xi::Job::SAM;
        default: return false;
    }
}

auto jobAbbr(const uint8 job) -> const char*
{
    static constexpr std::array<const char*, 23> names = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    return job < names.size() && names[job][0] != '\0' ? names[job] : "??";
}

auto jobTag(const xi::Job job, const uint8 level) -> std::string
{
    if (job == xi::Job::NONE)
    {
        return "none";
    }
    return fmt::format("{}{}", jobAbbr(static_cast<uint8>(job)), level);
}

auto storedLevel(const CCharEntity* PChar, const uint8 job) -> uint8
{
    if (job == 0 || job >= MAX_JOBTYPE)
    {
        return 0;
    }
    return PChar->jobs.job[job];
}

} // namespace

void teachSpells(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    learnSpells(PChar);
}

// Goals card and ensurePlan share this pick. The support table stays in this file.
auto nameHash(const Bot& bot, const uint8 race, const uint8 home) -> uint32
{
    uint32 hash = 2166136261u;
    for (const char ch : bot.name)
    {
        hash ^= static_cast<uint8>(std::tolower(static_cast<unsigned char>(ch)));
        hash *= 16777619u;
    }
    hash ^= static_cast<uint32>(race) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
    hash ^= static_cast<uint32>(home) + 0x9E3779B9u + (hash << 6) + (hash >> 2);
    return hash;
}

auto pickSupport(const uint32 hash, const uint8 home, const uint8 race) -> uint8
{
    const auto options = supportOptions(home);
    if (options.count == 0)
    {
        return static_cast<uint8>(xi::Job::WAR);
    }
    if ((hash % 4) != 0)
    {
        for (uint8 i = 0; i < options.count; ++i)
        {
            if (raceFavors(race, options.job[i]))
            {
                return options.job[i];
            }
        }
    }
    return options.job[hash % options.count];
}

namespace
{

// `hash` advances so a second extra is not the same draw.
auto pickWeighted(uint32& hash, const uint8 home, const uint8 support, const uint8 race, const uint8 skip) -> uint8
{
    struct Choice
    {
        uint8  job{};
        uint16 weight{};
    };
    std::array<Choice, kExtraWeights.size()> choices{};
    std::size_t                              count = 0;
    uint32                                   total = 0;
    for (const auto& row : kExtraWeights)
    {
        if (row.first == home || row.first == support || row.first == skip || row.first == 0)
        {
            continue;
        }
        auto weight = static_cast<uint16>(row.second);
        if (raceFavors(race, row.first))
        {
            weight = static_cast<uint16>(weight * 2);
        }
        choices[count++] = { row.first, weight };
        total += weight;
    }
    if (count == 0 || total == 0)
    {
        return 0;
    }
    auto cursor = hash % total;
    hash        = hash * 16777619u + 1;
    for (std::size_t i = 0; i < count; ++i)
    {
        if (cursor < choices[i].weight)
        {
            return choices[i].job;
        }
        cursor -= choices[i].weight;
    }
    return choices[count - 1].job;
}

void ensurePlan(Bot& bot, CCharEntity* PChar)
{
    auto share = bots::settingOr<uint32>("bots.JOB_NEVER_CHANGE_SHARE", 25);
    if (share > 100)
    {
        share = 100;
    }
    const auto home = bot.job != 0 ? bot.job : static_cast<uint8>(PChar->GetMJob());
    const bool card = freshStartOn() && goalsOn();
    if (bot.plan.ready && bot.plan.card == card && bot.plan.share == static_cast<uint8>(share) && bot.plan.home == home)
    {
        return;
    }

    auto hash = nameHash(bot, PChar->look.race, home);
    uint8 support  = 0;
    uint8 startJob = 0;
    // A pool row that names a subjob keeps it. Otherwise the table above.
    // start_job is the ladder's third job (WAR for a DRK card). 0 uses the same race default as create.
    // loadPool read the row. A character that was not in that load still queries.
    bool  haveRow = false;
    bool  subNull = true;
    uint8 column  = 0;
    if (const auto* pooled = poolRowOf(bot.charId))
    {
        haveRow  = true;
        subNull  = pooled->subjobNull;
        column   = pooled->subjob;
        startJob = pooled->startJob;
    }
    else if (const auto rset = ([&]
             {
                 bots::BotDbTimer t;
                 return db::preparedStmt("SELECT subjob, start_job FROM bot_pool WHERE charid = ?", bot.charId);
             }());
             rset && rset->next())
    {
        haveRow  = true;
        subNull  = rset->isNull("subjob");
        column   = subNull ? static_cast<uint8>(0) : rset->get<uint8>("subjob");
        startJob = rset->get<uint8>("start_job");
    }
    if (haveRow && !subNull && column != 0 && column != home && column < MAX_JOBTYPE && static_cast<xi::Job>(column) != xi::Job::MON)
    {
        support = column;
    }
    if (support == 0)
    {
        support = pickSupport(hash, home, PChar->look.race);
    }
    if (card && (startJob < 1 || startJob > 6))
    {
        startJob = freshStartJob(home, PChar->look.race);
    }

    JobPlan plan;
    plan.home        = home;
    plan.support     = support;
    plan.start       = card ? startJob : static_cast<uint8>(0);
    plan.share       = static_cast<uint8>(share);
    plan.neverChange = (hash % 100) < share;
    plan.ready       = true;
    plan.card        = card;
    // The card is the home, the support, and the starting job. A random extra would leave the ladder.
    if (card)
    {
        plan.neverChange = false;
        plan.count       = 0;
        plan.extra[0]    = 0;
        plan.extra[1]    = 0;
        bot.plan         = plan;
        return;
    }
    if (!plan.neverChange)
    {
        const bool two = ((hash / 100) % 5) == 0;
        plan.extra[0]  = pickWeighted(hash, home, support, PChar->look.race, 0);
        plan.count     = plan.extra[0] != 0 ? 1 : 0;
        if (two && plan.count == 1)
        {
            plan.extra[1] = pickWeighted(hash, home, support, PChar->look.race, plan.extra[0]);
            if (plan.extra[1] != 0)
            {
                plan.count = 2;
            }
        }
    }
    bot.plan = plan;
}

// A city (the three nations and Jeuno, so a bot's home city), a mog house, or any zone whose moogle can change jobs.
auto inTownOrHome(const CCharEntity* PChar) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    if ((static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0 || PChar->inMogHouse())
    {
        return true;
    }
    return PChar->loc.zone->CanUseMisc(xi::ZoneMisc::Mogmenu);
}

auto jobChangeReady(CCharEntity* PChar) -> bool
{
    const auto minutes = bots::settingOr<uint32>("bots.JOB_CHANGE_MINUTES", 120);
    if (minutes == 0)
    {
        return true;
    }
    const auto played = static_cast<int32>(timer::count_seconds(PChar->GetPlayTime(true)));
    const auto at     = PChar->getCharVar("bot-job-play");
    return at <= 0 || played >= at + static_cast<int32>(minutes) * 60;
}

// In a town or its home city, alone, out of combat, and not on a gather or citizen routine.
auto canChangeJob(Bot& bot) -> bool
{
    if (!settingOr<bool>("bots.JOB_CHANGE", false))
    {
        return false;
    }
    auto* PChar = bot.entity();
    // A fish, craft, gather, or other activity is a trip. The roll waits until the bot is idle, so it lands before the next pick.
    if (PChar == nullptr || PChar->loc.zone == nullptr || bot.citizen || bot.gather || bot.fishing || bot.crafting || bot.activity != Activity::None || kazhamRideBusy(bot.charId))
    {
        return false;
    }
    if (PChar->PParty != nullptr || PChar->isInEvent() || PChar->m_PMonstrosity != nullptr)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal)
    {
        return false;
    }
    if (PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr))
    {
        return false;
    }
    if (!inTownOrHome(PChar))
    {
        return false;
    }
    // A weapon fallback changes back inside the usual wait. The wait still applies to every other change.
    if (!bot.gearRevert && !jobChangeReady(PChar))
    {
        return false;
    }
    return true;
}

auto healerRankOf(const xi::Job job) -> int
{
    return job == xi::Job::WHM ? 2 : job == xi::Job::RDM || job == xi::Job::SCH ? 1 : 0;
}

auto tankRankOf(const xi::Job job) -> int
{
    switch (job)
    {
        case xi::Job::PLD: return 3;
        case xi::Job::NIN:
        case xi::Job::RUN: return 2;
        case xi::Job::WAR: return 1;
        default: return 0;
    }
}

auto fillsRole(const uint8 role, const xi::Job job) -> bool
{
    if (role == 0)
    {
        return isTank(job);
    }
    if (role == 1)
    {
        return healerRankOf(job) > 0;
    }
    if (role == 2)
    {
        return job == xi::Job::RDM || job == xi::Job::BRD || job == xi::Job::COR || job == xi::Job::GEO;
    }
    return false;
}

auto roleRank(const uint8 role, const xi::Job job) -> int
{
    if (role == 0)
    {
        return tankRankOf(job);
    }
    if (role == 1)
    {
        return healerRankOf(job);
    }
    return 0;
}

// A new job is stored at 1 so the mog-house change has a level to load. SaveCharJob writes char_jobs.
void ensureLevel(CCharEntity* PChar, const xi::Job job)
{
    const auto id = static_cast<uint8>(job);
    if (id == 0 || id >= MAX_JOBTYPE)
    {
        return;
    }
    // FRESH_START forces playerJobsOn(), and JOB_UNLOCKS_EX locks BLU through RUN the same way.
    // The quest script sets the unlock bit. A bit that is already set with no level still needs level 1.
    const bool questLocked = playerJobsOn() || (jobUnlocksExOn() && id >= 16 && id <= 22);
    if (questLocked)
    {
        if ((PChar->jobs.unlocked & (1u << id)) == 0)
        {
            return;
        }
        if (PChar->jobs.job[id] == 0)
        {
            PChar->jobs.job[id] = 1;
            charutils::SaveCharJob(PChar, job);
        }
        return;
    }
    PChar->jobs.unlocked |= (1u << id);
    if (PChar->jobs.job[id] == 0)
    {
        PChar->jobs.job[id] = 1;
    }
    charutils::SaveCharJob(PChar, job);
}

// The support job, once the main is high enough for a sub. Levelling the support itself uses the home job as the sub.
auto supportFor(const CCharEntity* PChar, const JobPlan& plan, const uint8 mainJob) -> uint8
{
    if (storedLevel(PChar, mainJob) < settings::get<uint8>("main.SUBJOB_QUEST_LEVEL"))
    {
        return 0;
    }
    auto sub = plan.support;
    if (sub == mainJob)
    {
        sub = plan.home;
    }
    if (sub == 0 || sub == mainJob || sub >= MAX_JOBTYPE)
    {
        return 0;
    }
    // A sub never gains experience, so a fresh level-1 support job would replace a working sub for good.
    // Keep the current sub while it is higher; the support job takes over once it has been levelled as a main.
    const auto current = static_cast<uint8>(PChar->GetSJob());
    if (current != 0 && current != mainJob && current != sub && storedLevel(PChar, current) > storedLevel(PChar, sub))
    {
        return 0;
    }
    return sub;
}

// GP_CLI_COMMAND_MYROOM_JOB::process (src/map/packets/c2s/0x100_myroom_job.cpp). Gear is put back by prepare() after this.
void mirrorJobChange(CCharEntity* PChar, const uint8 mainIndex, const uint8 subIndex)
{
    if (PChar->PPet != nullptr && PChar->PPet->objtype == TYPE_MOB)
    {
        petutils::DespawnPet(PChar);
    }

    const xi::Job prevMainJob    = PChar->GetMJob();
    const xi::Job prevSubJob     = PChar->GetSJob();
    const bool    hadBlueMage    = prevMainJob == xi::Job::BLU || prevSubJob == xi::Job::BLU;
    const bool    changingMainJob = mainIndex > 0;

    charutils::SaveJobChangeGear(PChar);

    if (changingMainJob)
    {
        PChar->resetPetZoningInfo();

        charutils::RemoveAllEquipment(PChar);
        PChar->SetMJob(mainIndex);

        if (PChar->GetSJob() == PChar->GetMJob())
        {
            // Bit 0 is the support-job unlock from the quest. Do not invent a sub before that.
            // Skipping the swap left the two jobs equal, which the client handler never allows.
            if (!subjobQuestOn() || (PChar->jobs.unlocked & 1u) != 0)
            {
                PChar->SetSJob(static_cast<uint8>(prevMainJob));
            }
            else
            {
                PChar->SetSJob(0);
            }
        }

        PChar->SetMLevel(PChar->jobs.job[static_cast<uint8>(PChar->GetMJob())]);
        // jobs.job[0] is not a loaded level. NONE has no sub level.
        if (PChar->GetSJob() == xi::Job::NONE)
        {
            PChar->SetSLevel(0);
        }
        else
        {
            PChar->SetSLevel(PChar->jobs.job[static_cast<uint8>(PChar->GetSJob())]);
        }

        puppetutils::LoadAutomaton(PChar);

        const bool canUseMeritMode = PChar->jobs.job[static_cast<uint8>(PChar->GetMJob())] >= 75 && charutils::hasKeyItem(PChar, xi::KeyItem::LimitBreaker);
        if (!canUseMeritMode && PChar->MeritMode)
        {
            if (([&]
            {
                bots::BotDbTimer t;
                return db::preparedStmt("UPDATE char_exp SET mode = ? WHERE charid = ? LIMIT 1", 0, PChar->id);
            }()))
            {
                PChar->MeritMode = false;
            }
        }
    }

    const bool changingSubJob    = subIndex > 0;
    const bool subJobMatchesMain = subIndex == static_cast<uint8>(PChar->GetMJob());

    if (changingSubJob && !subJobMatchesMain && (!subjobQuestOn() || (PChar->jobs.unlocked & 1u) != 0))
    {
        PChar->resetPetZoningInfo();

        PChar->SetSJob(subIndex);
        PChar->SetSLevel(PChar->jobs.job[static_cast<uint8>(PChar->GetSJob())]);

        puppetutils::LoadAutomaton(PChar);

        xi::DamageType subType = xi::DamageType::None;
        if (auto* weapon = dynamic_cast<CItemWeapon*>(PChar->m_Weapons[SLOT_SUB]))
        {
            subType = weapon->getDmgType();
        }

        if (subType > xi::DamageType::None && subType < xi::DamageType::HandToHand)
        {
            charutils::UnequipItem(PChar, SLOT_SUB);
        }
    }

    const bool hasBlueMage = PChar->GetMJob() == xi::Job::BLU || PChar->GetSJob() == xi::Job::BLU;
    if (hasBlueMage && !hadBlueMage)
    {
        blueutils::LoadSetSpells(PChar);
    }
    else if (hasBlueMage)
    {
        blueutils::ValidateBlueSpells(PChar);
    }
    else if (hadBlueMage)
    {
        blueutils::UnequipAllBlueSpells(PChar);
    }

    charutils::SetStyleLock(PChar, false);
    luautils::CheckForGearSet(PChar);

    jobpointutils::RefreshGiftMods(PChar);
    charutils::BuildingCharSkillsTable(PChar);
    charutils::CalculateStats(PChar);
    charutils::BuildingCharTraitsTable(PChar);
    PChar->PRecastContainer->ChangeJob();
    charutils::BuildingCharAbilityTable(PChar);
    charutils::BuildingCharWeaponSkills(PChar);

    if (changingMainJob)
    {
        charutils::LoadJobChangeGear(PChar);
    }

    if (auto* PTeleport = PChar->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Teleport))
    {
        PTeleport->SetPower(0);
    }

    PChar->StatusEffectContainer->DelStatusEffectsByFlag(xi::StatusEffectFlag::Dispelable | xi::StatusEffectFlag::Roll | xi::StatusEffectFlag::OnJobchange);

    if (PChar->PAI != nullptr && (PChar->PAI->IsCurrentState<CMagicState>() || PChar->PAI->IsCurrentState<CItemState>()))
    {
        PChar->PAI->InterruptStates();
    }

    // clang-format off
    PChar->ForParty([](CBattleEntity* PMember)
    {
        static_cast<CCharEntity*>(PMember)->PLatentEffectContainer->CheckLatentsPartyJobs();
    });
    // clang-format on

    PChar->UpdateHealth();

    PChar->health.hp = PChar->GetMaxHP();
    PChar->health.mp = PChar->GetMaxMP();
    PChar->updatemask |= UPDATE_HP;

    charutils::SaveCharStats(PChar);
    charutils::SaveCharJob(PChar, PChar->GetMJob());
    if (PChar->GetSJob() != xi::Job::NONE)
    {
        charutils::SaveCharJob(PChar, PChar->GetSJob());
    }

    PChar->pushPacket<GP_SERV_COMMAND_JOB_INFO>(PChar);
    PChar->pushPacket<CCharStatusPacket>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_CLISTATUS>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_CLISTATUS2>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_ABIL_RECAST>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_COMMAND_DATA>(PChar);
    charutils::SendExtendedJobPackets(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_MISCDATA::MERITS>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_MISCDATA::MONSTROSITY1>(PChar);
    PChar->pushPacket<GP_SERV_COMMAND_MISCDATA::MONSTROSITY2>(PChar);
    PChar->pushPacket<CCharSyncPacket>(PChar);
}

void markJobChange(Bot& bot, CCharEntity* PChar)
{
    const auto played = static_cast<int32>(timer::count_seconds(PChar->GetPlayTime(true)));
    PChar->setCharVar("bot-job-play", played);
    charutils::SavePlayTime(PChar);
    askRegear(bot, "job", static_cast<uint16>(PChar->GetMJob()));
    bot.wearCheck = true;
    bot.skipIds.clear();
    bot.bareRanged = false;
    bot.weaponTryAt    = {};
    bot.weaponFellBack = false;
    bot.armourTried    = false;
    const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
    const bool starter   = soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelow && PChar->loc.zone != nullptr &&
                    !inStartingArea(PChar->getZone());
    // PLAYER_ITEMS buys a weapon and cheap armour before that walk. Off, the old leave-town path is unchanged.
    if (playerItemsOn())
    {
        bot.armGear   = true;
        bot.toStarter = false;
    }
    else
    {
        bot.toStarter = starter;
    }
}

// MNK and PUP fight with their hands. Every other job needs a weapon it can equip.
auto fightsUnarmed(const xi::Job job) -> bool
{
    return job == xi::Job::MNK || job == xi::Job::PUP;
}

auto weaponWord(const SkillType skill) -> const char*
{
    switch (skill)
    {
        case SkillType::HandToHand: return "hand-to-hand";
        case SkillType::Dagger:     return "dagger";
        case SkillType::Sword:      return "sword";
        case SkillType::GreatSword: return "great sword";
        case SkillType::Axe:        return "axe";
        case SkillType::GreatAxe:   return "great axe";
        case SkillType::Scythe:     return "scythe";
        case SkillType::Polearm:    return "polearm";
        case SkillType::Katana:     return "katana";
        case SkillType::GreatKatana: return "great katana";
        case SkillType::Club:       return "club";
        case SkillType::Staff:      return "staff";
        default:                    return "weapon";
    }
}

// A real weapon in the main slot, not the bare-hand stand-in CheckUnarmedWeapon puts on an empty slot.
auto mainPieceOk(const CCharEntity* PChar, const CItem* PItem) -> bool
{
    const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem);
    if (PChar == nullptr || PWeapon == nullptr || PWeapon->getID() == 0 || PWeapon->getDelay() == 0 || PWeapon->getSkillType() == SkillType::Fishing)
    {
        return false;
    }
    return usable(PWeapon, PChar->GetMJob(), PChar->GetMLevel(), PChar->look.race);
}

// Inventory, the wardrobes, and (when the server allows it) the satchel, sack, and case.
// The same bags wearOwned equips from. Slot 0 of the inventory is the gil row.
template <typename Fn>
void forEachGearSlot(CCharEntity* PChar, Fn&& fn)
{
    if (PChar == nullptr)
    {
        return;
    }
    std::array<xi::Container, 14> bags{};
    uint8                         bagsN = 0;
    const auto                    addBag = [&](const xi::Container id)
    {
        if (bagsN >= bags.size())
        {
            return;
        }
        if (const auto* PBag = PChar->getStorage(id); PBag != nullptr && PBag->GetSize() > 0)
        {
            bags[bagsN++] = id;
        }
    };
    addBag(xi::Container::Inventory);
    addBag(xi::Container::Wardrobe);
    addBag(xi::Container::Wardrobe2);
    addBag(xi::Container::Wardrobe3);
    addBag(xi::Container::Wardrobe4);
    addBag(xi::Container::Wardrobe5);
    addBag(xi::Container::Wardrobe6);
    addBag(xi::Container::Wardrobe7);
    addBag(xi::Container::Wardrobe8);
    if (settings::get<bool>("main.EQUIP_FROM_OTHER_CONTAINERS"))
    {
        addBag(xi::Container::MogSatchel);
        addBag(xi::Container::MogSack);
        addBag(xi::Container::MogCase);
    }
    for (uint8 bag = 0; bag < bagsN; ++bag)
    {
        auto* PBag = PChar->getStorage(bags[bag]);
        if (PBag == nullptr)
        {
            continue;
        }
        const uint8 first = bags[bag] == xi::Container::Inventory ? 1 : 0;
        for (uint8 at = first; at <= PBag->GetSize(); ++at)
        {
            fn(bags[bag], at, PBag->GetItem(at));
        }
    }
}

// Free-slot counts and item ids for the bags forEachGearSlot walks. An add, a remove, or a
// one-for-one swap changes it. A stack that only changes quantity keeps the same stamp, and the
// few-second hold below is what still covers that.
auto gearStamp(CCharEntity* PChar) -> uint32
{
    uint32 stamp = 2166136261u;
    const auto mix = [&](const uint32 value)
    {
        stamp ^= value;
        stamp *= 16777619u;
    };
    const auto mixBag = [&](const xi::Container id)
    {
        const auto* PBag = PChar->getStorage(id);
        if (PBag == nullptr || PBag->GetSize() == 0)
        {
            mix(0);
            return;
        }
        mix((static_cast<uint32>(PBag->GetSize()) << 16) | PBag->GetFreeSlotsCount());
        // Slot 0 of the inventory is gil. Mixing that would drop the cache on every coin.
        const uint8 first = id == xi::Container::Inventory ? 1 : 0;
        for (uint8 at = first; at <= PBag->GetSize(); ++at)
        {
            if (const auto* PItem = PBag->GetItem(at); PItem != nullptr && PItem->getID() != 0)
            {
                mix(PItem->getID());
            }
        }
    };
    mixBag(xi::Container::Inventory);
    mixBag(xi::Container::Wardrobe);
    mixBag(xi::Container::Wardrobe2);
    mixBag(xi::Container::Wardrobe3);
    mixBag(xi::Container::Wardrobe4);
    mixBag(xi::Container::Wardrobe5);
    mixBag(xi::Container::Wardrobe6);
    mixBag(xi::Container::Wardrobe7);
    mixBag(xi::Container::Wardrobe8);
    if (settings::get<bool>("main.EQUIP_FROM_OTHER_CONTAINERS"))
    {
        mixBag(xi::Container::MogSatchel);
        mixBag(xi::Container::MogSack);
        mixBag(xi::Container::MogCase);
    }
    return stamp;
}

// Inventory only, and the quantity is part of it. gearStamp leaves a quantity change out on purpose:
// a crystal taken off a second stack does not change which ids are in the bag, and that is when two
// partial stacks need to be merged. Slot 0 is gil.
auto inventoryStamp(const CCharEntity* PChar) -> uint32
{
    uint32 stamp = 2166136261u;
    const auto mix = [&](const uint32 value)
    {
        stamp ^= value;
        stamp *= 16777619u;
    };
    const auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr)
    {
        return stamp;
    }
    mix(PBag->GetSize());
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr || PItem->getID() == 0)
        {
            mix(0);
            continue;
        }
        mix(PItem->getID());
        mix(PItem->getQuantity());
        mix(PItem->isBusy() ? 1u : 0u);
    }
    return stamp;
}

// One answer per character, job, level, and slot. A bag-count or item-id change drops it at once.
// The same stamp is trusted for a few seconds, which is as long as a player can see a piece the
// stamp did not notice (a stack whose quantity changed and whose ids did not).
struct OwnKey
{
    uint32 charId{};
    uint8  job{};
    uint8  level{};
    uint8  slot{};

    auto operator<(const OwnKey& other) const -> bool
    {
        if (charId != other.charId)
        {
            return charId < other.charId;
        }
        if (job != other.job)
        {
            return job < other.job;
        }
        if (level != other.level)
        {
            return level < other.level;
        }
        return slot < other.slot;
    }
};

struct OwnHit
{
    uint32            stamp{};
    uint16            item{};
    timer::time_point at{};
};

constexpr auto kOwnHold = std::chrono::seconds(3);

std::map<OwnKey, OwnHit> ownedHits;
timer::time_point        ownedSwept{};

auto recallOwned(CCharEntity* PChar, const uint8 job, const uint8 level, const uint8 slot, const uint32 stamp) -> std::optional<uint16>
{
    const auto now = timer::now();
    if (ownedSwept == timer::time_point{} || now >= ownedSwept + std::chrono::seconds(30))
    {
        ownedSwept = now;
        std::erase_if(ownedHits, [&](const auto& row) { return now >= row.second.at + kOwnHold; });
    }
    const auto it = ownedHits.find(OwnKey{ PChar->id, job, level, slot });
    if (it != ownedHits.end() && it->second.stamp == stamp && now < it->second.at + kOwnHold)
    {
        return it->second.item;
    }
    return std::nullopt;
}

void rememberOwned(CCharEntity* PChar, const uint8 job, const uint8 level, const uint8 slot, const uint16 item, const uint32 stamp)
{
    ownedHits.insert_or_assign(OwnKey{ PChar->id, job, level, slot }, OwnHit{ stamp, item, timer::now() });
}

// Best main-hand weapon already in a bag wearOwned can equip from. Preferred skill first, then damage per delay.
// knownStamp: gearStamp(PChar) already taken by a caller whose bags have not changed since (see prepare). Without it the
// bags are walked here.
auto ownedMain(CCharEntity* PChar, const uint8 job, const uint8 level, const std::optional<uint32> knownStamp = std::nullopt) -> uint16
{
    tickprof::Span span(tickprof::Part::Gear);
    if (PChar == nullptr || job == 0 || static_cast<xi::Job>(job) == xi::Job::MON)
    {
        return 0;
    }
    const auto stamp = knownStamp ? *knownStamp : gearStamp(PChar);
    if (const auto hit = recallOwned(PChar, job, level, SLOT_MAIN, stamp))
    {
        return *hit;
    }
    const auto skills    = preferredSkills(static_cast<xi::Job>(job));
    const auto race      = PChar->look.race;
    uint16     bestId    = 0;
    auto       bestRank  = skills.size();
    int32      bestScore = -1;
    forEachGearSlot(PChar, [&](xi::Container, uint8, CItem* PItem)
    {
        const auto* PWeapon = PItem != nullptr ? dynamic_cast<const CItemWeapon*>(PItem) : nullptr;
        if (PWeapon == nullptr || PWeapon->getID() == 0 || PWeapon->getDelay() == 0 || (PWeapon->getEquipSlotId() & (1u << SLOT_MAIN)) == 0 ||
            PWeapon->getSkillType() == SkillType::Fishing || !usable(PWeapon, static_cast<xi::Job>(job), level, race))
        {
            return;
        }
        const auto rank  = static_cast<std::size_t>(std::ranges::find(skills, PWeapon->getSkillType()) - skills.begin());
        const auto score = static_cast<int32>(PWeapon->getDamage() * 100000 / PWeapon->getDelay());
        if (bestId == 0 || rank < bestRank || (rank == bestRank && score > bestScore))
        {
            bestId    = PWeapon->getID();
            bestRank  = rank;
            bestScore = score;
        }
    });
    rememberOwned(PChar, job, level, SLOT_MAIN, bestId, stamp);
    return bestId;
}

// A piece the bag already holds for this slot, when the plan's piece is not there. Main prefers the job's weapon skill.
// knownStamp as for ownedMain.
auto ownedForSlot(CCharEntity* PChar, const uint8 slot, const std::optional<uint32> knownStamp = std::nullopt) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    if (slot == SLOT_MAIN)
    {
        return ownedMain(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel(), knownStamp);
    }
    const auto job   = PChar->GetMJob();
    const auto level = PChar->GetMLevel();
    const auto stamp = knownStamp ? *knownStamp : gearStamp(PChar);
    if (const auto hit = recallOwned(PChar, static_cast<uint8>(job), level, slot, stamp))
    {
        return *hit;
    }
    const auto race  = PChar->look.race;
    uint16     bestId = 0;
    int32      best   = -1;
    forEachGearSlot(PChar, [&](xi::Container, uint8, CItem* PItem)
    {
        const auto* PEquip = PItem != nullptr ? dynamic_cast<const CItemEquipment*>(PItem) : nullptr;
        if (PEquip == nullptr || !usable(PEquip, job, level, race) || (PEquip->getEquipSlotId() & (1u << slot)) == 0)
        {
            return;
        }
        if (slot == SLOT_SUB)
        {
            if (!PEquip->IsShield())
            {
                return;
            }
        }
        else if (dynamic_cast<const CItemWeapon*>(PEquip) != nullptr)
        {
            return;
        }
        const auto score = armourScore(PEquip, job);
        if (score > best)
        {
            best   = score;
            bestId = PEquip->getID();
        }
    });
    rememberOwned(PChar, static_cast<uint8>(job), level, slot, bestId, stamp);
    return bestId;
}

auto jobOpen(const CCharEntity* PChar, const uint8 id) -> bool
{
    if (PChar == nullptr || id == 0 || id >= MAX_JOBTYPE || static_cast<xi::Job>(id) == xi::Job::MON)
    {
        return false;
    }
    return (PChar->jobs.unlocked & (1u << id)) != 0;
}

// A job this bot can fight on with what it already owns: the previous job, else MNK or PUP, else any job with a weapon.
auto suitedJob(const Bot& bot, CCharEntity* PChar, const uint8 avoid) -> uint8
{
    const auto current = static_cast<uint8>(PChar->GetMJob());
    const auto suits   = [&](const uint8 id) -> bool
    {
        if (!jobOpen(PChar, id) || id == current || id == avoid)
        {
            return false;
        }
        if (id == static_cast<uint8>(xi::Job::MNK) || id == static_cast<uint8>(xi::Job::PUP))
        {
            return true;
        }
        const auto level = PChar->jobs.job[id] == 0 ? static_cast<uint8>(1) : PChar->jobs.job[id];
        return ownedMain(PChar, id, level) != 0;
    };
    if (suits(bot.prevFightJob))
    {
        return bot.prevFightJob;
    }
    if (suits(static_cast<uint8>(xi::Job::MNK)))
    {
        return static_cast<uint8>(xi::Job::MNK);
    }
    if (suits(static_cast<uint8>(xi::Job::PUP)))
    {
        return static_cast<uint8>(xi::Job::PUP);
    }
    uint8 best      = 0;
    uint8 bestLevel = 0;
    for (uint8 id = 1; id < MAX_JOBTYPE; ++id)
    {
        if (!suits(id))
        {
            continue;
        }
        const auto level = PChar->jobs.job[id];
        if (best == 0 || level > bestLevel)
        {
            best      = id;
            bestLevel = level;
        }
    }
    return best;
}

auto preferSkills(const xi::Job job, xi::SkillType* out, const uint8 cap) -> uint8
{
    uint8 n = 0;
    for (const auto skill : preferredSkills(job))
    {
        if (n >= cap)
        {
            break;
        }
        out[n++] = skill;
    }
    return n;
}

// A refused equip is skipped for this long, then the piece can be tried again. Not forever, and not the next tick.
constexpr auto kWearNoteFor = std::chrono::minutes(5);

auto wearNotedLive(const Bot& bot, const uint16 id, const timer::time_point now) -> bool
{
    if (id == 0)
    {
        return false;
    }
    for (std::size_t i = 0; i < kWearNoted; ++i)
    {
        if (bot.wearNoted[i] == id && bot.wearNotedAt[i] != timer::time_point{} && now < bot.wearNotedAt[i])
        {
            return true;
        }
    }
    return false;
}

void rememberWearNote(Bot& bot, const uint16 id, const timer::time_point now)
{
    if (id == 0)
    {
        return;
    }
    const auto until = now + kWearNoteFor;
    int        slot  = -1;
    for (std::size_t i = 0; i < kWearNoted; ++i)
    {
        const bool live = bot.wearNoted[i] != 0 && bot.wearNotedAt[i] != timer::time_point{} && now < bot.wearNotedAt[i];
        if (live && bot.wearNoted[i] == id)
        {
            bot.wearNotedAt[i] = until;
            return;
        }
        if (!live && slot < 0)
        {
            slot = static_cast<int>(i);
        }
    }
    if (slot < 0)
    {
        slot = 0;
        for (std::size_t i = 1; i < kWearNoted; ++i)
        {
            if (bot.wearNotedAt[i] < bot.wearNotedAt[static_cast<std::size_t>(slot)])
            {
                slot = static_cast<int>(i);
            }
        }
    }
    bot.wearNoted[static_cast<std::size_t>(slot)]   = id;
    bot.wearNotedAt[static_cast<std::size_t>(slot)] = until;
}

void forgetWearNote(Bot& bot, const uint16 id)
{
    if (id == 0)
    {
        return;
    }
    for (std::size_t i = 0; i < kWearNoted; ++i)
    {
        if (bot.wearNoted[i] == id)
        {
            bot.wearNoted[i]   = 0;
            bot.wearNotedAt[i] = {};
        }
    }
}

void clearWearNotes(Bot& bot)
{
    for (std::size_t i = 0; i < kWearNoted; ++i)
    {
        bot.wearNoted[i]   = 0;
        bot.wearNotedAt[i] = {};
    }
}

// At most kSortPerTick inventory sorts commit on one logic tick. The counter resets when the tick
// changes. A bag with nothing to write returns before this, so it does not spend the budget, and the
// next dirty bot in this pass or the next routine pass is the one that writes.
auto sortWriteAllowed(const timer::time_point tick) -> bool
{
    static timer::time_point budgetTick{};
    static uint8             budgetUsed = 0;
    if (budgetTick != tick)
    {
        budgetTick = tick;
        budgetUsed = 0;
    }
    if (budgetUsed >= kSortPerTick)
    {
        return false;
    }
    ++budgetUsed;
    return true;
}

} // namespace

// Learned blue spells only, in plan order, within the slots and set points a player would have.
// Unlearned spells stay unlearned. The set is rebuilt when the level or the known list changes.
void equipLearnedBlue(Bot& bot, CCharEntity* PChar)
{
    bot.blueDirty = false;
    if (PChar == nullptr || !blueLearnOn() || PChar->GetMJob() != xi::Job::BLU)
    {
        return;
    }
    const auto level = PChar->GetMLevel();
    bot.blueSetLevel = level;

    const auto slots  = blueutils::GetTotalSlots(PChar);
    const auto maxPts = blueutils::GetTotalBlueMagicPoints(PChar);
    if (slots == 0 || maxPts == 0)
    {
        return;
    }

    std::vector<CBlueSpell*> order;
    auto                     consider = [&](CSpell* PSpell)
    {
        auto* PBlue = dynamic_cast<CBlueSpell*>(PSpell);
        if (PBlue == nullptr)
        {
            return;
        }
        const auto need = PBlue->getJob(xi::Job::BLU);
        if (need == 0 || need > level || !charutils::hasSpell(PChar, static_cast<uint16>(PBlue->getID())))
        {
            return;
        }
        if (std::ranges::find(order, PBlue) == order.end())
        {
            order.push_back(PBlue);
        }
    };
    for (const auto& row : kBluePlan)
    {
        consider(spell::GetSpell(static_cast<xi::Spell>(row.spell)));
    }

    std::vector<CBlueSpell*> rest;
    for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
    {
        auto* PSpell = spell::GetSpell(static_cast<xi::Spell>(id));
        if (PSpell == nullptr || PSpell->getSpellGroup() != xi::SpellGroup::Blue || !charutils::hasSpell(PChar, id))
        {
            continue;
        }
        auto* PBlue = static_cast<CBlueSpell*>(PSpell);
        if (PBlue->getJob(xi::Job::BLU) == 0 || PBlue->getJob(xi::Job::BLU) > level)
        {
            continue;
        }
        if (std::ranges::find(order, PBlue) != order.end())
        {
            continue;
        }
        rest.push_back(PBlue);
    }
    std::ranges::sort(rest, [](CBlueSpell* a, CBlueSpell* b)
                      {
                          const auto la = a->getJob(xi::Job::BLU);
                          const auto lb = b->getJob(xi::Job::BLU);
                          if (la != lb)
                          {
                              return la < lb;
                          }
                          if (a->getSetPoints() != b->getSetPoints())
                          {
                              return a->getSetPoints() < b->getSetPoints();
                          }
                          return static_cast<uint16>(a->getID()) < static_cast<uint16>(b->getID());
                      });
    order.insert(order.end(), rest.begin(), rest.end());

    std::vector<CBlueSpell*> chosen;
    int                      pts = 0;
    for (auto* PBlue : order)
    {
        if (chosen.size() >= slots)
        {
            break;
        }
        const int cost = PBlue->getSetPoints();
        if (pts + cost > maxPts)
        {
            continue;
        }
        chosen.push_back(PBlue);
        pts += cost;
    }

    bool same = true;
    int  curN = 0;
    for (uint8 slot = 0; slot < 20; ++slot)
    {
        if (PChar->m_SetBlueSpells[slot] != 0)
        {
            ++curN;
        }
    }
    if (curN != static_cast<int>(chosen.size()))
    {
        same = false;
    }
    else
    {
        for (std::size_t i = 0; i < chosen.size(); ++i)
        {
            const auto packed = static_cast<uint16>(chosen[i]->getID()) - 0x200;
            if (PChar->m_SetBlueSpells[i] != packed)
            {
                same = false;
                break;
            }
        }
    }
    if (same)
    {
        return;
    }

    if (curN > 0)
    {
        blueutils::UnequipAllBlueSpells(PChar);
    }
    for (uint8 slot = 0; slot < chosen.size(); ++slot)
    {
        blueutils::SetBlueSpell(PChar, chosen[slot], slot, true);
    }
    blueutils::CalculateTraits(PChar);
    charutils::BuildingCharTraitsTable(PChar);
    settleBlueSet(PChar);
    ShowInfoFmt("bots: {} sets blue {} spells ({}/{})", bot.name, chosen.size(), pts, maxPts);
}

// The piece a buy trip asks for: the first slot in the same plan prepare equips, skipping ammo.
// Ammo is AH_BUY_AMMO. A Puppetmaster's Animator is ranged gear; its oil stays in the ammo slot.
auto nextGearBuy(CCharEntity* PChar) -> uint16
{
    if (PChar == nullptr)
    {
        return 0;
    }
    auto plan = planGear(PChar->GetMJob(), PChar->GetMLevel(), PChar->look.race);
    if (PChar->GetMJob() == xi::Job::PUP)
    {
        plan[SLOT_RANGED] = kAnimator;
        plan[SLOT_AMMO]   = kAutomatonOil;
    }
    for (uint8 slot = 0; slot < plan.size(); ++slot)
    {
        if (slot == SLOT_AMMO || plan[slot] == 0)
        {
            continue;
        }
        if (charutils::getItemCount(PChar, plan[slot]) == 0)
        {
            return plan[slot];
        }
    }
    return 0;
}

void playerPlan(const Bot& bot, CCharEntity* PChar, uint16* out)
{
    std::array<uint16, 16> plan{};
    if (PChar != nullptr)
    {
        const bool shaped = playerItemsOn();
        plan = planGear(PChar->GetMJob(), PChar->GetMLevel(), PChar->look.race, shaped ? bot.skipIds.data() : nullptr, shaped ? bot.skipIds.size() : 0, shaped && bot.bareRanged);
        if (PChar->GetMJob() == xi::Job::PUP)
        {
            plan[SLOT_RANGED] = kAnimator;
            plan[SLOT_AMMO]   = kAutomatonOil;
        }
    }
    for (uint8 slot = 0; slot < plan.size(); ++slot)
    {
        out[slot] = plan[slot];
    }
}

void wearOwned(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    // Wear, not Gear. The upkeep caller already opens a Wear span; the same part is counted once.
    // A purchase calls this on its own, and that time stays out of the vendor-scan bucket.
    tickprof::Span span(tickprof::Part::Wear);
    if (!playerItemsOn() || PChar == nullptr || PChar->loc.zone == nullptr || PChar->status != xi::Status::Normal || PChar->isDead() ||
        PChar->isInEvent() || PChar->requestedZoneChange || bot.fishing)
    {
        return;
    }
    // The staff stays on until the result is logged. The roll is the next ability tick, and this
    // pass used to put the axe back first, so the logged percent was the staff and the roll was not.
    // A job change, or a charm that never got a result, must not leave this set forever.
    if (bot.bstCharm != 0)
    {
        const auto now   = timer::now();
        const bool stale = bot.bstCharmAt == timer::time_point{} || now >= bot.bstCharmAt + std::chrono::seconds(3);
        if (!bstSoloer(PChar) || stale)
        {
            bot.bstCharm     = 0;
            bot.bstCharmAt   = {};
            bot.bstCharmHold = 0;
            bot.bstRefuse    = 0;
        }
        else
        {
            return;
        }
    }
    // A charm piece was just put on. The next pass would swap the axe back before Charm is sent.
    if (bot.bstCharmHold > 0)
    {
        --bot.bstCharmHold;
        return;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return;
    }

    const auto job   = PChar->GetMJob();
    const auto level = PChar->GetMLevel();
    const auto race  = PChar->look.race;
    // A refusal is remembered for this job and this main hand, and only until its timer.
    // Changing either makes every noted piece worth another try.
    const auto* PMainNow = PChar->getEquip(SLOT_MAIN);
    const auto  mainNow  = PMainNow != nullptr ? PMainNow->getID() : static_cast<uint16>(0);
    const auto  jobNow   = static_cast<uint8>(job);
    const auto  now      = timer::now();
    if (bot.wearNotedJob != jobNow || bot.wearNotedMain != mainNow)
    {
        bot.wearNotedJob  = jobNow;
        bot.wearNotedMain = mainNow;
        clearWearNotes(bot);
    }
    uint16     plan[16]{};
    playerPlan(bot, PChar, plan);
    // A piece the plan did not ask for, and one held for a trade or an auction, stays in the bag.
    // skipIds are pieces the plan already refused. The plan's own piece is still worn.
    const auto heldBack = [&](const CItem* PItem) -> bool
    {
        if (PItem == nullptr)
        {
            return false;
        }
        const auto id = PItem->getID();
        return std::ranges::find(bot.skipIds, id) != bot.skipIds.end() || tradeKept(id) || auctionHoldsReplaced(bot, PItem);
    };

    const auto fits = [&](const CItemEquipment* PItem, const uint8 slot) -> bool
    {
        if (PItem == nullptr || PItem->getID() == 0 || !usable(PItem, job, level, race) || (PItem->getEquipSlotId() & (1u << slot)) == 0)
        {
            return false;
        }
        if (slot == SLOT_SUB)
        {
            return PItem->IsShield();
        }
        if (slot == SLOT_MAIN || slot == SLOT_RANGED)
        {
            const auto* PWeapon = dynamic_cast<const CItemWeapon*>(PItem);
            return PWeapon != nullptr && PWeapon->getDelay() != 0 && PWeapon->getSkillType() != SkillType::Fishing;
        }
        return true;
    };
    const auto skills = preferredSkills(job);
    const auto beats  = [&](const CItemEquipment* PCand, const CItemEquipment* PWorn, const uint8 slot) -> bool
    {
        if (!fits(PCand, slot))
        {
            return false;
        }
        const bool candPlan = plan[slot] != 0 && PCand->getID() == plan[slot];
        const bool wornPlan = PWorn != nullptr && plan[slot] != 0 && PWorn->getID() == plan[slot];
        // The plan piece wins, even when another owned piece scores higher. That other piece is what prepare used to delete.
        if (wornPlan)
        {
            return false;
        }
        if (candPlan)
        {
            return true;
        }
        if (PWorn == nullptr || !fits(PWorn, slot))
        {
            return true;
        }
        const auto* PCandWeapon = dynamic_cast<const CItemWeapon*>(PCand);
        const auto* PWornWeapon = dynamic_cast<const CItemWeapon*>(PWorn);
        if (PCandWeapon != nullptr && PWornWeapon != nullptr && PCandWeapon->getDelay() != 0 && PWornWeapon->getDelay() != 0 &&
            (slot == SLOT_MAIN || slot == SLOT_RANGED || slot == SLOT_AMMO))
        {
            const auto rankOf = [&](const xi::SkillType skill) -> std::size_t
            {
                return static_cast<std::size_t>(std::ranges::find(skills, skill) - skills.begin());
            };
            const auto candRank = rankOf(PCandWeapon->getSkillType());
            const auto wornRank = rankOf(PWornWeapon->getSkillType());
            const auto candHit  = PCandWeapon->getDamage() * 100000 / PCandWeapon->getDelay();
            const auto wornHit  = PWornWeapon->getDamage() * 100000 / PWornWeapon->getDelay();
            return candRank < wornRank || (candRank == wornRank && candHit > wornHit);
        }
        return armourScore(PCand, job) > armourScore(PWorn, job);
    };

    bool changed = false;
    for (uint8 slot = SLOT_MAIN; slot <= SLOT_BACK; ++slot)
    {
        const CItemEquipment* PBest = nullptr;
        uint8                 fromSlot = 0;
        xi::Container         fromBag  = xi::Container::Inventory;
        forEachGearSlot(PChar, [&](const xi::Container bag, const uint8 at, CItem* PItem)
        {
            const auto* PEquip = PItem != nullptr ? dynamic_cast<const CItemEquipment*>(PItem) : nullptr;
            if (PItem != nullptr && wearNotedLive(bot, PItem->getID(), now))
            {
                return;
            }
            if (PItem != nullptr && PItem->getID() != plan[slot] && heldBack(PItem))
            {
                return;
            }
            bool wornElsewhere = false;
            for (uint8 other = SLOT_MAIN; other <= SLOT_BACK; ++other)
            {
                if (other != slot && PItem != nullptr && static_cast<const CItem*>(PChar->getEquip(static_cast<SLOTTYPE>(other))) == PItem)
                {
                    wornElsewhere = true;
                    break;
                }
            }
            if (wornElsewhere)
            {
                return;
            }
            if (!beats(PEquip, PChar->getEquip(static_cast<SLOTTYPE>(slot)), slot))
            {
                return;
            }
            if (PBest != nullptr && !beats(PEquip, PBest, slot))
            {
                return;
            }
            PBest    = PEquip;
            fromSlot = at;
            fromBag  = bag;
        });
        if (PBest == nullptr)
        {
            continue;
        }
        const auto id = PBest->getID();
        // Already logged, and the wait has not run out. Sending again was the shield line every half second.
        if (wearNotedLive(bot, id, now))
        {
            continue;
        }
        const auto* PWorn = PChar->getEquip(static_cast<SLOTTYPE>(slot));
        if (PWorn != nullptr && PWorn->getID() == id)
        {
            forgetWearNote(bot, id);
            continue;
        }
        // EquipArmor takes the main hand off for a shield when that hand is two-handed or hand-to-hand,
        // or refuses the shield after clearing the slot. Either way the next pass puts the weapon back.
        if (slot == SLOT_SUB)
        {
            if (const auto* PMain = dynamic_cast<const CItemWeapon*>(PChar->getEquip(SLOT_MAIN));
                PMain != nullptr && (PMain->isTwoHanded() || PMain->isHandToHand()))
            {
                rememberWearNote(bot, id, now);
                ShowInfoFmt("bots: {} leaves {} off ({})", bot.name, prettyName(PBest->getName()),
                            PMain->isTwoHanded() ? "two-handed weapon" : "hand-to-hand");
                continue;
            }
        }
        auto  packet = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
        auto* gear   = packet->as<GP_CLI_COMMAND_EQUIP_SET>();
        gear->PropertyItemIndex = fromSlot;
        gear->EquipKind         = slot;
        gear->Category          = static_cast<uint8>(fromBag);
        send(bot, packets, *packet);
        const auto* PAfter = PChar->getEquip(static_cast<SLOTTYPE>(slot));
        if (PAfter != nullptr && PAfter->getID() == id)
        {
            forgetWearNote(bot, id);
            changed = true;
            ShowInfoFmt("bots: {} equips {}", bot.name, prettyName(PBest->getName()));
        }
        else
        {
            rememberWearNote(bot, id, now);
            const char* why = "refused";
            if ((PBest->getJobs() & (1u << (static_cast<uint8>(job) - 1))) == 0)
            {
                why = "job";
            }
            else if ((PBest->getEquipSlotId() & (1u << slot)) == 0)
            {
                why = "slot";
            }
            ShowInfoFmt("bots: {} leaves {} off ({})", bot.name, prettyName(PBest->getName()), why);
        }
        if (slot == SLOT_MAIN)
        {
            const auto* PMainAfter = PChar->getEquip(SLOT_MAIN);
            const auto  afterId    = PMainAfter != nullptr ? PMainAfter->getID() : static_cast<uint16>(0);
            // A shield skipped for the previous weapon is tried with this one in the sub pass
            // just below. A refusal of the weapon just sent stays noted.
            if (afterId != bot.wearNotedMain)
            {
                const auto refused = afterId == id ? static_cast<uint16>(0) : id;
                bot.wearNotedMain  = afterId;
                clearWearNotes(bot);
                if (refused != 0)
                {
                    rememberWearNote(bot, refused, now);
                }
            }
        }
    }
    if (changed)
    {
        charutils::SaveCharEquip(PChar);
    }
}

// True when the main slot is empty or unusable, so this check does not shop an upgrade ahead of a weapon.
auto claimMainWeapon(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (!playerItemsOn() || PChar == nullptr || fightsUnarmed(PChar->GetMJob()) || mainWeaponReady(PChar))
    {
        return false;
    }
    if (ownedMain(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel()) != 0)
    {
        wearOwned(bot, packets, PChar);
        return true;
    }
    std::array<xi::SkillType, 4> prefer{};
    const auto                   count = preferSkills(PChar->GetMJob(), prefer.data(), static_cast<uint8>(prefer.size()));
    const auto                   offer = shopCheapWeapon(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel(), prefer.data(), count);
    if (offer.item != 0)
    {
        const std::vector<ShopBuy> wants{ ShopBuy{ offer.item, 1 } };
        uint16                     unsold = 0;
        shopForSupplies(bot, PChar, wants, unsold, true, true);
    }
    return true;
}

void prepare(Bot& bot, sol::state& lua)
{
    auto* PChar = bot.entity();
    const auto level    = PChar->GetMLevel();
    const auto job      = static_cast<uint8>(PChar->GetMJob());
    const auto jobLevel = PChar->jobs.job[job];
    // jobs.job, not GetMLevel. A level sync and a zone change move GetMLevel and are not a level-up.
    // The job id is stored with the level. levelJob is updated on another cadence and would call a job change a ding.
    if (filler::diaryReachedLevel(jobLevel, bot.preparedJob, job, bot.preparedJobId))
    {
        noteEvent(bot, fmt::format("reached level {}", jobLevel));
        // A new level can open a vendor rank, a craft, or a drop. The old misses are tried again.
        bot.skipIds.clear();
        bot.bareRanged = false;
        bot.leveledAt = timer::now();
    }
    bot.preparedJob   = jobLevel;
    bot.preparedJobId = job;
    bot.preparedLevel = level;

    if (const auto subJob = subJobScript(bot, PChar); !subJob.empty())
    {
        const auto script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n{}", PChar->id, subJob);
        if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: setting a subjob for {} failed: {}", bot.name, err.what());
        }
        else if (subjobQuestOn() && PChar->GetSJob() != xi::Job::NONE && PChar->GetSLevel() == 0)
        {
            // changesJob assigns the sub and does not setsLevel it. A cleared sub level stays 0,
            // so use the level that job already has. The main-level grant stays off.
            const auto stored = PChar->jobs.job[static_cast<uint8>(PChar->GetSJob())];
            if (stored > 0)
            {
                PChar->SetSLevel(stored);
            }
        }
    }

    // NATURAL_MAGIC (forced on by FRESH_START) does not hand out spells or blue magic.
    // BLUE_LEARN sets only spells the mage has already learned from a mob. The hunt is in bot_ai.
    if (!naturalMagicOn())
    {
        learnSpells(PChar);
        setBlueMagic(PChar);
    }
    else if (PChar->GetMJob() == xi::Job::BLU && blueLearnOn())
    {
        // Same gate as noteBlue. A level-up during a fight leaves the flags, and noteBlue sets the spells once it is calm.
        const bool calm = PChar->status == xi::Status::Normal && !PChar->isInEvent() && !PChar->requestedZoneChange &&
                          (PChar->PAI == nullptr || !PChar->PAI->IsEngaged());
        if (calm && (bot.blueSetLevel != level || bot.blueDirty))
        {
            equipLearnedBlue(bot, PChar);
        }
    }
    else if (PChar->GetMJob() == xi::Job::BLU)
    {
        if (!bot.blueMagicNoted)
        {
            bot.blueMagicNoted = true;
            ShowInfoFmt("bots: {} blue magic waits on a mob", bot.name);
        }
    }
    else
    {
        bot.blueMagicNoted = false;
        bot.blueSetLevel   = 0;
    }

    // A Puppetmaster's maneuvers need an Animator, and Repair takes oil from the ammo slot.
    // PLAYER_ITEMS skips a piece with no player source and, once ammunition cannot be bought or crafted, a bow or a gun.
    std::array<uint16, 16> plan{};
    {
        uint16 raw[16]{};
        playerPlan(bot, PChar, raw);
        for (uint8 slot = 0; slot < plan.size(); ++slot)
        {
            plan[slot] = raw[slot];
        }
    }
    bot.ammoId = plan[SLOT_AMMO];

    // A bid that missed is granted below when PLAYER_ITEMS is off. Once the piece is in the bag the miss is spent.
    if (bot.ahMissGear != 0 && charutils::getItemCount(PChar, bot.ahMissGear) > 0)
    {
        bot.ahMissGear = 0;
    }
    // AH_BUY_GEAR false returns 0, and this loop is the phase 1 grant when PLAYER_ITEMS is off.
    // Ten minutes is long enough for a free bot to be picked for a trip. After that the piece is granted, unless PLAYER_ITEMS is on.
    const auto heldGear = auctionHeldGear(bot, PChar);
    if (heldGear == 0)
    {
        bot.ahGearBy = {};
    }
    else if (bot.ahGearBy == timer::time_point{})
    {
        bot.ahGearBy = timer::now() + std::chrono::minutes(10);
    }

    // Items go through the Lua API, the same path GM commands use.
    // NATURAL_MAGIC leaves skills for TrySkillUP. That function already pushes
    // GP_SERV_COMMAND_CLISTATUS2 when the shown skill rises, so the client is not left at 0.
    // FRESH_START also leaves the new-player flag charCreate set.
    std::string script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n", PChar->id);
    if (!naturalMagicOn())
    {
        script += "p:capAllSkills()\n";
    }
    if (!freshStartOn())
    {
        script += "p:setNewPlayer(false)\n";
    }

    // A full bag fails every addItem below without a word: a samurai never got its bow.
    // PLAYER_BAGS keeps whatever size the character already has. Nothing is grown or shrunk here.
    if (!playerBagsOn())
    {
        if (const auto size = PChar->getStorage(xi::Container::Inventory)->GetSize(); size < kBagSize)
        {
            script += fmt::format("p:changeContainerSize({}, {})\n", static_cast<uint8>(xi::Container::Inventory), kBagSize - size);
        }
    }

    // The dice for each roll; the game hands out a roll only once its level comes.
    // NATURAL_MAGIC does not grant them. A Corsair learns rolls the way a player does.
    if (!naturalMagicOn() && (PChar->GetMJob() == xi::Job::COR || PChar->GetSJob() == xi::Job::COR))
    {
        for (const auto roll : kRolls)
        {
            script += fmt::format("if not p:hasLearnedAbility({0}) then p:addLearnedAbility({0}) end\n", roll);
        }
    }
    // The plan can name a shield while the piece that will actually go in the main hand is two-handed:
    // the plan's sword is not in the bag, and the bag's weapon is. Equipping the shield takes that
    // weapon off, holdForWeapon asks again, and prepare runs every tick.
    // From here to lua.safe_script below, prepare only writes the script: no bag changes, so one gearStamp walk serves
    // every ownedForSlot call (up to 8). Taken on first use.
    std::optional<uint32> bagStamp;
    const auto            stampNow = [&]() -> uint32
    {
        if (!bagStamp)
        {
            bagStamp = gearStamp(PChar);
        }
        return *bagStamp;
    };
    if (playerItemsOn())
    {
        auto mainId = plan[SLOT_MAIN];
        if (mainId == 0 || charutils::getItemCount(PChar, mainId) == 0)
        {
            if (const auto owned = ownedForSlot(PChar, SLOT_MAIN, stampNow()); owned != 0)
            {
                mainId = owned;
            }
        }
        if (mainId == 0)
        {
            if (const auto* PWorn = PChar->getEquip(SLOT_MAIN); PWorn != nullptr && mainPieceOk(PChar, PWorn))
            {
                mainId = PWorn->getID();
            }
        }
        const auto* PMain = mainId != 0 ? xi::items::lookup<CItemWeapon>(mainId) : nullptr;
        if (PMain == nullptr || PMain->getDelay() == 0 || PMain->isTwoHanded() || PMain->isHandToHand())
        {
            plan[SLOT_SUB] = 0;
        }
    }
    for (uint8 slot = 0; slot < plan.size(); ++slot)
    {
        // A fishing trip put a rod and bait in these slots. Swapping them back here would delete the rod.
        if (bot.fishing && (slot == SLOT_RANGED || slot == SLOT_AMMO))
        {
            continue;
        }
        if (plan[slot] == 0)
        {
            // Clear disallowed GM gear and shields already equipped by a MNK.
            if (const auto* PWorn = PChar->getEquip(static_cast<SLOTTYPE>(slot));
                PWorn != nullptr && (PWorn->hasFlag(xi::ItemFlag::GmOnly) || (PChar->GetMJob() == xi::Job::MNK && PWorn->IsShield())))
            {
                script += fmt::format("p:unequipItem({})\n", slot);
                if (PWorn->hasFlag(xi::ItemFlag::GmOnly))
                {
                    script += fmt::format("p:delItem({}, 1)\n", PWorn->getID());
                }
            }
            continue;
        }

        // This piece is waiting on a bid. The old one stays worn. A miss, or AH_BUY_GEAR off, falls through to addItem.
        // PLAYER_ITEMS never falls through: a miss is not granted.
        if (heldGear != 0 && plan[slot] == heldGear)
        {
            continue;
        }

        if (playerItemsOn())
        {
            // RemoveAllEquipment on a job change emptied the slot. The plan's piece is equipped only when the bag
            // already has it. Otherwise a weapon the new job can wear stays on: a RDM keeps the sword or dagger
            // a WAR or THF already owned. Both pieces are owned, so the one that comes off stays in the bag.
            auto       wear      = plan[slot];
            const bool ownedPlan = wear != 0 && charutils::getItemCount(PChar, wear) > 0;
            const bool armour    = slot == SLOT_HEAD || slot == SLOT_BODY || slot == SLOT_HANDS || slot == SLOT_LEGS || slot == SLOT_FEET || slot == SLOT_WAIST;
            if (!ownedPlan && (slot == SLOT_MAIN || armour || (slot == SLOT_SUB && plan[slot] != 0)))
            {
                wear = ownedForSlot(PChar, slot, stampNow());
            }
            if (wear == 0)
            {
                if (slot == SLOT_MAIN)
                {
                    if (const auto* PWorn = PChar->getEquip(SLOT_MAIN); PWorn != nullptr && !mainPieceOk(PChar, PWorn))
                    {
                        script += fmt::format("p:unequipItem({})\n", slot);
                    }
                }
                continue;
            }
            // PLAYER_ITEMS never creates the piece, so there is nothing the plan "put on" to delete.
            // Deleting the worn item destroyed whatever wearOwned had chosen, including a trade or an auction.
            script += fmt::format("do local old = p:getEquipID({0}); if old ~= {1} and p:hasItem({1}) then p:equipItem({1}, nil, {0}) end end\n", slot, wear);
            continue;
        }

        // The old item is deleted once the new one is on. A rod or bait is kept; it is the bot's fishing gear.
        // A piece the auction house can price stays in the bag for a trip. AH_ENABLED false still deletes it.
        const auto* PWorn = PChar->getEquip(static_cast<SLOTTYPE>(slot));
        const bool  keep  = PWorn != nullptr && (tradeKept(PWorn->getID()) || auctionHoldsReplaced(bot, PWorn));
        const auto  drop  = keep ? std::string() : fmt::format("if old ~= 0 and p:getEquipID({}) == {} then p:delItem(old, 1) end ", slot, plan[slot]);
        script += fmt::format("do local old = p:getEquipID({0}); if old ~= {1} then "
                              "if not p:hasItem({1}) then p:addItem({{ id = {1}, quantity = {2}, silent = true }}) end; p:equipItem({1}, nil, {0}); "
                              "{3}end end\n",
                              slot, plan[slot], slot == SLOT_AMMO ? stackOf(plan[slot]) : 1, drop);
    }

    if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
    {
        const sol::error err = result;
        ShowErrorFmt("bots: preparing {} failed: {}", bot.name, err.what());
    }
    bot.preparedLevel = PChar->GetMLevel();
}

// New loot lands in its own slot. The client's sort (GP_CLI_COMMAND_ITEM_STACK, 0x03A) merges partial
// stacks, and without that a bag fills with single crystals and seals about ten times too fast.
// The handler does that merge as one database write per slot (0x03a_item_stack.cpp, applyItemUpdate).
// This does the same merges, then one bulk write, and only when the inventory stamp changed.
void sortBags(Bot& bot, PacketSystem& /*packets*/, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->status != xi::Status::Normal || tick < bot.nextSort)
    {
        return;
    }

    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return;
    }

    const auto stamp = inventoryStamp(PChar);
    if (bot.sortStampSet && bot.sortStamp == stamp)
    {
        return;
    }

    const auto size = PBag->GetSize();
    if (size == 0 || size >= kSortSlots)
    {
        bot.sortStamp    = stamp;
        bot.sortStampSet = true;
        bot.sortFails    = 0;
        return;
    }

    // Same rules as GP_CLI_COMMAND_ITEM_STACK::process: earlier partial stack absorbs a later one of
    // the same id, busy slots stay put, and a full stack is not a source or a destination. Quantities
    // move in this table first. The bag and the database change together after the write commits.
    struct Cell
    {
        CItem* item{};
        uint32 qty{};
    };
    std::array<Cell, kSortSlots> cells{};
    for (uint8 slot = 1; slot <= size; ++slot)
    {
        auto* PItem = PBag->GetItem(slot);
        cells[slot] = Cell{ PItem, PItem != nullptr ? PItem->getQuantity() : 0 };
    }

    uint8 moves = 0;
    bool  more  = false;
    for (uint8 slot = 1; slot <= size && !more; ++slot)
    {
        auto& dest = cells[slot];
        if (dest.item == nullptr || dest.item->isBusy() || dest.qty == 0 || dest.qty >= dest.item->getStackSize())
        {
            continue;
        }
        for (uint8 from = slot + 1; from <= size; ++from)
        {
            auto& src = cells[from];
            if (src.item == nullptr || src.item->isBusy() || src.qty == 0 || src.item->getID() != dest.item->getID() ||
                src.qty >= src.item->getStackSize())
            {
                continue;
            }
            const auto stack   = dest.item->getStackSize();
            const auto total   = dest.qty + src.qty;
            const auto moveQty = total >= stack ? stack - dest.qty : src.qty;
            if (moveQty == 0)
            {
                continue;
            }
            if (moves >= kSortMoves)
            {
                more = true;
                break;
            }
            dest.qty += moveQty;
            src.qty -= moveQty;
            ++moves;
        }
    }

    if (moves == 0)
    {
        bot.sortStamp    = stamp;
        bot.sortStampSet = true;
        bot.sortFails    = 0;
        return;
    }

    struct QtyWrite
    {
        uint32 quantity;
        uint32 charId;
        uint8  location;
        uint8  slot;
    };
    struct SlotClear
    {
        uint32 charId;
        uint8  location;
        uint8  slot;
    };

    const auto             charId = static_cast<uint32>(PChar->id);
    const auto             loc    = static_cast<uint8>(xi::Container::Inventory);
    std::vector<QtyWrite>  writes;
    std::vector<SlotClear> clears;
    writes.reserve(moves * 2);
    clears.reserve(moves);
    for (uint8 slot = 1; slot <= size; ++slot)
    {
        auto* PItem = cells[slot].item;
        if (PItem == nullptr || cells[slot].qty == PItem->getQuantity())
        {
            continue;
        }
        // A stack consumed to nothing is a delete. Currency stays in the slot at quantity 0, as UpdateItem does.
        if (cells[slot].qty == 0 && !PItem->isType(ITEM_CURRENCY))
        {
            clears.push_back(SlotClear{ charId, loc, slot });
            continue;
        }
        writes.push_back(QtyWrite{ cells[slot].qty, charId, loc, slot });
    }
    if (writes.empty() && clears.empty())
    {
        if (!more)
        {
            bot.sortStamp    = stamp;
            bot.sortStampSet = true;
            bot.sortFails    = 0;
        }
        return;
    }

    // Thirty commits on one tick was the spike: each one is a begin, a bulk update, a bulk delete,
    // and a commit. Past the budget the bag is left as it is. The stamp stays stale, so a later pass
    // tries again.
    if (!sortWriteAllowed(tick))
    {
        return;
    }

    const auto wrote = db::transaction(
        [&]()
        {
            if (!writes.empty())
            {
                db::executeBulk(
                    "UPDATE char_inventory SET quantity = ? WHERE charid = ? AND location = ? AND slot = ?",
                    writes,
                    [](const QtyWrite& row)
                    {
                        return std::make_tuple(row.quantity, row.charId, row.location, row.slot);
                    });
            }
            if (!clears.empty())
            {
                db::executeBulk(
                    "DELETE FROM char_inventory WHERE charid = ? AND location = ? AND slot = ?",
                    clears,
                    [](const SlotClear& row)
                    {
                        return std::make_tuple(row.charId, row.location, row.slot);
                    });
            }
        });
    if (!wrote)
    {
        ShowErrorFmt("bots: sorting {} failed", bot.name);
        ++bot.sortFails;
        if (bot.sortFails >= kSortFailStop)
        {
            // The same missing row would be tried every few seconds. Keep this stamp so the next
            // pass returns until the bag itself changes, then start the count over.
            bot.sortStamp    = stamp;
            bot.sortStampSet = true;
            bot.sortFails    = 0;
            bot.nextSort     = {};
            return;
        }
        // 10s, then 20s, then 40s. A lock timeout waits longer instead of a fixed ten seconds.
        auto wait = std::chrono::seconds(10);
        if (bot.sortFails == 2)
        {
            wait = std::chrono::seconds(20);
        }
        else if (bot.sortFails >= 3)
        {
            wait = std::chrono::seconds(40);
        }
        bot.nextSort = tick + wait;
        return;
    }

    for (const auto& row : writes)
    {
        if (auto* PItem = PBag->GetItem(row.slot); PItem != nullptr)
        {
            PItem->setQuantity(row.quantity);
            PChar->pushPacket<GP_SERV_COMMAND_ITEM_NUM>(xi::Container::Inventory, row.slot, row.quantity);
        }
    }
    for (const auto& row : clears)
    {
        auto removed = PBag->RemoveItem(row.slot);
        PChar->pushPacket<GP_SERV_COMMAND_ITEM_ATTR>(nullptr, xi::Container::Inventory, row.slot);
        if (removed == nullptr)
        {
            continue;
        }
        luautils::OnItemDrop(PChar, removed.get());
        if (PChar->inventorySyncState().hasEquipChange(removed.get()))
        {
            PChar->inventorySyncState().clearEquipChanges();
            PChar->resyncEquipment();
        }
    }
    PChar->pushPacket<GP_SERV_COMMAND_ITEM_SAME>(PChar);

    bot.nextSort  = {};
    bot.sortFails = 0;
    if (more)
    {
        // The next routine pass finishes the bag. The stamp stays stale so that pass does not return early.
        bot.sortStampSet = false;
        return;
    }
    bot.sortStamp    = inventoryStamp(PChar);
    bot.sortStampSet = true;
}

// A trip asked for a tool. Same addItem as the stacks in restock. The module calls this on the tick
// the tool is waiting, not only on the 2 second clock. think() runs after that call, so the stack
// is here on the tick after the trip starts, ahead of the 20s throttle. With no trip pending this
// does not run. PLAYER_ITEMS does not create the tool. FRESH_START forces that helper on. The want
// list buys, crafts, gathers, or hunts for it.
void grantGatherTool(Bot& bot, sol::state& lua)
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || !bot.gather || bot.gather->giveTool == 0)
    {
        return;
    }
    const auto tool      = bot.gather->giveTool;
    bot.gather->giveTool = 0;
    if (playerItemsOn())
    {
        bot.wantTool = tool;
        return;
    }
    const auto script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n"
                                    "p:addItem({{ id = {}, quantity = {}, silent = true }})\n",
                                    PChar->id, tool, kGatherTools);
    if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
    {
        const sol::error err = result;
        ShowErrorFmt("bots: gathering tool for {} failed: {}", bot.name, err.what());
    }
}

// Ammunition back in the slot once a stack runs out, and ninja tools for Utsusemi.
void restock(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    if (PChar == nullptr)
    {
        return;
    }

    grantGatherTool(bot, lua);

    if (!throttle(bot, 0x30000, 0, std::chrono::seconds(20), tick))
    {
        return;
    }

    std::string script;
    uint8       spareGiveUp = 0; // SELL_LOOT: the slot a full bag gives up

    // Loot piles up until nothing fits, ammunition and medicine included.
    // A gathering, fishing, crafting, or auction trip keeps its yield; the purge comes back once the trip is over.
    // A free bot with shopping on keeps it too, long enough to walk the loot to a vendor. Fish, rods, and bait stay after that.
    // BAZAAR on also keeps a priced stack, and fish, craft, or gather goods waiting for a sit.
    // An auction trip about to list a stack keeps that stack too, including the craft reserve it is not posting.
    if (auto* PBag = PChar->getStorage(xi::Container::Inventory);
        PBag != nullptr && !bot.gather && !bot.fishing && !bot.crafting && !auctionBusy(bot) && !shopHoldsLoot(bot, PChar) && PBag->GetFreeSlotsCount() < kBagSpare)
    {
        static const std::set<uint16> kKept = { kEchoDrops, kSilentOil, kPrismPowder, kAutomatonOil, static_cast<uint16>(ITEMID::SHIHEI) };
        // S415 R51: PLAYER_ITEMS buys a gathering tool before the walk; the purge must not delete it.
        // R51c: up to triptime::kGatherToolKeep of each (keepsGatherTool); extras may go.
        // SELL_LOOT: what a vendor would buy waits here, and only a full bag gives up the cheapest of it.
        std::vector<sellloot::Stack> spared;
        int                          freed = 0;
        for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
        {
            if (const auto* PItem = PBag->GetItem(slot); PItem != nullptr && !PItem->isBusy() && PItem->getCharPrice() == 0 &&
                                                         !PItem->isType(ITEM_EQUIPMENT) && !kKept.contains(PItem->getID()) && !foodKept(PChar, PItem) &&
                                                         !keepsGatherTool(PChar, PItem) && !kazhamride::keepsScroll(PItem->getID(), kazhamRideBusy(bot.charId)) &&
                                                         !tradeKept(PItem->getID()) && !(bstCook(bot) && ownsCraftMaterial(bot, PItem->getID())) && !keptScroll(PChar, PItem) &&
                                                         !bazaarClaimed(bot, PChar, PItem) &&
                                                         !auctionProtects(bot, PChar, PItem))
            {
                bool worn = false;
                for (uint8 eq = 0; eq < EquipSlotCount; ++eq)
                {
                    if (PChar->getEquip(static_cast<SLOTTYPE>(eq)) == PItem)
                    {
                        worn = true;
                    }
                }
                // delItem(id, qty) deletes the first slot of that id. A smaller earlier stack makes take()
                // fail and log "kept item in slot". This slot is the one that was checked.
                uint32 value  = 0;
                bool   useful = false;
                if (!worn && lootSpared(bot, PChar, PItem, value, useful))
                {
                    if (value > 0)
                    {
                        spared.push_back({ slot, value, useful });
                    }
                    continue;
                }
                if (!worn && PItem->getQuantity() > 0)
                {
                    ++freed;
                    noteLootDeleted(PItem->getBasePrice() * PItem->getQuantity());
                    script += fmt::format("p:delItemAt({}, {}, 0, {})\n", PItem->getID(), PItem->getQuantity(), slot);
                }
            }
        }
        if (sellLootOn())
        {
            // Loot came in since the last sale that did not help: the next full-bag sale may try again.
            const bool forSale = lootForSale(bot, PChar) > 0;
            if (bot.shopNoSell && forSale && tick >= bot.lootRetryAt)
            {
                bot.shopNoSell  = false;
                bot.lootRetryAt = tick + std::chrono::milliseconds(sellloot::kNearWaitMs);
            }
            spareGiveUp = sellloot::giveUp(spared, PBag->GetFreeSlotsCount(), freed, forSale);
        }
    }

    if (const auto slot = spareGiveUp; slot != 0)
    {
        if (const auto* PItem = PChar->getStorage(xi::Container::Inventory)->GetItem(slot); PItem != nullptr)
        {
            noteLootDeleted(PItem->getBasePrice() * PItem->getQuantity());
            script += fmt::format("p:delItemAt({}, {}, 0, {})\n", PItem->getID(), PItem->getQuantity(), slot);
        }
    }

    // A bid that has had its ten minutes, or that already missed, is a grant again. AH_BUY false does neither.
    // PLAYER_ITEMS on: the timer can still expire, and auctionGrantLate does not arm a grant.
    auctionGrantLate(bot, PChar, tick);

    if (!bot.fishing && bot.ammoId != 0 && PChar->getEquip(SLOT_AMMO) == nullptr)
    {
        // Holding a stack means the last miss is over. The next empty slot can try the house again.
        if (charutils::getItemCount(PChar, bot.ammoId) > 0)
        {
            bot.ahAmmoMiss = false;
            bot.ahAmmoBy   = {};
            if (playerItemsOn())
            {
                script += fmt::format("p:equipItem({}, nil, {})\n", bot.ammoId, static_cast<uint8>(SLOT_AMMO));
            }
        }
        // AH_BUY_AMMO false, or a bid that already missed, keeps this grant. PLAYER_ITEMS never grants it.
        if (!playerItemsOn() && (bot.ahAmmoMiss || !auctionHoldsAmmo(bot, PChar)))
        {
            bot.ahAmmoBy = {};
            script += fmt::format("if not p:hasItem({0}) then p:addItem({{ id = {0}, quantity = {1}, silent = true }}) end\np:equipItem({0}, nil, {2})\n",
                                  bot.ammoId, stackOf(bot.ammoId), static_cast<uint8>(SLOT_AMMO));
        }
        else if (!playerItemsOn() && bot.ahAmmoBy == timer::time_point{})
        {
            bot.ahAmmoBy = tick + std::chrono::minutes(10);
        }
        else if (playerItemsOn() && auctionHoldsAmmo(bot, PChar) && bot.ahAmmoBy == timer::time_point{})
        {
            bot.ahAmmoBy = tick + std::chrono::minutes(10);
        }
    }

    // S415 R51b: the gathering tool buyGatherTool could not buy (gil short or no vendor), once per 6 hours.
    // R51c: not while zoning or with a full bag (it waits for a later pass), and freeTool clears and the 6-hour
    // stamp (by charId) is set only once the tool is in the main inventory, after the script below.
    uint16 grantTool = 0;
    if (bot.freeTool != 0)
    {
        auto*      PInv   = PChar->getStorage(xi::Container::Inventory);
        const bool zoning = PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (gatherToolsHeld(PChar, bot.freeTool) > 0)
        {
            bot.freeTool = 0; // one came some other way; no grant, no stamp
        }
        else if (!zoning && PInv != nullptr && PInv->GetFreeSlotsCount() > 0)
        {
            grantTool = bot.freeTool;
            script += fmt::format("p:addItem({{ id = {}, quantity = 1, silent = true }})\n", grantTool);
        }
    }

    // PLAYER_ITEMS: the want list buys these. Off, restock grants them as before.
    if (!playerItemsOn())
    {
        const bool ninja = PChar->GetMJob() == xi::Job::NIN || PChar->GetSJob() == xi::Job::NIN;
        if (ninja && charutils::hasSpell(PChar, static_cast<uint16>(xi::Spell::UtsusemiIchi)) && charutils::getItemCount(PChar, ITEMID::SHIHEI) < kToolStock)
        {
            script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", static_cast<uint16>(ITEMID::SHIHEI), stackOf(ITEMID::SHIHEI));
        }

        // Echo Drops for anyone with MP to be silenced out of, and Silent Oil and Prism Powder for everyone.
        for (const auto item : { kEchoDrops, kSilentOil, kPrismPowder })
        {
            if ((item != kEchoDrops || PChar->GetMaxMP() > 0) && charutils::getItemCount(PChar, item) < kMedicineStock)
            {
                script += fmt::format("p:addItem({{ id = {}, quantity = {}, silent = true }})\n", item, stackOf(item));
            }
        }
    }

    if (script.empty())
    {
        return;
    }

    script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n{}", PChar->id, script);
    if (const auto result = lua.safe_script(script, sol::script_pass_on_error); !result.valid())
    {
        const sol::error err = result;
        ShowErrorFmt("bots: restocking {} failed: {}", bot.name, err.what());
    }
    if (grantTool != 0 && gatherToolsHeld(PChar, grantTool) > 0)
    {
        bot.freeTool = 0;
        noteFreeToolGiven(bot.charId, tick);
    }
}

auto otherLevelledJobs(const CCharEntity* PChar) -> std::string
{
    if (PChar == nullptr)
    {
        return {};
    }
    std::string out;
    const auto  main = static_cast<uint8>(PChar->GetMJob());
    const auto  sub  = static_cast<uint8>(PChar->GetSJob());
    for (uint8 id = 1; id < MAX_JOBTYPE; ++id)
    {
        if (id == main || id == sub || static_cast<xi::Job>(id) == xi::Job::MON)
        {
            continue;
        }
        const auto level = PChar->jobs.job[id];
        if (level == 0)
        {
            continue;
        }
        if (!out.empty())
        {
            out += ", ";
        }
        else
        {
            out = "also ";
        }
        out += fmt::format("{} {}", jobAbbr(id), level);
    }
    return out;
}

auto jobChangeAllowed(Bot& bot) -> bool
{
    return canChangeJob(bot);
}

auto takeJob(Bot& bot, const uint8 job, const char* reason) -> bool
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || job == 0 || job >= MAX_JOBTYPE || static_cast<xi::Job>(job) == xi::Job::MON || !canChangeJob(bot))
    {
        return false;
    }
    // A level-75 Sage or an endgame shell's leader keeps its job: Bokuza went RNG 75 -> RDM 1 after a help and
    // would have stopped being a Sage at the next start.
    // Under 75 (FRESH_START) both still climb the card's job ladder.
    if (sageFull(bot) || crafterBot(bot) || fillerBot(bot) || subhelpBot(bot) || (shellLeader(bot.charId) && PChar->GetMLevel() >= 75))
    {
        return false;
    }

    ensurePlan(bot, PChar);
    if (bot.plan.card)
    {
        // The ladder levels the starting job before either card job. It is not an extra.
        if (job != bot.plan.home && job != bot.plan.support && job != bot.plan.start)
        {
            return false;
        }
    }
    else if (bot.plan.neverChange && job != bot.plan.home)
    {
        return false;
    }

    auto wantSub = supportFor(PChar, bot.plan, job);
    // The quest script sets bit 0. Until then a job change does not put a sub on the character.
    if (subjobQuestOn() && (PChar->jobs.unlocked & 1u) == 0)
    {
        wantSub = 0;
    }
    const bool expansionJob = job >= 16 && job <= 22;
    if (playerJobsOn() || (jobUnlocksExOn() && expansionJob))
    {
        const bool mainOpen = (PChar->jobs.unlocked & (1u << job)) != 0 && PChar->jobs.job[job] > 0;
        if (!mainOpen)
        {
            // A pool bot stays on a job it already has, unless POOL_ERRANDS is on and the quest exists.
            // Beastmaster is left to its own path. An expansion job is earned when the switch and the gate allow it.
            // A key bot earns a locked job by its quest.
            const bool poolClassic = poolErrandBot(bot) && job != kBstJob && job >= 7 && job <= 15;
            const bool poolEx      = expansionJob && jobUnlocksExOn() && poolErrandBot(bot);
            if (!bot.citizen && (endgameBot(bot) || poolClassic || poolEx))
            {
                bot.jobWant = job;
            }
            return false;
        }
        if (wantSub != 0 && ((PChar->jobs.unlocked & (1u << wantSub)) == 0 || PChar->jobs.job[wantSub] == 0))
        {
            wantSub = 0;
        }
    }
    // The block above runs only for an expansion main. A locked COR sub on a WAR main would
    // otherwise reach SetSJob with level 0, because ensureLevel will not grant 16-22.
    if (jobUnlocksExOn() && wantSub >= 16 && wantSub <= 22 &&
        ((PChar->jobs.unlocked & (1u << wantSub)) == 0 || PChar->jobs.job[wantSub] == 0))
    {
        wantSub = 0;
    }
    const bool mainDiff = static_cast<uint8>(PChar->GetMJob()) != job;
    const bool subDiff  = wantSub != 0 && static_cast<uint8>(PChar->GetSJob()) != wantSub;
    if (!mainDiff && !subDiff)
    {
        return false;
    }

    const auto oldMain      = PChar->GetMJob();
    const auto oldMainLevel = PChar->GetMLevel();
    const auto oldSub       = PChar->GetSJob();
    // GetSLevel is the level /check and the party list send. jobs.job[] is that job's own level
    // (WHM 50 stays 50). SetSLevel caps the equipped sub at map.SUBJOB_RATIO, half by default.
    const auto oldSubLevel  = oldSub == xi::Job::NONE ? static_cast<uint8>(0) : PChar->GetSLevel();

    // Too little gil for a weapon this job can use: stay, or move to a job the bag can already fight on.
    // This runs before ensureLevel, so a refused job is not stored. A closed vendor is not "too little gil".
    if (playerItemsOn() && mainDiff && !fightsUnarmed(static_cast<xi::Job>(job)))
    {
        auto level = storedLevel(PChar, job);
        if (level == 0)
        {
            level = 1; // ensureLevel would store 1; the check uses that without writing it
        }
        if (ownedMain(PChar, job, level) == 0)
        {
            std::array<xi::SkillType, 4> prefer{};
            const auto                   count = preferSkills(static_cast<xi::Job>(job), prefer.data(), static_cast<uint8>(prefer.size()));
            const auto                   offer = shopCheapWeapon(PChar, job, level, prefer.data(), count);
            const bool                   closed = offer.item == 0 && offer.reason != nullptr && std::string_view(offer.reason) == "vendor closed";
            if (offer.item == 0 && !closed)
            {
                if (!mainWeaponReady(PChar))
                {
                    // The job that was asked for is refused. The fallback's own result is what the caller sees.
                    const auto alt = suitedJob(bot, PChar, job);
                    if (alt == 0)
                    {
                        noteBareWeapon(bot, PChar, offer.reason != nullptr ? offer.reason : "no gil", timer::now());
                        return false;
                    }
                    const auto changed = takeJob(bot, alt, "weapon");
                    if (!changed)
                    {
                        noteBareWeapon(bot, PChar, offer.reason != nullptr ? offer.reason : "no gil", timer::now());
                    }
                    return changed;
                }
                return false;
            }
        }
    }

    ensureLevel(PChar, static_cast<xi::Job>(job));
    if (wantSub != 0)
    {
        ensureLevel(PChar, static_cast<xi::Job>(wantSub));
    }

    if (mainDiff)
    {
        bot.prevFightJob = static_cast<uint8>(oldMain);
    }

    // A sub-only change passes main index 0, the same as a client that left the main job alone.
    mirrorJobChange(PChar, mainDiff ? job : static_cast<uint8>(0), wantSub);

    const auto newSub      = PChar->GetSJob();
    const auto newSubLevel = newSub == xi::Job::NONE ? static_cast<uint8>(0) : PChar->GetSLevel();
    ShowInfoFmt("bots: {} changes job {}/{} -> {}/{} ({})", bot.name, jobTag(oldMain, oldMainLevel), jobTag(oldSub, oldSubLevel),
                jobTag(PChar->GetMJob(), PChar->GetMLevel()), jobTag(newSub, newSubLevel), reason != nullptr ? reason : "job");

    markJobChange(bot, PChar);
    // The meet was chosen at the old level. Point it at the town for this job before the next walk.
    retargetPartyMeet(bot);
    return true;
}

auto partyJob(Bot& bot, const uint8 role, const int center, const int lo, const int hi) -> uint8
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || role > 2 || !canChangeJob(bot))
    {
        return 0;
    }
    ensurePlan(bot, PChar);
    if (bot.plan.neverChange)
    {
        return 0;
    }

    const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
    const auto current   = static_cast<uint8>(PChar->GetMJob());
    uint8      bestJob   = 0;
    int        bestRank  = -1;
    int        bestLevel = -1;
    for (uint8 id = 1; id < MAX_JOBTYPE; ++id)
    {
        if (id == current || static_cast<xi::Job>(id) == xi::Job::MON)
        {
            continue;
        }
        if (bot.plan.card && id != bot.plan.home && id != bot.plan.support && id != bot.plan.start)
        {
            continue;
        }
        const auto level = static_cast<int>(storedLevel(PChar, id));
        if (level <= 0 || (soloBelow > 0 && static_cast<uint32>(level) < soloBelow))
        {
            continue;
        }
        const auto job = static_cast<xi::Job>(id);
        if (!fillsRole(role, job) || !fitsBand(center, lo, hi, level))
        {
            continue;
        }
        const auto rank = roleRank(role, job);
        if (bestJob == 0 || rank > bestRank || (rank == bestRank && level > bestLevel))
        {
            bestJob   = id;
            bestRank  = rank;
            bestLevel = level;
        }
    }
    return bestJob;
}

// Standing in a town this stay has not rolled. The 2 second clock samples the path once, so a
// pause of one tick between path legs used to be missed and the bot left town with no roll.
auto jobRollPending(Bot& bot) -> bool
{
    if (!bot.jobSeenLogin || bot.jobRolledTown)
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->status != xi::Status::Normal || !inTownOrHome(PChar))
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath())
    {
        return false;
    }
    return canChangeJob(bot);
}

void reviewJob(Bot& bot)
{
    if (!settingOr<bool>("bots.JOB_CHANGE", false))
    {
        return;
    }
    if (crafterBot(bot) || fillerBot(bot) || subhelpBot(bot))
    {
        bot.jobSeenLogin = true;
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->status != xi::Status::Normal)
    {
        return;
    }

    const bool town  = inTownOrHome(PChar);
    const bool first = !bot.jobSeenLogin;
    if (first)
    {
        bot.jobSeenLogin = true;
    }
    if (!town)
    {
        bot.jobRolledTown = false;
        return;
    }
    if (!first)
    {
        if (bot.jobRolledTown)
        {
            return;
        }
        // The module also calls this on a tick the bot is standing, so a pause between path legs
        // is not missed by the 2 second clock. Walking still waits.
        const bool walking = PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath();
        if (walking)
        {
            return;
        }
    }
    if (!canChangeJob(bot))
    {
        return;
    }
    bot.jobRolledTown = true;

    ensurePlan(bot, PChar);
    // The planner calls takeJob, including back to the home job when nothing is current.
    // A town roll would pick a job the card does not name.
    if (bot.plan.card)
    {
        return;
    }
    const auto current       = static_cast<uint8>(PChar->GetMJob());
    const auto homeLevel     = storedLevel(PChar, bot.plan.home);
    const auto supportLevel  = storedLevel(PChar, bot.plan.support);
    const auto half          = static_cast<uint8>(homeLevel / 2);
    const auto soloBelow     = settingOr<uint32>("bots.SOLO_BELOW", 10);
    const bool levelingSub   = !bot.plan.neverChange && current == bot.plan.support && bot.plan.support != bot.plan.home && supportLevel < half;

    // Stay on the support job until it is at least half the home job. A level under SOLO_BELOW still goes to a starting area.
    if (levelingSub)
    {
        if (soloBelow > 0 && static_cast<uint32>(supportLevel) < soloBelow && !inStartingArea(PChar->getZone()))
        {
            bot.toStarter = true;
        }
        return;
    }

    uint8       want   = bot.plan.home;
    const char* reason = "home";
    if (!bot.plan.neverChange && current == bot.plan.support && bot.plan.support != bot.plan.home && supportLevel >= half && homeLevel > 0)
    {
        want   = bot.plan.home;
        reason = "home";
    }
    else if (!bot.plan.neverChange && homeLevel >= settings::get<uint8>("main.SUBJOB_QUEST_LEVEL") && bot.plan.support != bot.plan.home &&
             supportLevel < half && xirand::GetRandomNumber<uint32>(100) < bots::settingOr<uint32>("bots.JOB_LEVEL_SUB_CHANCE", 30))
    {
        want   = bot.plan.support;
        reason = "sub";
    }
    else if (!bot.plan.neverChange && bot.plan.count > 0 && xirand::GetRandomNumber<uint32>(100) < bots::settingOr<uint32>("bots.JOB_LEVEL_EXTRA_CHANCE", 15))
    {
        want = bot.plan.extra[0];
        if (bot.plan.count > 1 && bot.plan.extra[1] != 0 && (want == current || xirand::GetRandomNumber<uint32>(2) == 0))
        {
            want = bot.plan.extra[1] == current ? bot.plan.extra[0] : bot.plan.extra[1];
        }
        reason = "extra";
    }
    else if (current != bot.plan.home)
    {
        want   = bot.plan.home;
        reason = "home";
    }
    else
    {
        want   = bot.plan.home;
        reason = "sub";
    }

    // A group member (Keystone, Yamato, Famiglia, the Harem) lives in its home city and its events.
    // A brand-new job there would stand in Jeuno at level 1 (owner, 2026-11-28). Until the starter-area
    // levelling walk is ready, group members keep their home job instead of taking a job under the solo band.
    if (botCohort(bot) != 0 && want != bot.plan.home)
    {
        const auto band = std::max<uint32>(soloBelow, 10);
        if (static_cast<uint32>(storedLevel(PChar, want)) < band)
        {
            want   = bot.plan.home;
            reason = "home";
        }
    }

    takeJob(bot, want, reason);
}

static auto purseWeapon(CCharEntity* PChar, const uint32 budget, const bool hereOnly) -> WeaponOffer
{
    if (PChar == nullptr || budget == 0 || fightsUnarmed(PChar->GetMJob()))
    {
        return { 0, "no vendor" };
    }
    std::array<xi::SkillType, 4> prefer{};
    const auto                   count = preferSkills(PChar->GetMJob(), prefer.data(), static_cast<uint8>(prefer.size()));
    return shopCheapWeapon(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel(), prefer.data(), count, budget, hereOnly);
}

auto smallPurseWeapon(CCharEntity* PChar, const uint32 budget, const bool hereOnly) -> uint16
{
    return purseWeapon(PChar, budget, hereOnly).item;
}

auto smallPurseWeaponAny(CCharEntity* PChar, const bool hereOnly) -> bool
{
    const auto offer = purseWeapon(PChar, 0xFFFFFFFFu, hereOnly);
    if (offer.item != 0)
    {
        return true;
    }
    // Closed, or none of them fit an ordinary purse. "no vendor" means this zone (or any zone) has none.
    const auto why = std::string_view(offer.reason != nullptr ? offer.reason : "");
    return why == "vendor closed" || why == "no gil";
}

auto mainWeaponReady(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (fightsUnarmed(PChar->GetMJob()))
    {
        return true;
    }
    const auto* PWorn = PChar->getEquip(SLOT_MAIN);
    return PWorn != nullptr && mainPieceOk(PChar, PWorn);
}

void noteBareWeapon(Bot& bot, CCharEntity* PChar, const char* reason, const timer::time_point tick)
{
    if (PChar == nullptr || fightsUnarmed(PChar->GetMJob()) || mainWeaponReady(PChar))
    {
        return;
    }
    // Already in the bag. prepare puts it on. That is not a bot with nothing to fight with.
    if (ownedMain(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel()) != 0)
    {
        return;
    }
    if (bot.weaponNotedAt != timer::time_point{} && tick < bot.weaponNotedAt + std::chrono::hours(1))
    {
        return;
    }
    bot.weaponNotedAt = tick;
    const auto skills = preferredSkills(PChar->GetMJob());
    const auto word   = skills.empty() ? "weapon" : weaponWord(skills.front());
    ShowInfoFmt("bots: {} has no {} for {} ({})", bot.name, word, jobAbbr(static_cast<uint8>(PChar->GetMJob())), reason != nullptr ? reason : "no weapon");
}

// A party idle in a town buys a weapon from a vendor in that town. Crossing zones would leave the party.
// True when a trip is waiting and the caller should run it.
auto shopWeaponInTown(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!playerItemsOn() || PChar == nullptr || bot.citizen || PChar->PParty == nullptr || PChar->loc.zone == nullptr ||
        !inTownOrHome(PChar))
    {
        return false;
    }
    if (fightsUnarmed(PChar->GetMJob()) || mainWeaponReady(PChar))
    {
        clearWeaponRegear(bot);
        return false;
    }
    if (bot.shop)
    {
        // A weapon buy already walking to a counter in this town keeps going. Any other trip cannot run in a party.
        if (bot.shop->partyTown && bot.shop->zone == PChar->getZone())
        {
            return true;
        }
        releaseShop(bot, "weapon");
    }
    // In the bag. One prepare puts it on. The same id is not asked again when that equip does not stay.
    if (const auto owned = ownedMain(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel()); owned != 0)
    {
        askRegear(bot, "weapon", owned);
        return false;
    }
    if (tick < bot.weaponTryAt)
    {
        return false;
    }
    // A scroll still owed, or gil raised for one, is not spent on a weapon from this town.
    // A stale earmark (known spell, nothing owed, or older than 30 minutes) does not hold the buy.
    clearStaleCoreFund(bot, PChar, tick);
    if (coreFundHolds(bot) || coreReadWaiting(bot, PChar, tick))
    {
        return false;
    }
    const auto                   job = static_cast<uint8>(PChar->GetMJob());
    std::array<xi::SkillType, 4> prefer{};
    const auto                   count = preferSkills(PChar->GetMJob(), prefer.data(), static_cast<uint8>(prefer.size()));
    const auto                   offer = shopCheapWeapon(PChar, job, PChar->GetMLevel(), prefer.data(), count);
    if (offer.item != 0)
    {
        const std::vector<ShopBuy> wants{ ShopBuy{ offer.item, 1 } };
        uint16                     unsold = 0;
        if (shopForSupplies(bot, PChar, wants, unsold, true, true, true) && bot.shop && bot.shop->zone == PChar->getZone())
        {
            bot.shop->partyTown = true;
            return true;
        }
        if (bot.shop)
        {
            releaseShop(bot, "weapon");
        }
    }
    bot.weaponTryAt = tick + std::chrono::minutes(1);
    return false;
}

// True while a weapon buy or an equip is in progress. A failed buy returns false: the retry clock only spaces the next ask.
auto holdForWeapon(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!playerItemsOn() || PChar == nullptr || bot.citizen || PChar->PParty != nullptr)
    {
        return false;
    }
    if (bot.shop)
    {
        return true;
    }
    if (mainWeaponReady(PChar))
    {
        clearWeaponRegear(bot);
        // The scroll comes before cheap armour, including one this purse cannot pay for yet.
        // shopSmallPurse is what buys it. The answer is cached for a minute.
        clearStaleCoreFund(bot, PChar, tick);
        if (scrollHoldsArmour(bot, PChar, tick) || coreFundHolds(bot) || coreReadWaiting(bot, PChar, tick))
        {
            return false;
        }
        if (!bot.armGear)
        {
            return false;
        }
        if (!bot.armourTried)
        {
            bot.armourTried = true;
            const auto wants = shopCheapArmour(PChar);
            if (!wants.empty())
            {
                uint16 unsold = 0;
                if (shopForSupplies(bot, PChar, wants, unsold, true, true))
                {
                    return true;
                }
            }
        }
        bot.armGear = false;
        const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
        if (soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelow && PChar->loc.zone != nullptr && !inStartingArea(PChar->getZone()))
        {
            bot.toStarter = true;
        }
        return bot.toStarter;
    }
    // The piece is in the bag but not in the hand. Hold, so Solo is not started and stopped for
    // "no weapon" every tick, and a bot invite is not declined. The ask itself waits on weaponTryAt.
    if (const auto owned = ownedMain(PChar, static_cast<uint8>(PChar->GetMJob()), PChar->GetMLevel()); owned != 0)
    {
        const bool asked = bot.regearWhy != nullptr && bot.regearKey == owned && std::string_view(bot.regearWhy) == "weapon";
        if (asked && tick < bot.weaponTryAt)
        {
            return true;
        }
        askRegear(bot, "weapon", owned);
        bot.weaponTryAt = tick + std::chrono::minutes(1);
        return true;
    }
    // Already asked. The clock spaces the next try. Selling, gathering, and hunting still run.
    if (tick < bot.weaponTryAt)
    {
        return false;
    }
    // The scroll's gil, or a scroll still owed in the bag, is not spent on a weapon.
    clearStaleCoreFund(bot, PChar, tick);
    if (coreFundHolds(bot) || coreReadWaiting(bot, PChar, tick))
    {
        return false;
    }
    const auto                   job = static_cast<uint8>(PChar->GetMJob());
    std::array<xi::SkillType, 4> prefer{};
    const auto                   count = preferSkills(PChar->GetMJob(), prefer.data(), static_cast<uint8>(prefer.size()));
    const auto                   offer = shopCheapWeapon(PChar, job, PChar->GetMLevel(), prefer.data(), count);
    if (offer.item != 0)
    {
        const std::vector<ShopBuy> wants{ ShopBuy{ offer.item, 1 } };
        uint16                     unsold = 0;
        if (shopForSupplies(bot, PChar, wants, unsold, true, true))
        {
            return true;
        }
    }
    bot.weaponTryAt = tick + std::chrono::minutes(1);
    const bool closed = offer.reason != nullptr && std::string_view(offer.reason) == "vendor closed";
    if (!closed && !bot.weaponFellBack && inTownOrHome(PChar))
    {
        bot.weaponFellBack = true;
        if (const auto alt = suitedJob(bot, PChar, job); alt != 0)
        {
            bot.gearRevert = true;
            const auto changed = takeJob(bot, alt, "weapon");
            bot.gearRevert = false;
            if (changed)
            {
                return true;
            }
        }
    }
    noteBareWeapon(bot, PChar, offer.reason != nullptr ? offer.reason : "no gil", tick);
    return false;
}

} // namespace bots
