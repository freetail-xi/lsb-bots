//
// Idle bots in a city. TOWN_LIFE false leaves the idle stand and the old
// town stroll alone. On, a free bot keeps one mood for 15 to 60 minutes:
// walking the city's points, sitting AFK, or a bazaar of what it already owns.
// The next point is chosen when the walk ends, and that choice is the only
// navmesh query. An empty zone advances the clock and does not path.
//

#include "bots.h"
#include "bot_town_data.h"

#include "common/logging.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/npc_entity.h"
#include "map/packets/c2s/0x0dc_config.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <array>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace bots
{

// Defined weakly in bot_town_hold.cpp. Job ES replaces both.
auto eventGathering(uint8 cohort) -> bool;
auto eventAttends(uint32 charId, uint8 cohort) -> bool;

namespace
{

constexpr uint32 kFew         = 3;   // walk and AFK points: a few bots, not a crowd
constexpr float  kSnap        = 8.0f; // a mesh point farther than this is a different place
constexpr float  kArrive      = 2.5f;
constexpr float  kBlockNpc    = 2.5f; // standing on the NPC
constexpr float  kBlockPlayer = 2.0f; // a real player at that NPC
constexpr auto   kYieldHold   = std::chrono::seconds(20);

enum class Mood : uint8
{
    None,
    Walk,
    Afk,
    Bazaar,
};

struct TownState
{
    Mood              mood{ Mood::None };
    uint16            zone{};
    int               point{ -1 };
    int               skip{ -1 };
    position_t        goal{};
    bool              goalReady{};
    bool              walking{};
    bool              arrived{};
    bool              bazaarOpen{};
    bool              away{};
    timer::time_point until{};
    timer::time_point pauseUntil{};
    timer::time_point yieldUntil{};
};

std::map<uint32, TownState> gTown;
std::set<xi::ZoneId>        gWatch;

auto stateOf(const uint32 charId) -> TownState&
{
    return gTown[charId];
}

auto hasState(const uint32 charId) -> bool
{
    return gTown.contains(charId);
}

auto knownZone(const uint16 zone) -> bool
{
    static const auto known = []
    {
        std::array<bool, 512> yes{};
        for (const auto& point : town::kPoints)
        {
            if (point.zone < yes.size())
            {
                yes[point.zone] = true;
            }
        }
        return yes;
    }();
    return zone < known.size() && known[zone];
}

auto watched(const xi::ZoneId zone) -> bool
{
    return gWatch.contains(zone);
}

auto bazaarCap() -> uint32
{
    const auto cap = settingOr<uint32>("bots.TOWN_BAZAAR_MAX", 1);
    return cap == 0 ? 1 : cap;
}

auto pointCap(const town::Point& point) -> uint32
{
    if ((point.use & town::kBazaar) != 0 && (point.use & town::kWalk) == 0)
    {
        return bazaarCap();
    }
    return kFew;
}

auto occupancy(const int index, const uint32 self) -> uint32
{
    uint32 n = 0;
    for (const auto& [id, st] : gTown)
    {
        if (id != self && st.point == index && st.mood != Mood::None)
        {
            ++n;
        }
    }
    return n;
}

auto partyHasReal(const CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            return true;
        }
    }
    return false;
}

// A cohort member waiting out the meet stays put. Pool bots are not on that clock.
auto townEventHold(const Bot& bot) -> bool
{
    const auto cohort = botCohort(bot);
    if (cohort == 0 || !eventGathering(cohort))
    {
        return false;
    }
    return eventAttends(bot.charId, cohort);
}

