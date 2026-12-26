//
// KAZHAM_RIDE: the sea guard for bots this feature gave the Kazham airship pass, and the one-bot round trip
// Port Jeuno -> Kazham -> Yuhtunga G-6 -> home. The rules are in bot_kazham_ride.h; this file reads the character,
// drives the walks through the ordinary route code, and logs each stage.
//

#include "bot_kazham_ride.h"

#include "bot_route.h"
#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "data/enums/key_item.h"
#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/ai/states/item_state.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/item_container.h"
#include "map/items/transactions/item_claim.h"
#include "map/navmesh/navmesh.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <optional>
#include <string>

namespace bots
{

namespace kr = kazhamride;

namespace
{

struct Ride
{
    kr::Trip          trip{};
    bool              roundTrip{}; // this feature started it; false is a way home only
    kr::FightGate     gate{};
    bool              scrollSaid{};
    int               gateTries{};
    timer::time_point gateTalk{}; // the last click on the departures door
    timer::time_point gateOpen{}; // its event has been open since
    timer::time_point scrollAt{};   // last use: stand still for the cast
    timer::time_point scrollNext{}; // the next try
    timer::time_point failSaid{};
};

// By char id, this process only. The mark in char_vars is what survives a restart or a handoff.
std::map<uint32, Ride> gRides;

timer::time_point gNextTrip{};
int               gFailsInRow = 0;

auto nowMs(const timer::time_point tick) -> std::int64_t
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count();
}

auto minutes(const std::int64_t ms) -> double
{
    return static_cast<double>(ms) / 60'000.0;
}

auto zoneNo(const CCharEntity* PChar) -> uint16
{
    return static_cast<uint16>(PChar->getZone());
}

auto holdsPass(const CCharEntity* PChar) -> bool
{
    return charutils::hasKeyItem(PChar, xi::KeyItem::AirshipPassForKazham);
}

auto marked(const CCharEntity* PChar) -> bool
{
    return PChar->getCharVar(kr::kMark) != 0;
}

auto standText(const CCharEntity* PChar) -> std::string
{
    const auto  zone = PChar->loc.zone != nullptr ? prettyName(PChar->loc.zone->getName()) : std::string("no zone");
    const auto& at   = PChar->loc.p;
    return fmt::format("{} {:.1f},{:.1f},{:.1f}", zone, at.x, at.y, at.z);
}

auto holdsScroll(CCharEntity* PChar) -> bool
{
    return PChar->getStorage(xi::Container::Inventory)->SearchItem(kr::kInstantWarp) != ERROR_SLOTID;
}

void standStill(CCharEntity* PChar)
{
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

void endRide(const uint32 id)
{
    gRides.erase(id);
    if (routeNamed(id, kr::kLabel))
    {
        endRoute(id);
    }
}

void finish(const Bot& bot, const CCharEntity* PChar, const Ride& ride, const timer::time_point tick)
{
    const auto now   = nowMs(tick);
    const bool clean = ride.trip.failed == nullptr;
    ShowInfoFmt("bots: kazham ride: {} trip {} at {} ({:.1f} min in all){}{}", bot.name, clean ? "OK" : "ended", standText(PChar), minutes(now - ride.trip.startMs),
                clean ? "" : ": ", clean ? "" : ride.trip.failed);
    if (ride.roundTrip)
    {
        gNextTrip   = tick + std::chrono::milliseconds(kr::nextTripMs(clean));
        gFailsInRow = clean ? 0 : gFailsInRow + 1;
        if (gFailsInRow >= kr::kStopAfterFails)
        {
            ShowInfoFmt("bots: kazham ride: {} failed trips in a row, no more until the map restarts", gFailsInRow);
        }
    }
    endRide(bot.charId);
}

// Every zone the trip stands in has to run in this process: the trip, the ship wait and the way home are one record.
auto zonesHere() -> bool
{
    return !splitMode() || (zoneLocal(xi::ZoneId::PortJeuno) && zoneLocal(static_cast<xi::ZoneId>(kr::kAirship)) &&
                            zoneLocal(xi::ZoneId::Kazham) && zoneLocal(static_cast<xi::ZoneId>(kr::kYuhtunga)));
}

auto canShip(const CCharEntity* PChar) -> bool
{
    return moveShipsOn() && holdsPass(PChar);
}

// One Scroll of Instant Warp in the bag. Granted when it is not, and logged for the review.
auto ensureScroll(const Bot& bot, CCharEntity* PChar, const std::string_view why) -> bool
{
    if (holdsScroll(PChar))
    {
        return true;
    }
    auto       claim = unblockGrantsOn() ? ItemClaimTransaction::start(PChar) : nullptr;
    const auto given = claim != nullptr ? claim->give(xi::Container::Inventory, kr::kInstantWarp, 1, Silence::Yes) : std::nullopt;
    if (!given.has_value() || !claim->commit() || !holdsScroll(PChar))
    {
        return false;
    }
    ShowInfoFmt("bots: {} granted Scroll of Instant Warp x1 (unblock: kazham ride, {}, review later)", bot.name, why);
    return true;
}

// Marked bots saved over the sea that are not online here. One read, and only when a trip is about to start.
auto offlineOverSea(const std::vector<Bot>& online, std::string& name) -> int
{
    const auto rset = ([&]
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT c.charid, c.charname, c.pos_zone FROM chars c JOIN char_vars v ON v.charid = c.charid "
                                "WHERE v.varname = ? AND v.value <> 0",
                                std::string(kr::kMark));
    }());
    int n = 0;
    while (rset && rset->next())
    {
        const auto id = rset->get<uint32>("charid");
        // An online bot is judged where it stands: over the sea it has a trip or a way home in gRides.
        if (kr::sideOf(rset->get<uint16>("pos_zone")) == kr::Side::Mainland ||
            std::ranges::any_of(online, [&](const Bot& bot) { return bot.charId == id && bot.entity() != nullptr; }))
        {
            continue;
        }
        name = rset->get<std::string>("charname");
        ++n;
    }
    return n;
}

