//
// Key bots earn inventory the way a player does. A pool bot does the same while POOL_ERRANDS is on.
//
//   Bluffnix in Lower Jeuno (scripts/quests/jeuno/helpers.lua). A talk on event 43 with
//   option 0 starts the Gobbiebag quest. A trade of the four pieces, or one Goblin Stew 880,
//   opens event 73, and that finish grows the inventory by 5. Quest state is only read.
//   The turn-in is bought, crafted, gathered, or hunted. Nothing is granted from here.
//   PLAYER_BAGS false leaves prepare's grant to 80 in place and does not start a trip.
//

#include "bots.h"

#include "bot_lvl18.h"
#include "bot_meet_keep.h"
#include "bot_route.h"

#include "common/logging.h"
#include "common/utils.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/item_container.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/packet_system.h"
#include "map/utils/itemutils.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x036_item_transfer.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x0e8_camp.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <string>
#include <string_view>

namespace bots
{

namespace
{

using errand::kCancelOption;
using errand::kStand;
using errand::kPlayerGap;
using errand::kEventWait;
using errand::kPlayerWait;
using errand::eventArea;
using errand::fighting;
using errand::standUp;
using errand::realPlayerNear;
using errand::sendTalk;
using errand::endCutscene;
constexpr uint8  kJeunoLog     = 3;        // xi.questLog.JEUNO
constexpr uint16 kAcceptEvent  = 43;       // helpers.lua onTrigger
constexpr uint16 kTradeEvent   = 73;       // helpers.lua onTrade, the bag grows in onEventFinish
constexpr uint16 kFameEvent    = 42;       // era module, fame short of the requirement
constexpr uint16 kStew         = 4094;     // Goblin Stew 880, the one-item trade
constexpr uint32 kBluffnix     = 17780762; // data/zones/lower_jeuno/npcs.yaml
constexpr uint16 kLowerJeuno   = 245;
constexpr uint8  kBagFull      = 80;
constexpr auto   kCheckGap     = std::chrono::seconds(30);
constexpr auto   kFailWait     = std::chrono::minutes(30);
constexpr auto   kWaitHour     = std::chrono::hours(1);
constexpr char   kNoSource[]   = "no vendor, can't craft, no gather, no drop";

// The ten Gobbiebag quests. Each finish adds 5 inventory slots, from 30 up to 80.
// Fame is the rank in the quest file. The era module raises it only when content is restricted.
struct BagQuest
{
    uint8       id;
    uint8       size;
    uint8       fame;
    uint16      item[4];
    const char* name;
};

constexpr BagQuest kQuests[] = {
    { 27, 30, 1, { 848, 652, 826, 788 }, "The Gobbiebag Part I" },
    { 28, 35, 1, { 851, 653, 827, 798 }, "The Gobbiebag Part II" },
    { 29, 40, 1, { 855, 745, 828, 797 }, "The Gobbiebag Part III" },
    { 30, 45, 1, { 931, 654, 829, 808 }, "The Gobbiebag Part IV" },
    { 74, 50, 3, { 1634, 1635, 1636, 1637 }, "The Gobbiebag Part V" },
    { 75, 55, 3, { 1738, 1739, 1740, 1741 }, "The Gobbiebag Part VI" },
    { 93, 60, 4, { 2530, 655, 830, 812 }, "The Gobbiebag Part VII" },
    { 94, 65, 4, { 2529, 2536, 2537, 813 }, "The Gobbiebag Part VIII" },
    { 123, 70, 5, { 747, 2538, 2704, 2743 }, "The Gobbiebag Part IX" },
    { 124, 75, 5, { 1711, 1459, 2705, 2744 }, "The Gobbiebag Part X" },
};

struct Need
{
    uint8 index{};
    bool  trade{}; // accepted: the turn-in. Otherwise the talk that starts it.
};

auto bagSize(const CCharEntity* PChar) -> uint16
{
    const auto* storage = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return storage != nullptr ? static_cast<uint16>(storage->GetSize()) : 0;
}

auto inventoryCount(CCharEntity* PChar, const uint16 itemId) -> uint32
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return 0;
    }
    uint32 count = 0;
    for (const auto slot : bag->SearchItems(itemId))
    {
        if (slot == 0)
        {
            continue;
        }
        const auto* item = bag->GetItem(slot);
        if (item != nullptr)
        {
            count += item->getQuantity();
        }
    }
    return count;
}

