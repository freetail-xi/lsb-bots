//
// AF1 quests. AF1 walked Messenger from Beyond, Ghosts of the Past, and Sin
// Hunting. AF2 adds Painful Memory (Tros), Dark Legacy (Vaa Huja), The
// Tenshodo Showdown (the stew), and The Doorman (Gavotvut and Barakbok).
//
// AF_QUESTS defaults to false. Fresh start does not force it on. Off, this
// drops a trip it left behind and does nothing else.
// Quest state is only read. The NPC scripts write it when the talk and trade
// packets arrive. The one grant is a trade item with no buy, craft, gather or
// drop (the stew), and only while UNBLOCK_GRANTS is on.
//

#include "bots.h"

#include "bot_artifact.h"
#include "bot_shard.h"
#include "bot_mission_data.h"
#include "bot_quest_group.h"
#include "bot_route.h"
#include "bot_unblock.h"

#include "common/logging.h"
#include "common/utils.h"
#include "common/vana_time.h"

#include "data/enums/key_item.h"

#include "map/ai/ai_container.h"
#include "map/entities/battle_entity.h"
#include "map/entities/char_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/utils/itemutils.h"
#include "map/items/transactions/item_claim.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/party.h"
#include "map/treasure_pool.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <chrono>
#include <map>
#include <vector>

namespace bots
{
namespace
{

auto gap() -> std::chrono::seconds
{
    return std::chrono::seconds(missionCheckSeconds());
}

// How long a grouped pop has been standing, waiting for the party. Cleared by any artifact wait.
auto popGather() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> rows;
    return rows;
}

// Grok merge fix round (Claude #10): read once a tick, not once per bot.
auto afQuestsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.AF_QUESTS", false); });
}

// Grok merge fix round (agy #12): the live clock moves to job; another job's running wait is parked, not lost.
// The ladder flag moves with the clock it belongs to. A death guard is not a ladder.
void holdFor(Bot& bot, const timer::time_point tick, const uint8 job)
{
    if (bot.afHoldJob != job)
    {
        bool nextLadder = false;
        auto parkJob    = bot.afParkJob;
        auto parkUntil  = bot.afParkUntil;
        auto parkLadder = bot.afParkLadder;
        if (parkJob == job)
        {
            nextLadder = tick < parkUntil && parkLadder;
            parkJob    = 0;
            parkUntil  = {};
            parkLadder = false;
        }
        if (bot.afHoldJob != 0 && tick < bot.afNext && !(parkJob != 0 && tick < parkUntil && parkUntil > bot.afNext))
        {
            parkLadder = bot.afLadder;
        }
        bot.afLadder     = nextLadder;
        bot.afParkLadder = parkLadder;
    }
    afq::retarget(bot.afHoldJob, bot.afNext, bot.afParkJob, bot.afParkUntil, job, tick);
}

auto jobTag(const uint8 job) -> const char*
{
    switch (job)
    {
        case 1:
            return "WAR";
        case 2:
            return "MNK";
        case 3:
            return "WHM";
        case 6:
            return "THF";
        case 8:
            return "DRK";
        case 10:
            return "BRD";
        case 11:
            return "RNG";
        default:
            return "??";
    }
}

auto itemLabel(const uint16 id) -> std::string
{
    if (const auto* row = xi::items::lookup(id); row != nullptr)
    {
        return prettyName(row->getName());
    }
    return fmt::format("item {}", id);
}

auto inventoryCount(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return 0;
    }
    uint32 total = 0;
    for (const auto slot : bag->SearchItems(itemId))
    {
        if (const auto* item = bag->GetItem(slot); item != nullptr)
        {
            total += item->getQuantity();
        }
    }
    return total;
}

auto freeSlots(CCharEntity* PChar) -> int
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : -1;
}

auto nmEntity(const uint32 id) -> CBattleEntity*
{
    if (id == 0)
    {
        return nullptr;
    }
    return dynamic_cast<CBattleEntity*>(zoneutils::GetEntity(id, TYPE_MOB));
}

// Up anywhere, not only in this zone. The fight step travels there.
auto nmAlive(const uint32 id) -> bool
{
    auto* mob = nmEntity(id);
    if (mob == nullptr || mob->PAI == nullptr || mob->isDead() || !mob->PAI->IsSpawned())
    {
        return false;
    }
    return true;
}

// Still spawned and dead: the drop is on its way into the pool. Clicking the ??? would pop another.
auto nmCorpse(const uint32 id) -> bool
{
    auto* mob = nmEntity(id);
    if (mob == nullptr || mob->PAI == nullptr || !mob->isDead() || !mob->PAI->IsSpawned())
    {
        return false;
    }
    return true;
}

// The drop claim uses a corpse only in this bot's zone. A corpse anywhere else is not this bot's pool.
auto nmCorpseHere(CCharEntity* PChar, const uint32 id) -> bool
{
    auto* mob = nmEntity(id);
    if (mob == nullptr || PChar == nullptr || PChar->loc.zone == nullptr || mob->loc.zone == nullptr)
    {
        return false;
    }
    if (!nmCorpse(id))
    {
        return false;
    }
    return mob->getZone() == PChar->getZone();
}

auto nmId(const uint8 job) -> uint32
{
    for (const auto& step : afq::kSteps)
    {
        if (step.job == job && step.kind == afq::Kind::Nm)
        {
            return step.npc;
        }
    }
    return 0;
}

auto nmDrop(const uint8 job) -> uint16
{
    for (const auto& step : afq::kSteps)
    {
        if (step.job == job && step.kind == afq::Kind::Nm)
        {
            return step.lackItem;
        }
    }
    return 0;
}

auto knownJob(const uint8 job) -> bool
{
    for (const auto& step : afq::kSteps)
    {
        if (step.job == job)
        {
            return true;
        }
    }
    return false;
}

