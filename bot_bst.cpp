//
// Beastmasters who solo. BST_SOLO false: nothing here runs.
//
//   A BST main at 30 or higher, with the job unlocked, does not look for a bot party.
//   It charms an Even Match or Decent Challenge (the server's own chance), fights
//   easier mobs with Fight, Sic, or Ready, and lets the pet go before the charm ends.
//   A jug is the fallback when nothing nearby is worth charming, or a try misses.
//   Pet food and, under PLAYER_ITEMS, jugs are bought. Charm gear is worn only when
//   it is already owned. A real player's party still gets a jug, and charm only if asked.
//

#include "bots.h"

#include "common/database.h"
#include <unordered_map>
#include "common/logging.h"
#include "common/utils.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/pet_entity.h"
#include "map/item_container.h"
#include "map/items/item_equipment.h"
#include "map/items/item_weapon.h"
#include "map/utils/itemutils.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x050_equip_set.h"
#include "map/recast_container.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <cmath>
#include <string>
#include <unordered_set>

namespace bots
{

auto bstJugName(const CItem* PAmmo) -> std::string;

namespace
{

using xi::Job;

constexpr uint16 kPetSheep    = 21; // PETID_SHEEP_FAMILIAR. A jug's weapon subskill is this pet id.
constexpr int    kCharmLand   = 50; // Gauge's "might charm". Below this the attempt usually misses.
constexpr int    kCharmGiveUp = 1;  // one miss, then a jug. A Tough mob is not attempted at all.
constexpr float  kCharmLook   = 30.0f; // same look as the hunt, for a better target than the nearest.
constexpr uint8  kPetHurt     = 55;
constexpr uint8  kTooWeak     = 25;

auto useJobAbility(Bot& bot, PacketSystem& packets, const uint16 id, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    auto* PChar    = bot.entity();
    auto* PAbility = ability::GetAbility(id);
    if (PChar == nullptr || PAbility == nullptr || PTarget == nullptr || !knowsAbility(PChar, id))
    {
        return false;
    }
    if (PChar->PRecastContainer != nullptr && PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, PAbility->getRecastId(), 0s))
    {
        return false;
    }
    if (!throttle(bot, 0xB570000u | id, PTarget->id, std::chrono::seconds(4), tick))
    {
        return false;
    }
    useAbility(bot, packets, id, PTarget);
    return true;
}

auto equipAmmo(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 itemId) -> bool
{
    const auto* worn = PChar->getEquip(SLOT_AMMO);
    if (worn != nullptr && worn->getID() == itemId)
    {
        return true;
    }
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr)
    {
        return false;
    }
    const auto slot = bag->SearchItem(itemId);
    if (slot == ERROR_SLOTID)
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
    auto* gear   = packet->as<GP_CLI_COMMAND_EQUIP_SET>();
    gear->PropertyItemIndex = static_cast<uint8>(slot);
    gear->EquipKind         = static_cast<uint8>(SLOT_AMMO);
    gear->Category          = static_cast<uint8>(xi::Container::Inventory);
    send(bot, packets, *packet);
    const auto* now = PChar->getEquip(SLOT_AMMO);
    return now != nullptr && now->getID() == itemId;
}

// scripts/globals/job_utils/beastmaster.lua getCharmChance, with gear mods (the Charm roll, not Gauge).
auto charmChance(CCharEntity* PChar, CMobEntity* PMob) -> int
{
    // A mob this bot already charmed still has the stats the roll used. Anyone else's pet does not.
    if (PChar == nullptr || PMob == nullptr || (PMob->PMaster != nullptr && PMob->PMaster != PChar))
    {
        return 0;
    }
    if ((PMob->m_Type & xi::MobType::Notorious) != xi::MobType::Normal)
    {
        return 0;
    }
    if (PMob->getMobMod(xi::MobMod::Charmable) == 0)
    {
        return 0;
    }
    const int bst    = PChar->jobs.job[static_cast<uint8>(Job::BST)];
    const int level  = static_cast<int>(PMob->GetMLevel());
    double    chance = 50.0 - static_cast<double>(PMob->getMod(xi::Mod::CHARMRES));
    if (bst < level)
    {
        const int gap = level - bst;
        if (level >= 71)
        {
            chance -= 10.0 * gap;
        }
        else if (level >= 51)
        {
            chance -= 5.0 * gap;
        }
        else
        {
            chance -= 3.0 * gap;
        }
    }
    const int rank = PMob->getMod(xi::Mod::LIGHT_RES_RANK);
    if (rank <= -3)
    {
        chance *= 1.5;
    }
    else if (rank <= -2)
    {
        chance *= 1.4;
    }
    else if (rank <= -1)
    {
        chance *= 1.2;
    }
    else if (rank > 0)
    {
        chance /= 2.0;
    }
    chance += PChar->getMod(xi::Mod::CHARM_CHANCE);
    chance += static_cast<double>(PChar->CHR()) - static_cast<double>(PMob->CHR());
    chance = std::clamp(chance, 0.0, 95.0);
    return static_cast<int>(std::lround(chance));
}