auto freeSlots(CCharEntity* PChar) -> int
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : 0;
}

// Jeuno fame is half the three nations, capped, then the same rank table the scripts use.
auto jeunoFame(const CCharEntity* PChar) -> uint8
{
    const auto& fame   = PChar->profile.fame;
    const auto  sum    = static_cast<uint32>(fame.Sandoria) + fame.Bastok + fame.Windurst;
    const auto  points = static_cast<uint16>(std::min<uint32>(sum / 2, 2500));
    static constexpr uint16 kRank[9] = { 0, 50, 125, 225, 325, 425, 488, 550, 613 };
    uint8 rank = 1;
    for (uint8 i = 0; i < 9; ++i)
    {
        if (points >= kRank[i])
        {
            rank = static_cast<uint8>(i + 1);
        }
    }
    return rank;
}

auto itemLabel(const uint16 id) -> std::string
{
    if (const auto* PItem = xi::items::lookup(id); PItem != nullptr && !PItem->getName().empty())
    {
        return prettyName(PItem->getName());
    }
    return fmt::format("item {}", id);
}

void noteWait(Bot& bot, const uint16 item, const std::string& label, const std::string_view reason, const timer::time_point tick)
{
    if (bot.bagNotedItem == item && bot.bagNotedAt != timer::time_point{} && tick < bot.bagNotedAt + kWaitHour)
    {
        return;
    }
    bot.bagNotedItem = item;
    bot.bagNotedAt   = tick;
    ShowInfoFmt("bots: {} bag quest waits: {} ({})", bot.name, label, reason);
}

auto nextNeed(CCharEntity* PChar) -> std::optional<Need>
{
    const auto size = bagSize(PChar);
    if (size == 0 || size >= kBagFull)
    {
        return std::nullopt;
    }
    bool prior = true;
    for (uint8 i = 0; i < std::size(kQuests); ++i)
    {
        const auto status = charutils::getQuestStatus(PChar, kJeunoLog, kQuests[i].id);
        if (status == 2)
        {
            prior = true;
            continue;
        }
        if (!prior || size != kQuests[i].size)
        {
            return std::nullopt;
        }
        return Need{ i, status == 1 };
    }
    return std::nullopt;
}

auto holdsAll(CCharEntity* PChar, const BagQuest& quest) -> bool
{
    for (const auto id : quest.item)
    {
        if (inventoryCount(PChar, id) < 1)
        {
            return false;
        }
    }
    return true;
}

// An open shelf the bot can pay. A closed guild, a rank the bot lacks, or an item no vendor sells is not a price.
auto openShelfPrice(CCharEntity* PChar, const uint16 itemId, uint32& price) -> bool
{
    uint16 zone = 0;
    bool   open = false;
    price       = 0;
    if (!cheapestShelf(PChar, itemId, price, zone, open))
    {
        return false;
    }
    return open;
}

// The four pieces are in the bag, or the stew is, or the gil covers an open shelf for whichever is missing.
// A piece no vendor sells fails that path. The stew shelf is the other way to finish the same step.
auto bagCanFinish(CCharEntity* PChar, const BagQuest& quest) -> bool
{
    if (holdsAll(PChar, quest) || inventoryCount(PChar, kStew) >= 1)
    {
        return true;
    }
    const int slots = freeSlots(PChar);
    if (slots < 1)
    {
        return false;
    }
    const auto gil      = errand::gilOf(PChar);
    uint64     pieceGil = 0;
    int        missing  = 0;
    bool       pieces   = true;
    for (const auto id : quest.item)
    {
        if (id == 0 || inventoryCount(PChar, id) >= 1)
        {
            continue;
        }
        uint32 price = 0;
        if (!openShelfPrice(PChar, id, price))
        {
            pieces = false;
            break;
        }
        pieceGil += price;
        ++missing;
    }
    if (pieces && missing > 0 && missing <= slots && pieceGil <= gil)
    {
        return true;
    }
    uint32 stewPrice = 0;
    if (openShelfPrice(PChar, kStew, stewPrice) && stewPrice <= gil)
    {
        return true;
    }
    return false;
}

