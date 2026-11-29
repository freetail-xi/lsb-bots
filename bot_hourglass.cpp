//
// Key bots earn a Prismatic Hourglass in game.
//
//   The vial cutscene is the city Trail Markings (dynamis.lua entryNpcOnTrigger). It
//   plays only when Dynamis_Status bit 0 is set, which the Xarcabard zone-in cutscene
//   sets for a rank 6 character (zones/Xarcabard/Zone.lua). The purchase is a gil
//   trade to Haggleblix, Antiqix, or Lootblox (hourglassAndCurrencyExchangeNPCOnTrade).
//   Gil and the key item change only inside those event finishes. Nothing is granted.
//

#include "bots.h"

#include "bot_route.h"
#include "common/logging.h"
#include "common/utils.h"

#include "data/enums/key_item.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/item_container.h"
#include "map/items/item.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/c2s/0x036_item_transfer.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x0e8_camp.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <chrono>
#include <set>
#include <string>

namespace bots
{

namespace
{

constexpr uint32 kCancelOption = 1u << 30; // utils.EVENT_CANCELLED_OPTION (scripts/utils/utils.lua)
constexpr int32  kXarcabardCs  = 13;       // zones/Xarcabard/Zone.lua onZoneIn
constexpr float  kStand        = 4.0f;     // inside the 6 yalm talk and trade range
constexpr float  kPlayerGap    = 6.0f;
constexpr auto   kEventWait    = std::chrono::seconds(30);
constexpr auto   kPlayerWait   = std::chrono::seconds(60);
constexpr auto   kCheckGap     = std::chrono::minutes(1);
constexpr auto   kFailWait     = std::chrono::hours(6);
constexpr auto   kSaveGap      = std::chrono::hours(1);
constexpr uint8  kLevel        = 75;

// City rows are the vial gates in bot_ai.cpp kDynaGates. The goblin spots are the yaml rows.
struct Mark
{
    xi::ZoneId  zone;
    uint32      npc;
    position_t  at;
    const char* name;
};

const Mark kCities[] = {
    { xi::ZoneId::SouthernSanDoria, 17719536, { 137.208f, -2.121f, 122.202f, 0, 137 }, "Trail Markings" },
    { xi::ZoneId::BastokMines, 17735798, { 98.655f, 0.996f, -66.299f, 0, 254 }, "Trail Markings" },
    { xi::ZoneId::WindurstWalls, 17756306, { -217.534f, -0.363f, -92.010f, 0, 68 }, "Trail Markings" },
    { xi::ZoneId::RuludeGardens, 17772629, { 34.945f, 9.000f, -49.667f, 0, 111 }, "Trail Markings" },
};

const Mark kVendors[] = {
    { xi::ZoneId::Beadeaux, 17379846, { -255.847f, 1.595f, 106.485f, 0, 100 }, "Haggleblix" },
    { xi::ZoneId::Davoi, 17388036, { 218.073f, 0.018f, -20.746f, 0, 155 }, "Lootblox" },
    { xi::ZoneId::CastleOztroja, 17396217, { -207.835f, 0.249f, -25.498f, 0, 165 }, "Antiqix" },
};

const Mark kXarcabard = { xi::ZoneId::Xarcabard, 0, { 572.933f, -2.023f, -273.348f, 0, 179 }, "Xarcabard" };

std::set<uint32> gErrand;
std::set<uint32> gVial;

void pruneErrands()
{
    const auto gone = [](const uint32 id) { return zoneutils::GetChar(id) == nullptr; };
    std::erase_if(gErrand, gone);
    std::erase_if(gVial, gone);
}

void remember(const Bot& bot)
{
    if (!bot.hourglass)
    {
        gErrand.erase(bot.charId);
        gVial.erase(bot.charId);
        return;
    }
    gErrand.insert(bot.charId);
    if (bot.hourglass->phase == HourglassPhase::Vial)
    {
        gVial.insert(bot.charId);
    }
    else
    {
        gVial.erase(bot.charId);
    }
}

void release(Bot& bot)
{
    endRoute(bot.charId);
    gErrand.erase(bot.charId);
    gVial.erase(bot.charId);
    bot.hourglass.reset();
}

void fail(Bot& bot, const timer::time_point tick, const std::string_view why)
{
    ShowInfoFmt("bots: {} hourglass errand stopped: {}", bot.name, why);
    release(bot);
    bot.hourglassNext = tick + kFailWait;
}

auto gilOf(const CCharEntity* PChar) -> uint32
{
    const auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    const auto* PGil = PBag != nullptr ? PBag->GetItem(0) : nullptr;
    return PGil != nullptr ? PGil->getQuantity() : 0;
}

auto hasGlass(const CCharEntity* PChar) -> bool
{
    return charutils::hasKeyItem(PChar, xi::KeyItem::PrismaticHourglass);
}

auto hasVial(const CCharEntity* PChar) -> bool
{
    return charutils::hasKeyItem(PChar, xi::KeyItem::VialOfShroudedSand);
}

auto unlocking(const CCharEntity* PChar) -> bool
{
    return (PChar->getCharVar("Dynamis_Status") & 1) != 0;
}

auto nationRank(const CCharEntity* PChar) -> uint8
{
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    if (nation > 2)
    {
        return 0;
    }
    return PChar->profile.rank[nation];
}

// Sky, Sea, and classic Dynamis. The same zones eventZone covers, switches ignored.
auto eventArea(const xi::ZoneId zone) -> bool
{
    switch (zone)
    {
        case xi::ZoneId::HallOfTheGods:
        case xi::ZoneId::RuaunGardens:
        case xi::ZoneId::TheShrineOfRuavitau:
        case xi::ZoneId::Altaieu:
        case xi::ZoneId::GrandPalaceOfHuxzoi:
        case xi::ZoneId::TheGardenOfRuhmet:
            return true;
        default:
            return dynamisZone(zone);
    }
}

auto fighting(const CCharEntity* PChar) -> bool
{
    return (PChar->PAI != nullptr && PChar->PAI->IsEngaged()) || PChar->GetBattleTarget() != nullptr;
}

auto vialEvent(const xi::ZoneId zone) -> int32
{
    switch (zone)
    {
        case xi::ZoneId::SouthernSanDoria:
            return 686;
        case xi::ZoneId::BastokMines:
            return 203;
        case xi::ZoneId::WindurstWalls:
            return 455;
        case xi::ZoneId::RuludeGardens:
            return 10016;
        default:
            return 0;
    }
}

auto buyEvent(const xi::ZoneId zone) -> int32
{
    switch (zone)
    {
        case xi::ZoneId::Beadeaux:
            return 134; // baseCs 130 + 4
        case xi::ZoneId::CastleOztroja:
            return 54; // baseCs 50 + 4
        case xi::ZoneId::Davoi:
            return 134; // baseCs 130 + 4
        default:
            return 0;
    }
}

auto nearer(const CCharEntity* PChar, const Mark& mark, const bool nation) -> int
{
    if (PChar->getZone() == mark.zone)
    {
        return static_cast<int>(distance(PChar->loc.p, mark.at));
    }
    int score = 100000;
    if (!zoneLocal(mark.zone))
    {
        score += 100000;
    }
    if (nation)
    {
        const auto home = static_cast<uint8>(PChar->profile.nation);
        const bool city = (home == 0 && mark.zone == xi::ZoneId::SouthernSanDoria) || (home == 1 && mark.zone == xi::ZoneId::BastokMines) ||
                          (home == 2 && mark.zone == xi::ZoneId::WindurstWalls);
        if (city)
        {
            score -= 20000;
        }
    }
    return score;
}

template <std::size_t N>
auto closest(const CCharEntity* PChar, const Mark (&rows)[N], const bool nation) -> const Mark&
{
    const Mark* best  = &rows[0];
    int         score = nearer(PChar, *best, nation);
    for (std::size_t i = 1; i < N; ++i)
    {
        const int here = nearer(PChar, rows[i], nation);
        if (here < score)
        {
            best  = &rows[i];
            score = here;
        }
    }
    return *best;
}

void pointAt(HourglassTrip& trip, const HourglassPhase phase, const Mark& mark)
{
    trip.phase      = phase;
    trip.zone       = mark.zone;
    trip.npc        = mark.npc;
    trip.at         = mark.at;
    trip.leftAt     = {};
    trip.actedAt    = {};
    trip.playerAt   = {};
    trip.acted      = false;
    trip.looked     = false;
    trip.entered    = false;
    trip.hops       = 0;
    trip.lookedZone = {};
    trip.npcId      = 0;
    trip.targid     = 0;
}

void begin(Bot& bot, CCharEntity* PChar, const HourglassPhase phase)
{
    HourglassTrip trip;
    if (phase == HourglassPhase::Unlock)
    {
        pointAt(trip, phase, kXarcabard);
    }
    else if (phase == HourglassPhase::Vial)
    {
        pointAt(trip, phase, closest(PChar, kCities, true));
    }
    else
    {
        pointAt(trip, phase, closest(PChar, kVendors, false));
    }
    bot.hourglass    = trip;
    bot.focusTarget  = 0;
    remember(bot);
}

auto roomFor(const uint32 self) -> bool
{
    pruneErrands();
    if (gErrand.contains(self))
    {
        return true;
    }
    return gErrand.size() < hourglassAtOnce();
}

void stopWalking(CCharEntity* PChar)
{
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

void standUp(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        auto  packet = makePacket<GP_CLI_COMMAND_CAMP>();
        packet->as<GP_CLI_COMMAND_CAMP>()->Mode = static_cast<uint32_t>(GP_CLI_COMMAND_CAMP_MODE::Off);
        send(bot, packets, *packet);
    }
}

void dropSideTrips(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    if (bot.fishing)
    {
        stopFishing(bot, packets, tick, "hourglass");
    }
    if (bot.crafting)
    {
        stopCrafting(bot, tick, "hourglass");
    }
    bot.gather.reset();
    releaseShop(bot);
}

auto realPlayerNear(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool near = false;
    PChar->loc.zone->ForEachChar([&](CCharEntity* POther) {
        if (near || POther == nullptr || POther->id == PChar->id || isPoolChar(POther->id) || POther->isDead() || POther->status != xi::Status::Normal)
        {
            return;
        }
        if (distance(POther->loc.p, at) <= kPlayerGap)
        {
            near = true;
        }
    });
    return near;
}

auto resolveNpc(HourglassTrip& trip, CCharEntity* PChar) -> bool
{
    if (trip.looked && trip.lookedZone == PChar->getZone())
    {
        return trip.npcId != 0;
    }
    trip.looked     = true;
    trip.lookedZone = PChar->getZone();
    trip.npcId      = 0;
    trip.targid     = 0;
    auto* PNpc      = dynamic_cast<CNpcEntity*>(zoneutils::GetEntity(trip.npc, TYPE_NPC));
    if (PNpc == nullptr || PNpc->loc.zone == nullptr || PNpc->getZone() != PChar->getZone() || PNpc->PAI == nullptr || !PNpc->PAI->IsSpawned() ||
        PNpc->status != xi::Status::Normal || PNpc->contentDisabled())
    {
        return false;
    }
    trip.npcId  = PNpc->id;
    trip.targid = PNpc->targid;
    trip.at     = PNpc->loc.p; // the live spot, so the 6 yalm talk and trade check is against the NPC
    return true;
}

void sendTalk(Bot& bot, PacketSystem& packets, const uint32 id, const uint16 targid)
{
    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = id;
    action->ActIndex = targid;
    action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
    send(bot, packets, *packet);
}

void sendGil(Bot& bot, PacketSystem& packets, const uint32 id, const uint16 targid, const uint32 gil)
{
    auto  packet    = makePacket<GP_CLI_COMMAND_ITEM_TRANSFER>();
    auto* trade     = packet->as<GP_CLI_COMMAND_ITEM_TRANSFER>();
    trade->UniqueNo = id;
    trade->ActIndex = targid;
    trade->ItemNum  = 1;
    for (uint8 i = 0; i < 10; ++i)
    {
        trade->ItemNumTbl[i]           = 0;
        trade->PropertyItemIndexTbl[i] = 0;
    }
    trade->ItemNumTbl[0]           = gil;
    trade->PropertyItemIndexTbl[0] = 0;
    send(bot, packets, *packet);
}

void endCutscene(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option)
{
    const auto* PTarget = PChar->currentEvent != nullptr ? PChar->currentEvent->targetEntity : nullptr;
    auto        packet  = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto*       end     = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo       = PTarget != nullptr ? PTarget->id : PChar->id;
    end->ActIndex       = PTarget != nullptr ? PTarget->targid : PChar->targid;
    end->EndPara        = option;
    end->Mode           = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum       = static_cast<uint16_t>(PChar->getZone());
    end->EventPara      = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

void clearStep(HourglassTrip& trip)
{
    trip.leftAt   = {};
    trip.actedAt  = {};
    trip.playerAt = {};
    trip.acted    = false;
    trip.looked   = false;
}

// True while the bot should keep this tick. False returns it to normal play.
auto runTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    auto& trip = *bot.hourglass;
    if (hasGlass(PChar))
    {
        release(bot);
        bot.hourglassNext = tick + kCheckGap;
        return false;
    }

    HourglassPhase want = HourglassPhase::Unlock;
    if (hasVial(PChar))
    {
        if (gilOf(PChar) < hourglassCost())
        {
            release(bot);
            bot.hourglassNext = tick;
            return false;
        }
        want = HourglassPhase::Buy;
    }
    else if (unlocking(PChar))
    {
        want = HourglassPhase::Vial;
    }
    if (trip.phase != want)
    {
        if (want == HourglassPhase::Unlock)
        {
            pointAt(trip, want, kXarcabard);
        }
        else if (want == HourglassPhase::Vial)
        {
            pointAt(trip, want, closest(PChar, kCities, true));
        }
        else
        {
            pointAt(trip, want, closest(PChar, kVendors, false));
        }
        remember(bot);
    }

    dropSideTrips(bot, packets, tick);
    const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
    if (!zoning)
    {
        standUp(bot, packets, PChar);
        if (bot.sitting || (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing)))
        {
            return true;
        }
    }