// A linker with a partner, and a real player inside that link radius.
// zone_entities.cpp links by family or by MOBMOD_SUBLINK. The default radius is 10.
auto linksNearPlayer(CMobEntity* PMob) -> bool
{
    if (PMob == nullptr || PMob->loc.zone == nullptr || PMob->getMobMod(xi::MobMod::NoLink) != 0)
    {
        return false;
    }
    const auto sub = PMob->getMobMod(xi::MobMod::Sublink);
    if (PMob->m_Link == 0 && sub == 0)
    {
        return false;
    }
    auto radius = static_cast<float>(PMob->getMobMod(xi::MobMod::LinkRadius));
    if (radius <= 0.0f)
    {
        radius = 10.0f;
    }
    // One answer per mob per tick, keyed by the entity. Instances of one zone reuse mob ids.
    // pickCharm asks this for every candidate, and each ask used to walk the zone.
    static uint64                                seenEpoch = 0;
    static std::unordered_map<CMobEntity*, bool> cached;
    if (mobListEpoch() != seenEpoch)
    {
        cached.clear();
        seenEpoch = mobListEpoch();
    }
    if (const auto it = cached.find(PMob); it != cached.end())
    {
        return it->second;
    }
    bool group  = false;
    bool player = realPlayerAt(PMob->getZone(), PMob->loc.p, radius) != nullptr;
    if (!mobTargetsReady(PMob->loc.zone))
    {
        snapshotMobs(PMob->loc.zone, [](CMobEntity*) {});
    }
    for (auto* other : zoneMobList(PMob->loc.zone))
    {
        if (other == nullptr || other == PMob || !other->isAlive() || distance(PMob->loc.p, other->loc.p) > radius)
        {
            continue;
        }
        const bool family   = PMob->m_Link != 0 && other->m_Link != 0 && other->m_Family == PMob->m_Family;
        const bool subMatch = sub != 0 && other->getMobMod(xi::MobMod::Sublink) == sub;
        if (!family && !subMatch)
        {
            continue;
        }
        group = true;
        if (realPlayerAt(other->getZone(), other->loc.p, radius) != nullptr)
        {
            player = true;
        }
        if (group && player)
        {
            break;
        }
    }
    const bool hit = group && player;
    cached[PMob]   = hit;
    return hit;
}

// ability_state.cpp rejects the job ability when the zone sets LosPlayerBlock and the ray misses.
// Zones without that flag roll anyway. The percent on the log is only meaningful once this passes.
auto charmSees(CCharEntity* PChar, CMobEntity* PMob) -> bool
{
    if (PChar == nullptr || PMob == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (!PChar->loc.zone->CanUseMisc(xi::ZoneMisc::LosPlayerBlock))
    {
        return true;
    }
    return PChar->CanSeeTarget(PMob);
}

// ignoreClaim: the mob is already on this bot (a resist, or a pet that just got free). Engaged and claimed do not block a re-charm.
auto charmSafe(CCharEntity* PChar, CMobEntity* PMob, const bool ignoreClaim = false) -> bool
{
    if (PMob == nullptr || !PMob->isAlive() || PMob->PAI == nullptr || !PMob->PAI->IsSpawned())
    {
        return false;
    }
    const bool ours = PChar != nullptr && PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo == PChar->id;
    if (!ignoreClaim && !ours && (PMob->PAI->IsEngaged() || PMob->m_OwnerID.isSet()))
    {
        return false;
    }
    if (PMob->m_Type != xi::MobType::Normal || leaveForPlayers(PChar, PMob) || linksNearPlayer(PMob))
    {
        return false;
    }
    // scripts/globals/exp_difficulty_curve.lua: 160 is Decent Challenge, 200 Even Match, 220 Tough.
    // A Tough mob is one level up (experience_table.lua) and the dLvl term makes the roll miss.
    const auto difficulty = charutils::CheckMob(PChar->GetMLevel(), PMob);
    if (difficulty != EMobDifficulty::DecentChallenge && difficulty != EMobDifficulty::EvenMatch)
    {
        return false;
    }
    // A hidden worm never gets a name, so the server never rolls. Line of sight is checked in
    // tryCharm, once the mob is in charm range: a wall at selection time skipped mobs the bot could walk to.
    // Charmable 0 (the family the server will not charm) already makes charmChance return 0.
    if (PMob->IsNameHidden())
    {
        return false;
    }
    return charmChance(PChar, PMob) >= kCharmLand;
}

// Highest chance inside the hunt look. The nearest Tough mob is how the old attempts missed.
auto pickCharm(CCharEntity* PChar) -> CMobEntity*
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    CMobEntity* best       = nullptr;
    int         bestChance = -1;
    float       bestDist   = 0.0f;
    snapshotMobs(PChar->loc.zone, [&](CMobEntity* PMob)
    {
        if (PMob == nullptr || distance(PChar->loc.p, PMob->loc.p) > kCharmLook || !charmSafe(PChar, PMob))
        {
            return;
        }
        const int   chance = charmChance(PChar, PMob);
        const float dist   = distance(PChar->loc.p, PMob->loc.p);
        if (best == nullptr || chance > bestChance || (chance == bestChance && dist < bestDist))
        {
            best       = PMob;
            bestChance = chance;
            bestDist   = dist;
        }
    });
    return best;
}

auto jugOut(CBattleEntity* PPet) -> bool
{
    const auto* PJug = dynamic_cast<CPetEntity*>(PPet);
    return PJug != nullptr && PJug->getPetType() == PET_TYPE::JUG_PET;
}

auto charmCooling(CCharEntity* PChar) -> bool
{
    const auto* PAbility = ability::GetAbility(ABILITY_CHARM);
    return PAbility != nullptr && PChar->PRecastContainer != nullptr &&
           PChar->PRecastContainer->HasRecast(xi::RecastType::Ability, PAbility->getRecastId(), 0s);
}

auto jugMode(const Bot& bot, const timer::time_point tick) -> bool
{
    return bot.bstJugUntil != timer::time_point{} && tick < bot.bstJugUntil;
}

auto askedCharm(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    return PChar->PParty != nullptr && bot.bstAskedUntil != timer::time_point{} && tick < bot.bstAskedUntil;
}

auto soloCharm(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bstSoloer(PChar) || jugMode(bot, tick))
    {
        return false;
    }
    return PChar->PParty == nullptr || askedCharm(bot, PChar, tick);
}