auto firstMissing(CCharEntity* PChar, const BagQuest& quest) -> uint16
{
    for (const auto id : quest.item)
    {
        if (inventoryCount(PChar, id) < 1)
        {
            return id;
        }
    }
    return 0;
}

auto seeking(const Bot& bot) -> bool
{
    return bot.shop || bot.fishing || bot.crafting || bot.gather || bot.bazaar || bot.auction || bot.activity != Activity::None;
}

void release(Bot& bot)
{
    endRoute(bot.charId, arbiter::PlanKind::Bag);
    bot.bag.reset();
}

void stopTrip(Bot& bot, const timer::time_point tick, const std::string_view why)
{
    ShowInfoFmt("bots: {} bag quest stopped: {}", bot.name, why);
    release(bot);
    bot.bagNext = tick + kFailWait;
}

void arm(Bot& bot, const BagPhase phase, const uint8 index, const bool stew)
{
    BagTrip trip;
    trip.phase = phase;
    trip.index = index;
    trip.stew  = stew;
    trip.zone  = static_cast<xi::ZoneId>(kLowerJeuno);
    trip.npc   = kBluffnix;
    trip.at    = { -43.179f, 5.899f, -113.002f, 0, 214 };
    bot.bag         = trip;
    bot.bagSeek     = 0;
    bot.focusTarget = 0;
}

void stopWalking(CCharEntity* PChar)
{
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

void dropSide(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    errand::dropSide(bot, packets, tick, "bag", false);
}

auto resolveNpc(BagTrip& trip, CCharEntity* PChar) -> bool
{
    return errand::resolveNpc(PChar, trip.npc, trip.npcId, trip.targid, trip.at, trip.looked, trip.lookedZone, false);
}

// One of each piece, or the single stew. A short stack sends nothing.
auto sendTurnIn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 id, const uint16 targid) -> bool
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    if (bag == nullptr || !bot.bag)
    {
        return false;
    }
    const auto& quest = kQuests[bot.bag->index];
    uint16      ids[4]{};
    uint8       n = 0;
    if (bot.bag->stew)
    {
        ids[0] = kStew;
        n      = 1;
    }
    else
    {
        for (uint8 i = 0; i < 4; ++i)
        {
            ids[i] = quest.item[i];
        }
        n = 4;
    }

    auto  packet = makePacket<GP_CLI_COMMAND_ITEM_TRANSFER>();
    auto* trade  = packet->as<GP_CLI_COMMAND_ITEM_TRANSFER>();
    trade->UniqueNo = id;
    trade->ActIndex = targid;
    for (uint8 i = 0; i < 10; ++i)
    {
        trade->ItemNumTbl[i]           = 0;
        trade->PropertyItemIndexTbl[i] = 0;
    }
    uint8 used[4]{};
    uint8 count = 0;
    for (uint8 i = 0; i < n && count < 4; ++i)
    {
        bool found = false;
        for (const auto slot : bag->SearchItems(ids[i]))
        {
            if (slot == 0 || found)
            {
                continue;
            }
            bool repeat = false;
            for (uint8 j = 0; j < count; ++j)
            {
                if (used[j] == slot)
                {
                    repeat = true;
                }
            }
            if (repeat)
            {
                continue;
            }
            const auto* item = bag->GetItem(slot);
            if (item == nullptr || item->getQuantity() == 0)
            {
                continue;
            }
            used[count]                        = static_cast<uint8>(slot);
            trade->ItemNumTbl[count]           = 1;
            trade->PropertyItemIndexTbl[count] = static_cast<uint8>(slot);
            ++count;
            found = true;
        }
        if (!found)
        {
            return false;
        }
    }
    trade->ItemNum = count;
    send(bot, packets, *packet);
    return true;
}