auto at(const kr::Spot& spot) -> position_t
{
    return position_t{ spot.x, spot.y, spot.z, 0, 0 };
}

// A whole walk on this zone's navmesh. A long one comes back in pieces; each has to end nearer. A walk that stops short
// of the point, or ends on another floor, is no walk.
auto legWalks(const kr::Leg& leg) -> bool
{
    const auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(leg.zone));
    auto*       mesh  = PZone != nullptr ? PZone->navMesh() : nullptr;
    if (mesh == nullptr)
    {
        return false;
    }
    const auto goal = at(leg.to);
    auto       here = at(leg.from);
    for (int piece = 0; piece < 8; ++piece)
    {
        const auto found = mesh->findPath(here, goal, 0.0f, AvoidLinks{ false });
        if (!found || found->points.empty())
        {
            return false;
        }
        const auto end = found->points.back().position;
        if (distance(end, goal, true) <= 2.0f && std::fabs(end.y - goal.y) <= 2.0f)
        {
            return true;
        }
        if (!found->isPartial || distance(end, goal, true) > distance(here, goal, true) - 3.0f)
        {
            return false;
        }
        here = end;
    }
    return false;
}

// Empty when every walk of the trip exists. The meshes do not change while the map runs: asked once.
auto roadsMissing() -> const std::string&
{
    static std::optional<std::string> missing;
    if (!missing)
    {
        std::string text;
        for (const auto& leg : kr::kLegs)
        {
            if (!legWalks(leg))
            {
                text += fmt::format("{}zone {} {} ({:.0f},{:.0f},{:.0f} to {:.0f},{:.0f},{:.0f})", text.empty() ? "" : "; ", leg.zone, leg.name, leg.from.x, leg.from.y,
                                    leg.from.z, leg.to.x, leg.to.y, leg.to.z);
            }
        }
        missing = std::move(text);
    }
    return *missing;
}