auto stepAway(CCharEntity* PChar, const position_t& from, const timer::time_point tick) -> void
{
    const float dx  = PChar->loc.p.x - from.x;
    const float dz  = PChar->loc.p.z - from.z;
    const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));
    position_t  away = PChar->loc.p;
    away.x += dx / len * 22.0f;
    away.z += dz / len * 22.0f;
    walkTo(PChar, away, 2.0f, tick, "bst");
}

// Highest pet food (17016-17023) or jug (skill 0, subskill >= sheep) this level can wear that a vendor sells.
auto bestSold(const uint8 level, const bool food) -> uint16
{
    uint16       pick = 0;
    uint8        req  = 0;
    const uint16 from = food ? static_cast<uint16>(17016) : static_cast<uint16>(17800);
    const uint16 to   = food ? static_cast<uint16>(17023) : static_cast<uint16>(17999);
    for (uint16 id = from; id <= to; ++id)
    {
        const auto* PItem = xi::items::lookup<CItemEquipment>(id);
        if (PItem == nullptr || PItem->getReqLvl() > level || PItem->getReqLvl() < req || !shopSells(id))
        {
            continue;
        }
        if (!food)
        {
            const auto* PJug = dynamic_cast<const CItemWeapon*>(PItem);
            if (PJug == nullptr || PJug->getSkillType() != xi::SkillType::None || PJug->getSubSkillType() < kPetSheep)
            {
                continue;
            }
        }
        req  = PItem->getReqLvl();
        pick = id;
    }
    return pick;
}

auto itemLabel(const uint16 id, const char* fallback) -> std::string
{
    const auto* PItem = xi::items::lookup(id);
    if (PItem == nullptr || PItem->getName().empty())
    {
        return fallback;
    }
    return prettyName(PItem->getName());
}

auto charmRefuseWord(const uint8 why) -> const char*
{
    switch (why)
    {
        case 1: return "too far";
        case 2: return "line of sight";
        case 3: return "already claimed";
        case 4: return "already has a pet";
        case 5: return "someone's pet";
        case 6: return "recast";
        case 7: return "unable";
        default: return "refused";
    }
}

auto noteCharmResult(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> void
{
    if (bot.bstCharm == 0 || bot.bstCharmAt == timer::time_point{})
    {
        return;
    }
    const bool stuck = PChar->PPet != nullptr && PChar->PPet->id == bot.bstCharm;
    if (!stuck && bot.bstRefuse == 0 && tick < bot.bstCharmAt + std::chrono::seconds(2))
    {
        return;
    }
    std::string mob = "a mob";
    auto*       PMob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(bot.bstCharm, TYPE_MOB));
    if (PMob != nullptr)
    {
        mob = prettyName(PMob->getName());
    }
    if (bot.bstRefuse != 0)
    {
        // The server pushed a battle message and did not roll. The stored percent is not a miss.
        // A refusal used to count as a miss. With no recast, the next tick would send Charm again.
        ShowInfoFmt("bots: {} charm refused on {}: {}", bot.name, mob, charmRefuseWord(bot.bstRefuse));
        if (bot.bstFails < 250)
        {
            ++bot.bstFails;
        }
        if (bot.bstFails >= kCharmGiveUp)
        {
            bot.bstFails    = 0;
            bot.bstJugUntil = tick + std::chrono::minutes(10);
        }
    }
    else
    {
        // Gear is still the piece worn at the roll (wearOwned holds it while bstCharm is set).
        // CHR, the BST level gap, CHARM_CHANCE, and the mob's resist are read now, not when the mob was picked.
        if (PMob != nullptr)
        {
            bot.bstChance = charmChance(PChar, PMob);
        }
        if (stuck)
        {
            ShowInfoFmt("bots: {} charms {} ({}%)", bot.name, mob, bot.bstChance);
            bot.bstFails = 0;
        }
        else
        {
            ShowInfoFmt("bots: {} charm failed on {} ({}%)", bot.name, mob, bot.bstChance);
            if (bot.bstFails < 250)
            {
                ++bot.bstFails;
            }
            if (bot.bstFails >= kCharmGiveUp)
            {
                bot.bstFails    = 0;
                bot.bstJugUntil = tick + std::chrono::minutes(10);
            }
        }
    }
    bot.bstCharm     = 0;
    bot.bstCharmAt   = {};
    bot.bstCharmHold = 0;
    bot.bstRefuse    = 0;
    bot.wearCheck    = true;
}

auto goHome(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto zone = PChar->profile.home_point.destination;
    if (zone == xi::ZoneId::Unknown || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        disengage(bot, packets);
    }
    if (PChar->getZone() == zone)
    {
        if (distance(PChar->loc.p, PChar->profile.home_point.p) > 8.0f)
        {
            walkTo(PChar, PChar->profile.home_point.p, 3.0f, tick, "bst");
        }
        return true;
    }
    if (throttle(bot, 0xB571000u, PChar->id, std::chrono::minutes(1), tick))
    {
        travel(PChar, zone, PChar->profile.home_point.p, "bst");
    }
    return true;
}

auto tooWeak(CCharEntity* PChar) -> bool
{
    if (PChar->GetHPP() > kTooWeak || PChar->PPet != nullptr || PChar->PAI == nullptr || !PChar->PAI->IsEngaged())
    {
        return false;
    }
    const auto* PFoe = PChar->GetBattleTarget();
    return PFoe != nullptr && static_cast<int>(PFoe->GetMLevel()) >= static_cast<int>(PChar->GetMLevel()) + 3;
}