// True when this event belonged to the trip. A warp menu stays on the trip.
auto finishOpen(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.bag || PChar->currentEvent == nullptr)
    {
        return false;
    }
    if (const auto warp = routeWarpOption(PChar))
    {
        endCutscene(bot, packets, PChar, *warp);
        routeWarpNote(PChar);
        return true;
    }
    if (moveTouchOn() && routeTouchMenu(PChar))
    {
        endCutscene(bot, packets, PChar, 0);
        return true;
    }

    const auto  eventId = PChar->currentEvent->eventId;
    const auto  index   = bot.bag->index;
    const auto& quest   = kQuests[index];
    const auto  phase   = bot.bag->phase;
    if (eventId == kAcceptEvent && phase == BagPhase::Accept)
    {
        endCutscene(bot, packets, PChar, 0);
        if (charutils::getQuestStatus(PChar, kJeunoLog, quest.id) == 1)
        {
            ShowInfoFmt("bots: {} bag quest accepted {}", bot.name, quest.name);
        }
        else
        {
            ShowInfoFmt("bots: {} bag quest stopped: talk did not accept {}", bot.name, quest.name);
            bot.bagNext = tick + kFailWait;
            release(bot);
            return true;
        }
        release(bot);
        bot.bagNext = tick;
        return true;
    }
    if (eventId == kTradeEvent && phase == BagPhase::Trade)
    {
        endCutscene(bot, packets, PChar, 0);
        if (charutils::getQuestStatus(PChar, kJeunoLog, quest.id) == 2)
        {
            ShowInfoFmt("bots: {} bag quest complete {} (inventory {})", bot.name, quest.name, bagSize(PChar));
        }
        else
        {
            ShowInfoFmt("bots: {} bag quest stopped: trade did not finish {}", bot.name, quest.name);
            bot.bagNext = tick + kFailWait;
            release(bot);
            return true;
        }
        release(bot);
        bot.bagNext = tick;
        return true;
    }
    if (eventId == kFameEvent)
    {
        endCutscene(bot, packets, PChar, 0);
        const auto level = jeunoFame(PChar);
        noteWait(bot, 0, "Jeuno fame", fmt::format("level {}, needs {}", level, quest.fame), tick);
        release(bot);
        bot.bagNext = tick + kWaitHour;
        return true;
    }
    if (eventId == kAcceptEvent && phase == BagPhase::Trade)
    {
        endCutscene(bot, packets, PChar, 0);
        release(bot);
        bot.bagNext = tick + kCheckGap;
        return true;
    }

    endCutscene(bot, packets, PChar, kCancelOption);
    stopTrip(bot, tick, fmt::format("cutscene {}", eventId));
    return true;
}

auto seekTurnIn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const BagQuest& quest, const timer::time_point tick) -> bool;