auto townFree(const Bot& bot, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || !knownZone(static_cast<uint16>(PChar->getZone())))
    {
        return false;
    }
    // A help row (HH or a Sage) is a reason to drop the mood: /away, a seat or a priced bazaar must not stay up while helping.
    if (bot.citizen || bot.helpMob != 0 || bot.playerFollowParty != 0 || bot.stay || bot.restNow || huntHelpActive(bot.charId))
    {
        return false;
    }
    if (PChar->PAI == nullptr)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent() || charZoning(PChar))
    {
        return false;
    }
    if (!PChar->PAI->CanChangeState() || PChar->PAI->IsEngaged())
    {
        return false;
    }
    if (bot.shop || bot.fishing || bot.crafting || bot.gather || bot.auction || bot.mission || bot.hourglass || bot.bag || bot.bagSeek != 0)
    {
        return false;
    }
    if (bot.egFarm || bot.egSit || bot.toStarter || bot.headingOut || bot.order.has_value() || !bot.queued.empty() || bot.partyMeet.has_value())
    {
        return false;
    }
    if (bot.returnUntil != timer::time_point{} || routeActive(bot.charId) || recruitByLeader(bot.charId) != nullptr)
    {
        return false;
    }
    if (bot.bazaar && !bot.townBazaar)
    {
        return false;
    }
    if (bot.activity != Activity::None && bot.activity != Activity::Seeking)
    {
        return false;
    }
    // A hunt target, or a camp seek walking out through the city: a reason to leave.
    if (bot.focusTarget != 0 || bot.preySpot.has_value())
    {
        return false;
    }
    if (PChar->PParty != nullptr)
    {
        // Only a cohort party idling in its own city. A real player's party is followed.
        if (botCohort(bot) == 0 || !inCohortCity(botCohort(bot), PChar->getZone()) || bot.withPlayer || partyHasReal(PChar))
        {
            return false;
        }
        // A member takes a mood only while its bot leader is idle in a mood here too. A leader heading
        // out, on a route, or in another zone drops that mood, so the member follows it again.
        const auto* PLead = PChar->PParty->GetLeader();
        if (PLead != nullptr && PLead != PChar)
        {
            if (!isPoolChar(PLead->id) || PLead->loc.zone == nullptr || PLead->getZone() != PChar->getZone() || routeActive(PLead->id))
            {
                return false;
            }
            const auto lead = gTown.find(PLead->id);
            if (lead == gTown.end() || lead->second.mood == Mood::None)
            {
                return false;
            }
        }
    }
    return true;
}

void setAway(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const bool away)
{
    if (PChar == nullptr || PChar->isInEvent() || PChar->isAway() == away)
    {
        return;
    }
    auto  packet   = makePacket<GP_CLI_COMMAND_CONFIG>();
    auto* config   = packet->as<GP_CLI_COMMAND_CONFIG>();
    config->AwayFlg = 1;
    config->SetFlg  = static_cast<uint8_t>(away ? GP_CLI_COMMAND_CONFIG_SETFLG::On : GP_CLI_COMMAND_CONFIG_SETFLG::Off);
    send(bot, packets, *packet);
}

void endBazaar(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (!bot.townBazaar)
    {
        return;
    }
    // bazaarShut does not send during a cutscene. Leave the flags so the next tick can close it.
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isInEvent())
    {
        return;
    }
    bazaarShut(bot, packets, PChar);
    if (PChar->hasBazaar() || PChar->isSettingBazaarPrices)
    {
        return;
    }
    bot.bazaar.reset();
    bot.townBazaar = false;
    if (bot.activity != Activity::Bazaar)
    {
        bot.activitySpot.reset();
    }
}

void clearMood(Bot& bot, PacketSystem* packets, CCharEntity* PChar, TownState& st)
{
    // isDead() reads PAI. Without an AI there is nothing to send, so the prices and /away wait.
    const bool canSend = packets != nullptr && PChar != nullptr && PChar->PAI != nullptr;
    bool       hold    = false;
    if (canSend)
    {
        if (st.bazaarOpen || bot.townBazaar)
        {
            endBazaar(bot, *packets, PChar);
            // Still priced, or the close could not be sent. Try again next tick.
            if (bot.townBazaar)
            {
                hold = true;
            }
        }
        if (!PChar->isDead() && bot.sitting)
        {
            setSitting(bot, *packets, false);
        }
        if (st.away)
        {
            setAway(bot, *packets, PChar, false);
            // A cutscene drops the config packet. Keep the mood until the flag is actually off.
            if (PChar->isAway())
            {
                hold = true;
            }
        }
        if (st.walking && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
            st.walking = false;
        }
    }
    else if (bot.townBazaar || st.away)
    {
        hold = true;
    }
    if (!hold)
    {
        gTown.erase(bot.charId);
        return;
    }
    // Held only to finish closing. No mood: not AFK for chat, not on a point, not in the minute line.
    st.mood      = Mood::None;
    st.point     = -1;
    st.arrived   = false;
    st.goalReady = false;
    st.walking   = false;
}