auto rewardPet(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    auto* PPet = PChar->PPet;
    if (PPet == nullptr || !PPet->isAlive() || PPet->GetHPP() >= kPetHurt || !knowsAbility(PChar, ABILITY_REWARD))
    {
        if (bot.bstFoodOn)
        {
            if (bot.bstAmmo != 0 && charutils::getItemCount(PChar, bot.bstAmmo) > 0)
            {
                equipAmmo(bot, packets, PChar, bot.bstAmmo);
            }
            bot.bstFoodOn = false;
            bot.bstAmmo   = 0;
        }
        return false;
    }
    const auto food = bestSold(PChar->GetMLevel(), true);
    if (food == 0)
    {
        return false;
    }
    if (charutils::getItemCount(PChar, food) < 1)
    {
        // A vendor walk mid-fight leaves the pet alone. Wait, and try again once both are out of combat.
        const bool busy = (PChar->PAI != nullptr && PChar->PAI->IsEngaged()) || (PPet->PAI != nullptr && PPet->PAI->IsEngaged());
        if (busy)
        {
            return false;
        }
        seekPlayerItem(bot, packets, PChar, food, 1, tick);
        return bot.shop.has_value();
    }
    // The equip packet lands before the next tick. Reward on the tick the food is already worn.
    const auto* worn = PChar->getEquip(SLOT_AMMO);
    if (worn == nullptr || worn->getID() != food)
    {
        if (worn != nullptr)
        {
            bot.bstAmmo = worn->getID();
        }
        equipAmmo(bot, packets, PChar, food);
        bot.bstFoodOn = true;
        return true;
    }
    bot.bstFoodOn = true;
    if (!useJobAbility(bot, packets, ABILITY_REWARD, PChar, tick))
    {
        return false;
    }
    ShowInfoFmt("bots: {} rewards {} ({})", bot.name, prettyName(PPet->getName()), itemLabel(food, "pet food"));
    return true;
}

auto releasePet(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PPet, const timer::time_point tick) -> bool
{
    const bool easy = static_cast<int>(PPet->GetMLevel()) <= static_cast<int>(PChar->GetMLevel());
    const bool idle = PPet->PAI == nullptr || !PPet->PAI->IsEngaged();
    // An idle charmed pet follows, so the 18 yalm gap never opens. Leave first, then step off a tough one.
    if (idle)
    {
        if (knowsAbility(PChar, ABILITY_LEAVE) && useJobAbility(bot, packets, ABILITY_LEAVE, PChar, tick))
        {
            ShowInfoFmt("bots: {} releases {}", bot.name, prettyName(PPet->getName()));
            if (!easy)
            {
                bot.holdTarget = PPet->id;
                stepAway(PChar, PPet->loc.p, tick);
            }
        }
        return knowsAbility(PChar, ABILITY_LEAVE);
    }
    if (distance(PChar->loc.p, PPet->loc.p) >= 18.0f)
    {
        if (knowsAbility(PChar, ABILITY_LEAVE) && useJobAbility(bot, packets, ABILITY_LEAVE, PChar, tick))
        {
            ShowInfoFmt("bots: {} releases {}", bot.name, prettyName(PPet->getName()));
            if (!easy)
            {
                bot.holdTarget = PPet->id;
            }
            return true;
        }
        return false;
    }
    if (distance(PChar->loc.p, PPet->loc.p) < 18.0f)
    {
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        stepAway(PChar, PPet->loc.p, tick);
        return true;
    }
    return false;
}

auto charmEnding(CBattleEntity* PPet, const timer::time_point tick) -> bool
{
    if (PPet == nullptr || !PPet->isCharmed || PPet->charmTime == timer::time_point{})
    {
        return false;
    }
    return tick + std::chrono::seconds(20) >= PPet->charmTime;
}

// A jug already in hand. Not a vendor list: a shop trip is the wrong answer while something is hitting the bot.
auto heldJug(CCharEntity* PChar) -> uint16
{
    uint16 pick = 0;
    uint8  req  = 0;
    const auto take = [&](const CItem* PItem)
    {
        const auto* PJug = dynamic_cast<const CItemWeapon*>(PItem);
        if (PJug == nullptr || PJug->getSkillType() != xi::SkillType::None || PJug->getSubSkillType() < kPetSheep ||
            PJug->getReqLvl() > PChar->GetMLevel() || PJug->getReqLvl() < req)
        {
            return;
        }
        req  = PJug->getReqLvl();
        pick = PJug->getID();
    };
    take(PChar->getEquip(SLOT_AMMO));
    auto* PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr)
    {
        return pick;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        take(PBag->GetItem(slot));
    }
    return pick;
}

auto callHeldJug(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto jug = heldJug(PChar);
    if (jug == 0)
    {
        return false;
    }
    const auto* worn = PChar->getEquip(SLOT_AMMO);
    if (worn == nullptr || worn->getID() != jug)
    {
        equipAmmo(bot, packets, PChar, jug);
        return true;
    }
    if (!useJobAbility(bot, packets, ABILITY_CALL_BEAST, PChar, tick))
    {
        return false;
    }
    ShowInfoFmt("bots: {} calls {}", bot.name, bstJugName(worn));
    return true;
}

auto buyJug(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!playerItemsOn())
    {
        return false;
    }
    const auto jug = bestSold(PChar->GetMLevel(), false);
    if (jug == 0 || charutils::getItemCount(PChar, jug) > 0)
    {
        if (jug != 0 && charutils::getItemCount(PChar, jug) > 0)
        {
            equipAmmo(bot, packets, PChar, jug);
        }
        return false;
    }
    seekPlayerItem(bot, packets, PChar, jug, 1, tick);
    return bot.shop.has_value();
}