auto runTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    // The party-meet walk stays. release() would end that route, so the bag is only forgotten.
    if (meetErrandWaits(bot, "bag"))
    {
        bot.bag.reset();
        bot.bagSeek = 0;
        bot.bagNext = tick + kCheckGap;
        return false;
    }
    auto& trip = *bot.bag;
    if (trip.index >= std::size(kQuests))
    {
        release(bot);
        return false;
    }

    dropSide(bot, packets, tick);
    const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
    if (!zoning)
    {
        standUp(bot, packets, PChar);
        if (bot.sitting || (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing)))
        {
            return true;
        }
    }

    const auto giveUp = [&]() -> bool {
        if (trip.hops < 1)
        {
            trip.hops++;
            trip.leftAt = {};
            return true;
        }
        stopTrip(bot, tick, "no path");
        return false;
    };

    if (zoning)
    {
        if (trip.leftAt != timer::time_point{} && tick - trip.leftAt > kEventWait)
        {
            stopTrip(bot, tick, "no path");
            return false;
        }
        return true;
    }

    // A bot-only party is left so this character can walk. A real player's party never reaches this:
    // onBags releases the trip first.
    if (PChar->PParty != nullptr)
    {
        leaveParty(bot, packets);
        if (PChar->PParty != nullptr)
        {
            return true;
        }
    }
    if (trip.phase == BagPhase::Fetch)
    {
        seekTurnIn(bot, packets, PChar, kQuests[trip.index], tick);
        release(bot);
        return false;
    }

    if (PChar->getZone() != trip.zone)
    {
        if (moveMissionsOn())
        {
            const auto step = routeToZone(PChar, trip.zone, tick, "bag", &bot, &packets, trip.at);
            if (step == RouteMove::Kept)
            {
                bot.bag.reset();
                bot.bagSeek = 0;
                bot.bagNext = tick + kCheckGap;
                return false;
            }
            if (step == RouteMove::Failed)
            {
                stopTrip(bot, tick, "no path");
                return false;
            }
            if (step == RouteMove::Zoning)
            {
                if (trip.leftAt == timer::time_point{})
                {
                    trip.leftAt = tick;
                }
            }
            else
            {
                trip.leftAt = {};
            }
            return true;
        }
        if (trip.leftAt == timer::time_point{})
        {
            if (meetErrandWaits(bot, "bag"))
            {
                bot.bag.reset();
                bot.bagSeek = 0;
                bot.bagNext = tick + kCheckGap;
                return false;
            }
            travel(PChar, trip.zone, trip.at, "bag");
            trip.leftAt  = tick;
            trip.actedAt = {};
            trip.acted   = false;
            return true;
        }
        if (tick - trip.leftAt > kEventWait)
        {
            return giveUp();
        }
        return true;
    }
    trip.leftAt = {};
    trip.hops   = 0;

    if (!resolveNpc(trip, PChar))
    {
        stopTrip(bot, tick, "NPC not found");
        return false;
    }
    if (distance(PChar->loc.p, trip.at) > kStand)
    {
        walkTo(PChar, trip.at, kStand, tick, "bag", &bot, &packets);
        return true;
    }
    stopWalking(PChar);

    if (realPlayerNear(PChar, trip.at))
    {
        if (trip.playerAt == timer::time_point{})
        {
            trip.playerAt = tick;
        }
        else if (tick - trip.playerAt >= kPlayerWait)
        {
            release(bot);
            bot.bagNext = tick + kPlayerWait;
        }
        return bot.bag.has_value();
    }
    trip.playerAt = {};

    // A trade already sent, or a cutscene already open, has to finish. A later arrival must not freeze it.
    if (poolErrandBot(bot) && !trip.acted && !PChar->isInEvent())
    {
        const auto place = npcQueuePlace(PChar, trip.at);
        if (place > 0)
        {
            if (trip.queueSince == timer::time_point{})
            {
                trip.queueSince = tick;
            }
            else if (tick - trip.queueSince >= kPlayerWait)
            {
                release(bot);
                bot.bagNext = tick + kPlayerWait;
                return false;
            }
            const auto shown = static_cast<uint8>(std::min(place, 255));
            if (!trip.queueLogged || trip.queueAt != shown)
            {
                trip.queueLogged = true;
                trip.queueAt     = shown;
                const char* name = "Bluffnix";
                if (const auto* entity = PChar->GetEntity(trip.targid, TYPE_NPC); entity != nullptr && entity->id == trip.npcId && !entity->getName().empty())
                {
                    name = entity->getName().c_str();
                }
                ShowInfoFmt("bots: {} waits for {} (queue {})", bot.name, name, place);
            }
            return true;
        }
        trip.queueLogged = false;
        trip.queueAt     = 0;
        trip.queueSince  = {};
    }

    if (!trip.acted)
    {
        const bool trade = trip.phase == BagPhase::Trade;
        if (trade)
        {
            if (!sendTurnIn(bot, packets, PChar, trip.npcId, trip.targid))
            {
                stopTrip(bot, tick, "items not in inventory");
                return false;
            }
        }
        else
        {
            sendTalk(bot, packets, trip.npcId, trip.targid);
        }
        trip.acted   = true;
        trip.actedAt = tick;
        if (PChar->isInEvent())
        {
            finishOpen(bot, packets, PChar, tick);
            return bot.bag.has_value();
        }
        return true;
    }
    if (tick - trip.actedAt > kEventWait)
    {
        stopTrip(bot, tick, "event not started");
        return false;
    }
    return true;
}

auto busy(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar->isDead() || PChar->isInEvent() || PChar->inMogHouse() || fighting(PChar))
    {
        return true;
    }
    if (PChar->status != xi::Status::Normal || PChar->requestedZoneChange || eventArea(PChar->getZone()))
    {
        return true;
    }
    return bot.bazaar || bot.auction || bot.hourglass || bot.mission || bot.order || seeking(bot);
}