auto moodWord(const Mood mood) -> const char*
{
    switch (mood)
    {
        case Mood::Walk:   return "walk";
        case Mood::Afk:    return "afk";
        case Mood::Bazaar: return "bazaar";
        case Mood::None:   return "none";
    }
    return "none";
}

auto zoneName(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

// Walk and AFK share the roll when a bazaar is not possible. Their settings keep their ratio.
auto fallbackMood(const uint32 walk, const uint32 afk) -> Mood
{
    const auto sum = walk + afk;
    if (sum == 0 || xirand::GetRandomNumber<uint32>(sum) < walk)
    {
        return Mood::Walk;
    }
    return Mood::Afk;
}

// false: the old bazaar or /away did not close. The mood is left as None and the next tick tries again.
auto pickMood(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick) -> bool
{
    if (st.bazaarOpen || bot.townBazaar)
    {
        endBazaar(bot, packets, PChar);
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    if (st.away)
    {
        setAway(bot, packets, PChar, false);
    }
    if (bot.townBazaar || (st.away && PChar->isAway()))
    {
        st.mood    = Mood::None;
        st.point   = -1;
        st.arrived = false;
        st.walking = false;
        return false;
    }

    auto walk = settingOr<uint32>("bots.TOWN_WALK_PCT", 55);
    auto afk  = settingOr<uint32>("bots.TOWN_AFK_PCT", 25);
    auto baz  = settingOr<uint32>("bots.TOWN_BAZAAR_PCT", 20);
    if (walk + afk + baz == 0)
    {
        walk = 55;
        afk  = 25;
        baz  = 20;
    }
    const auto roll = xirand::GetRandomNumber<uint32>(walk + afk + baz);
    auto       mood = Mood::Walk;
    if (roll < walk)
    {
        mood = Mood::Walk;
    }
    else if (roll < walk + afk)
    {
        mood = Mood::Afk;
    }
    else
    {
        mood = Mood::Bazaar;
    }
    // The town sit writes the bot-wide activity spot and timer. A Seeking activity would inherit a 90-120 minute sit.
    if (mood == Mood::Bazaar && (!townHasSellable(bot, PChar) || bot.activity != Activity::None))
    {
        mood = fallbackMood(walk, afk);
    }

    const auto minutes = xirand::GetRandomNumber<uint32>(15, 61);
    st                 = TownState{};
    st.mood            = mood;
    st.zone            = static_cast<uint16>(PChar->getZone());
    st.until           = tick + std::chrono::minutes(minutes);
    st.away            = mood == Mood::Afk && xirand::GetRandomNumber<uint32>(100) < 40;
    // Set before the walk, so a bag purge does not eat the stacks the sit has not priced yet.
    bot.townBazaar     = mood == Mood::Bazaar;
    if (st.away)
    {
        setAway(bot, packets, PChar, true);
    }
    ShowDebugFmt("bots: {} town {} in {} for {} min", bot.name, moodWord(mood), zoneName(PChar->getZone()), minutes);
    return true;
}

auto choosePoint(const uint32 self, const uint16 zone, const uint8 use, const int avoid) -> int
{
    std::vector<int> fits;
    const auto       n = static_cast<int>(town::kPoints.size());
    for (int i = 0; i < n; ++i)
    {
        const auto& point = town::kPoints[static_cast<std::size_t>(i)];
        if (point.zone != zone || (point.use & use) == 0 || i == avoid)
        {
            continue;
        }
        if (occupancy(i, self) >= pointCap(point))
        {
            continue;
        }
        fits.push_back(i);
    }
    if (fits.empty())
    {
        return -1;
    }
    return fits[xirand::GetRandomNumber<std::size_t>(fits.size())];
}

// Ok, the budget said wait, or the mesh has no point close enough.
enum class Snap : uint8
{
    Ok,
    Later,
    Miss,
};

auto snapPoint(CCharEntity* PChar, const int index, position_t& out) -> Snap
{
    const auto& row = town::kPoints[static_cast<std::size_t>(index)];
    position_t  want{};
    want.x = row.x;
    want.y = row.y;
    want.z = row.z;
    // A town point always queries, even when the row is already on the mesh, and keeps the mesh facing.
    // There is no floor gap and no chars-column check: a close mesh point is the stand.
    const auto snap = snapToMesh(PChar->loc.zone, want, MeshSnapOpt{
        .maxFlat       = kSnap,
        .limitY        = false,
        .keepRotation  = false,
        .acceptValid   = false,
        .checkIn       = false,
        .checkOut      = false,
    });
    if (snap.take == MeshSnapTake::Later)
    {
        return Snap::Later;
    }
    if (snap.take != MeshSnapTake::Point)
    {
        return Snap::Miss;
    }
    out = snap.point;
    return Snap::Ok;
}

// A real player at an NPC this bot is standing on. The NPC position is copied out. No entity is kept.
auto blockingNpc(CCharEntity* PChar) -> std::optional<position_t>
{
    if (PChar->loc.zone == nullptr || !nearRealPlayer(PChar->getZone(), PChar->loc.p, 6.0f))
    {
        return std::nullopt;
    }

    std::optional<position_t> npcAt;
    float                     best = kBlockNpc;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc == nullptr || PNpc->status != xi::Status::Normal)
            {
                return;
            }
            const float away = distance(PChar->loc.p, PNpc->loc.p);
            if (away < best)
            {
                best  = away;
                npcAt = PNpc->loc.p;
            }
        });
    if (!npcAt.has_value())
    {
        return std::nullopt;
    }
    for (const auto id : realPlayerIds(PChar->getZone()))
    {
        const auto* POther = PChar->loc.zone->GetCharByID(id);
        if (POther == nullptr || POther == PChar || POther->inMogHouse() || POther->PAI == nullptr || POther->isDead())
        {
            continue;
        }
        if (distance(POther->loc.p, *npcAt) <= kBlockPlayer)
        {
            return npcAt;
        }
    }
    return std::nullopt;
}