auto gilHeld(CCharEntity* PChar) -> uint32
{
    const auto* PGil = PChar->getStorage(xi::Container::Inventory)->GetItem(0);
    return PGil != nullptr ? PGil->getQuantity() : 0;
}

// Standing free: nobody's party, trip, sale, fight or role.
auto freeForRide(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (bot.leaving || bot.citizen || bot.withPlayer || bot.playerFollowParty != 0 || bot.helpMob != 0 || bot.egFarm || bot.egSit || bot.mission || bot.hourglass ||
        bot.bag || bot.bagSeek != 0 || bot.shop || bot.bazaar || bot.gather || bot.fishing || bot.crafting || bot.auction || bot.partyMeet || bot.headingOut ||
        bot.returnUntil != timer::time_point{} || bot.toStarter || !loginSettled(bot))
    {
        return false;
    }
    if (crafterBot(bot) || fillerBot(bot) || sageBot(bot) || subhelpBot(bot) || subhelpTaken(bot.charId) || subhelpWindowOpen(bot.charId) || pilotNamed(bot.name) ||
        shellLeader(bot.charId) || huntHelpActive(bot.charId) || raiseCallPending(bot) || recruitByLeader(bot.charId) != nullptr || bazaarSitting(bot, PChar))
    {
        return false;
    }
    // A real player's invite waiting for its answer is somebody who needs this bot.
    return PChar->PParty == nullptr && PChar->InvitePending.entity.UniqueNo == 0 && PChar->status == xi::Status::Normal && !charZoning(PChar) && !PChar->isDead() && !PChar->isInEvent() &&
           PChar->PAI != nullptr && !underAttack(PChar);
}

// Last resort: the dock route home has failed for an hour. A player would read this scroll too. True: it owns the tick.
auto readScroll(Bot& bot, PacketSystem& packets, CCharEntity* PChar, Ride& ride, const timer::time_point tick) -> bool
{
    if (ride.scrollAt != timer::time_point{} && tick - ride.scrollAt < std::chrono::seconds(15))
    {
        standStill(PChar); // a step would break the cast
        return true;
    }
    if (tick < ride.scrollNext)
    {
        return false; // it did not take: the dock again for a while
    }
    ride.scrollNext = tick + std::chrono::minutes(5);
    const char* why = nullptr;
    const auto  home = static_cast<uint16>(PChar->profile.home_point.destination);
    if (home == 0 || kr::sideOf(home) != kr::Side::Mainland)
    {
        why = "its home point is not on the mainland";
    }
    else if (!ensureScroll(bot, PChar, "no way home by the dock"))
    {
        why = "none in the bag and none could be granted";
    }
    if (why != nullptr)
    {
        if (!ride.scrollSaid)
        {
            ride.scrollSaid = true;
            ShowInfoFmt("bots: kazham ride: {} cannot use an Instant Warp scroll: {}; keeps trying", bot.name, why);
        }
        return false;
    }
    standStill(PChar);
    if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        ride.scrollNext = tick; // kneeling: the caller stands it up, the next look reads
        return false;
    }
    const bool started = useItem(bot, packets, kr::kInstantWarp, PChar) && PChar->PAI->IsCurrentState<CItemState>();
    ShowInfoFmt("bots: {} {} a Scroll of Instant Warp at {} (unblock: kazham ride, review later)", bot.name, started ? "reads" : "could not start", standText(PChar));
    if (!started)
    {
        ride.scrollNext = tick + std::chrono::minutes(1);
        return false;
    }
    ride.scrollAt = tick;
    return true;
}

} // namespace

auto kazhamRideBusy(const uint32 charId) -> bool
{
    return gRides.contains(charId);
}

auto seaRefused(const CCharEntity* PChar, const xi::ZoneId from, const xi::ZoneId to, const std::string_view source) -> bool
{
    // The pair first: nearly every move ends here, without reading a key item or a char var.
    if (PChar == nullptr || !kr::seaCrossing(static_cast<uint16>(from), static_cast<uint16>(to)))
    {
        return false;
    }
    if (!kr::refuses(static_cast<uint16>(from), static_cast<uint16>(to), marked(PChar), holdsPass(PChar), kazhamRideOn(), source))
    {
        return false;
    }
    return true;
}