auto afFacts() -> const std::vector<ms::Fact>&
{
    static const auto rows = [] {
        std::vector<ms::Fact> out;
        out.reserve(afq::stepCount());
        for (const auto& step : afq::kSteps)
        {
            ms::Fact fact{};
            fact.kind = step.kind == afq::Kind::Farm ? ms::Kind::Farm : step.kind == afq::Kind::Nm ? ms::Kind::Nm : ms::Kind::Npc;
            fact.nation   = 255;
            fact.mission  = 255;
            fact.option   = step.option;
            fact.csid     = step.csid;
            fact.zone     = step.zone;
            fact.npc      = step.npc;
            fact.x        = step.x;
            fact.y        = step.y;
            fact.z        = step.z;
            fact.quiet    = step.quiet;
            fact.stand    = step.stand;
            fact.statusEq = 255;
            fact.var      = nullptr;
            fact.varEq    = -1;
            fact.name     = step.name;
            if (step.kind == afq::Kind::Farm && step.lackItem != 0)
            {
                fact.items[0]  = step.lackItem;
                fact.counts[0] = 1;
                fact.nItems    = 1;
            }
            else if (step.kind == afq::Kind::Npc && step.tradeItem != 0)
            {
                fact.items[0]  = step.tradeItem;
                fact.counts[0] = step.tradeQty;
                fact.nItems    = 1;
            }
            out.push_back(fact);
        }
        return out;
    }();
    return rows;
}

// True while the drop is still in the pool. A solo bot lots it. A real player in the pool is left to lot.
auto dropPending(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 item) -> bool
{
    auto* pool = PChar != nullptr ? PChar->PTreasurePool : nullptr;
    if (pool == nullptr || item == 0 || PChar->isInEvent())
    {
        return false;
    }
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID != item)
        {
            continue;
        }
        if (pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            return true;
        }
        for (const auto* member : pool->getMembers())
        {
            if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
            {
                return true;
            }
        }
        auto* bag = PChar->getStorage(xi::Container::Inventory);
        if (bag == nullptr || bag->GetFreeSlotsCount() == 0)
        {
            return true;
        }
        auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
        auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
        lot->TrophyItemIndex   = slot;
        lot->PropertyItemIndex = 0;
        send(bot, packets, *packet);
        return true;
    }
    return false;
}

auto holdTrip(Bot& bot) -> bool
{
    if (bot.mission && bot.mission->af)
    {
        bot.mission->job    = false;
        bot.mission->subjob = false;
        bot.mission->lb     = false;
        return true;
    }
    return false;
}

// A plain nation walk yields. A fight, a battlefield, or another quest's trip does not.
auto claimTrip(Bot& bot, CCharEntity* PChar) -> bool
{
    if (holdTrip(bot))
    {
        return true;
    }
    if (bot.mission)
    {
        const bool engaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
        const bool plain   = bot.mission->act == MissionAct::Walk && !engaged && PChar->PBattlefield == nullptr && bot.focusTarget == 0;
        if (!plain || bot.mission->job || bot.mission->subjob || bot.mission->lb)
        {
            return false;
        }
        ShowInfoFmt("bots: {} pauses a mission walk for an artifact quest", bot.name);
        dropMissionTrip(bot);
    }
    bot.mission         = MissionTrip{};
    bot.mission->af     = true;
    bot.mission->job    = false;
    bot.mission->subjob = false;
    bot.mission->lb     = false;
    return true;
}

void waitFor(Bot& bot, const timer::time_point tick, const uint8 job, const std::chrono::seconds delay)
{
    if (bot.mission && bot.mission->af)
    {
        dropMissionTrip(bot);
    }
    holdFor(bot, tick, job);
    bot.afNext   = tick + delay;
    bot.afLadder = delay <= std::chrono::minutes(40);
    popGather().erase(bot.charId);
}

// Grok merge fix round (Claude #1): why this bot may not walk an artifact quest now, or null. Artifact quests are a
// pool errand (R52): pool errand bots only (POOL_ERRANDS; a Harem bot with HAREM_ERRANDS while no hunt is on or due;
// never a crafter or a citizen), not a Sage at 75, not a leader still recruiting. A party is decided after the step
// is known: a camp party still pauses, and a QUEST_GROUPS party on a group fight does not (Grok AF2).
auto errandBlock(const Bot& bot, const CCharEntity* /*PChar*/) -> const char*
{
    if (!poolErrandBot(bot) || crafterBot(bot) || sageFull(bot))
    {
        return "not an errand bot";
    }
    if (haremHuntBusy(bot))
    {
        return "harem hunt";
    }
    if (recruitByLeader(bot.charId) != nullptr)
    {
        return "recruiting";
    }
    return nullptr;
}

void noteFull(Bot& bot, const timer::time_point tick, const uint8 job)
{
    if (bot.afNote != 3)
    {
        ShowInfoFmt("bots: {} artifact stopped: inventory full", bot.name);
        bot.afNote = 3;
    }
    waitFor(bot, tick, job, std::chrono::hours(1));
}

void clearAfGate(Bot& bot)
{
    bot.afGateNeed   = 0;
    bot.afGateFact   = 0xFFFF;
    bot.afGateSince  = {};
    bot.afGateLookAt = {};
}

// A ladder wait only. A death guard, a full bag, and a no-source hour stay. The job is the gate's job.
void releaseAfWait(Bot& bot, const uint8 job, const timer::time_point tick)
{
    const auto deathHolds = [&](const timer::time_point until) {
        return bot.afDeathJob == job && until == bot.afDeathUntil && tick < bot.afDeathUntil;
    };
    if (bot.afLadder && (bot.afHoldJob == job || bot.afHoldJob == 0) && !deathHolds(bot.afNext))
    {
        bot.afNext   = {};
        bot.afLadder = false;
    }
    if (bot.afParkJob == job && bot.afParkLadder && !deathHolds(bot.afParkUntil))
    {
        bot.afParkJob    = 0;
        bot.afParkUntil  = {};
        bot.afParkLadder = false;
    }
}

auto questMeta(const uint8 job) -> const afq::Step*
{
    for (const auto& step : afq::kSteps)
    {
        if (step.job == job)
        {
            return &step;
        }
    }
    return nullptr;
}