// later: the mesh query waited on the budget, so the caller may try again next tick.
auto asideFrom(CCharEntity* PChar, const position_t& npcAt, bool& later) -> std::optional<position_t>
{
    later = false;
    float dx = PChar->loc.p.x - npcAt.x;
    float dz = PChar->loc.p.z - npcAt.z;
    const float len = std::hypot(dx, dz);
    if (len < 0.2f)
    {
        dx = 3.0f;
        dz = 0.0f;
    }
    else
    {
        dx = dx / len * 3.0f;
        dz = dz / len * 3.0f;
    }
    position_t step = PChar->loc.p;
    step.x += dx;
    step.z += dz;
    auto* mesh = PChar->loc.zone != nullptr ? PChar->loc.zone->navMesh() : nullptr;
    if (mesh == nullptr)
    {
        return step;
    }
    const auto near = navClosest(mesh, step);
    if (near.later)
    {
        later = true;
        return std::nullopt;
    }
    if (!near.point.has_value())
    {
        return std::nullopt;
    }
    return *near.point;
}

enum class WalkStart : uint8
{
    No,    // the mesh refused this goal
    Later, // the path budget is spent; try the same goal next tick
    Yes,
};

auto startWalk(CCharEntity* PChar, const position_t& goal, const timer::time_point tick) -> WalkStart
{
    if (PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return WalkStart::No;
    }
    if (!pathbudget::allow())
    {
        return WalkStart::Later;
    }
    auto* path = PChar->PAI->PathFind.get();
    if (path == nullptr)
    {
        return WalkStart::No;
    }
    bool started = false;
    {
        pathbudget::Charge charge;
        tickprof::Span     span(tickprof::Part::Path);
        // No PATHFLAG_RUN: a city walk stays at walking speed.
        started = path->PathAround(goal, 2.0f);
    }
    if (!started)
    {
        return WalkStart::No;
    }
    followStep(PChar, tick);
    return WalkStart::Yes;
}