auto noteZone(Bot& bot, CCharEntity* PChar) -> void
{
    if (PChar->PParty != nullptr || PChar->loc.zone == nullptr || bot.mission || bot.shop || bot.crafting || bot.fishing || bot.gather)
    {
        return;
    }
    const auto type = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
    const auto field = static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon);
    if ((type & field) == 0 || (type & static_cast<uint16>(xi::ZoneType::City)) != 0)
    {
        return;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (zone == 0 || bot.bstZone == zone)
    {
        return;
    }
    bot.bstZone = zone;
    ShowInfoFmt("bots: {} solos as BST at {}", bot.name, prettyName(PChar->loc.zone->getName()));
}

// Light Staff and the other CHARM_CHANCE weapons (item_mods 391). Worn only when already owned
// and the level can equip it. Nothing is bought. The equip lands before the next tick, same as Reward.
auto wearCharmGear(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    // wearOwned is what puts the axe back, and it never runs while PLAYER_ITEMS is off.
    if (!playerItemsOn())
    {
        return false;
    }
    const auto job   = static_cast<uint8>(PChar->GetMJob());
    const auto level = PChar->GetMLevel();
    const auto race  = PChar->look.race;
    if (job == 0)
    {
        return false;
    }
    const CItemEquipment* best      = nullptr;
    int                   bestMod   = 0;
    uint8                 bestSlot  = 0;
    uint8                 bestBag   = 0;
    uint8                 bestIndex = 0;
    const auto            consider  = [&](const uint8 bag, const uint8 index, CItem* PItem)
    {
        auto* PEquip = dynamic_cast<CItemEquipment*>(PItem);
        if (PEquip == nullptr || PEquip->isBusy())
        {
            return;
        }
        const int charm = PEquip->getModifier(xi::Mod::CHARM_CHANCE);
        if (charm <= bestMod || PEquip->hasFlag(xi::ItemFlag::GmOnly) || PEquip->getReqLvl() > level || PEquip->getILvl() != 0 ||
            (PEquip->getJobs() & (1u << (job - 1))) == 0 || !PEquip->isEquippableByRace(race))
        {
            return;
        }
        uint8 slot = 255;
        for (uint8 at = 0; at < 16; ++at)
        {
            if ((PEquip->getEquipSlotId() & (1u << at)) != 0)
            {
                slot = at;
                break;
            }
        }
        if (slot == 255)
        {
            return;
        }
        const auto* worn    = PChar->getEquip(static_cast<SLOTTYPE>(slot));
        const auto* wornEq  = dynamic_cast<const CItemEquipment*>(worn);
        const int   wornMod = wornEq != nullptr ? wornEq->getModifier(xi::Mod::CHARM_CHANCE) : 0;
        if (charm <= wornMod || (worn != nullptr && worn->getID() == PEquip->getID()))
        {
            return;
        }
        best      = PEquip;
        bestMod   = charm;
        bestSlot  = slot;
        bestBag   = bag;
        bestIndex = index;
    };
    const xi::Container bags[] = {
        xi::Container::Inventory, xi::Container::Wardrobe,  xi::Container::Wardrobe2, xi::Container::Wardrobe3, xi::Container::Wardrobe4,
        xi::Container::Wardrobe5, xi::Container::Wardrobe6, xi::Container::Wardrobe7, xi::Container::Wardrobe8,
    };
    for (const auto bag : bags)
    {
        auto* PBag = PChar->getStorage(bag);
        if (PBag == nullptr)
        {
            continue;
        }
        const uint8 first = bag == xi::Container::Inventory ? 1 : 0;
        for (uint8 at = first; at <= PBag->GetSize(); ++at)
        {
            consider(static_cast<uint8>(bag), at, PBag->GetItem(at));
        }
    }
    if (best == nullptr)
    {
        return false;
    }
    auto  packet = makePacket<GP_CLI_COMMAND_EQUIP_SET>();
    auto* gear   = packet->as<GP_CLI_COMMAND_EQUIP_SET>();
    gear->PropertyItemIndex = bestIndex;
    gear->EquipKind         = bestSlot;
    gear->Category          = bestBag;
    send(bot, packets, *packet);
    bot.bstCharmHold = 1;
    return true;
}