auto fillSnap(CCharEntity* PChar, const uint8 job, const uint8 status) -> afq::Snap
{
    afq::Snap snap{};
    const auto* meta = questMeta(job);
    if (PChar == nullptr || meta == nullptr)
    {
        return snap;
    }
    snap.job      = job;
    snap.level    = static_cast<uint8>(PChar->GetMLevel());
    snap.gate     = settings::get<uint8>("main.AF1_QUEST_LEVEL");
    snap.unlocked = job < 32 && (PChar->jobs.unlocked & (1u << job)) != 0;
    // hasCompletedQuest(JEUNO, PATH_OF_THE_BARD): log 3, quest 20. getQuestStatus reports that complete bit as 2.
    constexpr uint8 kJeuno         = 3;
    constexpr uint8 kPathOfTheBard = 20;
    snap.prior                     = job != 10 || charutils::getQuestStatus(PChar, kJeuno, kPathOfTheBard) == 2;
    snap.status   = status;
    snap.prog     = PChar->getCharVar(fmt::format("Quest[{}][{}]Prog", meta->log, meta->quest));
    const auto primary = nmId(job);
    const auto second  = primary != 0 ? afAlly(primary) : 0u;
    // A corpse is still spawned. The flap and the ??? do not pop another until it is gone, so it counts as up.
    const bool living  = nmAlive(primary) || (second != 0 && nmAlive(second));
    const bool corpse  = nmCorpse(primary) || (second != 0 && nmCorpse(second));
    snap.mobUp         = living || corpse;
    bool needKilled    = false;
    bool needDay       = false;
    for (const auto& step : afq::kSteps)
    {
        if (step.job != job)
        {
            continue;
        }
        needKilled = needKilled || step.killed >= 0;
        needDay    = needDay || step.day == 1;
        const uint16 ids[3] = { step.needItem, step.lackItem, step.tradeItem };
        for (const auto id : ids)
        {
            if (id == 0 || snap.nHold >= 4)
            {
                continue;
            }
            bool seen = false;
            for (uint8 i = 0; i < snap.nHold; ++i)
            {
                if (snap.hold[i].item == id)
                {
                    seen = true;
                }
            }
            if (!seen)
            {
                snap.hold[snap.nHold++] = { id, inventoryCount(PChar, id) };
            }
        }
        const uint16 kis[2] = { step.needKi, step.lackKi };
        for (const auto ki : kis)
        {
            if (ki == 0 || snap.nKi >= 6 || !charutils::hasKeyItem(PChar, static_cast<xi::KeyItem>(ki)))
            {
                continue;
            }
            bool seen = false;
            for (uint8 i = 0; i < snap.nKi; ++i)
            {
                if (snap.ki[i] == ki)
                {
                    seen = true;
                }
            }
            if (!seen)
            {
                snap.ki[snap.nKi++] = ki;
            }
        }
    }
    if (needKilled)
    {
        snap.killed = static_cast<int32>(PChar->GetLocalVar(fmt::format("Quest[{}][{}]nmKilled", meta->log, meta->quest)));
    }
    if (needDay)
    {
        const auto timer = PChar->getCharVar(fmt::format("Quest[{}][{}]Timer", meta->log, meta->quest));
        const auto today = vanadiel_time::count_days(vanadiel_time::now().time_since_epoch());
        snap.dayDue      = timer == 0 || static_cast<uint32>(timer) <= today;
    }
    return snap;
}

// The group-fight fact this character is on right now, or 0xFFFF.
auto groupFactNow(CCharEntity* PChar) -> uint16
{
    if (PChar == nullptr)
    {
        return 0xFFFF;
    }
    const auto job = static_cast<uint8>(PChar->GetMJob());
    const auto* meta = questMeta(job);
    if (meta == nullptr)
    {
        return 0xFFFF;
    }
    const auto status = charutils::getQuestStatus(PChar, meta->log, meta->quest);
    if (status != 1)
    {
        return 0xFFFF;
    }
    const auto snap  = fillSnap(PChar, job, status);
    const auto index = afq::findStep(snap);
    if (index < 0 || !afq::kSteps[static_cast<std::size_t>(index)].group)
    {
        return 0xFFFF;
    }
    return afq::gateFact(job);
}

auto healerJob(const CCharEntity* PChar) -> bool
{
    const auto job = PChar->GetMJob();
    return job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH;
}

struct PartyFight
{
    int  size{ 1 };
    int  minLevel{ 1 };
    bool healer{};
};

// Close enough to fight beside the bot who is about to pop or engage. The hunt range.
constexpr float kPartyNear = 30.f;

// hereOnly: a living fight counts members who are alive, not zoning, in zone, and near. Otherwise every living member.
auto partyFightOf(CCharEntity* PChar, const uint16 zone, const bool hereOnly) -> PartyFight
{
    PartyFight row;
    row.minLevel = static_cast<int>(PChar->GetMLevel());
    row.healer   = healerJob(PChar);
    if (PChar->PParty == nullptr)
    {
        return row;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar || ch->PAI == nullptr || ch->isDead())
        {
            continue;
        }
        if (hereOnly)
        {
            if (ch->loc.zone == nullptr || charZoning(ch) || static_cast<uint16>(ch->getZone()) != zone)
            {
                continue;
            }
            if (distance(ch->loc.p, PChar->loc.p, true) > kPartyNear)
            {
                continue;
            }
        }
        ++row.size;
        row.minLevel = std::min(row.minLevel, static_cast<int>(ch->GetMLevel()));
        row.healer   = row.healer || healerJob(ch);
    }
    return row;
}

// A living member who is not yet beside this bot (other zone, zoning, or far). The pop waits for them.
auto partyEnRoute(CCharEntity* PChar, const uint16 zone) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || ch == PChar || ch->PAI == nullptr || ch->isDead())
        {
            continue;
        }
        if (ch->loc.zone == nullptr || charZoning(ch) || static_cast<uint16>(ch->getZone()) != zone ||
            distance(ch->loc.p, PChar->loc.p, true) > kPartyNear)
        {
            return true;
        }
    }
    return false;
}