// false: the last mood is still closing (a priced bazaar or /away). Nothing else runs this tick.
auto ensureMood(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick) -> bool
{
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (st.mood == Mood::None || tick >= st.until || st.zone != zone)
    {
        if (!pickMood(bot, packets, PChar, st, tick))
        {
            return false;
        }
    }
    else if (st.away && !PChar->isAway())
    {
        // An empty zone may have dropped the packet. Set it once someone can see it.
        setAway(bot, packets, PChar, true);
    }
    if (st.bazaarOpen && !bot.bazaar)
    {
        // The trip was cleared under the sit. Take the prices down, then the mood may open it again.
        endBazaar(bot, packets, PChar);
        if (st.mood == Mood::Bazaar)
        {
            bot.townBazaar = true;
        }
        st.bazaarOpen = false;
        st.arrived    = false;
        st.goalReady  = false;
        st.point      = -1;
    }
    return true;
}

// Standing still: step off an NPC a real player has walked up to.
auto yieldSpot(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick) -> bool
{
    if (tick < st.yieldUntil || st.walking)
    {
        return false;
    }
    // A clear spot waits too. Otherwise every standing bot scans the zone every tick.
    st.yieldUntil  = tick + kYieldHold;
    const auto npcAt = blockingNpc(PChar);
    if (!npcAt.has_value())
    {
        return false;
    }
    // Stand and step on the same tick. A stand alone let the bazaar sit phase sit straight back down.
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    bool       later = false;
    const auto step  = asideFrom(PChar, *npcAt, later);
    if (!step.has_value())
    {
        if (later)
        {
            st.yieldUntil = tick;
        }
        return true;
    }
    const auto started = startWalk(PChar, *step, tick);
    if (started == WalkStart::Later)
    {
        // The path budget is spent. Try again next tick; this return keeps the sit phase from sitting meanwhile.
        st.yieldUntil = tick;
    }
    if (started == WalkStart::Yes)
    {
        st.walking   = true;
        st.goal      = *step;
        st.goalReady = true;
        st.arrived   = false;
        // The sit follows the step. Otherwise the pricer walks back onto the NPC at run speed.
        if (st.bazaarOpen)
        {
            bot.activitySpot = Place{ PChar->getZone(), *step };
        }
    }
    return true;
}

void finishWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick)
{
    st.walking = false;
    // A step off an NPC is not a new destination. The sit stays where it moved.
    if (st.bazaarOpen)
    {
        st.arrived = true;
        return;
    }
    if (!st.goalReady || distance(PChar->loc.p, st.goal) > 4.0f)
    {
        st.skip      = st.point;
        st.point     = -1;
        st.goalReady = false;
        st.arrived   = false;
        return;
    }
    st.arrived = true;
    if (st.mood == Mood::Walk)
    {
        st.pauseUntil = tick + std::chrono::seconds(xirand::GetRandomNumber<uint32>(30, 301));
        if (!bot.sitting && xirand::GetRandomNumber<uint32>(100) < 35)
        {
            setSitting(bot, packets, true);
        }
    }
    else if (st.mood == Mood::Afk)
    {
        st.pauseUntil = st.until;
        if (!bot.sitting && xirand::GetRandomNumber<uint32>(100) < 50)
        {
            setSitting(bot, packets, true);
        }
    }
    else if (st.mood == Mood::Bazaar && !st.bazaarOpen)
    {
        townBazaarBegin(bot, PChar);
        st.bazaarOpen = true;
    }
}

