//
// SUBJOB_HELPERS. A few high-level pool rows, kept online in Lower Jeuno beside MAX_ONLINE.
// A bot who cannot farm a subjob item shouts once, waits out the 3 minute real-player window,
// then one helper takes up to five bots for that item and zone. The helper fights. The needy
// bots stay in the party and lot. The helper passes. SUBJOB_HELPERS false: nothing is flagged.
//

#include "bots.h"

#include "bot_route.h"
#include "bot_solo_prey.h"
#include "bot_subhelp.h"
#include "bot_subjob.h"

#include "common/database.h"
#include "common/logging.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/items/transactions/item_claim.h"
#include "map/lua/luautils.h"
#include "map/notoriety_container.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/party.h"
#include "map/treasure_pool.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots
{

namespace
{

std::set<uint32>                              gChars;
std::set<uint32>                              gReady;
std::set<uint32>                              gHome;
std::unordered_map<uint32, timer::time_point> gSetupNext;
std::unordered_map<uint32, timer::time_point> gHomeWarp;
std::unordered_map<uint32, timer::time_point> gLeaveNext;
const std::unordered_map<uint32, Bot*>*       gById = nullptr;

enum class Phase : uint8
{
    Open = 0,
    Failed,
};

struct Need
{
    uint16            item{};
    uint16            farmZone{};
    uint16            shoutZone{};
    timer::time_point until{};
    bool              shouted{};
    Phase             phase{ Phase::Open };
};

struct ZoneShout
{
    uint32            bot{};
    timer::time_point until{};
};

struct Job
{
    uint16              item{};
    uint16              farmZone{};
    xi::ZoneId          zone{};
    position_t          pos{};
    uint32              mobId{};
    subhelp::SpawnFacts facts{};
    std::string         label;
    std::string         helperName;
    std::vector<uint32> needy;
    timer::time_point   started{};
    timer::time_point   idleSince{};
    timer::time_point   looked{};
    timer::time_point   nextWarp{};
    timer::time_point   nextInvite{};
    timer::time_point   walkSince{};
    int                 logged{ -1 };
    bool                answered{};
    bool                haveSpot{};
    bool                canFight{};
    bool                mobUp{};
    bool                hadCompany{};
    bool                stop{};
    std::set<uint32>    told{};
    subhelp::GiveUp     why{ subhelp::GiveUp::None };
    uint16              family{};
    timer::time_point   liveLooked{};
    uint32              liveId{};
    position_t          livePos{};
    bool                liveAny{};
    bool                liveFree{};
    int                 kills{};
    int                 items{};
    int                 warps{};
    std::int64_t        farmMs{};   // SUBHELP_FIX: in the farm zone with the spawn up (subhelp::farmStep)
    timer::time_point   farmSeen{}; // the last farmStep sample
};

std::unordered_map<uint32, Need>      gNeed;
std::unordered_map<uint32, uint32>    gNeedy; // needy char -> helper char
std::unordered_map<uint32, uint32>    gYes;   // needy char -> real player who said yes
std::unordered_map<uint16, ZoneShout> gZoneShout;
std::unordered_map<uint32, Job>       gJobs;

struct RetakeBlock
{
    uint32            helper{};
    uint16            item{};
    uint16            zone{};
    timer::time_point at{};
};

std::vector<RetakeBlock> gRetake;

constexpr auto kWarpGap   = std::chrono::seconds(10);
constexpr auto kInviteGap = std::chrono::seconds(5);
constexpr auto kLookGap   = std::chrono::seconds(10);

auto findBot(std::vector<Bot>& online, const uint32 id) -> Bot*
{
    if (gById != nullptr)
    {
        const auto it = gById->find(id);
        if (it == gById->end())
        {
            return nullptr;
        }
        return it->second;
    }
    for (auto& bot : online)
    {
        if (bot.charId == id)
        {
            return &bot;
        }
    }
    return nullptr;
}

struct BotIndex
{
    explicit BotIndex(const std::unordered_map<uint32, Bot*>* next)
    {
        gById = next;
    }

    ~BotIndex()
    {
        gById = nullptr;
    }

    BotIndex(const BotIndex&)            = delete;
    BotIndex& operator=(const BotIndex&) = delete;
    BotIndex(BotIndex&&)                 = delete;
    BotIndex& operator=(BotIndex&&)      = delete;
};

constexpr auto kLeaveGap = std::chrono::seconds(5);

void eraseZoneShout(const uint32 charId)
{
    for (auto it = gZoneShout.begin(); it != gZoneShout.end();)
    {
        if (it->second.bot == charId)
        {
            it = gZoneShout.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

auto poolHolds(CCharEntity* PChar, const uint16 item) -> bool
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || item == 0)
    {
        return false;
    }
    const auto& items = PChar->PTreasurePool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID == item)
        {
            return true;
        }
    }
    return false;
}

void leaveSolo(Bot& bot, CCharEntity* PChar, PacketSystem& packets, const timer::time_point now)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() >= 2)
    {
        return;
    }
    if (partyHasRealPlayer(PChar->PParty) || charZoning(PChar) || PChar->isInEvent())
    {
        return;
    }
    const auto wait = gLeaveNext.find(bot.charId);
    if (wait != gLeaveNext.end() && now < wait->second)
    {
        return;
    }
    gLeaveNext[bot.charId] = now + kLeaveGap;
    leaveParty(bot, packets);
}

auto foeOnMember(CCharEntity* PChar) -> CMobEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    for (auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member->loc.zone == nullptr || member->getZone() != PChar->getZone())
        {
            continue;
        }
        if (member->PAI != nullptr && member->GetBattleTarget() != nullptr && member->GetBattleTarget()->objtype == TYPE_MOB && member->GetBattleTarget()->PAI != nullptr &&
            !member->GetBattleTarget()->isDead())
        {
            return static_cast<CMobEntity*>(member->GetBattleTarget());
        }
        if (member->PNotorietyContainer == nullptr)
        {
            continue;
        }
        for (auto* entity : *member->PNotorietyContainer)
        {
            if (entity == nullptr || entity->objtype != TYPE_MOB || entity->PAI == nullptr || entity->isDead())
            {
                continue;
            }
            if (entity->GetBattleTarget() == member)
            {
                return static_cast<CMobEntity*>(entity);
            }
        }
    }
    return nullptr;
}

auto itemLabel(const uint16 item) -> std::string
{
    if (const auto* row = xi::items::lookup(item); row != nullptr)
    {
        return prettyName(row->getName());
    }
    return std::to_string(item);
}

auto zoneName(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return std::to_string(static_cast<uint16>(zone));
}

auto holding(CCharEntity* PChar, const uint16 item) -> bool
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || item == 0)
    {
        return false;
    }
    for (const auto slot : bag->SearchItems(item))
    {
        if (const auto* row = bag->GetItem(slot); row != nullptr && row->getQuantity() > 0)
        {
            return true;
        }
    }
    return false;
}

auto closeTo(const position_t& a, const position_t& b) -> bool
{
    const auto dx = a.x - b.x;
    const auto dz = a.z - b.z;
    return dx * dx + dz * dz < 45.0f * 45.0f;
}

auto deadChar(const CCharEntity* PChar) -> bool
{
    return PChar == nullptr || PChar->PAI == nullptr || PChar->isDead();
}

auto ledBy(const CCharEntity* PChar, const uint32 id) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || id == 0)
    {
        return false;
    }
    const auto* lead = dynamic_cast<const CCharEntity*>(PChar->PParty->GetLeader());
    return lead != nullptr && lead->id == id;
}

auto camped(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() < 2)
    {
        return false;
    }
    if (partyHasRealPlayer(PChar->PParty))
    {
        return false;
    }
    const auto* lead = dynamic_cast<const CCharEntity*>(PChar->PParty->GetLeader());
    if (lead != nullptr && gChars.contains(lead->id))
    {
        return false;
    }
    return true;
}

auto realParty(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty);
}