// The quest is accepted and a piece is missing. 1 owns nothing (a trip started or it can wait).
auto seekTurnIn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const BagQuest& quest, const timer::time_point tick) -> bool
{
    if (holdsAll(PChar, quest) || inventoryCount(PChar, kStew) >= 1)
    {
        return false;
    }
    const auto missing = firstMissing(PChar, quest);
    if (missing == 0)
    {
        return false;
    }
    if (freeSlots(PChar) <= 0)
    {
        noteWait(bot, missing, itemLabel(missing), "bag full", tick);
        bot.bagNext = tick + kCheckGap;
        return true;
    }
    const auto took = seekPlayerItem(bot, packets, PChar, missing, 1, tick);
    if (took == 1)
    {
        bot.bagSeek = missing;
        bot.bagNext = tick + kCheckGap;
        return true;
    }
    if (took == 0)
    {
        bot.bagNext = tick + kCheckGap;
        return true;
    }
    const auto stew = seekPlayerItem(bot, packets, PChar, kStew, 1, tick);
    if (stew == 1)
    {
        bot.bagSeek = kStew;
        bot.bagNext = tick + kCheckGap;
        return true;
    }
    if (stew == 0)
    {
        bot.bagNext = tick + kCheckGap;
        return true;
    }
    noteWait(bot, missing, itemLabel(missing), kNoSource, tick);
    bot.bagNext = tick + kWaitHour;
    return true;
}

} // namespace

auto bagFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.bag || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return false;
    }
    return finishOpen(bot, packets, PChar, tick);
}