auto beginWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick) -> bool
{
    if (!st.goalReady)
    {
        if (st.point < 0)
        {
            const uint8 use = st.mood == Mood::Bazaar ? town::kBazaar : st.mood == Mood::Afk ? town::kAfk : town::kWalk;
            st.point        = choosePoint(bot.charId, st.zone, use, st.skip);
            if (st.mood == Mood::Bazaar && st.point < 0)
            {
                // The row is full. Walk or sit instead of stacking on a tile.
                st.mood        = fallbackMood(settingOr<uint32>("bots.TOWN_WALK_PCT", 55), settingOr<uint32>("bots.TOWN_AFK_PCT", 25));
                st.skip        = -1;
                bot.townBazaar = false;
                return true;
            }
            if (st.point < 0)
            {
                st.pauseUntil = tick + std::chrono::seconds(30);
                st.arrived    = true;
                return true;
            }
        }
        position_t goal{};
        const auto snapped = snapPoint(PChar, st.point, goal);
        if (snapped == Snap::Later)
        {
            return true;
        }
        if (snapped == Snap::Miss)
        {
            st.skip  = st.point;
            st.point = -1;
            return true;
        }
        st.goal      = goal;
        st.goalReady = true;
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
        return true;
    }
    // Already on the spot: PathAround would refuse, and the pause or the sit can start.
    if (distance(PChar->loc.p, st.goal) <= kArrive)
    {
        finishWalk(bot, packets, PChar, st, tick);
        return true;
    }
    switch (startWalk(PChar, st.goal, tick))
    {
        case WalkStart::Yes:
            st.walking = true;
            st.arrived = false;
            break;
        case WalkStart::Later:
            break;
        case WalkStart::No:
            st.skip      = st.point;
            st.point     = -1;
            st.goalReady = false;
            break;
    }
    return true;
}

auto runMood(Bot& bot, PacketSystem& packets, CCharEntity* PChar, TownState& st, const timer::time_point tick) -> bool
{
    auto* path = PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr ? PChar->PAI->PathFind.get() : nullptr;
    if (path != nullptr && path->IsFollowingPath())
    {
        followStep(PChar, tick);
        st.walking = true;
        return true;
    }
    if (st.walking)
    {
        finishWalk(bot, packets, PChar, st, tick);
        return true;
    }
    if (st.mood == Mood::Bazaar && st.bazaarOpen)
    {
        if (yieldSpot(bot, packets, PChar, st, tick))
        {
            return true;
        }
        if (!onBazaarSit(bot, packets, PChar, tick))
        {
            endBazaar(bot, packets, PChar);
            st.bazaarOpen = false;
            st.until      = tick;
        }
        return true;
    }
    // An AFK point sets pauseUntil to the mood's end. With no free point it is 30 seconds, then choosePoint runs again.
    if (st.arrived && tick < st.pauseUntil)
    {
        if (yieldSpot(bot, packets, PChar, st, tick))
        {
            return true;
        }
        return true;
    }
    if (st.mood == Mood::Walk && st.arrived && st.pauseUntil != timer::time_point{} && tick >= st.pauseUntil)
    {
        st.arrived    = false;
        st.goalReady  = false;
        st.skip       = st.point;
        st.point      = -1;
        st.pauseUntil = {};
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
            return true;
        }
    }
    return beginWalk(bot, packets, PChar, st, tick);
}

} // namespace

auto townLifeOn() -> bool
{
    return settingOr<bool>("bots.TOWN_LIFE", false);
}

void noteTownWatch(const std::set<xi::ZoneId>& zones)
{
    gWatch = zones;
}

void townRelease(Bot& bot, PacketSystem* packets, CCharEntity* PChar)
{
    if (!hasState(bot.charId) && !bot.townBazaar)
    {
        return;
    }
    auto& st = stateOf(bot.charId);
    clearMood(bot, packets, PChar, st);
}

void townForget(const uint32 charId)
{
    gTown.erase(charId);
}