auto factsOf(const CMobEntity* mob) -> subhelp::SpawnFacts
{
    subhelp::SpawnFacts facts;
    if (mob == nullptr)
    {
        return facts;
    }
    facts.known = true;
    if (const auto window = mob->spawnWindow(); window.has_value())
    {
        facts.window  = true;
        facts.spawn   = window->spawnHour;
        facts.despawn = window->despawnHour;
    }
    if ((mob->m_SpawnType & xi::SpawnType::AtNight) != xi::SpawnType::Normal)
    {
        facts.night = true;
    }
    if ((mob->m_SpawnType & xi::SpawnType::AtEvening) != xi::SpawnType::Normal)
    {
        facts.evening = true;
    }
    return facts;
}

auto mobEntity(const uint32 mobId) -> CMobEntity*
{
    if (mobId == 0)
    {
        return nullptr;
    }
    return dynamic_cast<CMobEntity*>(zoneutils::GetEntity(mobId, TYPE_MOB));
}

auto mobAlive(const uint32 mobId) -> bool
{
    const auto* mob = mobEntity(mobId);
    if (mob == nullptr || mob->PAI == nullptr)
    {
        return false;
    }
    return !mob->isDead() && mob->PAI->IsSpawned();
}

// A real player's claim, fight, or PLAYER_LEEWAY. Our own party does not count.
auto playerHolds(CCharEntity* PChar, CMobEntity* PMob) -> bool
{
    if (PChar == nullptr || PMob == nullptr)
    {
        return false;
    }
    if (leaveForPlayers(PChar, PMob))
    {
        return true;
    }
    if (!PMob->m_OwnerID.isSet() || PMob->m_OwnerID.UniqueNo == 0)
    {
        return false;
    }
    const auto owner = PMob->m_OwnerID.UniqueNo;
    if (owner == PChar->id)
    {
        return false;
    }
    if (PChar->PParty != nullptr)
    {
        for (const auto* member : PChar->PParty->members)
        {
            if (member != nullptr && member->id == owner)
            {
                return false;
            }
        }
    }
    return !isPoolChar(owner);
}

void rememberMob(Job& job, CMobEntity* PMob)
{
    if (PMob == nullptr)
    {
        return;
    }
    job.facts = factsOf(PMob);
    if (PMob->m_Family != 0)
    {
        job.family = PMob->m_Family;
    }
}

auto dropsItem(const CMobEntity* PMob, const uint16 item) -> bool
{
    if (PMob == nullptr || item == 0)
    {
        return false;
    }
    const auto* drops = PMob->dropList();
    if (drops == nullptr)
    {
        return false;
    }
    const auto hit = [&](const DropItem_t& row)
    {
        return row.ItemID == item && row.DropRate != 0 && (row.DropType == DROP_NORMAL || row.DropType == DROP_GROUPED);
    };
    for (const auto& row : drops->Items)
    {
        if (hit(row))
        {
            return true;
        }
    }
    for (const auto& group : drops->Groups)
    {
        if (group.GroupRate == 0)
        {
            continue;
        }
        for (const auto& row : group.Items)
        {
            if (hit(row))
            {
                return true;
            }
        }
    }
    return false;
}

struct LivePick
{
    bool       any{};
    bool       free{};
    uint32     id{};
    position_t pos{};
};

// Nearest spawned mob of this family that drops the item. Claimed mobs count as up, and are not a new target.
auto nearestLive(CCharEntity* PChar, const uint16 item, const uint16 family, const xi::ZoneId zone) -> LivePick
{
    LivePick out;
    if (PChar == nullptr || item == 0 || family == 0)
    {
        return out;
    }
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return out;
    }
    auto best = 0.0f;
    auto have = false;
    snapshotMobs(PZone, [&](CMobEntity* PMob)
                 {
                     if (PMob == nullptr || PMob->m_Family != family || PMob->PMaster != nullptr)
                     {
                         return;
                     }
                     const auto kind = PMob->m_Type;
                     if ((kind & (xi::MobType::Event | xi::MobType::Fished | xi::MobType::Battlefield)) != xi::MobType::Normal)
                     {
                         return;
                     }
                     if (PMob->loc.zone == nullptr || PMob->getZone() != zone)
                     {
                         return;
                     }
                     if (PMob->PAI == nullptr || PMob->isDead() || !PMob->PAI->IsSpawned())
                     {
                         return;
                     }
                     if (!dropsItem(PMob, item))
                     {
                         return;
                     }
                     out.any = true;
                     if (playerHolds(PChar, PMob))
                     {
                         return;
                     }
                     const auto dx = PMob->loc.p.x - PChar->loc.p.x;
                     const auto dz = PMob->loc.p.z - PChar->loc.p.z;
                     const auto d2 = dx * dx + dz * dz;
                     if (have && d2 >= best)
                     {
                         return;
                     }
                     have     = true;
                     best     = d2;
                     out.free = true;
                     out.id   = PMob->id;
                     out.pos  = PMob->loc.p;
                 });
    return out;
}

void noteRetake(const uint32 helper, const uint16 item, const uint16 zone, const timer::time_point now)
{
    std::erase_if(gRetake, [&](const RetakeBlock& row)
                  {
                      return row.helper == helper && row.item == item && row.zone == zone;
                  });
    RetakeBlock row;
    row.helper = helper;
    row.item   = item;
    row.zone   = zone;
    row.at     = now;
    gRetake.push_back(row);
}

auto retakeOn(const uint32 helper, const uint16 item, const uint16 zone, const timer::time_point now, const bool playerAsked) -> bool
{
    std::erase_if(gRetake, [&](const RetakeBlock& row)
                  {
                      const auto elapsed = std::chrono::duration_cast<std::chrono::minutes>(now - row.at).count();
                      return !subhelp::retakeBlocked(elapsed, true, false);
                  });
    for (const auto& row : gRetake)
    {
        if (row.helper != helper || row.item != item || row.zone != zone)
        {
            continue;
        }
        const auto elapsed = std::chrono::duration_cast<std::chrono::minutes>(now - row.at).count();
        return subhelp::retakeBlocked(elapsed, true, playerAsked);
    }
    return false;
}

void yieldBot(Bot& bot, const uint16 item)
{
    bot.subjobHelp  = false;
    bot.subhelpHand = false;
    bot.subjobAskYes = false;
    bot.subjobAskPlayer = 0;
    bot.subjobAskName.clear();
    bot.subjobAskHeard.clear();
    bot.subjobAskUntil = {};
    bot.focusTarget    = 0;
    yieldSubjob(bot, item, static_cast<int>(subjobSoloLevel()));
    gNeed.erase(bot.charId);
    gYes.erase(bot.charId);
}

// SUBHELP_FIX: the farm-grant rule (bot_ai.cpp grantFarmItem) for a needy bot whose helper's job dropped nothing.
// Only with grants effectively on (unblockGrantsOn). One of the item, logged "review later". True: the bot holds it now.
auto grantNeedy(Bot& bot, CCharEntity* PChar, const uint16 item, const std::string& label, const char* why) -> bool
{
    if (!unblockGrantsOn() || PChar == nullptr || item == 0)
    {
        return false;
    }
    if (!holding(PChar, item))
    {
        auto       claim = ItemClaimTransaction::start(PChar);
        const auto given = claim != nullptr ? claim->give(xi::Container::Inventory, item, 1, Silence::Yes) : std::nullopt;
        if (!given.has_value() || !claim->commit())
        {
            ShowInfoFmt("bots: {} grant of {} failed (unblock: subhelp {}; bag full?)", bot.name, label, why);
            return false;
        }
        soloprey::census().addGrant();
        ShowInfoFmt("{}", soloprey::grantText(bot.name, fmt::format("{} x1", label), fmt::format("subhelp {}", why)));
    }
    bot.subjobHelp  = false;
    bot.subhelpHand = false;
    bot.focusTarget = 0;
    return true;
}