auto seaJumpStopped(const CCharEntity* PChar, const xi::ZoneId to, const std::string_view source) -> bool
{
    if (PChar == nullptr || !seaRefused(PChar, PChar->getZone(), to, source))
    {
        return false;
    }
    static std::map<uint32, timer::time_point> said;
    const auto                                 now = timer::now();
    if (auto& at = said[PChar->id]; at == timer::time_point{} || now - at >= std::chrono::minutes(10))
    {
        at = now;
        ShowInfoFmt("bots: {} instant move over the sea refused ({}, zone {} -> {})", PChar->getName(), source, zoneNo(PChar), static_cast<uint16>(to));
    }
    return true;
}

auto seaPlaceStopped(const uint32 charId, const xi::ZoneId to) -> bool
{
    const auto rset = ([&]
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT c.pos_zone FROM chars c JOIN char_vars v ON v.charid = c.charid WHERE c.charid = ? AND v.varname = ? AND v.value <> 0 LIMIT 1",
                                charId, std::string(kr::kMark));
    }());
    if (!rset || rset->rowsCount() == 0 || !rset->next())
    {
        return false; // not marked: placed as before
    }
    const auto from = rset->get<uint16>("pos_zone");
    if (!kr::refuses(from, static_cast<uint16>(to), true, true, false, "login"))
    {
        return false;
    }
    ShowInfoFmt("bots: char {} logs in where it was (zone {}): zone {} is over the sea", charId, from, static_cast<uint16>(to));
    return true;
}

