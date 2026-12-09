//
// AF1 for the three quests in JOB_AF1_DESIGN.md: Messenger from Beyond,
// Ghosts of the Past, and Sin Hunting.
//
// AF_QUESTS defaults to false. Fresh start does not force it on. Off, this
// drops a trip it left behind and does nothing else.
// Quest state is only read. The NPC scripts write it when the talk and trade
// packets arrive. Nothing here grants an item, a key item, fame, or experience.
//

#include "bots.h"

#include "bot_artifact.h"
#include "bot_mission_data.h"
#include "bot_quest_group.h"

#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/entities/battle_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/treasure_pool.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"

#include <chrono>
#include <vector>

namespace bots
{
namespace
{

auto gap() -> std::chrono::seconds
{
    return std::chrono::seconds(missionCheckSeconds());
}

// Grok merge fix round (Claude #10): read once a tick, not once per bot.
auto afQuestsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.AF_QUESTS", false); });
}

// Grok merge fix round (agy #12): the live clock moves to job; another job's running wait is parked, not lost.
void holdFor(Bot& bot, const timer::time_point tick, const uint8 job)
{
    afq::retarget(bot.afHoldJob, bot.afNext, bot.afParkJob, bot.afParkUntil, job, tick);
}

auto jobTag(const uint8 job) -> const char*
{
    switch (job)
    {
        case 2:
            return "MNK";
        case 3:
            return "WHM";
        case 11:
            return "RNG";
        default:
            return "??";
    }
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
    bot.afNext = tick + delay;
}

// Grok merge fix round (Claude #1): why this bot may not walk an artifact quest now, or null. Artifact quests are a
// pool errand (R52): pool errand bots only (POOL_ERRANDS; a Harem bot with HAREM_ERRANDS while no hunt is on or due;
// never a crafter or a citizen), not a Sage at 75, not a leader still recruiting, and not in a party of two or more
// (a party leader walked its camp party off, and a Harem bot's trip was dropped and re-claimed every tick).
auto errandBlock(const Bot& bot, const CCharEntity* PChar) -> const char*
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
    if (PChar->PParty != nullptr && PChar->PParty->members.size() >= 2)
    {
        return "party";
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

auto onArtifact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick) -> bool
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
        return false;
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
    const bool leader = PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar;
    if (!leader)
    {
        if (bot.mission && bot.mission->af)
        {
            if (bot.afNote != 2)
            {
                ShowInfoFmt("bots: {} artifact paused: party", bot.name);
                bot.afNote = 2;
            }
            dropMissionTrip(bot);
        }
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
    const auto status = charutils::getQuestStatus(PChar, meta->log, meta->quest);
    if (status == 2)
    {
        if (bot.afJob == job)
        {
            ShowInfoFmt("bots: {} completes {} artifact", bot.name, jobTag(job));
            bot.afJob = 0;
        }
        waitFor(bot, tick, job, std::chrono::hours(1));
        bot.afStep     = 0xFFFF;
        bot.afFails    = 0;
        bot.afFailFact = 0;
        return false;
    }

    const auto drop = nmDrop(job);
    if (status == 1 && drop != 0 && inventoryCount(PChar, drop) == 0 && (dropPending(bot, packets, PChar, drop) || nmCorpse(nmId(job))))
    {
        if (!claimTrip(bot, PChar))
        {
            return false;
        }
        return false;
    }

    afq::Snap snap{};
    snap.job      = job;
    snap.level    = static_cast<uint8>(PChar->GetMLevel());
    snap.gate     = settings::get<uint8>("main.AF1_QUEST_LEVEL");
    snap.unlocked = job < 32 && (PChar->jobs.unlocked & (1u << job)) != 0;
    snap.status   = status;
    snap.prog     = PChar->getCharVar(fmt::format("Quest[{}][{}]Prog", meta->log, meta->quest));
    snap.mobUp    = nmAlive(nmId(job));
    for (const auto& step : afq::kSteps)
    {
        if (step.job != job || snap.nHold >= 4)
        {
            continue;
        }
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
    }
    const auto index = afq::findStep(snap);
    if (index < 0)
    {
        // Available but under the gate, or not unlocked: look again on the mission check, not every tick.
        waitFor(bot, tick, job, gap());
        return false;
    }
    const auto& step = afq::kSteps[static_cast<std::size_t>(index)];
    const bool  bagStep = step.reward || step.kind == afq::Kind::Nm || step.kind == afq::Kind::Farm || (step.quiet != 0 && step.lackItem != 0);
    if (bagStep && freeSlots(PChar) < 1)
    {
        noteFull(bot, tick, job);
        return false;
    }
    // Grok merge fix round (agy #6): a pop step is judged on its NM before the ??? is clicked or the pickaxe traded, by
    // the same rule walkHunt applies to the fight (real level and party, never con; solo needs the NM's level + 2).
    // The bot is solo here (errandBlock). Refused: the 5/10/20/40-minute ladder on afNext, and no pop.
    if (const int nmLevel = afq::popNmLevel(step);
        nmLevel > 0 && questgroup::bossFightRefused(safeSoloPicksOn(), false, false, 1, false, static_cast<int>(PChar->GetMLevel()), nmLevel))
    {
        const auto fact = static_cast<uint16>(afq::kFactBase + index);
        bot.afFails     = bot.afFails > 0 && bot.afFailFact == fact ? static_cast<uint8>(std::min<int>(bot.afFails + 1, 4)) : uint8{ 1 };
        bot.afFailFact  = fact;
        const auto minutes = afq::ladderMinutes(bot.afFails);
        ShowInfoFmt("bots: {} artifact stopped: pop too hard solo ({} lv {}, needs lv {})", bot.name, step.name, nmLevel,
                    nmLevel - questgroup::bossSlack(1, false));
        ShowInfoFmt("bots: {} backoff {} minutes before this mission step", bot.name, minutes);
        waitFor(bot, tick, job, std::chrono::minutes(minutes));
        return false;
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
            ShowInfoFmt("bots: {} artifact stopped: no source for item {}", bot.name, step.tradeItem);
            waitFor(bot, tick, job, std::chrono::hours(1));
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
    return walkMissionFact(bot, packets, PChar, tick, facts[static_cast<std::size_t>(index)]);
}

} // namespace bots