void endJob(std::vector<Bot>& online, PacketSystem& packets, const uint32 helperId, const subhelp::GiveUp why, const bool yieldMembers)
{
    const auto it = gJobs.find(helperId);
    if (it == gJobs.end())
    {
        return;
    }
    const auto job = it->second;
    gJobs.erase(it);
    if (planArbiterA())
    {
        endOwnedWalk(helperId, arbiter::PlanKind::Subhelp);
        for (const auto id : job.needy)
        {
            endOwnedWalk(id, arbiter::PlanKind::Subhelp);
        }
    }
    const auto* text = subhelp::giveUpText(why);
    if (why != subhelp::GiveUp::None && text[0] != '\0')
    {
        ShowInfoFmt("bots: {} gives up: {}", job.helperName, text);
    }
    const auto* ended = text;
    if (why == subhelp::GiveUp::None || ended[0] == '\0')
    {
        ended = "done";
    }
    const auto mins = std::chrono::duration_cast<std::chrono::minutes>(timer::now() - job.started).count();
    ShowInfoFmt("bots: {} subhelp job ended ({}): {} kills, {} items, {} warps, {} min", job.helperName, ended, job.kills, job.items, job.warps, mins);
    const bool dryEnd = why == subhelp::GiveUp::NoItems || why == subhelp::GiveUp::LowYield;
    if (why == subhelp::GiveUp::NoKill || why == subhelp::GiveUp::TwoHours || why == subhelp::GiveUp::NoJoin || why == subhelp::GiveUp::NoSource || why == subhelp::GiveUp::Left ||
        dryEnd)
    {
        noteRetake(helperId, job.item, job.farmZone, timer::now());
    }
    for (const auto id : job.needy)
    {
        gNeedy.erase(id);
        gNeed.erase(id);
        gYes.erase(id);
        auto* bot = findBot(online, id);
        if (bot == nullptr)
        {
            continue;
        }
        auto*      PChar    = bot->entity();
        const bool withReal = PChar != nullptr && PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty);
        bot->subhelpHand    = false;
        if (!withReal && PChar != nullptr && PChar->PParty != nullptr)
        {
            leaveParty(*bot, packets);
        }
        // SUBHELP_FIX: a dry job's needy bots get the item by the farm-grant rule (unblock grants on, review later).
        if (dryEnd && !withReal && grantNeedy(*bot, PChar, job.item, job.label, subhelp::giveUpText(why)))
        {
            continue;
        }
        if (yieldMembers && !withReal)
        {
            yieldBot(*bot, job.item);
        }
    }
    if (auto* helper = findBot(online, helperId); helper != nullptr)
    {
        helper->focusTarget = 0;
        // A leader who leaves passes the lead, so a player who joined keeps the party.
        // A helper who is only a member of a real player's party stays in it.
        if (auto* PChar = helper->entity(); PChar != nullptr && PChar->PParty != nullptr)
        {
            const bool memberOfReal = partyHasRealPlayer(PChar->PParty) && PChar->PParty->GetLeader() != PChar;
            if (!memberOfReal)
            {
                leaveParty(*helper, packets);
            }
        }
        gHome.insert(helperId);
    }
}

auto warpTo(Bot& bot, CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* why, const char* reason = nullptr) -> bool
{
    if (deadChar(PChar) || charZoning(PChar))
    {
        return false;
    }
    if (zoneutils::GetZone(zone) == nullptr)
    {
        return false;
    }
    if (splitMode() && !zoneLocal(zone))
    {
        return false;
    }
    endRoute(bot.charId);
    if (bot.mission)
    {
        bot.mission.reset();
    }
    bot.focusTarget = 0;
    bot.farmItem    = 0;
    bot.headingOut  = false;
    bot.returnCamp.reset();
    if (travel(PChar, zone, pos, "subhelp") != TravelResult::Moved)
    {
        return false;
    }
    const auto name = zoneName(zone);
    if (reason != nullptr && reason[0] != '\0')
    {
        ShowInfoFmt("bots: {} warped to {} (unblock: {}): {}", bot.name, name, why, reason);
    }
    else
    {
        ShowInfoFmt("bots: {} warped to {} (unblock: {})", bot.name, name, why);
    }
    return true;
}

void parkHome(Bot& bot, CCharEntity* PChar, const timer::time_point now)
{
    if (deadChar(PChar) || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return;
    }
    if (PChar->getZone() == xi::ZoneId::LowerJeuno)
    {
        gHome.erase(bot.charId);
        return;
    }
    if (const auto wait = gHomeWarp.find(bot.charId); wait != gHomeWarp.end() && now < wait->second)
    {
        return;
    }
    auto spot = homeSpot(xi::ZoneId::LowerJeuno);
    if (!spot)
    {
        return;
    }
    spot->x += static_cast<float>(bot.charId % 4) * 1.5f;
    gHomeWarp[bot.charId] = now + kWarpGap;
    if (!zoneLocal(xi::ZoneId::LowerJeuno))
    {
        return;
    }
    warpTo(bot, PChar, xi::ZoneId::LowerJeuno, *spot, "subhelp reserve");
}

void refreshSpot(Job& job, CCharEntity* PChar, const timer::time_point now)
{
    if (PChar == nullptr || now < job.looked + kLookGap)
    {
        return;
    }
    job.looked = now;
    auto* mob = mobEntity(job.mobId);
    rememberMob(job, mob);
    const bool engaged  = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
    const bool alive    = mobAlive(job.mobId);
    const bool reserved = playerHolds(PChar, mob);
    const bool inPool   = poolHolds(PChar, job.item);
    if (job.haveSpot && subhelp::keepSpot(engaged, alive, reserved, inPool))
    {
        return;
    }
    const auto spot = farmSpotPrefer(PChar, job.item, job.farmZone, true);
    if (!spot)
    {
        return;
    }
    if (spot->mobId != job.mobId)
    {
        // The caller already sampled the previous id. Clearing mobUp here would drop that kill.
        job.walkSince = {};
    }
    job.zone     = spot->zone;
    job.pos      = spot->pos;
    job.mobId    = spot->mobId;
    job.haveSpot = true;
    rememberMob(job, mobEntity(job.mobId));
}