void kazhamRideSchedule(std::vector<Bot>& online, const timer::time_point now)
{
    // A trip whose bot is no longer online here (a logout, a crash, a handoff). The mark brings it home at the next login.
    for (auto it = gRides.begin(); it != gRides.end();)
    {
        if (std::ranges::any_of(online, [&](const Bot& bot) { return bot.charId == it->first; }))
        {
            ++it;
            continue;
        }
        ShowInfoFmt("bots: kazham ride: char {} trip ended: it left this map process ({})", it->first, kr::stageText(it->second.trip.stage));
        if (it->second.roundTrip)
        {
            gNextTrip = now + std::chrono::milliseconds(kr::nextTripMs(false));
            ++gFailsInRow;
        }
        it = gRides.erase(it);
    }
    if (!kazhamRideOn())
    {
        return;
    }
    if (gNextTrip == timer::time_point{})
    {
        gNextTrip = now + std::chrono::minutes(5); // the logins settle first
        return;
    }
    if (now < gNextTrip || kr::startBlocked(static_cast<int>(gRides.size()), 0, gFailsInRow, true) != nullptr)
    {
        return;
    }
    gNextTrip = now + std::chrono::minutes(1); // the next look when nobody fits

    static timer::time_point noneSaid{};
    const auto               none = [&](const std::string& why)
    {
        if (noneSaid == timer::time_point{} || now - noneSaid >= std::chrono::hours(1))
        {
            noneSaid = now;
            ShowInfoFmt("bots: kazham ride: no trip: {}", why);
        }
    };
    if (!moveShipsOn() || !moveMissionsOn())
    {
        none("MOVE_SHIPS and MOVE_MISSIONS have to be on");
        return;
    }
    if (!zonesHere())
    {
        none("Port Jeuno, the airship, Kazham and Yuhtunga are not all on this map process");
        return;
    }

    std::string lost;
    if (const auto* why = kr::startBlocked(0, offlineOverSea(online, lost), 0, true); why != nullptr)
    {
        none(fmt::format("{} ({})", why, lost));
        return;
    }

    // Both berths, the paid door and the camp have to be reachable on foot, there and back.
    if (const auto& missing = roadsMissing(); !missing.empty())
    {
        none(fmt::format("no walk on the navmesh: {}", missing));
        return;
    }

    Bot* best   = nullptr;
    int  strong = 0;
    int  free   = 0;
    int  top    = 0;
    for (auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr)
        {
            continue;
        }
        const int level = static_cast<int>(PChar->GetMLevel());
        top             = std::max(top, level);
        if (level < kr::kMinLevel)
        {
            continue;
        }
        ++strong;
        if (!freeForRide(bot, PChar))
        {
            continue;
        }
        ++free;
        if (gilHeld(PChar) < kr::kGateGil)
        {
            continue; // the departures door in Port Jeuno
        }
        // A pass from somewhere else keeps its owner as it is today: that bot is not picked.
        if (kr::sideOf(zoneNo(PChar)) != kr::Side::Mainland || (holdsPass(PChar) && !marked(PChar)) ||
            kr::sideOf(static_cast<uint16>(PChar->profile.home_point.destination)) != kr::Side::Mainland)
        {
            continue;
        }
        const int hops = recruitFootHops(xi::ZoneId::PortJeuno, PChar->getZone(), ngStandY(PChar));
        if (hops < 0 || hops > kr::kMaxHops)
        {
            continue;
        }
        // One that already has the pass from here, then the normal pool before a cohort, then the highest level.
        const auto better = [&]() -> bool
        {
            if (best == nullptr)
            {
                return true;
            }
            if (marked(PChar) != marked(best->entity()))
            {
                return marked(PChar);
            }
            const bool poolNow  = botCohort(bot) == 0;
            const bool poolBest = botCohort(*best) == 0;
            return poolNow != poolBest ? poolNow : level > static_cast<int>(best->entity()->GetMLevel());
        };
        if (better())
        {
            best = &bot;
        }
    }
    if (best == nullptr)
    {
        none(fmt::format("no bot fits (level {}+: {} online, {} free, none of them with 200 gil within {} zone lines of Port Jeuno; highest level online {})", kr::kMinLevel, strong,
                         free, kr::kMaxHops, top));
        return;
    }

    auto* PChar = best->entity();
    // The last resort first: without it in the bag there is no trip, and nothing was given.
    if (const auto* why = kr::startBlocked(0, 0, 0, ensureScroll(*best, PChar, "the last way home")); why != nullptr)
    {
        none(fmt::format("{} ({})", why, best->name));
        return;
    }
    // The mark is stored before the pass, so no holder of this pass is ever without it.
    if (!marked(PChar))
    {
        PChar->setCharVar(kr::kMark, 1);
    }
    if (!holdsPass(PChar))
    {
        charutils::addKeyItem(PChar, xi::KeyItem::AirshipPassForKazham);
        charutils::SaveKeyItems(PChar);
        ShowInfoFmt("bots: {} granted AirshipPassForKazham (unblock: kazham ride, review later)", best->name);
    }
    if (best->activity != Activity::None)
    {
        stopActivity(*best, now, "kazham ride");
    }
    best->focusTarget = 0;
    best->preySpot.reset();
    endRoute(best->charId);
    Ride ride;
    ride.roundTrip    = true;
    ride.trip.startMs = nowMs(now);
    ride.trip.stageMs = ride.trip.startMs;
    gRides[best->charId] = ride;
    ShowInfoFmt("bots: kazham ride: {} (level {}) starts at {}", best->name, static_cast<int>(PChar->GetMLevel()), standText(PChar));
}