struct GroupScan
{
    bool   any{};
    uint32 clicker{};
};

// Who still needs this job's group fight, and who clicks next. The party leader clicks while they still need it;
// after that, the lowest id still on the fight. The Doorman kill bit is only the clicker's.
auto scanGroup(CCharEntity* PChar, const uint16 gate) -> GroupScan
{
    GroupScan out;
    out.clicker = PChar != nullptr ? PChar->id : 0;
    if (PChar == nullptr || PChar->PParty == nullptr || gate == 0xFFFF)
    {
        return out;
    }
    auto*  lead   = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    bool   leadOn = false;
    uint32 best   = 0;
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr || groupFactNow(ch) != gate)
        {
            continue;
        }
        out.any = true;
        if (ch == lead)
        {
            leadOn = true;
        }
        if (best == 0 || ch->id < best)
        {
            best = ch->id;
        }
    }
    if (leadOn && lead != nullptr)
    {
        out.clicker = lead->id;
    }
    else if (best != 0)
    {
        out.clicker = best;
    }
    return out;
}

// A quest party: 2 or 3 pool errand bots, every one of them accepted on this quest. A camp mate on another job is not.
auto questParty(CCharEntity* PChar, const uint8 log, const uint16 quest) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    const auto members = PChar->PParty->members.size();
    if (members < 2 || members > questgroup::kGroupCap)
    {
        return false;
    }
    for (auto* member : PChar->PParty->members)
    {
        auto* ch = dynamic_cast<CCharEntity*>(member);
        if (ch == nullptr)
        {
            return false;
        }
        if (ch != PChar)
        {
            const auto* other = missionBot(ch->id);
            if (other == nullptr || !poolErrandBot(*other))
            {
                return false;
            }
        }
        const auto* meta = questMeta(static_cast<uint8>(ch->GetMJob()));
        if (meta == nullptr || meta->log != log || meta->quest != quest)
        {
            return false;
        }
        if (charutils::getQuestStatus(ch, log, quest) != 1)
        {
            return false;
        }
    }
    return true;
}

auto grantTrade(Bot& bot, CCharEntity* PChar, const afq::Step& step, const timer::time_point tick) -> bool
{
    // One artifact grant per bot per 30 minutes (bot_unblock.h). A Rare stew cannot be given twice while held;
    // a pickaxe or a cherry can, and the ledger is what stops that.
    static unblock::GrantLedger<timer::time_point> grants;
    if (!unblockGrantsOn() || step.tradeItem == 0 || freeSlots(PChar) < 1 || !grants.due(bot.charId, unblock::GrantKind::Artifact, tick))
    {
        return false;
    }
    auto claim = ItemClaimTransaction::start(PChar);
    if (claim == nullptr)
    {
        return false;
    }
    const auto qty = step.tradeQty == 0 ? uint32{ 1 } : static_cast<uint32>(step.tradeQty);
    if (!claim->give(xi::Container::Inventory, step.tradeItem, qty, Silence::Yes).has_value() || !claim->commit())
    {
        return false;
    }
    grants.stamp(bot.charId, unblock::GrantKind::Artifact, tick);
    ShowInfoFmt("bots: {} granted {} x{} (unblock: artifact {}, no source)", bot.name, itemLabel(step.tradeItem), qty, step.name);
    return true;
}

} // namespace

auto afFactIndex(const ms::Fact* fact) -> uint16
{
    if (fact == nullptr)
    {
        return 0xFFFF;
    }
    const auto& rows = afFacts();
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        if (fact == &rows[i])
        {
            return static_cast<uint16>(afq::kFactBase + i);
        }
    }
    return 0xFFFF;
}

void settleAfGroup(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!bot.afGrouped || PChar == nullptr)
    {
        return;
    }
    const bool listed   = PChar->PParty != nullptr && PChar->PParty->members.size() >= 2;
    const bool mateAway = !listed && partyMateAccounted(PChar, tick);
    if (!listed && !mateAway)
    {
        bot.afGrouped = false;
        return;
    }
    if (!listed)
    {
        return;
    }
    const auto  job  = static_cast<uint8>(PChar->GetMJob());
    const auto* meta = questMeta(job);
    if (meta == nullptr || !questParty(PChar, meta->log, meta->quest))
    {
        bot.afGrouped = false;
    }
}