void runJob(std::vector<Bot>& online, PacketSystem& packets, const uint32 helperId, const timer::time_point now)
{
    auto it = gJobs.find(helperId);
    if (it == gJobs.end())
    {
        return;
    }
    auto& job = it->second;
    if (job.stop)
    {
        const auto why   = job.why == subhelp::GiveUp::None ? subhelp::GiveUp::Left : job.why;
        const bool yield = why != subhelp::GiveUp::RealPlayer;
        endJob(online, packets, helperId, why, yield);
        return;
    }
    auto* helper = findBot(online, helperId);
    if (helper == nullptr)
    {
        endJob(online, packets, helperId, subhelp::GiveUp::Left, true);
        return;
    }
    auto* PHelper = helper->entity();
    if (PHelper != nullptr && realParty(PHelper))
    {
        for (const auto id : job.needy)
        {
            gNeedy.erase(id);
            gNeed.erase(id);
            if (auto* bot = findBot(online, id); bot != nullptr)
            {
                bot->subhelpHand = false;
            }
        }
        job.needy.clear();
        endJob(online, packets, helperId, subhelp::GiveUp::RealPlayer, false);
        return;
    }

    std::vector<uint32> drop;
    std::vector<uint32> got;
    for (const auto id : job.needy)
    {
        auto* bot = findBot(online, id);
        if (bot == nullptr)
        {
            drop.push_back(id);
            continue;
        }
        auto* PChar = bot->entity();
        if (PChar != nullptr && ledBy(PChar, helperId))
        {
            job.hadCompany = true;
        }
        if (PChar != nullptr && holding(PChar, job.item))
        {
            got.push_back(id);
            continue;
        }
        if (PChar != nullptr && PChar->PParty != nullptr && !ledBy(PChar, helperId) && PChar->PParty->members.size() >= 2)
        {
            if (realParty(PChar))
            {
                bot->subhelpHand = false;
                drop.push_back(id);
                continue;
            }
            if (camped(PChar))
            {
                drop.push_back(id);
            }
        }
    }
    job.items += static_cast<int>(got.size());
    for (const auto id : got)
    {
        if (auto* bot = findBot(online, id); bot != nullptr)
        {
            ShowInfoFmt("bots: {} got {} with {}", bot->name, job.label, job.helperName);
            bot->subjobHelp  = false;
            bot->subhelpHand = false;
            bot->focusTarget = 0;
            if (auto* PChar = bot->entity(); PChar != nullptr && PChar->PParty != nullptr && !partyHasRealPlayer(PChar->PParty))
            {
                leaveParty(*bot, packets);
            }
        }
        gNeedy.erase(id);
        gNeed.erase(id);
    }
    for (const auto id : drop)
    {
        gNeedy.erase(id);
        gNeed.erase(id);
    }
    if (!got.empty() || !drop.empty())
    {
        std::erase_if(job.needy, [&](const uint32 id)
                      {
                          return std::ranges::find(got, id) != got.end() || std::ranges::find(drop, id) != drop.end();
                      });
    }
    if (job.needy.empty())
    {
        endJob(online, packets, helperId, subhelp::GiveUp::None, false);
        return;
    }
    if (static_cast<int>(job.needy.size()) != job.logged)
    {
        ShowInfoFmt("bots: {} helps {} bots farm {}", job.helperName, job.needy.size(), job.label);
        job.logged = static_cast<int>(job.needy.size());
    }

    // Sample the id we have before refreshSpot can replace it. One kill per transition, then the new id is watched as it is.
    auto track = subhelp::MobTrack{ job.mobId, job.mobUp, job.kills, false };
    track      = subhelp::sampleMob(track, mobAlive(job.mobId));
    refreshSpot(job, PHelper, now);
    if (job.mobId != track.id)
    {
        track = subhelp::replaceMob(track, job.mobId, mobAlive(job.mobId));
    }
    job.kills = track.kills;
    job.mobUp = track.up;
    const auto hour     = static_cast<int>(luautils::VanadielHour());
    const bool waiting  = !subhelp::spawnUp(job.item, job.facts, hour);
    const bool reserved = playerHolds(PHelper, mobEntity(job.mobId));
    const bool aliveNow = mobAlive(job.mobId);
    const bool up       = aliveNow && !waiting && !reserved;
    const bool dead     = deadChar(PHelper);
    auto       walkSec  = std::int64_t{ 0 };
    if (job.walkSince != timer::time_point{})
    {
        walkSec = std::chrono::duration_cast<std::chrono::seconds>(now - job.walkSince).count();
    }
    const bool justDied  = track.killed;
    const bool cacheDead = job.liveFree && !mobAlive(job.liveId);
    const bool lookDue   = job.liveLooked == timer::time_point{} || now >= job.liveLooked + kLookGap || cacheDead || justDied;
    const bool needLive  = job.haveSpot && PHelper != nullptr && (!aliveNow || reserved || subhelp::walkStuck(walkSec));
    if (needLive && lookDue)
    {
        const auto live = nearestLive(PHelper, job.item, job.family, job.zone);
        job.liveLooked  = now;
        job.liveAny     = live.any;
        job.liveFree    = live.free;
        job.liveId      = live.id;
        job.livePos     = live.pos;
    }
    const bool respawnPending = job.haveSpot && !aliveNow && !job.liveAny && !waiting;
    // The kill was sampled before the id changed. That transition restarts the clock, as does a window or a pending respawn.
    if (subhelp::idleFrom(justDied, waiting, respawnPending))
    {
        job.idleSince = now;
    }
    const auto jobMin  = std::chrono::duration_cast<std::chrono::minutes>(now - job.started).count();
    const auto idleMin = std::chrono::duration_cast<std::chrono::minutes>(now - job.idleSince).count();
    const auto clock   = subhelp::clockOf(jobMin, idleMin, waiting, respawnPending);
    if (clock == subhelp::Clock::TwoHours)
    {
        endJob(online, packets, helperId, subhelp::GiveUp::TwoHours, true);
        return;
    }
    if (clock == subhelp::Clock::NoKill)
    {
        endJob(online, packets, helperId, subhelp::GiveUp::NoKill, true);
        return;
    }
    if (subhelp::joinDue(jobMin, job.hadCompany))
    {
        endJob(online, packets, helperId, subhelp::GiveUp::NoJoin, true);
        return;
    }
    // SUBHELP_FIX: a job that drops nothing ends (20 farm min no item, 30 farm min under 1 item per 10 kills). Farm minutes
    // run from the first arrival in the farm zone and pause while the spawn window is closed or a respawn is pending.
    {
        const bool inFarm  = job.haveSpot && PHelper != nullptr && PHelper->loc.zone != nullptr && PHelper->getZone() == job.zone;
        const auto deltaMs = job.farmSeen == timer::time_point{} ? std::int64_t{ 0 } : std::chrono::duration_cast<std::chrono::milliseconds>(now - job.farmSeen).count();
        job.farmMs         = subhelp::farmStep(job.farmMs, deltaMs, inFarm, waiting, respawnPending);
        job.farmSeen       = now;
    }
    if (const auto dry = subhelp::yieldEnd(subhelpFixOn(), job.farmMs / 60'000, job.kills, job.items); dry != subhelp::GiveUp::None)
    {
        endJob(online, packets, helperId, dry, true);
        return;
    }

    const bool inZone  = PHelper != nullptr && PHelper->loc.zone != nullptr && PHelper->getZone() == job.zone;
    const bool engaged = PHelper != nullptr && PHelper->PAI != nullptr && PHelper->PAI->IsEngaged();
    const bool inPool  = poolHolds(PHelper, job.item);
    // A dead spawn is not "close". The walk clock has to reach the stuck time, so a live drop can be picked.
    const bool close = inZone && closeTo(PHelper->loc.p, job.pos) && (aliveNow || inPool);
    const auto how   = subhelp::approachOf(inZone, close, engaged, inPool, subhelp::walkStuck(walkSec), job.liveFree);
    bool       tookLive = false;
    if (how == subhelp::Approach::Retarget && job.liveFree)
    {
        const bool cachedAlive = mobAlive(job.liveId);
        const bool held        = playerHolds(PHelper, mobEntity(job.liveId));
        if (subhelp::cachedMob(cachedAlive, held) == subhelp::CachedMob::Commit)
        {
            tookLive  = true;
            track     = subhelp::sampleMob(track, mobAlive(job.mobId));
            track     = subhelp::replaceMob(track, job.liveId, true);
            job.kills = track.kills;
            job.mobUp = track.up;
            if (track.killed)
            {
                job.idleSince = now;
            }
            job.mobId     = job.liveId;
            job.pos       = job.livePos;
            job.haveSpot  = true;
            job.walkSince = now;
            rememberMob(job, mobEntity(job.mobId));
            if (!dead && PHelper != nullptr && !charZoning(PHelper))
            {
                moveToward(PHelper, job.pos, 3.0f, now);
            }
        }
        else
        {
            job.liveFree   = false;
            job.liveLooked = {};
        }
    }
    if (!tookLive && (how == subhelp::Approach::Walk || how == subhelp::Approach::Wait || how == subhelp::Approach::Retarget) && !reserved)
    {
        if (how == subhelp::Approach::Walk && job.walkSince == timer::time_point{})
        {
            job.walkSince = now;
        }
        if (!dead && PHelper != nullptr && !charZoning(PHelper) && job.haveSpot)
        {
            moveToward(PHelper, job.pos, 3.0f, now);
        }
    }
    else if (!tookLive)
    {
        job.walkSince = {};
        if (how == subhelp::Approach::Warp && !dead && !reserved && PHelper != nullptr && !charZoning(PHelper) && job.haveSpot && now >= job.nextWarp)
        {
            job.nextWarp = now + kWarpGap;
            if (warpTo(*helper, PHelper, job.zone, job.pos, "subhelp", subhelp::warpWhy(false)))
            {
                ++job.warps;
            }
        }
    }

    if (!job.answered && inZone && PHelper != nullptr && PHelper->status == xi::Status::Normal && !charZoning(PHelper))
    {
        shoutFixed(*helper, std::string(subhelp::answerLine()));
        job.answered = true;
    }

    bool company = false;
    if (!dead && PHelper != nullptr)
    {
        for (std::size_t i = 0; i < job.needy.size(); ++i)
        {
            auto* bot = findBot(online, job.needy[i]);
            if (bot == nullptr)
            {
                continue;
            }
            auto* PChar = bot->entity();
            if (deadChar(PChar) || charZoning(PChar))
            {
                continue;
            }
            if (ledBy(PChar, helperId))
            {
                job.hadCompany = true;
                if (PChar->loc.zone != nullptr && PChar->getZone() == job.zone)
                {
                    company = true;
                }
                const bool fighting = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
                const bool away     = PChar->loc.zone == nullptr || PChar->getZone() != job.zone || !closeTo(PChar->loc.p, job.pos);
                if (!fighting && away && !reserved && job.haveSpot)
                {
                    auto at = job.pos;
                    at.x += static_cast<float>(i + 1) * 1.5f;
                    if (PChar->loc.zone == nullptr || PChar->getZone() != job.zone)
                    {
                        routeToZone(PChar, job.zone, now, "subhelp", bot, &packets, at);
                    }
                    else
                    {
                        walkTo(PChar, at, 3.0f, now, "subhelp", bot, &packets);
                    }
                }
                continue;
            }
            if (PChar->PParty != nullptr)
            {
                leaveSolo(*bot, PChar, packets, now);
                continue;
            }
            if (PHelper->loc.zone == nullptr || PHelper->getZone() != job.zone || now < job.nextInvite)
            {
                continue;
            }
            const auto seats = PHelper->PParty != nullptr ? PHelper->PParty->members.size() : std::size_t{ 1 };
            if (seats >= 6)
            {
                break;
            }
            const auto targ = PChar->loc.zone != nullptr && PChar->getZone() == PHelper->getZone() ? PChar->targid : static_cast<uint16>(0);
            job.nextInvite  = now + kInviteGap;
            inviteChar(*helper, packets, bot->charId, targ);
            if (!job.told.contains(bot->charId))
            {
                tell(*helper, bot->name, std::string(subhelp::answerLine()));
                job.told.insert(bot->charId);
            }
            break;
        }
    }
    job.canFight = company && up && !waiting && !dead;
}

void markFailed(const std::vector<uint32>& ids)
{
    for (const auto id : ids)
    {
        if (auto it = gNeed.find(id); it != gNeed.end())
        {
            it->second.phase = Phase::Failed;
        }
    }
}

void takeGroup(std::vector<Bot>& online, PacketSystem& packets, const uint16 item, const uint16 zone, const uint32 wantHelper, const std::vector<uint32>& ids, const timer::time_point now)
{
    if (ids.empty() || !subjobHelpersOn())
    {
        return;
    }
    uint32 helperId = 0;
    if (wantHelper != 0)
    {
        const auto existing = gJobs.find(wantHelper);
        if (existing != gJobs.end())
        {
            if (!huntHelpActive(wantHelper) && !existing->second.stop && existing->second.item == item && existing->second.farmZone == zone &&
                existing->second.needy.size() < static_cast<std::size_t>(subhelp::kBatchCap))
            {
                helperId = wantHelper;
            }
        }
        else if (!huntHelpActive(wantHelper) && gChars.contains(wantHelper) && gReady.contains(wantHelper) && !gHome.contains(wantHelper))
        {
            helperId = wantHelper;
        }
    }
    else
    {
        for (const auto& [id, job] : gJobs)
        {
            if (huntHelpActive(id) || job.stop || job.item != item || job.farmZone != zone)
            {
                continue;
            }
            if (job.needy.size() >= static_cast<std::size_t>(subhelp::kBatchCap))
            {
                continue;
            }
            helperId = id;
            break;
        }
    }
    auto* helper = helperId != 0 ? findBot(online, helperId) : nullptr;
    if (helper == nullptr && wantHelper == 0)
    {
        std::vector<subhelp::Choice> choices;
        for (const auto id : gChars)
        {
            auto* bot = findBot(online, id);
            if (bot == nullptr)
            {
                continue;
            }
            auto*           PChar = bot->entity();
            subhelp::Choice choice;
            choice.id        = id;
            choice.name      = bot->name;
            choice.free      = !huntHelpActive(id) && !gJobs.contains(id) && !gHome.contains(id) && (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() < 2) && !retakeOn(id, item, zone, now, false);
            choice.ready     = gReady.contains(id);
            choice.realParty = realParty(PChar);
            choice.dead      = deadChar(PChar);
            choices.push_back(std::move(choice));
        }
        const auto picked = subhelp::pickHelper(choices);
        if (!picked)
        {
            markFailed(ids);
            return;
        }
        helperId = *picked;
        helper   = findBot(online, helperId);
    }
    if (helper == nullptr || helper->entity() == nullptr)
    {
        markFailed(ids);
        return;
    }

    if (!gJobs.contains(helperId) && retakeOn(helperId, item, zone, now, false))
    {
        markFailed(ids);
        return;
    }
    auto& job = gJobs[helperId];
    if (job.helperName.empty())
    {
        job.item        = item;
        job.farmZone    = zone;
        job.helperName  = helper->name;
        job.started     = now;
        job.idleSince   = now;
        job.label       = itemLabel(item);
        job.logged      = -1;
        const auto spot = farmSpotPrefer(helper->entity(), item, zone, true);
        if (!spot)
        {
            gJobs.erase(helperId);
            markFailed(ids);
            return;
        }
        job.zone     = spot->zone;
        job.pos      = spot->pos;
        job.mobId    = spot->mobId;
        job.haveSpot = true;
        rememberMob(job, mobEntity(job.mobId));
    }
    for (const auto id : ids)
    {
        if (job.needy.size() >= static_cast<std::size_t>(subhelp::kBatchCap))
        {
            break;
        }
        if (std::ranges::find(job.needy, id) != job.needy.end() || huntHelpActive(id))
        {
            continue;
        }
        job.needy.push_back(id);
        gNeedy[id] = helperId;
        gNeed.erase(id);
        gYes.erase(id);
        // think returns before poll while they are taken, so the player ask has to close here.
        // closeSubjobAsk lives in bot_mission.cpp's anonymous namespace. The help-book slot
        // has already expired (helpers answer after the window). Clearing the fields is enough
        // for poll to return Farm and turn the item in.
        if (auto* bot = findBot(online, id); bot != nullptr)
        {
            bot->subjobAskPlayer = 0;
            bot->subjobAskName.clear();
            bot->subjobAskHeard.clear();
            bot->subjobAskUntil   = {};
            bot->subjobAskYes     = false;
            bot->subjobAskInvited = false;
            bot->subjobHelpGoneAt = {};
            bot->subjobHelp       = false;
            bot->subhelpHand      = true;
        }
    }
    (void)packets;
}

void assignDue(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    struct Due
    {
        uint32      id{};
        uint16      item{};
        uint16      zone{};
        std::string name;
    };

    std::vector<Due>    due;
    std::vector<uint32> failed;
    for (auto& [id, need] : gNeed)
    {
        if (need.phase != Phase::Open || now < need.until || gNeedy.contains(id) || gYes.contains(id))
        {
            continue;
        }
        auto* bot   = findBot(online, id);
        auto* PChar = bot != nullptr ? bot->entity() : nullptr;
        if (bot == nullptr || PChar == nullptr)
        {
            continue;
        }
        // A zone-in clears PParty for a few seconds. subjobHelp is the player's party that is still theirs.
        if (bot->subjobHelp || bot->subhelpHand || partyGapOpen(PChar->id))
        {
            continue;
        }
        if (PChar->PParty != nullptr && PChar->PParty->members.size() < 2)
        {
            leaveSolo(*bot, PChar, packets, now);
            continue;
        }
        if (camped(PChar) || realParty(PChar))
        {
            failed.push_back(id);
            continue;
        }
        Due row;
        row.id   = id;
        row.item = need.item;
        row.zone = need.farmZone;
        row.name = bot->name;
        due.push_back(std::move(row));
    }
    for (const auto id : failed)
    {
        if (auto it = gNeed.find(id); it != gNeed.end())
        {
            it->second.phase = Phase::Failed;
        }
    }
    std::ranges::sort(due, [](const Due& a, const Due& b)
                      {
                          return a.name < b.name;
                      });
    std::vector<std::pair<uint16, uint16>> keys;
    for (const auto& row : due)
    {
        const auto key = std::pair<uint16, uint16>{ row.item, row.zone };
        if (std::ranges::find(keys, key) == keys.end())
        {
            keys.push_back(key);
        }
    }
    for (const auto& key : keys)
    {
        std::vector<subhelp::Needy> rows;
        for (const auto& row : due)
        {
            if (row.item != key.first || row.zone != key.second)
            {
                continue;
            }
            subhelp::Needy one;
            one.id           = row.id;
            one.name         = row.name;
            one.item         = row.item;
            one.zone         = row.zone;
            one.windowClosed = true;
            rows.push_back(std::move(one));
        }
        std::vector<subhelp::Seat> seats;
        for (const auto& [id, job] : gJobs)
        {
            if (job.stop || job.item != key.first || job.farmZone != key.second)
            {
                continue;
            }
            subhelp::Seat seat;
            seat.id    = id;
            seat.name  = job.helperName;
            seat.needy = job.needy.size();
            seat.onJob = true;
            seats.push_back(std::move(seat));
        }
        for (const auto id : gChars)
        {
            if (gJobs.contains(id))
            {
                continue;
            }
            auto* bot = findBot(online, id);
            if (bot == nullptr)
            {
                continue;
            }
            auto*           PChar = bot->entity();
            subhelp::Seat   seat;
            seat.id    = id;
            seat.name  = bot->name;
            seat.free  = !gHome.contains(id) && !kazhamRideBusy(id) && (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() < 2) && !realParty(PChar) && !deadChar(PChar) && !retakeOn(id, key.first, key.second, now, false);
            seat.ready = gReady.contains(id);
            seats.push_back(std::move(seat));
        }
        const auto batches = subhelp::assignBatches(rows, key.first, key.second, seats);
        std::set<uint32> placed;
        for (const auto& batch : batches)
        {
            takeGroup(online, packets, key.first, key.second, batch.helper, batch.ids, now);
            for (const auto id : batch.ids)
            {
                if (gNeedy.contains(id))
                {
                    placed.insert(id);
                }
            }
        }
        for (const auto& row : rows)
        {
            if (placed.contains(row.id))
            {
                continue;
            }
            if (auto it = gNeed.find(row.id); it != gNeed.end() && it->second.phase == Phase::Open)
            {
                it->second.phase = Phase::Failed;
            }
        }
    }
}

} // namespace

void flagSubhelpers(std::vector<PoolEntry>& pool)
{
    gChars.clear();
    if (!subjobHelpersOn())
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS subhelp tinyint(1) unsigned NOT NULL DEFAULT 0");
    }

    std::unordered_map<uint32, bool> saved;
    if (const auto rset = ([&]
                           {
                               bots::BotDbTimer t;
                               return db::preparedStmt("SELECT charid, subhelp FROM bot_pool WHERE enabled = 1 AND key_bot = 0");
                           }()))
    {
        while (rset->next())
        {
            saved.emplace(rset->get<uint32>("charid"), rset->get<uint8>("subhelp") != 0);
        }
    }

    const auto                 citizens = citizenIds(pool);
    std::vector<subhelp::Card> cards;
    for (const auto& entry : pool)
    {
        subhelp::Card card;
        card.id        = entry.charId;
        card.name      = entry.name;
        card.level     = static_cast<int>(entry.level);
        card.sage      = entry.sage;
        card.crafter   = entry.crafter != 0;
        card.key       = entry.keyBot;
        card.cohort    = entry.cohort;
        card.filler    = entry.filler;
        card.citizen   = citizens.contains(entry.charId);
        const auto was = saved.find(entry.charId);
        card.flagged   = was != saved.end() && was->second;
        cards.push_back(std::move(card));
    }

    const auto flagged = subhelp::flagCards(cards, static_cast<std::size_t>(subjobHelpersOnline()));
    if (!flagged.release.empty())
    {
        bots::BotDbTimer t;
        db::transaction([&]()
                        {
                            db::executeBulk("UPDATE bot_pool SET subhelp = 0 WHERE charid = ?", flagged.release, [](const uint32 id)
                                            {
                                                return std::make_tuple(id);
                                            });
                        });
        for (const auto id : flagged.release)
        {
            charutils::SetCharVar(id, "subhelp-ready", 0);
            gReady.erase(id);
        }
        ShowInfoFmt("bots: {} subhelp rows released", flagged.release.size());
    }
    bool stampedOk = flagged.stamp.empty();
    if (!flagged.stamp.empty())
    {
        stampedOk = [&]
        {
            bots::BotDbTimer t;
            return db::transaction([&]()
                                   {
                                       db::executeBulk("UPDATE bot_pool SET subhelp = 1 WHERE charid = ? AND key_bot = 0", flagged.stamp, [](const uint32 id)
                                                       {
                                                           return std::make_tuple(id);
                                                       });
                                   });
        }();
        if (!stampedOk)
        {
            ShowErrorFmt("bots: could not flag subjob helpers");
        }
    }

    const std::set<uint32> released(flagged.release.begin(), flagged.release.end());
    std::set<uint32>       stamped;
    if (stampedOk)
    {
        stamped.insert(flagged.stamp.begin(), flagged.stamp.end());
    }
    std::size_t count = 0;
    for (auto& entry : pool)
    {
        const auto was = saved.find(entry.charId);
        const bool had = was != saved.end() && was->second && !released.contains(entry.charId);
        entry.subhelp  = had || stamped.contains(entry.charId);
        if (!entry.subhelp)
        {
            continue;
        }
        gChars.insert(entry.charId);
        ++count;
        if (stamped.contains(entry.charId))
        {
            ShowInfoFmt("bots: subhelp {} (level {})", entry.name, static_cast<int>(entry.level));
        }
    }
    const auto want = static_cast<std::size_t>(subjobHelpersOnline());
    if (count < want)
    {
        ShowWarningFmt("bots: {} subjob helpers flagged, SUBJOB_HELPERS_ONLINE wants {}", count, want);
    }
}