auto tryCharm(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CMobEntity* PMob, const timer::time_point tick) -> bool
{
    auto* PAbility = ability::GetAbility(ABILITY_CHARM);
    float range    = PAbility != nullptr ? PAbility->getRange() : 0.0f;
    if (range < 2.0f)
    {
        range = 8.0f;
    }
    if (distance(PChar->loc.p, PMob->loc.p) > range - 1.0f)
    {
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        walkTo(PChar, PMob->loc.p, range - 2.0f, tick, "bst");
        return true;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        disengage(bot, packets);
        return true;
    }
    // Melee while Charm is down claims the mob, and the next charmSafe then gives up.
    if (charmCooling(PChar))
    {
        return true;
    }
    // The staff has to be on before the roll. wearOwned would put the axe back on the next pass.
    if (wearCharmGear(bot, packets, PChar))
    {
        return true;
    }
    // A sit, a rest, or a mount stays until the bot stands. Charm never leaves that pose on its own.
    if (PChar->isMounted())
    {
        auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
        auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
        action->UniqueNo = PChar->id;
        action->ActIndex = PChar->targid;
        action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Dismount;
        send(bot, packets, *packet);
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing) &&
        PChar->animation != xi::Animation::Healing)
    {
        PChar->StatusEffectContainer->DelStatusEffectSilent(xi::StatusEffect::Healing);
    }
    const auto anim = PChar->animation;
    if (bot.sitting || anim == xi::Animation::Sit || anim == xi::Animation::Healing ||
        (anim >= xi::Animation::Sitchair0 && anim <= xi::Animation::Sitchair10))
    {
        setSitting(bot, packets, false);
    }
    if ((PChar->animation != xi::Animation::None && PChar->animation != xi::Animation::Attack) || PChar->PAI == nullptr ||
        !PChar->PAI->CanChangeState())
    {
        // An ability already in flight ends, and engaging now would claim the mob. Any other pose does not.
        if (PChar->PAI != nullptr && !PChar->PAI->CanChangeState() &&
            (PChar->animation == xi::Animation::None || PChar->animation == xi::Animation::Attack))
        {
            return true;
        }
        bot.focusTarget = 0;
        return false;
    }
    // The packet is dropped unless the server will actually call getCharmChance. Logging the
    // percent anyway was the "85%" miss: Gusgen and Aydeewa block line of sight, the roll never happens.
    // This is in charm range. Selection does not raycast, or a pillar would skip a mob the bot can walk to.
    if (PMob->IsNameHidden() || !charmSees(PChar, PMob))
    {
        if (throttle(bot, 0xB572001u, PMob->id, std::chrono::minutes(1), tick))
        {
            ShowInfoFmt("bots: {} charm refused on {}: line of sight", bot.name, prettyName(PMob->getName()));
        }
        bot.focusTarget = 0;
        return true;
    }
    // CanUseAbility drops AlreadyClaimed without a packet. Facing is not checked on a job ability.
    if (PChar->PPet != nullptr)
    {
        if (throttle(bot, 0xB572002u, PMob->id, std::chrono::minutes(1), tick))
        {
            ShowInfoFmt("bots: {} charm refused on {}: already has a pet", bot.name, prettyName(PMob->getName()));
        }
        bot.focusTarget = 0;
        return true;
    }
    if (!PChar->IsMobOwner(PMob))
    {
        if (throttle(bot, 0xB572003u, PMob->id, std::chrono::minutes(1), tick))
        {
            ShowInfoFmt("bots: {} charm refused on {}: already claimed", bot.name, prettyName(PMob->getName()));
        }
        bot.focusTarget = 0;
        return true;
    }
    if (PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->LookAt(PMob->loc.p);
    }
    const int chance = charmChance(PChar, PMob);
    if (!useJobAbility(bot, packets, ABILITY_CHARM, PMob, tick))
    {
        return false;
    }
    bot.bstCharm   = PMob->id;
    bot.bstChance  = chance;
    bot.bstCharmAt = tick;
    bot.focusTarget = 0;
    return true;
}

} // namespace

auto bstCharmBand(const int level) -> std::pair<int, int>
{
    // Decent Challenge through Even Match. scripts/data/experience_table.lua, base exp 160 through 219.
    // One level up is 220, which is Tough, in every bracket through 75. The low end is the last
    // row that is still 160: -3 at 31, -4 at 41, -5 at 51, -6 at 61, -7 at 71.
    int lo = -2;
    if (level >= 71)
    {
        lo = -7;
    }
    else if (level >= 61)
    {
        lo = -6;
    }
    else if (level >= 51)
    {
        lo = -5;
    }
    else if (level >= 41)
    {
        lo = -4;
    }
    else if (level >= 31)
    {
        lo = -3;
    }
    return { lo, 0 };
}

auto bstSoloer(const CCharEntity* PChar) -> bool
{
    if (!bstSoloOn() || PChar == nullptr || PChar->GetMJob() != xi::Job::BST || PChar->GetMLevel() < 30)
    {
        return false;
    }
    // A Sage helps players: it joins the helper party and is not walked off to a solo camp. Fatira (BST 75)
    // declined Bokuza's invite on a Leaping Lizzy help and soloed in South Gustaberg instead.
    if (sageBotsOn() && isSageChar(PChar->id))
    {
        return false;
    }
    if (crafterBotsOn() && isCrafterChar(PChar->id))
    {
        return false;
    }
    if (fillerBotsOn() && isFillerChar(PChar->id))
    {
        return false;
    }
    const auto job = static_cast<uint8>(xi::Job::BST);
    return (PChar->jobs.unlocked & (1u << job)) != 0 && PChar->jobs.job[job] > 0;
}

auto cardJobOf(const Bot& bot) -> uint8
{
    if (bot.cardJobRead)
    {
        return bot.cardJob;
    }
    bot.cardJobRead = true;
    bot.cardJob     = 0;
    if (const auto* row = poolRowOf(bot.charId))
    {
        bot.cardJob = row->cardJob;
        return bot.cardJob;
    }
    if (const auto rset = db::preparedStmt("SELECT card_job FROM bot_pool WHERE charid = ?", bot.charId);
        rset && rset->next() && !rset->isNull("card_job"))
    {
        bot.cardJob = rset->get<uint8>("card_job");
    }
    return bot.cardJob;
}

auto petFromJug(const uint8 petId) -> const char*
{
    switch (petId)
    {
        case 21: return "Sheep Familiar";
        case 22: return "Hare Familiar";
        case 23: return "Crab Familiar";
        case 24: return "Courier Carrie";
        case 25: return "Homunculus";
        case 26: return "Flytrap Familiar";
        case 27: return "Tiger Familiar";
        case 28: return "Flowerpot Bill";
        case 29: return "Eft Familiar";
        case 30: return "Lizard Familiar";
        case 31: return "Mayfly Familiar";
        case 32: return "Funguar Familiar";
        case 33: return "Beetle Familiar";
        case 34: return "Antlion Familiar";
        case 35: return "Mite Familiar";
        case 36: return "Lullaby Melodia";
        case 37: return "Keeneared Steffi";
        case 38: return "Flowerpot Ben";
        case 39: return "Saber Siravarde";
        case 40: return "Coldblood Como";
        case 41: return "Shellbuster Orob";
        case 42: return "Voracious Audrey";
        case 43: return "Ambusher Allie";
        case 44: return "Lifedrinker Lars";
        case 45: return "Panzer Galahad";
        case 46: return "Chopsuey Chucky";
        case 47: return "Amigo Sabotender";
        default: return nullptr;
    }
}