auto onBags(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick) -> bool
{
    if (!playerBagsOn())
    {
        if (bot.bag)
        {
            release(bot);
        }
        bot.bagSeek = 0;
        return false;
    }
    if (bot.citizen || (!endgameBot(bot) && !poolErrandBot(bot)))
    {
        if (bot.bag)
        {
            release(bot);
        }
        bot.bagSeek = 0;
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // PARTY_HOLDS_TRIPS. A camp party does not start or keep a bag errand.
    if (partyCampBlocksTrip(bot, PChar, withRealPlayer, partytrip::Kind::Errand, tick))
    {
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (zoning && bot.bag)
        {
            return true;
        }
        // A cutscene or a battlefield keeps an errand already set. It does not start one.
        const bool scene = PChar->PBattlefield != nullptr || PChar->isInEvent();
        if (!scene)
        {
            if (bot.bag)
            {
                logPartyCampDrop(bot, "bag");
                release(bot);
            }
            // bagSeek is not a zone trip. Leaving it set skips onMission and standIdle for the whole party.
            bot.bagSeek = 0;
            return false;
        }
        if (!bot.bag)
        {
            bot.bagSeek = 0;
            return false;
        }
    }

    // Fame rank 1 is 0 points, so Gobbiebag Part I is open on a fresh character. The walk
    // leaves the starter zone through King Ranperre's Tomb, the mesh stalls, and the
    // fallback hop drops the bot in a field where an empty zone then stands it idle.
    // Under the solo band the starter hunt owns the bot. The quest waits until that band.
    // A zone change already in flight is left alone. Returning true with no trip would
    // swallow the rest of think for every low-level zone line.
    if (underSoloBand(static_cast<uint32>(PChar->GetMLevel())))
    {
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        // bagSeek is not a zone trip. Returning true for it used to end think() on every zone line.
        if (zoning && bot.bag)
        {
            return true;
        }
        if (!zoning && (bot.bag || bot.bagSeek != 0))
        {
            ShowInfoFmt("bots: {} leaves the bag quest until level {}", bot.name, soloBandLevel());
            if (bot.bag || routeNamed(bot.charId, "bag"))
            {
                release(bot);
            }
            bot.bagSeek = 0;
        }
        return false;
    }

    // Outside the meeting zone a solo cohort member walks home first. The trip stays set.
    if (cohortMeetFirst(bot, PChar) && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }
    // Still recruiting. The trip stays set and does not walk while invitees are on the way.
    if (recruitByLeader(bot.charId) != nullptr && !PChar->isInEvent() && PChar->status != xi::Status::Disappear && !PChar->requestedZoneChange)
    {
        return false;
    }

    // A cohort party stays together. A walk already started waits; joining does not drop it.
    if (holdsCohortParty(bot, PChar))
    {
        // Releasing here used to end the route while the zone change was still in flight.
        if (bot.bag && (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange))
        {
            return true;
        }
        if (bot.bagNext < tick + kCheckGap)
        {
            bot.bagNext = tick + kCheckGap;
        }
        return false;
    }

    if (bot.bag)
    {
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (withRealPlayer || eventArea(PChar->getZone()) || PChar->isDead() || PChar->inMogHouse() ||
            (!zoning && PChar->status != xi::Status::Normal))
        {
            release(bot);
            bot.bagNext = tick + kCheckGap;
            return false;
        }
        if (fighting(PChar))
        {
            return false;
        }
        return runTrip(bot, packets, PChar, tick);
    }

    if (bot.bagSeek != 0)
    {
        if (inventoryCount(PChar, bot.bagSeek) >= 1)
        {
            bot.bagSeek = 0;
        }
        else if (seeking(bot))
        {
            return false;
        }
        else
        {
            bot.bagSeek = 0;
            bot.bagNext = tick + kCheckGap;
            return false;
        }
    }

    if (withRealPlayer || busy(bot, PChar))
    {
        return false;
    }
    if (!bot.bag && poolStagger(bot, tick))
    {
        return false;
    }
    if (bot.bagNext == timer::time_point{})
    {
        bot.bagNext = tick + std::chrono::seconds(bot.charId % 30);
        if (tick < bot.bagNext)
        {
            return false;
        }
    }
    if (tick < bot.bagNext)
    {
        return false;
    }

    const auto need = nextNeed(PChar);
    if (!need)
    {
        bot.bagNext = tick + kCheckGap;
        return false;
    }
    const auto& quest = kQuests[need->index];
    const auto  fame  = jeunoFame(PChar);

    // MEET_KEEPS_TRIP. Accepting, and working toward a missing piece, needs fame and is
    // refused while a level goal under 18 still has a meet town. The walk to Lower Jeuno
    // to turn the quest in is checked later, and also needs a finishable turn-in.
    // Off: the fame checks below are the only gate, as before.
    meetkeep::BagWork work;
    work.switchOn = meetKeepsTripOn();
    if (work.switchOn)
    {
        const int  level  = static_cast<int>(PChar->GetMLevel());
        const auto lv     = static_cast<uint8>(std::min(75, level));
        const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
        const auto meet   = partyMeetFor(lv, nation, PChar->getZone());
        work.fameMet       = fame >= quest.fame;
        work.level18OrMore = !(bot.goalLeveling && level < kLvl18Level);
        work.meetInReach   = static_cast<uint16>(meet.town) != 0;
        if (!meetkeep::bagMayWork(work))
        {
            if (!work.fameMet)
            {
                noteWait(bot, 0, "Jeuno fame", fmt::format("level {}, needs {}", fame, quest.fame), tick);
                bot.bagNext = tick + kWaitHour;
            }
            else
            {
                bot.bagNext = tick + kCheckGap;
            }
            (void)meetErrandWaits(bot, "bag");
            return false;
        }
    }

    if (need->trade)
    {
        if (!holdsAll(PChar, quest) && inventoryCount(PChar, kStew) < 1 && PChar->PParty != nullptr)
        {
            arm(bot, BagPhase::Fetch, need->index, false);
            return runTrip(bot, packets, PChar, tick);
        }
        if (seekTurnIn(bot, packets, PChar, quest, tick))
        {
            return false;
        }
        if (fame < quest.fame)
        {
            noteWait(bot, 0, "Jeuno fame", fmt::format("level {}, needs {}", fame, quest.fame), tick);
            bot.bagNext = tick + kWaitHour;
            return false;
        }
        // The turn-in walk. Pieces still missing stay on seekTurnIn above. Switch off skips this.
        if (work.switchOn && !meetkeep::bagMayTurnIn(work, bagCanFinish(PChar, quest)))
        {
            bot.bagNext = tick + kCheckGap;
            return false;
        }
        const bool stew = !holdsAll(PChar, quest);
        arm(bot, BagPhase::Trade, need->index, stew);
        return runTrip(bot, packets, PChar, tick);
    }

    if (fame < quest.fame)
    {
        noteWait(bot, 0, "Jeuno fame", fmt::format("level {}, needs {}", fame, quest.fame), tick);
        bot.bagNext = tick + kWaitHour;
        return false;
    }
    arm(bot, BagPhase::Accept, need->index, false);
    return runTrip(bot, packets, PChar, tick);
}

void dropBagErrand(Bot& bot)
{
    release(bot);
    bot.bagSeek = 0;
}

} // namespace bots