auto subhelpBot(const Bot& bot) -> bool
{
    return subjobHelpersOn() && gChars.contains(bot.charId);
}

auto subhelpOnJob(const uint32 charId) -> bool
{
    if (!subjobHelpersOn())
    {
        return false;
    }
    const auto it = gJobs.find(charId);
    if (it == gJobs.end() || it->second.stop || it->second.needy.empty())
    {
        return false;
    }
    return true;
}

// SMALLFIX: the live job's start stamp (ms), 0 with no live job. The idle line restarts its state minutes on a change.
auto subhelpJobKey(const uint32 charId) -> std::int64_t
{
    if (!subhelpOnJob(charId))
    {
        return 0;
    }
    const auto& job = gJobs.find(charId)->second;
    return std::max<std::int64_t>(1, std::chrono::duration_cast<std::chrono::milliseconds>(job.started.time_since_epoch()).count());
}

auto subhelpLoginPlace(const std::vector<Bot>& online) -> std::optional<Place>
{
    if (!zoneLocal(xi::ZoneId::LowerJeuno) || zoneutils::GetZone(xi::ZoneId::LowerJeuno) == nullptr)
    {
        return std::nullopt;
    }
    auto spot = homeSpot(xi::ZoneId::LowerJeuno);
    if (!spot)
    {
        return std::nullopt;
    }
    int here = 0;
    for (const auto& bot : online)
    {
        if (!subhelpBot(bot))
        {
            continue;
        }
        const auto* PChar = bot.entity();
        if (PChar != nullptr && PChar->loc.zone != nullptr && PChar->getZone() == xi::ZoneId::LowerJeuno)
        {
            ++here;
        }
    }
    spot->x += static_cast<float>(here) * 1.5f;
    return Place{ xi::ZoneId::LowerJeuno, *spot };
}