    // A zone change that never finishes, or a request that never leaves, is "no path".
    // One retry covers a homepoint that lands in a third zone after the first request.
    const auto giveUpTravel = [&]() -> bool
    {
        if (trip.hops < 1)
        {
            trip.hops++;
            trip.leftAt = {};
            if (trip.phase == HourglassPhase::Unlock)
            {
                trip.entered = false;
            }
            return true;
        }
        fail(bot, tick, "no path");
        return false;
    };

    if (zoning)
    {
        // Still in the zone change. Retrying here would clear the timer and wait forever.
        if (trip.leftAt != timer::time_point{} && tick - trip.leftAt > kEventWait)
        {
            fail(bot, tick, "no path");
            return false;
        }
        return true;
    }

    auto leaveThen = [&](const auto& go) -> bool
    {
        if (PChar->PParty != nullptr)
        {
            leaveParty(bot, packets);
            if (PChar->PParty != nullptr)
            {
                return true;
            }
        }
        go();
        return true;
    };

    // Cutscene 13 plays from onZoneIn only. A bot already in Xarcabard has to zone again.
    // travel() is that request, same zone included. enterZone's login runs the cutscene.
    // From another zone the line crossing is the zone-in, so this does not travel.
    if (trip.phase == HourglassPhase::Unlock && !trip.entered)
    {
        if (PChar->getZone() == trip.zone || !moveMissionsOn())
        {
            return leaveThen([&]()
            {
                travel(PChar, trip.zone, trip.at, "hourglass");
                trip.entered = true;
                trip.leftAt  = tick;
                trip.actedAt = {};
                trip.acted   = false;
            });
        }
        trip.entered = true;
    }