auto kazhamRideOwns(const Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || charZoning(PChar))
    {
        return false;
    }
    const auto zone = zoneNo(PChar);
    auto       it   = gRides.find(bot.charId);
    if (it == gRides.end() && kr::sideOf(zone) == kr::Side::Mainland)
    {
        return false;
    }
    // A real player's party, or any party, takes the bot. If that ends over the sea, the way home below starts.
    if (PChar->PParty != nullptr || bot.withPlayer || bot.playerFollowParty != 0)
    {
        if (it != gRides.end())
        {
            // Not a failed trip: it does not count toward the three in a row.
            ShowInfoFmt("bots: kazham ride: {} trip ended at {}: it joined a party", bot.name, standText(PChar));
            if (it->second.roundTrip)
            {
                gNextTrip = tick + std::chrono::milliseconds(kr::nextTripMs(true));
            }
            endRide(bot.charId);
        }
        return false;
    }
    if (it == gRides.end())
    {
        // A mission may have its own business over there. A marked bot always gets a way home: the ship, or with none the
        // scroll. Another holder only while the switch is on and the ship can take it.
        if (bot.mission || !(marked(PChar) || (kazhamRideOn() && !bot.citizen && canShip(PChar))))
        {
            return false;
        }
        it = gRides.emplace(bot.charId, Ride{}).first;
        it->second.trip = kr::homeTrip(zone, nowMs(tick));
        endRoute(bot.charId);
        ShowInfoFmt("bots: kazham ride: {} heads home from {} (no trip in hand)", bot.name, standText(PChar));
    }

    auto&      ride = it->second;
    const auto was  = ride.trip;
    kr::Facts  facts;
    facts.zone     = zone;
    facts.switchOn = kazhamRideOn();
    facts.nowMs    = nowMs(tick);
    facts.atCamp   = zone == kr::kYuhtunga && distance(PChar->loc.p, position_t{ kr::kCampX, kr::kCampY, kr::kCampZ, 0, 0 }, true) <= kr::kCampNear;
    ride.trip      = kr::step(was, facts);
    if (ride.trip.failed != nullptr && was.failed == nullptr && ride.trip.stage != kr::Stage::Done)
    {
        ShowInfoFmt("bots: kazham ride: {} goes home: {} (at {})", bot.name, ride.trip.failed, standText(PChar));
    }
    if (ride.trip.stage != was.stage)
    {
        ShowInfoFmt("bots: kazham ride: {} {}: {:.1f} min, at {}", bot.name, kr::stageText(was.stage), minutes(facts.nowMs - was.stageMs), standText(PChar));
    }
    if (ride.trip.stage == kr::Stage::Done)
    {
        finish(bot, PChar, ride, tick);
        return false;
    }
    return true;
}

auto kazhamRideRests(const uint32 charId) -> bool
{
    const auto it = gRides.find(charId);
    if (it == gRides.end())
    {
        return false;
    }
    const auto stage = it->second.trip.stage;
    return stage == kr::Stage::ToDock || stage == kr::Stage::ToCamp || stage == kr::Stage::Stay || stage == kr::Stage::HomeWalk;
}

auto kazhamRideScroll(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto it = gRides.find(bot.charId);
    return it != gRides.end() && kr::scrollDue(it->second.trip, zoneNo(PChar), nowMs(tick), canShip(PChar)) &&
           readScroll(bot, packets, PChar, it->second, tick);
}

// The departures door's event is open: walk through, and only then let the event end. True: keep it open.
auto kazhamGateHold(const Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto it = gRides.find(bot.charId);
    if (it == gRides.end() || it->second.trip.stage != kr::Stage::Board || PChar->loc.zone == nullptr || zoneNo(PChar) != kr::kPortJeuno ||
        PChar->currentEvent == nullptr || PChar->currentEvent->eventId != kr::kGateEvent)
    {
        return false;
    }
    auto& open = it->second.gateOpen;
    if (open == timer::time_point{})
    {
        open = tick;
    }
    if (kr::gatePays(PChar->loc.p.z))
    {
        open = {};
        standStill(PChar);
        ShowInfoFmt("bots: kazham ride: {} is through the departures door, at {}", bot.name, standText(PChar));
        return false;
    }
    if (tick - open >= std::chrono::seconds(20))
    {
        open = {}; // it did not get through: end the event here (no charge) and try the door again
        return false;
    }
    moveToward(PChar, at(kr::kGateInside), 0.5f, tick);
    return true;
}