void subhelpSupply(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    if (!subhelpBot(bot))
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    if (gReady.contains(bot.charId))
    {
        return;
    }
    if (const auto wait = gSetupNext.find(bot.charId); wait != gSetupNext.end() && tick < wait->second)
    {
        return;
    }
    const auto cap = levelCap();
    if (charutils::GetCharVar(PChar, "subhelp-ready") != 0 && PChar->GetMLevel() >= cap)
    {
        gReady.insert(bot.charId);
        return;
    }
    const bool raiseCap = PChar->jobs.genkai < cap;
    const bool raiseLvl = PChar->GetMLevel() < cap;
    if (raiseCap || raiseLvl)
    {
        std::string script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n", PChar->id);
        if (raiseCap)
        {
            script += fmt::format("p:setLevelCap({})\n", static_cast<unsigned>(cap));
        }
        if (raiseLvl)
        {
            script += fmt::format("p:setLevel({})\n", static_cast<unsigned>(cap));
        }
        gSetupNext[bot.charId] = tick + std::chrono::seconds(30);
        const auto result      = lua.safe_script(script, sol::script_pass_on_error);
        if (!result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: subhelp setup for {} failed: {}", bot.name, err.what());
            return;
        }
        if (raiseLvl && PChar->GetMLevel() >= cap)
        {
            ShowInfoFmt("bots: {} granted level {} (unblock: subhelp setup)", bot.name, static_cast<unsigned>(PChar->GetMLevel()));
        }
    }
    if (PChar->GetMLevel() < cap)
    {
        return;
    }
    teachSpells(PChar);
    askRegear(bot, "subhelp", 1);
    charutils::SetCharVar(PChar, "subhelp-ready", 1);
    gReady.insert(bot.charId);
}