    if (PChar->getZone() != trip.zone)
    {
        if (moveMissionsOn())
        {
            if (PChar->PParty != nullptr)
            {
                leaveParty(bot, packets);
                if (PChar->PParty != nullptr)
                {
                    return true;
                }
            }
            // The 30 second wait above is only the zone change. The walk may take the hop cap.
            const auto step = routeToZone(PChar, trip.zone, tick, "hourglass", &bot, &packets, trip.at);
            if (step == RouteMove::Failed)
            {
                fail(bot, tick, "no path");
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
            return leaveThen([&]()
            {
                travel(PChar, trip.zone, trip.at, "hourglass");
                trip.leftAt  = tick;
                trip.actedAt = {};
                trip.acted   = false;
            });
        }
        if (tick - trip.leftAt > kEventWait)
        {
            return giveUpTravel();
        }
        return true;
    }
    trip.leftAt = {};
    trip.hops   = 0;

    if (trip.phase == HourglassPhase::Unlock)
    {
        // The zone-in cutscene, if it opened, was finished before this think.
        if (trip.actedAt == timer::time_point{})
        {
            trip.actedAt = tick;
        }
        else if (tick - trip.actedAt > kEventWait)
        {
            fail(bot, tick, "event not started");
            return false;
        }
        return true;
    }

    if (PChar->PParty != nullptr)
    {
        leaveParty(bot, packets);
        if (PChar->PParty != nullptr)
        {
            return true;
        }
    }
    if (!resolveNpc(trip, PChar))
    {
        fail(bot, tick, "NPC not found");
        return false;
    }
    if (distance(PChar->loc.p, trip.at) > kStand)
    {
        walkTo(PChar, trip.at, kStand, tick, "hourglass", &bot, &packets);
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
            bot.hourglassNext = tick + kCheckGap;
            return false;
        }
        return true;
    }
    trip.playerAt = {};