auto kazhamBerths(const CCharEntity* PChar) -> bool
{
    return PChar != nullptr && (kazhamRideOn() || marked(PChar));
}

auto kazhamRideFights(const Bot& bot, const bool foe, const timer::time_point tick) -> bool
{
    const auto it = gRides.find(bot.charId);
    if (it == gRides.end())
    {
        return false;
    }
    const auto was  = it->second.gate;
    const auto look = kr::stepGate(was, foe, nowMs(tick));
    it->second.gate = look.gate;
    if (look.gate.freeMs != was.freeMs && look.gate.freeMs != 0)
    {
        ShowInfoFmt("bots: kazham ride: {} walks on after {} min of one fight", bot.name, kr::kFightMaxMs / kr::kMinute);
    }
    return look.fights;
}

void kazhamRideDrive(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    const auto it = gRides.find(bot.charId);
    if (it == gRides.end())
    {
        return;
    }
    auto&      ride  = it->second;
    const auto zone  = zoneNo(PChar);
    const auto stage = ride.trip.stage;
    if (stage == kr::Stage::Stay)
    {
        standStill(PChar);
        return;
    }
    if (stage == kr::Stage::Board && zone == kr::kPortJeuno && !kr::pastGate(PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z))
    {
        CNpcEntity* PGate = nullptr;
        PChar->loc.zone->ForEachNpc([&](CNpcEntity* PNpc)
                                    {
                                        if (PNpc != nullptr && PNpc->getName() == kr::kGate)
                                        {
                                            PGate = PNpc;
                                        }
                                    });
        if (PGate == nullptr || ride.gateTries >= kr::kGateTries)
        {
            ride.trip.failed = PGate == nullptr ? "the departures door is not in this zone" : "the departures door did not let it through";
            finish(bot, PChar, ride, tick);
            return;
        }
        if (distance(PChar->loc.p, PGate->loc.p, true) > 4.0f)
        {
            walkTo(PChar, at(kr::kGateStand), 1.5f, tick, kr::kLabel, &bot, &packets);
            return;
        }
        standStill(PChar);
        if (ride.gateTalk == timer::time_point{} || tick - ride.gateTalk >= std::chrono::seconds(5))
        {
            ++ride.gateTries;
            ride.gateTalk = tick;
            ShowInfoFmt("bots: kazham ride: {} shows the pass at the departures door ({} gil), at {}", bot.name, gilHeld(PChar), standText(PChar));
            auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
            auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
            action->UniqueNo = PGate->id;
            action->ActIndex = PGate->targid;
            action->ActionID = GP_CLI_COMMAND_ACTION_ACTIONID::Talk;
            send(bot, packets, *packet);
        }
        return;
    }
    const position_t camp{ kr::kCampX, kr::kCampY, kr::kCampZ, 0, 0 };
    if (stage == kr::Stage::ToCamp && zone == kr::kYuhtunga)
    {
        walkTo(PChar, camp, kr::kCampNear / 2.0f, tick, kr::kLabel, &bot, &packets);
        return;
    }
    auto       goal = xi::ZoneId::PortJeuno;
    position_t at{};
    if (stage == kr::Stage::Board || stage == kr::Stage::VoyageOut)
    {
        goal = xi::ZoneId::Kazham;
    }
    else if (stage == kr::Stage::ToCamp)
    {
        goal = static_cast<xi::ZoneId>(kr::kYuhtunga);
        at   = camp;
    }
    // The ordinary route: zone lines, the berth, the ship. A closed trip: it fails and is asked again, never an instant hop.
    if (routeToZone(PChar, goal, tick, kr::kLabel, &bot, &packets, at) == RouteMove::Failed &&
        (ride.failSaid == timer::time_point{} || tick - ride.failSaid >= std::chrono::minutes(5)))
    {
        ride.failSaid = tick;
        ShowInfoFmt("bots: kazham ride: {} has no route at {} ({}); tries again", bot.name, standText(PChar), kr::stageText(stage));
    }
}

} // namespace bots