void subhelpMaintain(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    const auto indexBots = [&]()
    {
        std::unordered_map<uint32, Bot*> byId;
        const bool                       busy = !gJobs.empty() || !gNeed.empty() || !gHome.empty() || !gNeedy.empty();
        if (!busy)
        {
            return byId;
        }
        byId.reserve(online.size());
        for (auto& bot : online)
        {
            byId.emplace(bot.charId, &bot);
        }
        return byId;
    };
    auto           byId = indexBots();
    const BotIndex index(byId.empty() ? nullptr : &byId);
    if (!subjobHelpersOn())
    {
        std::vector<uint32> ids;
        for (const auto& [id, job] : gJobs)
        {
            (void)job;
            ids.push_back(id);
        }
        for (const auto id : ids)
        {
            endJob(online, packets, id, subhelp::GiveUp::SwitchOff, true);
        }
        gNeed.clear();
        gYes.clear();
        gZoneShout.clear();
        gHome.clear();
        gNeedy.clear();
        gLeaveNext.clear();
        gRetake.clear();
        return;
    }
    for (auto it = gZoneShout.begin(); it != gZoneShout.end();)
    {
        if (now >= it->second.until)
        {
            it = gZoneShout.erase(it);
        }
        else
        {
            ++it;
        }
    }
    std::vector<uint32> jobs;
    for (const auto& [id, job] : gJobs)
    {
        (void)job;
        jobs.push_back(id);
    }
    for (const auto id : jobs)
    {
        runJob(online, packets, id, now);
    }
    assignDue(online, packets, now);
    const auto parkIdle = [&](Bot& bot)
    {
        if (gJobs.contains(bot.charId))
        {
            return;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() == xi::ZoneId::LowerJeuno)
        {
            gHome.erase(bot.charId);
            return;
        }
        if (PChar->PParty != nullptr)
        {
            if (!partyHasRealPlayer(PChar->PParty) && !charZoning(PChar) && !PChar->isInEvent())
            {
                const auto wait = gLeaveNext.find(bot.charId);
                if (wait == gLeaveNext.end() || now >= wait->second)
                {
                    gLeaveNext[bot.charId] = now + kLeaveGap;
                    leaveParty(bot, packets);
                }
            }
            return;
        }
        parkHome(bot, PChar, now);
    };
    if (byId.empty())
    {
        for (auto& bot : online)
        {
            if (gChars.contains(bot.charId))
            {
                parkIdle(bot);
            }
        }
        return;
    }
    for (const auto id : gChars)
    {
        if (auto* bot = findBot(online, id); bot != nullptr)
        {
            parkIdle(*bot);
        }
    }
}

void subhelpForget(const uint32 charId)
{
    gHome.erase(charId);
    gYes.erase(charId);
    gNeed.erase(charId);
    eraseZoneShout(charId);
    const auto needy = gNeedy.find(charId);
    if (needy != gNeedy.end())
    {
        const auto helperId = needy->second;
        gNeedy.erase(needy);
        if (const auto job = gJobs.find(helperId); job != gJobs.end())
        {
            std::erase(job->second.needy, charId);
            if (job->second.needy.empty())
            {
                job->second.stop = true;
                job->second.why  = subhelp::GiveUp::Left;
            }
        }
    }
    if (const auto job = gJobs.find(charId); job != gJobs.end())
    {
        job->second.stop = true;
        job->second.why  = subhelp::GiveUp::Left;
    }
}

void subhelpOpenWindow(const uint32 charId, const uint16 item, const uint16 farmZone, const uint16 shoutZone, const timer::time_point until)
{
    if (gNeedy.contains(charId) || item == 0 || huntHelpActive(charId))
    {
        return;
    }
    auto& need = gNeed[charId];
    if (need.phase == Phase::Open && need.item == item && need.until != timer::time_point{})
    {
        return;
    }
    // A yes for the previous step does not block this one.
    gYes.erase(charId);
    const auto shouted = need.shouted && need.item == item;
    need.item          = item;
    need.farmZone      = farmZone;
    need.shoutZone     = shoutZone;
    need.until         = until;
    need.shouted       = shouted;
    need.phase         = Phase::Open;
}

void subhelpTryShout(Bot& bot, CCharEntity* PChar, const uint16 item, const std::string& label, const timer::time_point tick)
{
    if (!subjobHelpersOn() || PChar == nullptr || PChar->loc.zone == nullptr || item == 0 || label.empty())
    {
        return;
    }
    const auto it = gNeed.find(bot.charId);
    if (it == gNeed.end() || it->second.phase != Phase::Open)
    {
        return;
    }
    const auto zone     = static_cast<uint16>(PChar->getZone());
    auto       zoneOpen = false;
    if (const auto shout = gZoneShout.find(zone); shout != gZoneShout.end() && tick < shout->second.until && shout->second.bot != bot.charId)
    {
        zoneOpen = true;
    }
    if (!subhelp::mayShout(true, it->second.shouted, zoneOpen))
    {
        return;
    }
    shoutFixed(bot, subhelp::shoutLine(bot.charId, item, label));
    it->second.shouted = true;
    gZoneShout[zone]   = ZoneShout{ bot.charId, tick + std::chrono::seconds(subhelp::kAskSec) };
    ShowInfoFmt("bots: {} shouts for help with item {}", bot.name, item);
}

auto subhelpWindowOpen(const uint32 charId) -> bool
{
    const auto it = gNeed.find(charId);
    return it != gNeed.end() && it->second.phase == Phase::Open;
}

auto subhelpTaken(const uint32 charId) -> bool
{
    // KAZHAM_RIDE: a bot on that trip is taken the same way. No recruiter, seeder, or call for help asks it.
    return gNeedy.contains(charId) || kazhamRideBusy(charId);
}

// A party with a subjob helper on a live job in it (the helper's own farm party). A needy bot alone does not count:
// it may sit in some other bot party.
auto subhelpParty(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !subjobHelpersOn())
    {
        return false;
    }
    if (PChar->PParty == nullptr)
    {
        return subhelpOnJob(PChar->id);
    }
    return std::ranges::any_of(PChar->PParty->members, [](const CBattleEntity* PMember) { return PMember != nullptr && subhelpOnJob(PMember->id); });
}

auto subhelpFailed(const uint32 charId) -> bool
{
    const auto it = gNeed.find(charId);
    return it != gNeed.end() && it->second.phase == Phase::Failed;
}

void subhelpClearWindow(const uint32 charId)
{
    gNeed.erase(charId);
    gYes.erase(charId);
    eraseZoneShout(charId);
}