auto onArtifact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick, const bool campLeaderHold) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (!afQuestsOn())
    {
        if (bot.mission && bot.mission->af)
        {
            dropMissionTrip(bot);
        }
        clearAfGate(bot);
        return false;
    }
    // Invites run here, not from the nation walk, so MISSIONS off still forms the party. This does not hold that walk.
    if (bot.afGateNeed != 0)
    {
        artifactGroupTick(bot, PChar, tick);
    }
    if (bot.citizen || bot.hourglass || bot.bag)
    {
        if (bot.mission && bot.mission->af)
        {
            dropMissionTrip(bot);
        }
        return false;
    }
    if (withRealPlayer)
    {
        if (bot.mission && bot.mission->af)
        {
            if (bot.afNote != 1)
            {
                ShowInfoFmt("bots: {} artifact paused: real player", bot.name);
                bot.afNote = 1;
            }
            dropMissionTrip(bot);
        }
        return false;
    }
    if (const char* why = errandBlock(bot, PChar); why != nullptr)
    {
        if (bot.mission && bot.mission->af)
        {
            // A cutscene or a zone change already under way finishes first, as haremErrandRecall does.
            if (PChar->isInEvent() || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
            {
                return true;
            }
            const uint8 note = std::string_view(why) == "party" ? 2 : 4;
            if (bot.afNote != note)
            {
                ShowInfoFmt("bots: {} artifact paused: {}", bot.name, why);
                bot.afNote = note;
            }
            dropMissionTrip(bot);
        }
        return false;
    }
    // A camp leader holds an artifact trip the same way as a job or a limit break. onMission, later this tick,
    // drops it and logs the hold. A fight, a cutscene, or a zone change already under way keeps the trip.
    // afGrouped is not campLeaderHold: that party is on the artifact step together.
    if (campLeaderHold && PChar->PBattlefield == nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear &&
        !PChar->requestedZoneChange)
    {
        return false;
    }
    if (PChar->isInEvent())
    {
        return bot.mission && bot.mission->af;
    }
    if (PChar->isDead())
    {
        return false;
    }
    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange || PChar->inMogHouse())
    {
        return bot.mission && bot.mission->af;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged() && !(bot.mission && bot.mission->af))
    {
        return false;
    }

    const auto job = static_cast<uint8>(PChar->GetMJob());
    if (!(bot.mission && bot.mission->af) && afq::waiting(bot.afHoldJob, bot.afNext, bot.afParkJob, bot.afParkUntil, job, tick))
    {
        return false;
    }
    if (!(bot.mission && bot.mission->af) && bot.goalSteer && (bot.goalKind == GoalKind::Subjob || bot.goalKind == GoalKind::Unlock))
    {
        return false;
    }
    if (!(bot.mission && bot.mission->af) && bot.goalSteer && bot.goalJob != 0 && bot.goalJob != job &&
        (bot.goalKind == GoalKind::Level || bot.goalKind == GoalKind::Limit || bot.goalKind == GoalKind::Maat))
    {
        return false;
    }
    if (!knownJob(job))
    {
        waitFor(bot, tick, job, std::chrono::hours(1));
        return false;
    }

    const auto* meta = static_cast<const afq::Step*>(nullptr);
    for (const auto& step : afq::kSteps)
    {
        if (step.job == job)
        {
            meta = &step;
            break;
        }
    }
    if (meta == nullptr)
    {
        return false;
    }
    const auto status      = charutils::getQuestStatus(PChar, meta->log, meta->quest);
    const bool listedParty = PChar->PParty != nullptr && PChar->PParty->members.size() >= 2;
    // PopMember takes a zoning mate off the vector. They are still on this party id, so the group mark stays.
    const bool mateAway    = !listedParty && partyMateAccounted(PChar, tick);
    if (!listedParty && !mateAway)
    {
        bot.afGrouped = false;
    }
    const bool inParty = listedParty;
    // One quest-party read. A camp party (not this quest) pauses. A quest party that broke leaves.
    const bool sameQuest = inParty && questParty(PChar, meta->log, meta->quest);
    if (status == 2)
    {
        if (inParty && bot.afGrouped)
        {
            leaveParty(bot, packets);
            bot.afGrouped = false;
        }
        if (bot.afJob == job)
        {
            ShowInfoFmt("bots: {} completes {} artifact", bot.name, jobTag(job));
            bot.afJob = 0;
        }
        waitFor(bot, tick, job, std::chrono::hours(1));
        bot.afStep     = 0xFFFF;
        bot.afFails    = 0;
        bot.afFailFact = 0;
        clearAfGate(bot);
        return false;
    }

    // Camp check before the drop, so a camp party does not claim a trip for a corpse in some other zone.
    if (inParty && !sameQuest)
    {
        if (bot.afGrouped)
        {
            leaveParty(bot, packets);
            bot.afGrouped = false;
            waitFor(bot, tick, job, gap());
            return false;
        }
        if (bot.mission && bot.mission->af)
        {
            if (bot.afNote != 2)
            {
                ShowInfoFmt("bots: {} artifact paused: party", bot.name);
                bot.afNote = 2;
            }
            dropMissionTrip(bot);
        }
        // A hold for another job (a death guard) must not skip this gap. afHoldJob is that other job.
        if (bot.afHoldJob != job || bot.afNext < tick + gap())
        {
            waitFor(bot, tick, job, gap());
        }
        return false;
    }

    const auto drop = nmDrop(job);
    if (status == 1 && drop != 0 && inventoryCount(PChar, drop) == 0 && (dropPending(bot, packets, PChar, drop) || nmCorpseHere(PChar, nmId(job))))
    {
        if (!claimTrip(bot, PChar))
        {
            return false;
        }
        return false;
    }

    const auto  snap  = fillSnap(PChar, job, status);
    const auto  index = afq::findStep(snap);
    if (index < 0)
    {
        // Available but under the gate, or not unlocked, or a day wait: look again on the mission check, not every tick.
        clearAfGate(bot);
        waitFor(bot, tick, job, gap());
        return false;
    }
    const auto& step    = afq::kSteps[static_cast<std::size_t>(index)];
    const auto  fact    = static_cast<uint16>(afq::kFactBase + index);
    // Grouped only on a group step. A same-job party on a solo nmLevel step still takes the fight check below.
    const bool  grouped = sameQuest && step.group;
    const auto  gate    = afq::gateFact(job);
    const auto  scan    = sameQuest && gate != 0xFFFF ? scanGroup(PChar, gate) : GroupScan{};
    auto        partyBackoff = [&]() {
        if (bot.afNote != 2)
        {
            ShowInfoFmt("bots: {} artifact paused: party", bot.name);
            bot.afNote = 2;
        }
        bot.afFails        = bot.afFails > 0 && bot.afFailFact == fact ? static_cast<uint8>(std::min<int>(bot.afFails + 1, 4)) : uint8{ 1 };
        bot.afFailFact     = fact;
        const auto minutes = afq::ladderMinutes(bot.afFails);
        ShowInfoFmt("bots: {} backoff {} minutes before this mission step", bot.name, minutes);
        waitFor(bot, tick, job, std::chrono::minutes(minutes));
    };
    if (grouped)
    {
        // Solo ladder hits are not group refusals. The first tick of a group attempt starts the pair of tries clean.
        if (!bot.afGrouped)
        {
            bot.afFails    = 0;
            bot.afFailFact = 0;
        }
        bot.afGrouped = true;
    }
    // Two group refusals in a row: leave and walk this step solo, instead of looping the 40-minute ladder in place.
    if (grouped && bot.afFails >= 2 && bot.afFailFact == fact)
    {
        leaveParty(bot, packets);
        bot.afGrouped = false;
        waitFor(bot, tick, job, gap());
        return false;
    }
    if (grouped)
    {
        const auto all = partyFightOf(PChar, step.zone, false);
        if (questgroup::bossFightRefused(false, false, all.size, all.healer, all.minLevel, step.nmLevel))
        {
            partyBackoff();
            return false;
        }
    }
    // Off the group fight. The Doorman kill bit is only the clicker's, so the party stays until every member has it
    // and each clicks the flap in turn. Leaving after the leader's kill drops the pool under 3 and the rest fight alone.
    // A shared-progress fight (Tros, Vaa Huja) has nobody left on the group step, so the party leaves and walks solo.
    if (sameQuest && !step.group && bot.afGrouped)
    {
        if (scan.any)
        {
            // Combat already ran this tick. A fight in progress keeps that path; walking back onto the
            // pop point would pull a helper off the mob. When the fight ends they stand on the pop again.
            if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
            {
                return true;
            }
            // Stand on the pop so the next clicker and the party meet there. afGather blocks the click:
            // a finished Doorman click would take the key item, and another Tros click would pop a second one.
            int popAt = -1;
            for (std::size_t i = 0; i < afq::stepCount(); ++i)
            {
                const auto& row = afq::kSteps[i];
                if (row.job == job && row.group && row.kind == afq::Kind::Npc && row.mob == afq::Mob::Down)
                {
                    popAt = static_cast<int>(i);
                    break;
                }
            }
            const auto& facts = afFacts();
            if (popAt >= 0 && static_cast<std::size_t>(popAt) < facts.size() && claimTrip(bot, PChar))
            {
                if (bot.mission)
                {
                    bot.mission->afGather = true;
                }
                return walkMissionFact(bot, packets, PChar, tick, facts[static_cast<std::size_t>(popAt)]);
            }
            return true;
        }
        leaveParty(bot, packets);
        bot.afGrouped = false;
        waitFor(bot, tick, job, gap());
        return false;
    }
    if (grouped && scan.clicker != PChar->id)
    {
        // The clicker pops. Everyone else follows. The hold skips the step read until the check gap.
        waitFor(bot, tick, job, gap());
        return false;
    }
    // A living group fight does not start until enough members are in the zone and near. Members
    // still crossing this zone count as on the way: walkHunt would count them as already here.
    bool holdFight = false;
    if (grouped && step.kind == afq::Kind::Nm)
    {
        const auto here  = partyFightOf(PChar, step.zone, true);
        const bool ready = !questgroup::bossFightRefused(false, false, here.size, here.healer, here.minLevel, step.nmLevel);
        if (!ready && !partyEnRoute(PChar, step.zone))
        {
            partyBackoff();
            return false;
        }
        if (!ready)
        {
            holdFight          = true;
            const auto  at      = position_t{ step.x, step.y, step.z, 0, 0 };
            const bool  arrived = static_cast<uint16>(PChar->getZone()) == step.zone && distance(PChar->loc.p, at, true) <= 20.f;
            if (arrived)
            {
                auto& since = popGather()[bot.charId];
                if (since == timer::time_point{})
                {
                    since = tick;
                }
                if (tick - since >= std::chrono::milliseconds(questgroup::kBossGatherMs))
                {
                    popGather().erase(bot.charId);
                    partyBackoff();
                    return false;
                }
            }
            else
            {
                popGather().erase(bot.charId);
            }
        }
    }
    const bool  bagStep = step.reward || step.kind == afq::Kind::Nm || step.kind == afq::Kind::Farm || (step.quiet != 0 && step.lackItem != 0);
    if (bagStep && freeSlots(PChar) < 1)
    {
        noteFull(bot, tick, job);
        return false;
    }
    // A pop, and a living group fight, are judged on the NM before the ??? is clicked or the bot walks in, by the
    // same rule walkHunt applies (real level and party, never con; solo needs the NM's level + 2). A corpse is not
    // judged: the fight step stands on it until it despawns, and the flap is not clicked meanwhile. A quest party
    // that can take it is not refused here. Solo and refused: the 5/10/20/40 ladder, and a QUEST_GROUPS gate.
    if (!grouped)
    {
        const bool livingFight = step.kind == afq::Kind::Nm && (nmAlive(step.npc) || (step.ally != 0 && nmAlive(step.ally)));
        const bool pop         = step.kind == afq::Kind::Npc && step.mob == afq::Mob::Down;
        if (const int nmLevel = afq::judgedLevel(step);
            (livingFight || pop) && nmLevel > 0 &&
            questgroup::bossFightRefused(false, false, 1, false, static_cast<int>(PChar->GetMLevel()), nmLevel))
        {
            if (step.group)
            {
                noteAfFightGate(bot, PChar, fact, nmLevel, tick);
            }
            bot.afFails     = bot.afFails > 0 && bot.afFailFact == fact ? static_cast<uint8>(std::min<int>(bot.afFails + 1, 4)) : uint8{ 1 };
            bot.afFailFact  = fact;
            const auto minutes = afq::ladderMinutes(bot.afFails);
            const auto row = rescueRowSuffix(bot, fmt::format("errand:artifact quest:{}", fact), "artifact pop too hard solo", step.npc,
                                             static_cast<uint8>(shard::FightKind::Boss));
            ShowInfoFmt("bots: {} artifact stopped: pop too hard solo ({} lv {}, needs lv {}{})", bot.name, step.name, nmLevel,
                        nmLevel - questgroup::bossSlack(1, false), row);
            ShowInfoFmt("bots: {} backoff {} minutes before this mission step", bot.name, minutes);
            waitFor(bot, tick, job, std::chrono::minutes(minutes));
            return false;
        }
    }
    if (!step.group)
    {
        clearAfGate(bot);
    }
    const bool needTrade = step.kind == afq::Kind::Npc && step.tradeItem != 0 && inventoryCount(PChar, step.tradeItem) < step.tradeQty;
    // Grok merge fix round (agy #7): a shop, gather, synth or fish already running is checked before the trip is claimed,
    // so a claimed trip is not left set while nothing walks it.
    if (needTrade && !(bot.mission && bot.mission->af) && (bot.shop || bot.gather || bot.crafting || bot.fishing))
    {
        return false;
    }
    if (!claimTrip(bot, PChar))
    {
        return false;
    }
    if (bot.mission)
    {
        bot.mission->afGather = false;
    }
    holdFor(bot, tick, job);
    bot.afNote = 0;

    if (needTrade)
    {
        if (bot.shop || bot.gather || bot.crafting || bot.fishing)
        {
            return false;
        }
        if (tick < bot.afNext)
        {
            return false;
        }
        const auto took = seekPlayerItem(bot, packets, PChar, step.tradeItem, step.tradeQty, tick);
        if (took < 0)
        {
            if (freeSlots(PChar) < 1)
            {
                noteFull(bot, tick, job);
                return false;
            }
            // Buy, craft, gather and farm all missed. UNBLOCK_GRANTS gives the piece (the stew). Off: the hour wait.
            if (grantTrade(bot, PChar, step, tick))
            {
                return false;
            }
            ShowInfoFmt("bots: {} artifact stopped: no source for item {}", bot.name, step.tradeItem);
            waitFor(bot, tick, job, unblockGrantsOn() ? std::chrono::seconds(questgroup::kGrantRetryMs / 1000) : std::chrono::hours(1));
            return false;
        }
        if (bot.afJob != job)
        {
            ShowInfoFmt("bots: {} starts {} artifact", bot.name, jobTag(job));
            bot.afJob = job;
        }
        if (bot.afStep != static_cast<uint16>(index))
        {
            ShowInfoFmt("bots: {} artifact {}", bot.name, step.name);
            bot.afStep     = static_cast<uint16>(index);
            bot.afFails    = 0;
            bot.afFailFact = 0;
        }
        // Grok merge fix round (Claude #5, agy #7): no source this tick (short on gil, a shop cooldown). The trip is
        // dropped for the gap, so missions, unlocks, limit breaks, recruiting and job change are not held behind it.
        if (took == 0)
        {
            waitFor(bot, tick, job, gap());
        }
        return false;
    }

    const auto& facts = afFacts();
    if (static_cast<std::size_t>(index) >= facts.size())
    {
        return false;
    }
    if (bot.afJob != job)
    {
        ShowInfoFmt("bots: {} starts {} artifact", bot.name, jobTag(job));
        bot.afJob   = job;
        bot.afFails = 0;
    }
    if (bot.afStep != static_cast<uint16>(index))
    {
        ShowInfoFmt("bots: {} artifact {}", bot.name, step.name);
        bot.afStep     = static_cast<uint16>(index);
        bot.afFails    = 0;
        bot.afFailFact = 0;
    }
    // A grouped pop does not click until enough of the party to pass the fight check is alive, not zoning,
    // in the pop's zone, and near this bot. The wait is walkHunt's gather timeout; then the ladder.
    const bool groupedPop = grouped && step.kind == afq::Kind::Npc && step.mob == afq::Mob::Down;
    if (groupedPop)
    {
        const auto  here    = partyFightOf(PChar, step.zone, true);
        const bool  ready   = !questgroup::bossFightRefused(false, false, here.size, here.healer, here.minLevel, step.nmLevel);
        const float within  = step.stand > 0.f ? step.stand : errand::kStand;
        const auto  at      = position_t{ step.x, step.y, step.z, 0, 0 };
        const bool  arrived = static_cast<uint16>(PChar->getZone()) == step.zone && distance(PChar->loc.p, at, true) <= within;
        if (bot.mission)
        {
            bot.mission->afGather = !ready;
        }
        if (arrived && !ready)
        {
            auto& since = popGather()[bot.charId];
            if (since == timer::time_point{})
            {
                since = tick;
            }
            if (tick - since >= std::chrono::milliseconds(questgroup::kBossGatherMs))
            {
                popGather().erase(bot.charId);
                partyBackoff();
                return false;
            }
        }
        else
        {
            popGather().erase(bot.charId);
        }
    }
    else if (!holdFight)
    {
        popGather().erase(bot.charId);
    }
    if (holdFight && bot.mission)
    {
        // walkHunt stands on the camp instead of engaging while the party is still crossing the zone.
        bot.mission->afGather = true;
    }
    return walkMissionFact(bot, packets, PChar, tick, facts[static_cast<std::size_t>(index)]);
}