auto bstJugName(const CItem* PAmmo) -> std::string
{
    const auto* PJug = dynamic_cast<const CItemWeapon*>(PAmmo);
    if (PJug == nullptr)
    {
        return "a jug pet";
    }
    if (const char* pet = petFromJug(PJug->getSubSkillType()))
    {
        return pet;
    }
    if (!PJug->getName().empty())
    {
        return prettyName(PJug->getName());
    }
    return "a jug pet";
}

auto bstClaimTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    if (!bstSoloer(PChar) || PChar == nullptr || PTarget == nullptr || PTarget->objtype != TYPE_MOB)
    {
        return false;
    }
    noteCharmResult(bot, PChar, tick);
    // The staff stays on only while this tick is still a charm attempt. Anything else asks for the axe.
    struct GearGuard
    {
        Bot& bot;
        bool keep{ false };
        ~GearGuard()
        {
            if (!keep && bot.bstCharm == 0 && bot.bstCharmHold > 0)
            {
                bot.bstCharmHold = 0;
                bot.wearCheck    = true;
            }
        }
    } gear{ bot };
    if (PChar->PParty != nullptr && !askedCharm(bot, PChar, tick))
    {
        return false;
    }
    if (bot.bstCharm != 0)
    {
        gear.keep = true;
        return true;
    }
    if (tooWeak(PChar))
    {
        bot.focusTarget = 0;
        bot.nextHunt    = tick + std::chrono::minutes(2);
        return goHome(bot, packets, PChar, tick);
    }
    auto* PMob = static_cast<CMobEntity*>(PTarget);
    auto* PPet = PChar->PPet;
    if (PPet != nullptr && PPet->isCharmed && (charmEnding(PPet, tick) || PPet->GetHPP() < 15))
    {
        return releasePet(bot, packets, PChar, PPet, tick);
    }
    // A player's "charm" while a jug is out: dismiss the jug, then charm on a later tick.
    if (askedCharm(bot, PChar, tick) && PPet != nullptr && jugOut(PPet) && knowsAbility(PChar, ABILITY_LEAVE))
    {
        if (useJobAbility(bot, packets, ABILITY_LEAVE, PChar, tick))
        {
            ShowInfoFmt("bots: {} releases {}", bot.name, prettyName(PPet->getName()));
        }
        gear.keep = true;
        return true;
    }
    if (PPet != nullptr && (PTarget == PPet || PTarget->id == PPet->id))
    {
        bot.focusTarget = 0;
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        return true;
    }
    if (PPet != nullptr && rewardPet(bot, packets, PChar, tick))
    {
        return true;
    }
    // The pet got free, or a charm just resisted, and the mob is on the bot.
    // Even Match and Decent Challenge are at or under the bot, so the old "gap <= 0 means fight"
    // would have skipped every mob this job is willing to charm. An easy one is still a fight.
    // A tough one is a jug already in hand. Walking off or a shop trip leaves the bot in melee range.
    if (PPet == nullptr && PMob->GetBattleTarget() == PChar)
    {
        // Charm on recast, or HP already at the homepoint line: fight. tryCharm would disengage and stand there.
        if (soloCharm(bot, PChar, tick) && charmSafe(PChar, PMob, true) && !charmCooling(PChar) && PChar->GetHPP() > kTooWeak)
        {
            const bool going = tryCharm(bot, packets, PChar, PMob, tick);
            gear.keep        = going;
            return going;
        }
        const int gap = static_cast<int>(PMob->GetMLevel()) - static_cast<int>(PChar->GetMLevel());
        if (gap <= 0)
        {
            return false;
        }
        if (callHeldJug(bot, packets, PChar, tick))
        {
            return true;
        }
        return false;
    }
    if (!soloCharm(bot, PChar, tick))
    {
        if (jugMode(bot, tick) && PPet == nullptr && PChar->PParty == nullptr)
        {
            if (buyJug(bot, packets, PChar, tick))
            {
                return true;
            }
            const auto* PAmmo = PChar->getEquip(SLOT_AMMO);
            if (PAmmo != nullptr && useJobAbility(bot, packets, ABILITY_CALL_BEAST, PChar, tick))
            {
                ShowInfoFmt("bots: {} calls {}", bot.name, bstJugName(PAmmo));
            }
            return PAmmo != nullptr;
        }
        return false;
    }
    if (PPet != nullptr)
    {
        return false;
    }
    // A party asked for "charm": only their target. pickCharm is the unpartied look.
    if (PChar->PParty != nullptr)
    {
        if (linksNearPlayer(PMob) || leaveForPlayers(PChar, PMob))
        {
            bot.focusTarget = 0;
            bot.nextHunt    = tick + std::chrono::seconds(12);
            return true;
        }
        if (!charmSafe(PChar, PMob))
        {
            bot.bstJugUntil = tick + std::chrono::minutes(10);
            if (buyJug(bot, packets, PChar, tick))
            {
                return true;
            }
            const auto* PAmmo = PChar->getEquip(SLOT_AMMO);
            if (PAmmo != nullptr && useJobAbility(bot, packets, ABILITY_CALL_BEAST, PChar, tick))
            {
                ShowInfoFmt("bots: {} calls {}", bot.name, bstJugName(PAmmo));
                return true;
            }
            return false;
        }
        const bool going = tryCharm(bot, packets, PChar, PMob, tick);
        gear.keep        = going;
        return going;
    }
    if (linksNearPlayer(PMob) || leaveForPlayers(PChar, PMob))
    {
        if (auto* other = pickCharm(PChar); other != nullptr && other != PMob)
        {
            bot.focusTarget = other->id;
            const bool going = tryCharm(bot, packets, PChar, other, tick);
            gear.keep        = going;
            return going;
        }
        bot.focusTarget = 0;
        bot.nextHunt    = tick + std::chrono::seconds(12);
        return true;
    }
    if (auto* best = pickCharm(PChar))
    {
        bot.focusTarget = best->id;
        const bool going = tryCharm(bot, packets, PChar, best, tick);
        gear.keep        = going;
        return going;
    }
    bot.bstJugUntil = tick + std::chrono::minutes(10);
    if (buyJug(bot, packets, PChar, tick))
    {
        return true;
    }
    const auto* PAmmo = PChar->getEquip(SLOT_AMMO);
    if (PAmmo != nullptr && useJobAbility(bot, packets, ABILITY_CALL_BEAST, PChar, tick))
    {
        ShowInfoFmt("bots: {} calls {}", bot.name, bstJugName(PAmmo));
        return true;
    }
    return PChar->PParty == nullptr && PAmmo != nullptr;
}