    if (!trip.acted)
    {
        if (trip.phase == HourglassPhase::Buy && gilOf(PChar) < hourglassCost())
        {
            release(bot);
            bot.hourglassNext = tick;
            return false;
        }
        if (trip.phase == HourglassPhase::Vial && (!unlocking(PChar) || hasVial(PChar) || vialEvent(PChar->getZone()) == 0))
        {
            clearStep(trip);
            return true;
        }
        if (trip.phase == HourglassPhase::Buy)
        {
            sendGil(bot, packets, trip.npcId, trip.targid, hourglassCost());
        }
        else
        {
            sendTalk(bot, packets, trip.npcId, trip.targid);
        }
        trip.acted   = true;
        trip.actedAt = tick;
        // The trade and talk handlers open the event before send() returns. Finish it on this tick.
        if (PChar->isInEvent())
        {
            return hourglassFinish(bot, packets, PChar, tick);
        }
        return true;
    }
    if (tick - trip.actedAt > kEventWait)
    {
        fail(bot, tick, "event not started");
        return false;
    }
    return true;
}

} // namespace

auto hourglassWantsVial(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || !hourglassOn())
    {
        return false;
    }
    pruneErrands();
    return gVial.contains(PChar->id);
}

auto hourglassFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!bot.hourglass || PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return false;
    }
    const auto zone    = PChar->getZone();
    const auto eventId = PChar->currentEvent->eventId;
    // A warp menu is answered with the teleport option. Option 0 would close it without paying.
    if (const auto warp = routeWarpOption(PChar))
    {
        endCutscene(bot, packets, PChar, *warp);
        routeWarpNote(PChar);
        return true;
    }
    // A crystal or guide the walk talked to. Option 0 leaves the death homepoint where it was.
    if (moveTouchOn() && routeTouchMenu(PChar))
    {
        endCutscene(bot, packets, PChar, 0);
        return true;
    }
    const bool unlock  = zone == xi::ZoneId::Xarcabard && eventId == kXarcabardCs;
    const bool vial    = eventId != 0 && eventId == vialEvent(zone);
    const bool buy     = eventId != 0 && eventId == buyEvent(zone);
    if (!unlock && !vial && !buy)
    {
        endCutscene(bot, packets, PChar, kCancelOption);
        fail(bot, tick, "cutscene options unknown");
        return true;
    }

    // The vial and purchase finishes ignore the option. 0 is the client's skip.
    // Xarcabard cutscene 13 ignores it too and sets Dynamis_Status bit 0.
    endCutscene(bot, packets, PChar, 0);
    if (buy)
    {
        if (!hasGlass(PChar))
        {
            fail(bot, tick, "event did not grant the hourglass");
            return true;
        }
        ShowInfoFmt("bots: {} bought a prismatic hourglass", bot.name);
        release(bot);
        bot.hourglassNext = tick + kCheckGap;
        return true;
    }
    if (vial && !hasVial(PChar))
    {
        fail(bot, tick, "event did not grant the vial");
        return true;
    }
    if (unlock && !hasVial(PChar) && !unlocking(PChar))
    {
        fail(bot, tick, "event did not set Dynamis_Status");
        return true;
    }
    if (bot.hourglass)
    {
        clearStep(*bot.hourglass);
    }
    return true;
}