auto afAlly(const uint32 npc) -> uint32
{
    if (npc == 0)
    {
        return 0;
    }
    for (const auto& step : afq::kSteps)
    {
        if (step.npc == npc && step.ally != 0)
        {
            return step.ally;
        }
        if (step.ally == npc)
        {
            return step.npc;
        }
    }
    return 0;
}

void noteAfFightGate(Bot& bot, CCharEntity* PChar, const uint16 fact, const int nmLevel, const timer::time_point tick)
{
    if (!questGroupsOn() || PChar == nullptr || PChar->PParty != nullptr || nmLevel <= 0)
    {
        return;
    }
    const auto* step = afq::stepAt(fact);
    if (step == nullptr || !step->group)
    {
        return;
    }
    const auto canonical = afq::gateFact(step->job);
    if (canonical == 0xFFFF)
    {
        return;
    }
    // Own fields. A nation gate in gateNeed is left alone, and this gate does not hold the nation walk.
    const int  level = static_cast<int>(PChar->GetMLevel());
    const int  solo  = nmLevel - questgroup::bossSlack(1, false);
    const auto need  = questgroup::needLevel(questgroup::GateKind::Fight, level, solo);
    const bool same  = bot.afGateNeed != 0 && bot.afGateFact == canonical;
    bot.afGateNeed   = static_cast<uint8>(need);
    bot.afGateFact   = canonical;
    bot.afGateLookAt = {};
    if (!same)
    {
        bot.afGateSince = tick;
        ShowInfoFmt("bots: {} quest gate: artifact {} needs lv {} (now {}): levels first or groups up", bot.name, step->name, need, level);
    }
}