auto bstUpkeep(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bstSoloer(PChar) || PChar == nullptr)
    {
        return false;
    }
    noteCharmResult(bot, PChar, tick);
    // Out of the fight without a Charm in flight: the staff was for an attempt that never went out.
    if (bot.bstCharm == 0 && bot.bstCharmHold > 0)
    {
        bot.bstCharmHold = 0;
        bot.wearCheck    = true;
    }
    if (PChar->PParty == nullptr)
    {
        noteZone(bot, PChar);
    }
    if (PChar->PParty != nullptr && !askedCharm(bot, PChar, tick))
    {
        return false;
    }
    if (tooWeak(PChar))
    {
        bot.focusTarget = 0;
        bot.nextHunt    = tick + std::chrono::minutes(2);
        return goHome(bot, packets, PChar, tick);
    }
    if (PChar->GetHPP() <= kTooWeak && PChar->PPet == nullptr && bot.nextHunt > tick + std::chrono::seconds(40))
    {
        const auto home = PChar->profile.home_point.destination;
        if (PChar->getZone() != home || distance(PChar->loc.p, PChar->profile.home_point.p) > 8.0f)
        {
            return goHome(bot, packets, PChar, tick);
        }
    }
    auto* PPet = PChar->PPet;
    if (PPet != nullptr && PPet->isCharmed && charmEnding(PPet, tick))
    {
        return releasePet(bot, packets, PChar, PPet, tick);
    }
    if (rewardPet(bot, packets, PChar, tick))
    {
        return true;
    }
    if (jugMode(bot, tick) && PPet == nullptr)
    {
        return buyJug(bot, packets, PChar, tick);
    }
    return false;
}

void noteBstCensus(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick, const bool countSolo)
{
    if (!bstSoloOn())
    {
        return;
    }
    static timer::time_point seenTick{};
    static timer::time_point next{};
    static int               online = 0;
    static int               pets   = 0;
    static int               fishing = 0;
    static int               cooking = 0;
    static int                     loggedOnline = 0;
    static int                     loggedPets   = 0;
    static int                     loggedFishing = 0;
    static int                     loggedCooking = 0;
    static std::unordered_set<uint32> fishedHour;
    static std::unordered_set<uint32> cookedHour;
    if (seenTick != tick)
    {
        loggedOnline  = online;
        loggedPets    = pets;
        loggedFishing = fishing;
        loggedCooking = cooking;
        if (seenTick != timer::time_point{} && next != timer::time_point{} && tick >= next)
        {
            ShowInfoFmt("bots: bst soloers: {} online, {} with a pet, {} fishing, {} cooking, fished {}, cooked {} in the last hour",
                        loggedOnline, loggedPets, loggedFishing, loggedCooking, fishedHour.size(), cookedHour.size());
            fishedHour.clear();
            cookedHour.clear();
            next = tick + std::chrono::hours(1);
        }
        if (next == timer::time_point{})
        {
            next = tick + std::chrono::hours(1);
        }
        seenTick = tick;
        online   = 0;
        pets     = 0;
        fishing  = 0;
        cooking  = 0;
    }
    if (PChar == nullptr)
    {
        return;
    }
    // Online is still the level-30 soloers. Fishing is whoever the fish weight sends, including under 30 and a card BST.
    if (countSolo && bstSoloer(PChar))
    {
        ++online;
        if (PChar->PPet != nullptr && PChar->PPet->status != xi::Status::Disappear)
        {
            ++pets;
        }
    }
    // The trip, not the cast animation. A pause between casts is still fishing.
    // Craft counts on the walk to the guild, before the trip object exists.
    const bool fishingNow = bot.fishing.has_value() || bot.activity == Activity::Fish || PChar->isFishing();
    // Only cooking. The trip names its craft; before it exists, the craft startCrafting would pick.
    const bool craftingNow = bot.crafting.has_value() || bot.activity == Activity::Craft || PChar->isCrafting();
    const bool cookingNow  = craftingNow && (bot.crafting ? bot.crafting->craft == static_cast<uint8>(xi::SkillType::Cooking)
                                                          : std::string_view(pilotCraftName(bot)) == "cooking");
    if (!fishingNow && !cookingNow)
    {
        return;
    }
    if (PChar->GetMJob() != xi::Job::BST && cardJobOf(bot) != static_cast<uint8>(xi::Job::BST))
    {
        return;
    }
    if (fishingNow)
    {
        ++fishing;
        fishedHour.insert(bot.charId);
    }
    if (cookingNow)
    {
        ++cooking;
        cookedHour.insert(bot.charId);
    }
}

} // namespace bots