void subhelpNoteHeard(Bot& bot, const uint8 kind, const std::string& from, const std::string& text)
{
    if (!subjobHelpersOn() || from.empty() || text.empty())
    {
        return;
    }
    if (!isShout(kind) && !isTell(kind))
    {
        return;
    }
    if (!subhelpWindowOpen(bot.charId) && bot.subjobAskPlayer == 0 && !subhelpTaken(bot.charId))
    {
        return;
    }
    if (bot.subjobAskYes || gYes.contains(bot.charId))
    {
        return;
    }
    if (subjob::heardReply(text) != subjob::HeardReply::Yes)
    {
        return;
    }
    auto* who = zoneutils::GetCharByName(from);
    if (who == nullptr || isPoolChar(who->id) || who->loc.zone == nullptr)
    {
        return;
    }
    const bool asked = bot.subjobAskPlayer != 0 && bot.subjobAskPlayer == who->id;
    auto       owns  = false;
    auto       here  = false;
    if (isShout(kind))
    {
        const auto slot = gZoneShout.find(static_cast<uint16>(who->getZone()));
        owns            = slot != gZoneShout.end() && slot->second.bot == bot.charId && timer::now() < slot->second.until;
        here            = owns;
    }
    const auto kindOf = subhelp::yesFrom(isTell(kind), isShout(kind), asked, owns, here);
    if (kindOf == subhelp::YesKind::None)
    {
        return;
    }
    if (kindOf == subhelp::YesKind::Shout && !noteSubjobShoutYes(who->id, bot.charId, timer::now()))
    {
        return;
    }
    gYes[bot.charId] = who->id;
    // Drop before think's early return, so this tick's poll can invite the player.
    subhelpDropFromJob(bot.charId);
}

auto subhelpYesId(const uint32 charId) -> uint32
{
    const auto it = gYes.find(charId);
    if (it == gYes.end())
    {
        return 0;
    }
    return it->second;
}

void subhelpClearYes(const uint32 charId)
{
    gYes.erase(charId);
}

void subhelpDropFromJob(const uint32 charId)
{
    const auto needy = gNeedy.find(charId);
    if (needy == gNeedy.end())
    {
        return;
    }
    const auto helperId = needy->second;
    gNeedy.erase(needy);
    const auto job = gJobs.find(helperId);
    if (job == gJobs.end())
    {
        return;
    }
    std::erase(job->second.needy, charId);
    if (job->second.needy.empty())
    {
        job->second.stop = true;
        job->second.why  = subhelp::GiveUp::RealPlayer;
    }
}

auto subhelpOwns(const Bot& bot) -> bool
{
    if (!subjobHelpersOn())
    {
        return false;
    }
    if (gChars.contains(bot.charId))
    {
        return true;
    }
    return gNeedy.contains(bot.charId);
}

auto subhelpInviteFrom(const uint32 charId, const uint32 fromId) -> bool
{
    const auto it = gNeedy.find(charId);
    return it != gNeedy.end() && it->second == fromId && fromId != 0;
}

void subhelpLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || PChar->isInEvent() || answeredLoot(PChar->id))
    {
        return;
    }
    const auto needy = gNeedy.find(bot.charId);
    auto       jobId = uint32{ 0 };
    if (gChars.contains(bot.charId))
    {
        jobId = bot.charId;
    }
    else if (needy != gNeedy.end())
    {
        jobId = needy->second;
    }
    const auto jobIt = gJobs.find(jobId);
    if (jobIt == gJobs.end() || jobIt->second.item == 0)
    {
        return;
    }
    const auto item   = jobIt->second.item;
    const bool helper = gChars.contains(bot.charId) && jobIt->first == bot.charId;
    if (!helper && holding(PChar, item))
    {
        return;
    }
    auto*       pool  = PChar->PTreasurePool;
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID != item || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        if (helper)
        {
            auto packet                                                  = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
            packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
            send(bot, packets, *packet);
            markLootAnswered(PChar->id);
            return;
        }
        auto* bag = PChar->getStorage(xi::Container::Inventory);
        if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
        {
            return;
        }
        auto  packet           = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
        auto* lot              = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
        lot->TrophyItemIndex   = slot;
        lot->PropertyItemIndex = 0;
        send(bot, packets, *packet);
        markLootAnswered(PChar->id);
        return;
    }
}

auto subhelpAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar))
    {
        return false;
    }
    const auto walking = [&](const Job* job) -> bool
    {
        if (routeActive(PChar->id))
        {
            return true;
        }
        if (job == nullptr || !job->haveSpot)
        {
            return false;
        }
        if (PChar->loc.zone == nullptr || PChar->getZone() != job->zone)
        {
            return true;
        }
        return !closeTo(PChar->loc.p, job->pos);
    };
    // A party caster or archer stands off and casts. A low mage, and a white mage or geomancer with no party, swings.
    const auto atRange = [&]() -> bool
    {
        if (PChar->PParty == nullptr && lowLevelMage(PChar))
        {
            return false;
        }
        const auto job = PChar->GetMJob();
        if (PChar->PParty == nullptr && (job == xi::Job::GEO || job == xi::Job::WHM))
        {
            return false;
        }
        if (isRanged(PChar))
        {
            return true;
        }
        return isCaster(job) && !knowsNoSpells(PChar);
    };
    const bool helper = gChars.contains(bot.charId);
    if (!helper)
    {
        if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
        {
            return false;
        }
        bot.focusTarget = 0;
        const Job* job   = nullptr;
        const auto needy = gNeedy.find(bot.charId);
        if (needy != gNeedy.end())
        {
            if (const auto found = gJobs.find(needy->second); found != gJobs.end())
            {
                job = &found->second;
            }
        }
        if (walking(job))
        {
            return false;
        }
        bots::stand(PChar);
        return true;
    }
    if (auto* add = foeOnMember(PChar); add != nullptr && !playerHolds(PChar, add))
    {
        bot.focusTarget = add->id;
        // think() keeps a caster at range. Engaging here would turn auto-attack on and walk them in.
        if (!atRange() && PChar->GetBattleTarget() != add)
        {
            engage(bot, packets, add);
        }
        return false;
    }
    const auto it = gJobs.find(bot.charId);
    if (it == gJobs.end() || !it->second.canFight)
    {
        // A player took the farm mob after we pulled. Drop it. Any other fight is left alone.
        CMobEntity* held = nullptr;
        if (it != gJobs.end())
        {
            held = mobEntity(it->second.mobId);
        }
        if (held != nullptr && PChar->GetBattleTarget() == held && playerHolds(PChar, held))
        {
            bot.focusTarget = 0;
            disengage(bot, packets);
            bots::stand(PChar);
            return true;
        }
        if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
        {
            return false;
        }
        bot.focusTarget = 0;
        if (it != gJobs.end() && walking(&it->second))
        {
            return false;
        }
        bots::stand(PChar);
        return true;
    }
    auto* mob = mobEntity(it->second.mobId);
    if (mob == nullptr || mob->PAI == nullptr || mob->isDead() || !mob->PAI->IsSpawned())
    {
        if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
        {
            return false;
        }
        bot.focusTarget = 0;
        if (walking(&it->second))
        {
            return false;
        }
        bots::stand(PChar);
        return true;
    }
    // Something else has the helper. Do not path off that fight onto the farm mob.
    if (PChar->GetBattleTarget() != nullptr && PChar->GetBattleTarget() != mob)
    {
        return false;
    }
    if (playerHolds(PChar, mob))
    {
        if (PChar->GetBattleTarget() == mob)
        {
            bot.focusTarget = 0;
            disengage(bot, packets);
            bots::stand(PChar);
            return true;
        }
        return false;
    }
    if (mob->loc.zone == nullptr || PChar->loc.zone == nullptr || mob->getZone() != PChar->getZone())
    {
        bot.focusTarget = 0;
        return false;
    }
    bot.focusTarget = mob->id;
    if (atRange())
    {
        // think() holds range and act() casts. Engaging would turn auto-attack on and close to melee.
        return false;
    }
    // Attack clears the path set just before it. Engage first, then walk, and keep walking
    // on later ticks while already engaged. Otherwise the helper swings in place.
    if (PChar->GetBattleTarget() != mob)
    {
        engage(bot, packets, mob);
    }
    moveToward(PChar, mob->loc.p, 2.5f, tick);
    return false;
}

} // namespace bots