auto onHourglass(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool withRealPlayer, const timer::time_point tick) -> bool
{
    if (!hourglassOn())
    {
        if (bot.hourglass)
        {
            release(bot);
        }
        return false;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }

    // The duty stays asleep until six of this cohort are at 75. A member below that does not start an errand.
    // ENDGAME_WAKE off skips this, and the checks below are the ones that already existed.
    // Releasing while a zone change is in flight used to end the route. That tick falls through.
    if (endgameWakeOn() && isEndgameBot(bot))
    {
        const auto cohort = botCohort(bot);
        if (cohort != 0 && (!endgameDutyReady(cohort, "hourglass", kEndgameLevel) || PChar->GetMLevel() < kEndgameLevel))
        {
            const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
            if (!(zoning && bot.hourglass))
            {
                if (bot.hourglass)
                {
                    release(bot);
                }
                return false;
            }
        }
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

    // A cohort party stays together. An errand already started waits; joining does not drop it.
    if (holdsCohortParty(bot, PChar))
    {
        // Releasing here used to end the route while the zone change was still in flight.
        if (bot.hourglass && (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange))
        {
            return true;
        }
        if (bot.hourglassNext < tick + kCheckGap)
        {
            bot.hourglassNext = tick + kCheckGap;
        }
        return false;
    }

    if (bot.hourglass)
    {
        const bool zoning = PChar->status == xi::Status::Disappear || PChar->requestedZoneChange;
        if (withRealPlayer || eventArea(PChar->getZone()) || PChar->isDead() || (!zoning && (PChar->status != xi::Status::Normal || PChar->inMogHouse())))
        {
            release(bot);
            bot.hourglassNext = tick + kCheckGap;
            return false;
        }
        if (fighting(PChar))
        {
            return false;
        }
        return runTrip(bot, packets, PChar, tick);
    }

    if (bot.hourglassNext != timer::time_point{} && tick < bot.hourglassNext)
    {
        return false;
    }
    // A Chocobo's Wounds grass farm owns the bot until it ends (endWoundsFarm). An hourglass trip
    // started on top of it would walk the bot to Jeuno and cost the feed an hour.
    if (bot.woundsFarm)
    {
        return false;
    }
    bot.hourglassNext = tick + kCheckGap;

    // A new errand runs off-night: never during the group's meet or run, which pull it out of the
    // cohort party. One already walking finishes.
    if (eventBusy(botCohort(bot)))
    {
        return false;
    }

    if (!isEndgameBot(bot) || bot.citizen || PChar->GetMLevel() < kLevel || withRealPlayer || eventArea(PChar->getZone()) || fighting(PChar) ||
        PChar->isDead() || PChar->status != xi::Status::Normal || PChar->inMogHouse() || bot.bazaar || bot.auction)
    {
        return false;
    }
    if (!hasVial(PChar))
    {
        const auto floor = settings::get<uint32>("main.DYNA_LEVEL_MIN");
        if (floor != 0 && PChar->GetMLevel() < floor)
        {
            fail(bot, tick, "below DYNA_LEVEL_MIN");
            return false;
        }
        if (!unlocking(PChar) && nationRank(PChar) < 6)
        {
            fail(bot, tick, fmt::format("nation rank {} (needs 6)", nationRank(PChar)));
            return false;
        }
    }
    else if (gilOf(PChar) < hourglassCost())
    {
        if (bot.hourglassSaveAt == timer::time_point{} || tick - bot.hourglassSaveAt >= kSaveGap)
        {
            ShowInfoFmt("bots: {} saving for hourglass ({}/{})", bot.name, gilOf(PChar), hourglassCost());
            bot.hourglassSaveAt = tick;
        }
        return false;
    }
    if (!roomFor(bot.charId))
    {
        return false;
    }

    if (!hasVial(PChar))
    {
        begin(bot, PChar, unlocking(PChar) ? HourglassPhase::Vial : HourglassPhase::Unlock);
    }
    else
    {
        begin(bot, PChar, HourglassPhase::Buy);
    }
    return runTrip(bot, packets, PChar, tick);
}

void dropHourglassErrand(Bot& bot)
{
    release(bot);
}

} // namespace bots