void artifactGroupTick(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!afQuestsOn() || !questGroupsOn() || PChar == nullptr || !poolErrandBot(bot) || bot.afGateNeed == 0 || !afq::isAfGate(bot.afGateFact))
    {
        clearAfGate(bot);
        return;
    }
    struct Clock
    {
        timer::time_point                   nextRun{};
        timer::time_point                   since{};
        std::map<uint32, timer::time_point> invited;
    };
    static std::map<uint32, Clock> clocks;
    auto&                          clock = clocks[bot.charId];
    if (clock.since != bot.afGateSince)
    {
        clock       = Clock{};
        clock.since = bot.afGateSince;
    }
    if (clock.nextRun != timer::time_point{} && tick < clock.nextRun)
    {
        return;
    }
    clock.nextRun = tick + std::chrono::milliseconds(questgroup::kGateTickMs);
    const auto* gated  = afq::stepAt(bot.afGateFact);
    const auto  gateJob = gated != nullptr ? gated->job : uint8{ 0 };
    const auto  since   = std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.afGateSince).count();
    const auto  now     = groupFactNow(PChar);
    const bool  switched = gateJob != static_cast<uint8>(PChar->GetMJob());
    auto        drop     = [&](const bool release) {
        if (release)
        {
            releaseAfWait(bot, gateJob, tick);
        }
        clearAfGate(bot);
        clocks.erase(bot.charId);
    };
    if (since >= questgroup::kGateMs)
    {
        drop(true);
        return;
    }
    if (now != bot.afGateFact)
    {
        // A job switch clears the stale gate and leaves that job's ladder parked. The new job's wait stays.
        drop(!switched);
        return;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto kind  = questgroup::GateKind::Fight;
    if (PChar->PParty != nullptr)
    {
        // A mixed party, or a mate whose step has already moved on, does not clear the gate.
        if (PChar->PParty->members.size() <= questgroup::kGroupCap)
        {
            int  mates    = 0;
            int  minLevel = level;
            bool all      = true;
            for (auto* member : PChar->PParty->members)
            {
                auto* ch = dynamic_cast<CCharEntity*>(member);
                if (ch == nullptr || ch->PAI == nullptr || ch->isDead())
                {
                    all = false;
                    break;
                }
                if (ch == PChar)
                {
                    continue;
                }
                if (groupFactNow(ch) != bot.afGateFact)
                {
                    all = false;
                    break;
                }
                ++mates;
                minLevel = std::min(minLevel, static_cast<int>(ch->GetMLevel()));
            }
            if (all && mates > 0 && !bot.withPlayer && questgroup::partyTakes(kind, mates + 1, minLevel, bot.afGateNeed))
            {
                ShowInfoFmt("bots: {} quest group: tries artifact with {} more", bot.name, mates);
                // Solo ladder hits are not the two group refusals. A party that can take the fight starts clean.
                bot.afFails    = 0;
                bot.afFailFact = 0;
                drop(true);
            }
        }
        return;
    }
    if (!questgroup::gateHolds(false, level, bot.afGateNeed))
    {
        ShowInfoFmt("bots: {} quest gate open: artifact (lv {})", bot.name, level);
        drop(true);
        return;
    }
    const auto lookedMs = std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.afGateLookAt).count();
    if (bot.afGateLookAt != timer::time_point{} && lookedMs < questgroup::kGroupLookMs)
    {
        return;
    }
    bot.afGateLookAt = tick;
    auto* online     = tickBots();
    if (online == nullptr || bot.withPlayer || PChar->InvitePending.entity.UniqueNo != 0 || charZoning(PChar) || cohortErrand(bot) || !bot.invites.empty() ||
        bot.haremBot)
    {
        return;
    }
    std::erase_if(clock.invited, [&](const auto& row) { return tick - row.second >= std::chrono::milliseconds(questgroup::kReinviteMs); });
    const auto here = PChar->getZone();
    std::vector<questgroup::GateRow> rows;
    for (auto& other : *online)
    {
        if (other.afGateNeed == 0 || other.afGateFact != bot.afGateFact || other.haremBot || !poolErrandBot(other))
        {
            continue;
        }
        auto* ch = other.entity();
        if (ch == nullptr || ch->loc.zone == nullptr)
        {
            continue;
        }
        questgroup::GateRow row;
        row.id     = other.charId;
        row.nation = 255;
        row.fact   = other.afGateFact;
        row.level  = static_cast<int>(ch->GetMLevel());
        const bool walkable = ch->getZone() == here ||
                              (other.charId > bot.charId ? onFootWithinCap(ch->getZone(), here) : onFootWithinCap(here, ch->getZone()));
        row.free = ch->PParty == nullptr && ch->InvitePending.entity.UniqueNo == 0 && !other.withPlayer && !charZoning(ch) && !cohortErrand(other) &&
                   !other.mission && walkable && (other.charId == bot.charId || !clock.invited.contains(other.charId));
        rows.push_back(row);
    }
    const questgroup::GateRow self{ bot.charId, 255, bot.afGateFact, level, true };
    const auto ids = questgroup::pickGroup(self, rows, kind, bot.afGateNeed, questgroup::kGroupCap);
    if (ids.empty())
    {
        return;
    }
    std::string names;
    for (const auto id : ids)
    {
        if (const auto* other = missionBot(id); other != nullptr && std::ranges::find(bot.invites, other->name) == bot.invites.end())
        {
            bot.invites.push_back(other->name);
            clock.invited[id] = tick;
            names += names.empty() ? other->name : ", " + other->name;
        }
    }
    if (names.empty())
    {
        return;
    }
    noteInvitesChanged();
    ShowInfoFmt("bots: {} quest group: invites {} for artifact (needs lv {})", bot.name, names, static_cast<int>(bot.afGateNeed));
}

} // namespace bots