auto townBazaarYield(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (!bot.townBazaar)
    {
        return true;
    }
    townRelease(bot, &packets, PChar);
    return !bot.townBazaar;
}

void townDropIfBusy(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    // /away on a pool bot with no mood behind it: a crash, or a logout that could not send the packet.
    // The flag is saved with the character, so it comes back at login. Cleared whatever TOWN_LIFE says.
    if (PChar != nullptr && PChar->PAI != nullptr && !hasState(bot.charId) && PChar->isAway() && isPoolChar(bot.charId) &&
        PChar->status == xi::Status::Normal && !charZoning(PChar))
    {
        setAway(bot, packets, PChar, false);
    }
    if (!townLifeOn())
    {
        if (hasState(bot.charId) || bot.townBazaar)
        {
            townRelease(bot, &packets, PChar);
        }
        return;
    }
    if (PChar == nullptr || !townFree(bot, PChar))
    {
        townRelease(bot, &packets, PChar);
    }
}

auto townAfk(const Bot& bot) -> bool
{
    const auto it = gTown.find(bot.charId);
    if (it == gTown.end() || it->second.mood != Mood::Afk)
    {
        return false;
    }
    return timer::now() < it->second.until;
}

void townMinuteLine()
{
    if (!townLifeOn() || gTown.empty())
    {
        return;
    }
    std::map<uint16, std::array<int, 3>> counts;
    const auto                           now = timer::now();
    for (const auto& [id, st] : gTown)
    {
        if (st.mood == Mood::None || now >= st.until)
        {
            continue;
        }
        auto& row = counts[st.zone];
        if (st.mood == Mood::Walk)
        {
            ++row[0];
        }
        else if (st.mood == Mood::Afk)
        {
            ++row[1];
        }
        else if (st.mood == Mood::Bazaar)
        {
            ++row[2];
        }
        (void)id;
    }
    if (counts.empty())
    {
        return;
    }
    std::string line;
    for (const auto& [zone, row] : counts)
    {
        if (!line.empty())
        {
            line += "; ";
        }
        line += fmt::format("{} walk {}, afk {}, bazaar {}", zoneName(static_cast<xi::ZoneId>(zone)), row[0], row[1], row[2]);
    }
    ShowInfoFmt("bots: town life: {}", line);
}

void townAdvance(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (!townLifeOn())
    {
        if (hasState(bot.charId) || bot.townBazaar)
        {
            townRelease(bot, &packets, PChar);
        }
        return;
    }
    if (!townFree(bot, PChar))
    {
        if (hasState(bot.charId) || bot.townBazaar)
        {
            townRelease(bot, &packets, PChar);
        }
        return;
    }
    if (townEventHold(bot))
    {
        townRelease(bot, &packets, PChar);
        return;
    }
    // Nobody is here to see a walk. The mood still expires and is picked again.
    // The idle stand clears any path after this, so the walk is not left half-finished.
    auto& st = stateOf(bot.charId);
    if (!ensureMood(bot, packets, PChar, st, tick))
    {
        return;
    }
    st.walking = false;
}

auto townAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!townLifeOn())
    {
        if (hasState(bot.charId) || bot.townBazaar)
        {
            townRelease(bot, &packets, PChar);
        }
        return false;
    }
    if (!townFree(bot, PChar))
    {
        if (hasState(bot.charId) || bot.townBazaar)
        {
            townRelease(bot, &packets, PChar);
        }
        return false;
    }
    if (townEventHold(bot))
    {
        townRelease(bot, &packets, PChar);
        return false;
    }
    auto& st = stateOf(bot.charId);
    if (!ensureMood(bot, packets, PChar, st, tick))
    {
        // Still closing the last bazaar or /away. Standing is all this tick does.
        return true;
    }
    if (PChar->loc.zone == nullptr || !watched(PChar->getZone()))
    {
        // A path started while someone was here keeps walking after they leave. Stop it.
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath())
        {
            PChar->PAI->PathFind->Clear();
        }
        st.walking = false;
        return true;
    }
    return runMood(bot, packets, PChar, st, tick);
}

} // namespace bots
