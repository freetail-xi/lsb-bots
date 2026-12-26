#pragma once

// JOB TRAVEL: the travel decisions that need no server types. The header compiles alone
// (tests/guide_miss_test.cc, tests/travel_plan_test.cc).
//   1. GUIDE_MISS_SHARED (default false): Survival Guide misses are counted per bot. A zone's guide closes for
//      everyone only after kGuideMissBots different bots missed it inside kGuideMissMs, and the closing expires.
//   2. OUTPOST_AFTER_HOME (default false): an outpost teleporter after one Home Point warp into the porter zone.
//      That pair is the route's two paid hops: no chocobo or ferry after both.
//   3. RIDE_KEEP (default false): a goal change keeps a ferry or airship the bot is already boarding.
//   4. Log only, no switch: the ride ledger (one trip per bot, kept across walks) and the hourly edge census.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::travelplan
{

// ---- 1. GUIDE_MISS_SHARED ----

inline constexpr std::int64_t kGuideMissMs   = 10 * 60 * 1000;
inline constexpr std::size_t  kGuideMissBots = 3;

enum class GuideMiss : std::uint8_t
{
    Known = 0, // this bot's miss is already counted, or the guide is already closed
    Counted,   // a new miss; the guide stays open for the other bots
    Closed,    // this miss closed the guide for everyone, for kGuideMissMs
};

// Per zone: who missed the guide and when. A row is kept for kGuideMissMs whatever zone the bot is in by then (a home
// point skip is dropped when its bot changes zone; a guide is missed on the way out of the zone, so that rule would
// never let three bots add up).
struct GuideMisses
{
    struct Zone
    {
        std::map<std::uint32_t, std::int64_t> by; // bot -> when it missed
        std::int64_t                          closedUntil{};
    };
    std::map<std::uint16_t, Zone> zones;

    // Closed for everyone.
    [[nodiscard]] auto closed(const std::uint16_t zone, const std::int64_t nowMs) const -> bool
    {
        const auto it = zones.find(zone);
        return it != zones.end() && nowMs < it->second.closedUntil;
    }

    // This bot does not try the guide: it is closed for everyone, or the bot's own miss is younger than the window.
    [[nodiscard]] auto skips(const std::uint16_t zone, const std::uint32_t bot, const std::int64_t nowMs) const -> bool
    {
        const auto it = zones.find(zone);
        if (it == zones.end())
        {
            return false;
        }
        if (nowMs < it->second.closedUntil)
        {
            return true;
        }
        const auto row = it->second.by.find(bot);
        return row != it->second.by.end() && nowMs - row->second < kGuideMissMs;
    }

    // Misses still inside the window, for the log line.
    [[nodiscard]] auto fresh(const std::uint16_t zone, const std::int64_t nowMs) const -> std::size_t
    {
        const auto it = zones.find(zone);
        if (it == zones.end())
        {
            return 0;
        }
        std::size_t n = 0;
        for (const auto& [bot, at] : it->second.by)
        {
            static_cast<void>(bot);
            if (nowMs - at < kGuideMissMs)
            {
                ++n;
            }
        }
        return n;
    }

    auto note(const std::uint16_t zone, const std::uint32_t bot, const std::int64_t nowMs) -> GuideMiss
    {
        auto& row = zones[zone];
        std::erase_if(row.by, [&](const auto& miss) { return nowMs - miss.second >= kGuideMissMs; });
        if (nowMs < row.closedUntil || row.by.contains(bot))
        {
            return GuideMiss::Known;
        }
        row.by[bot] = nowMs;
        if (row.by.size() < kGuideMissBots)
        {
            return GuideMiss::Counted;
        }
        row.closedUntil = nowMs + kGuideMissMs;
        return GuideMiss::Closed;
    }
};

// ---- 2. OUTPOST_AFTER_HOME ----

// Whether a search node may offer the outpost teleporter. Layer 0 (no paid warp yet) always may: the old rule.
// Layer 1 (after a paid warp) may only with the switch on, when the hop that entered the node is a Home Point warp
// (so it landed in this zone, the porter's) and nothing else on the way in was a warp, a ride, an exit, a rental or
// a teleporter.
inline auto outpostFromNode(const int layer, const bool hasHomeWarp, const bool hasOtherPaid, const bool on) -> bool
{
    if (layer == 0)
    {
        return true;
    }
    return layer == 1 && on && hasHomeWarp && !hasOtherPaid;
}

// Home Point then the outpost is the route's two paid hops. A chocobo or a ferry after both would be a third.
// The switch off never blocks, and layer 0 never blocks (that outpost is still the old single paid hop).
inline auto blocksThirdPaid(const bool on, const bool layer1, const bool hasHome, const bool hasOutpost) -> bool
{
    return on && layer1 && hasHome && hasOutpost;
}

// ---- 3. RIDE_KEEP ----

struct RideKeep
{
    bool on{};          // bots.RIDE_KEEP
    bool rideCurrent{}; // the walk's current hop is a ferry or an airship (a plan in hand, no search running)
    bool boarded{};     // already aboard: the deck wait handles a goal change there
    bool inDeparture{}; // the bot stands in the ride's departure zone
    bool landsInGoal{}; // the ride lands in the new goal zone
    int  fromLanding{ -1 }; // zone lines from the ride's landing zone to the new goal (-1: no road)
    int  fromHere{ -1 };    // zone lines from the departure zone to the new goal (-1: no road)
};

// The new goal lies across the same ride: it lands there, or the landing is fewer zone lines from the goal than the
// dock is (the test the chocobo and outpost wants use).
inline auto rideLeadsTo(const RideKeep& f) -> bool
{
    if (f.landsInGoal)
    {
        return true;
    }
    return f.fromLanding >= 0 && (f.fromHere < 0 || f.fromLanding < f.fromHere);
}

// A goal change keeps the route through the ride (ticket, dock walk and wait are not started over).
inline auto keepRideOnGoalChange(const RideKeep& f) -> bool
{
    return f.on && f.rideCurrent && !f.boarded && f.inDeparture && rideLeadsTo(f);
}

// A boarded trip lands once the bot is ashore: the ship unloaded (into the walk's goal, or any dock), or the walk
// was dropped after that. Still aboard, the row waits for the unloading so a later deck wait does not open a second.
inline auto rideShouldLand(const bool aboard, const bool ashore) -> bool
{
    return aboard && ashore;
}

// FERRY_RIDE_FIX (default false). A ferry or airship voyage zone has no zone line, so the party meet's partyWalkOk
// is false there and the meet ended the walk (dropPartyRoute) on the zone change into the ship, before the ride hop
// could board (41.5.76: boarded 0 / landed 0 for days). On: on a voyage zone the meet keeps driving routeToZone, which
// boards through the ride hop or holds the deck wait until the landing.
inline auto meetWalkOnVoyage(const bool fixOn, const bool onVoyage) -> bool
{
    return fixOn && onVoyage;
}

// FERRY_RIDE_FIX: a walk with an unboarded ride trip that ends while the bot already stands on the voyage zone has
// boarded (the zone change is the boarding). Off: it is left pending as "waiting at the dock" and dropped later.
inline auto rideWalkGoneBoarded(const bool fixOn, const bool unboarded, const bool onVoyage) -> bool
{
    return fixOn && unboarded && onVoyage;
}

// FERRY_RIDE_FIX (SMALLFIX): a bot's session end waits while it is on a voyage zone, then until it has walked off the
// dock it landed on (kOffDockYalms from the landing spot, or kOffDockMs on the dock), never past kShipHoldCapMs after
// the planned end (41.5.79 Wemmiwammu: "session is over" on the Mhaura ferry). The track starts when the end is due.
inline constexpr std::int64_t kShipHoldCapMs = 30LL * 60 * 1000;
inline constexpr std::int64_t kOffDockMs     = 3LL * 60 * 1000;
inline constexpr float        kOffDockYalms  = 20.0F;
// SHIPHOLD: for this long after the landing stamp a settled look moves the landing spot (a server-side jump after
// enterZone, the snap or onZoneIn, is not a walk). The 3-min clock still counts from the first stamp.
inline constexpr std::int64_t kLandSettleMs = 15LL * 1000;

struct ShipTrack
{
    bool          rode{};     // seen on a voyage zone since the end was due
    std::int64_t  landedMs{}; // first look ashore after that, 0 not yet
    std::uint16_t landZone{};
    float         x{}, y{}, z{}; // where it stood on that look (the dock)
    bool          said{};        // the "held: on the ship" line went out
    std::int64_t  lastLookMs{};  // SHIPHOLD3: the last sessionShipHeld look (log only: a gap means the bot was not free)
};

// SHIPHOLD: a look counts for the landing only when settled: not mid-zone (loc.zone null, Disappear/Shutdown) and not at
// the zone origin, where a ferry drops a bot before enterZone moves it (Ship_bound_for_Selbina setPos 0,0,0).
inline auto settledLook(const bool zoning, const float x, const float z) -> bool
{
    return !zoning && (x != 0.0F || z != 0.0F);
}

// An unsettled look (settled false) neither starts the landing nor moves it.
inline auto stepShipTrack(const ShipTrack& prior, const bool onShip, const std::uint16_t zone, const float x, const float y, const float z,
                          const std::int64_t nowMs, const bool settled = true) -> ShipTrack
{
    ShipTrack t = prior;
    if (onShip)
    {
        t.rode     = true;
        t.landedMs = 0;
        return t;
    }
    if (!t.rode || !settled)
    {
        return t;
    }
    if (t.landedMs == 0)
    {
        t.landedMs = nowMs > 0 ? nowMs : 1;
    }
    else if (nowMs - t.landedMs >= kLandSettleMs)
    {
        return t;
    }
    t.landZone = zone;
    t.x        = x;
    t.y        = y;
    t.z        = z;
    return t;
}

// SHIPHOLD2: the last ride ashore, stamped on the voyage-zone -> land zone change, whatever the session end.
struct LandStamp
{
    std::int64_t  ms{}; // 0 none
    std::uint16_t zone{};
    float         x{}, y{}, z{};
};

// A track that has not seen a ride is seeded from a landing less than kOffDockMs old (41.5.83 Popolato: the end came
// due 41 s after the landing, so the track never saw the ship). An origin stamp seeds the ride only.
inline auto seedShipTrack(const ShipTrack& prior, const LandStamp& land, const std::int64_t nowMs) -> ShipTrack
{
    if (prior.rode || land.ms <= 0 || nowMs - land.ms >= kOffDockMs)
    {
        return prior;
    }
    ShipTrack t = prior;
    t.rode      = true;
    if (settledLook(false, land.x, land.z))
    {
        t.landedMs = land.ms;
        t.landZone = land.zone;
        t.x        = land.x;
        t.y        = land.y;
        t.z        = land.z;
    }
    return t;
}

// True: the session end waits this look. Off, past the cap, or never aboard since the end was due: false (as before).
inline auto shipEndHeld(const bool fixOn, const ShipTrack& t, const bool onShip, const std::uint16_t zone, const float x, const float y, const float z,
                        const std::int64_t pastEndMs, const std::int64_t nowMs) -> bool
{
    if (!fixOn || pastEndMs >= kShipHoldCapMs)
    {
        return false;
    }
    if (onShip)
    {
        return true;
    }
    // SHIPHOLD: rode, no settled look ashore yet (mid-zone or at the origin): wait for the landing spot.
    if (t.rode && t.landedMs <= 0)
    {
        return true;
    }
    if (t.landedMs <= 0 || zone != t.landZone || nowMs - t.landedMs >= kOffDockMs)
    {
        return false;
    }
    const float dx = x - t.x;
    const float dy = y - t.y;
    const float dz = z - t.z;
    return dx * dx + dy * dy + dz * dz < kOffDockYalms * kOffDockYalms;
}

// SHIPHOLD: why a held end after a ride was let go (log only). Call when shipEndHeld is false and t.rode.
enum class ShipRelease : std::uint8_t
{
    Cap,
    OffDock,
    DockTime,
    ZoneChange,
};

inline auto shipReleaseWhy(const ShipTrack& t, const std::uint16_t zone, const std::int64_t pastEndMs, const std::int64_t nowMs) -> ShipRelease
{
    if (pastEndMs >= kShipHoldCapMs || t.landedMs <= 0)
    {
        return ShipRelease::Cap;
    }
    // SHIPHOLD3: 3 min ashore already ends it, whatever the zone (41.5.84 Ranelin read "zone change" after 775 s).
    if (nowMs - t.landedMs >= kOffDockMs)
    {
        return ShipRelease::DockTime;
    }
    return zone != t.landZone ? ShipRelease::ZoneChange : ShipRelease::OffDock;
}

// "off the dock 25 y" / "3 min on the dock" / "zone change" / "cap", then " (t s after landing)" when it landed, and
// ", last look N s before" when the previous look is more than kLandSettleMs old (the bot was not free in between).
inline auto shipReleaseText(const ShipRelease why, const float yalms, const std::int64_t sinceLandMs, const std::int64_t gapMs = -1) -> std::string
{
    std::string out;
    switch (why)
    {
        case ShipRelease::OffDock:
            out = "off the dock " + std::to_string(static_cast<int>(yalms)) + " y";
            break;
        case ShipRelease::DockTime:
            out = "3 min on the dock";
            break;
        case ShipRelease::ZoneChange:
            out = "zone change";
            break;
        case ShipRelease::Cap:
            out = "cap";
            break;
    }
    out += sinceLandMs >= 0 ? " (" + std::to_string(sinceLandMs / 1000) + " s after landing" : " (not landed";
    if (gapMs > kLandSettleMs)
    {
        out += ", last look " + std::to_string(gapMs / 1000) + " s before";
    }
    out += ")";
    return out;
}

// ---- 4a. The ride ledger (log only) ----
//
// A walk is replaced on every goal change and erased by its caller, so "planned" used to count the same ferry again
// for each new walk and nothing said where a trip ended. The ledger keeps one trip per bot across walks: it starts
// when a plan with a ride is installed, steps through the stages below, and ends on the landing. A walk that ends
// before boarding leaves the trip pending: a next plan with the same ride goes on with it (not a drop, not counted
// again), any other plan, or kRidePendMs without one, drops it with one line that says why.

inline constexpr std::uint8_t kNoRide      = 0xFF;
inline constexpr std::int64_t kRidePendMs  = 5 * 60 * 1000;
inline constexpr std::int64_t kRideStaleMs = 2 * 60 * 60 * 1000;

enum class RideStage : std::uint8_t
{
    Planned = 0, // a plan with the ride is installed
    Departure,   // the ride hop is current: the bot is in the departure zone
    Ticket,      // the ticket is in hand (bought or held), or the ride needs none
    Waiting,     // standing at the dock
    Boarded,     // on the voyage zone
};

inline auto rideStageText(const RideStage stage) -> std::string_view
{
    switch (stage)
    {
        case RideStage::Planned:
            return "on the way to the departure zone";
        case RideStage::Departure:
            return "in the departure zone, no ticket yet";
        case RideStage::Ticket:
            return "ticket in hand, walking to the dock";
        case RideStage::Waiting:
            return "waiting at the dock";
        case RideStage::Boarded:
            return "aboard";
    }
    return "?";
}

// One hour of the funnel. Each trip counts once per stage it passes, so planned >= departure >= ... for one trip.
// boarded includes deck; a deck crossing with no trip in the ledger is boarded without being planned.
struct RideHour
{
    std::int64_t planned{};
    std::int64_t departure{};
    std::int64_t ticket{};
    std::int64_t bought{};
    std::int64_t waiting{};
    std::int64_t boarded{};
    std::int64_t deck{};
    std::int64_t landed{};
    std::int64_t dropped{};
    std::int64_t kept{}; // plans that took up a pending trip's ride again
};

struct RideTrip
{
    std::uint8_t ride{ kNoRide };
    RideStage    stage{ RideStage::Planned };
    bool         bought{};
    bool         pending{}; // the walk that held the ride ended; the next plan, or kRidePendMs, decides
    std::int64_t pendingMs{};
    std::int64_t touchedMs{};
    std::string  name;
    std::string  trip; // the plan that holds it: "<label> toward <goal>"
    std::string  why;  // why that walk ended
};

// One "drops the <ride> (<text>)" line.
struct RideDrop
{
    std::uint8_t ride{ kNoRide };
    std::string  name;
    std::string  text;
};

struct RideLedger
{
    std::map<std::uint32_t, RideTrip> trips;
    RideHour                          hour;

    // Steps the trip up to `stage`, counting each stage it passes.
    void reach(RideTrip& trip, const RideStage stage)
    {
        while (trip.stage < stage)
        {
            trip.stage = static_cast<RideStage>(static_cast<std::uint8_t>(trip.stage) + 1);
            switch (trip.stage)
            {
                case RideStage::Planned:
                    break;
                case RideStage::Departure:
                    ++hour.departure;
                    break;
                case RideStage::Ticket:
                    ++hour.ticket;
                    break;
                case RideStage::Waiting:
                    ++hour.waiting;
                    break;
                case RideStage::Boarded:
                    ++hour.boarded;
                    break;
            }
        }
    }

    // sinceMs < 0: the walk had not ended (the plan itself changed). next empty: no plan followed (the sweep).
    [[nodiscard]] static auto dropOf(const RideTrip& trip, const std::string_view why, const std::int64_t sinceMs, const std::string_view next) -> RideDrop
    {
        RideDrop out;
        out.ride = trip.ride;
        out.name = trip.name;
        out.text = std::string(why.empty() ? std::string_view("walk ended") : why);
        if (!trip.trip.empty())
        {
            out.text += "; trip " + trip.trip;
        }
        out.text += "; reached: " + std::string(rideStageText(trip.stage));
        if (next.empty())
        {
            out.text += "; no plan with it for " + std::to_string(sinceMs < 0 ? 0 : sinceMs / 1000) + " s";
            return out;
        }
        if (sinceMs >= 0)
        {
            out.text += "; " + std::to_string(sinceMs / 1000) + " s ago";
        }
        out.text += "; next plan: " + std::string(next);
        return out;
    }

    // A new trip. Counted as planned.
    auto open(const std::uint32_t bot, const std::string_view name, const std::uint8_t ride, const std::string_view trip, const std::int64_t nowMs) -> RideTrip&
    {
        auto& row     = trips[bot];
        row           = RideTrip{};
        row.ride      = ride;
        row.name      = std::string(name);
        row.trip      = std::string(trip);
        row.touchedMs = nowMs;
        ++hour.planned;
        return row;
    }

    // The bot's trip for this ride that has not boarded yet. A stage seen with no such trip starts one.
    auto own(const std::uint32_t bot, const std::string_view name, const std::uint8_t ride, const std::int64_t nowMs) -> RideTrip&
    {
        const auto it = trips.find(bot);
        if (it == trips.end() || it->second.ride != ride || it->second.stage >= RideStage::Boarded)
        {
            return open(bot, name, ride, {}, nowMs);
        }
        it->second.touchedMs = nowMs;
        it->second.pending   = false;
        return it->second;
    }

    // A plan was installed for this bot. hasRide: it holds a ferry or an airship (`ride` is the first one).
    // An open trip for the same ride goes on: no drop, and it is not counted as planned again. Any other plan ends
    // a trip that had not boarded: the returned drop is its one log line. A boarded trip waits for its landing.
    auto plan(const std::uint32_t bot, const std::string_view name, const bool hasRide, const std::uint8_t ride, const std::string_view trip,
              const std::int64_t nowMs) -> std::optional<RideDrop>
    {
        std::optional<RideDrop> drop;
        if (const auto it = trips.find(bot); it != trips.end())
        {
            auto&      row    = it->second;
            const bool aboard = row.stage >= RideStage::Boarded;
            if (!aboard && hasRide && row.ride == ride)
            {
                if (row.pending)
                {
                    ++hour.kept;
                }
                row.pending   = false;
                row.why.clear();
                row.trip      = std::string(trip);
                row.touchedMs = nowMs;
                if (!name.empty())
                {
                    row.name = std::string(name);
                }
                return drop;
            }
            if (aboard)
            {
                // Any plan while boarded waits for the landing. Replacing the row here would lose that count.
                row.touchedMs = nowMs;
                return drop;
            }
            drop = dropOf(row, row.pending ? std::string_view(row.why) : std::string_view("plan changed"), row.pending ? nowMs - row.pendingMs : -1,
                          trip.empty() ? std::string_view("?") : trip);
            ++hour.dropped;
            trips.erase(it);
        }
        if (hasRide)
        {
            open(bot, name, ride, trip, nowMs);
        }
        return drop;
    }

    // The bot holds a trip that has not boarded and whose walk is still alive.
    [[nodiscard]] auto unboarded(const std::uint32_t bot) const -> bool
    {
        const auto it = trips.find(bot);
        return it != trips.end() && !it->second.pending && it->second.stage < RideStage::Boarded;
    }

    // The walk that held the ride ended, or its plan was dropped, before boarding. The first reason is kept.
    void walkEnded(const std::uint32_t bot, const std::string_view why, const std::int64_t nowMs)
    {
        const auto it = trips.find(bot);
        if (it == trips.end() || it->second.pending || it->second.stage >= RideStage::Boarded)
        {
            return;
        }
        it->second.pending   = true;
        it->second.pendingMs = nowMs;
        it->second.touchedMs = nowMs;
        it->second.why       = std::string(why);
    }

    // The ride hop is current. boughtNow: the ticket was bought on this visit (not held from before).
    void stage(const std::uint32_t bot, const std::string_view name, const std::uint8_t ride, const RideStage stage, const bool boughtNow,
               const std::int64_t nowMs)
    {
        auto& row = own(bot, name, ride, nowMs);
        reach(row, stage < RideStage::Boarded ? stage : RideStage::Waiting);
        if (boughtNow && !row.bought)
        {
            row.bought = true;
            ++hour.bought;
        }
    }

    // Aboard through the ride hop. True when this boarding is newly counted (a deck crossing may have counted it).
    auto board(const std::uint32_t bot, const std::string_view name, const std::uint8_t ride, const std::int64_t nowMs) -> bool
    {
        if (const auto it = trips.find(bot); it != trips.end() && it->second.stage >= RideStage::Boarded)
        {
            it->second.touchedMs = nowMs;
            return false;
        }
        reach(own(bot, name, ride, nowMs), RideStage::Boarded);
        return true;
    }

    // On a voyage zone with no ride hop current (the walk was replaced or its plan dropped as the ship came in).
    // True when this crossing is newly counted as boarded.
    auto deck(const std::uint32_t bot, const std::string_view name, const std::int64_t nowMs) -> bool
    {
        const auto it = trips.find(bot);
        if (it != trips.end() && it->second.stage >= RideStage::Boarded)
        {
            it->second.touchedMs = nowMs;
            return false;
        }
        ++hour.deck;
        if (it != trips.end())
        {
            it->second.pending   = false;
            it->second.touchedMs = nowMs;
            reach(it->second, RideStage::Boarded);
            return true;
        }
        auto& row     = trips[bot];
        row           = RideTrip{};
        row.name      = std::string(name);
        row.stage     = RideStage::Boarded;
        row.touchedMs = nowMs;
        ++hour.boarded;
        return true;
    }

    // The bot is back on land. True when a boarded trip ended here.
    auto land(const std::uint32_t bot) -> bool
    {
        const auto it = trips.find(bot);
        if (it == trips.end() || it->second.stage < RideStage::Boarded)
        {
            return false;
        }
        ++hour.landed;
        trips.erase(it);
        return true;
    }

    // The bot holds a boarded trip (aboard, waiting for the landing).
    [[nodiscard]] auto aboard(const std::uint32_t bot) const -> bool
    {
        const auto it = trips.find(bot);
        return it != trips.end() && it->second.stage >= RideStage::Boarded;
    }

    // A boarded trip that is not a landing: a death homepoint, or the character is already gone. Not counted.
    void discardAboard(const std::uint32_t bot)
    {
        const auto it = trips.find(bot);
        if (it == trips.end() || it->second.stage < RideStage::Boarded)
        {
            return;
        }
        trips.erase(it);
    }

    // Logout or a cross-map handoff. An unboarded trip ends now, as that, and is not left for the next plan to keep
    // or drop. A boarded trip is forgotten: the bot left the map, it did not land.
    auto leave(const std::uint32_t bot, const std::string_view why) -> std::optional<RideDrop>
    {
        const auto it = trips.find(bot);
        if (it == trips.end())
        {
            return std::nullopt;
        }
        if (it->second.stage >= RideStage::Boarded)
        {
            trips.erase(it);
            return std::nullopt;
        }
        RideDrop out;
        out.ride = it->second.ride;
        out.name = it->second.name;
        if (why.empty())
        {
            out.text = "logout or handoff";
        }
        else
        {
            out.text = std::string(why);
        }
        if (!it->second.trip.empty())
        {
            out.text += "; trip " + it->second.trip;
        }
        out.text += "; reached: ";
        out.text += rideStageText(it->second.stage);
        ++hour.dropped;
        trips.erase(it);
        return out;
    }

    // Once a minute. A pending trip no plan took up for kRidePendMs is dropped (one line). A row nothing touched for
    // kRideStaleMs (a logout aboard) is forgotten.
    auto sweep(const std::int64_t nowMs) -> std::vector<RideDrop>
    {
        std::vector<RideDrop> out;
        for (auto it = trips.begin(); it != trips.end();)
        {
            const auto& row = it->second;
            if (row.pending && row.stage < RideStage::Boarded && nowMs - row.pendingMs >= kRidePendMs)
            {
                out.push_back(dropOf(row, row.why, nowMs - row.pendingMs, {}));
                ++hour.dropped;
                it = trips.erase(it);
                continue;
            }
            if (nowMs - row.touchedMs >= kRideStaleMs)
            {
                it = trips.erase(it);
                continue;
            }
            ++it;
        }
        return out;
    }

    auto takeHour() -> RideHour
    {
        return std::exchange(hour, RideHour{});
    }
};

// ---- 4b. The hourly edge census (log only) ----

enum class EdgeKind : std::uint8_t
{
    Home = 0,
    Guide,
    Spell,
    Outpost,
    Chocobo,
    Ride,
    Count,
};

inline constexpr std::size_t kEdgeKinds = static_cast<std::size_t>(EdgeKind::Count);

inline auto edgeName(const EdgeKind kind) -> std::string_view
{
    switch (kind)
    {
        case EdgeKind::Home:
            return "home point";
        case EdgeKind::Guide:
            return "survival guide";
        case EdgeKind::Spell:
            return "warp spell";
        case EdgeKind::Outpost:
            return "outpost";
        case EdgeKind::Chocobo:
            return "chocobo";
        case EdgeKind::Ride:
            return "ferry/airship";
        case EdgeKind::Count:
            break;
    }
    return "?";
}

inline auto edgeBit(const EdgeKind kind) -> std::uint8_t
{
    return kind < EdgeKind::Count ? static_cast<std::uint8_t>(1u << static_cast<unsigned>(kind)) : static_cast<std::uint8_t>(0);
}

// Per kind: edges the planner priced into a search, installed plans whose search priced at least one, and installed
// plans that use one. "Priced but never won" is a price problem; "never priced" is a gate (unlock, level, gil, layer).
struct EdgeCensus
{
    std::array<std::int64_t, kEdgeKinds> edges{};
    std::array<std::int64_t, kEdgeKinds> offered{};
    std::array<std::int64_t, kEdgeKinds> won{};
    std::int64_t                         plans{};

    void offer(const EdgeKind kind)
    {
        if (kind < EdgeKind::Count)
        {
            ++edges[static_cast<std::size_t>(kind)];
        }
    }

    // One installed plan. offeredMask: edgeBit of every kind its search priced. wonMask: every kind in its hops.
    void plan(const std::uint8_t offeredMask, const std::uint8_t wonMask)
    {
        ++plans;
        for (std::size_t i = 0; i < kEdgeKinds; ++i)
        {
            const auto bit = static_cast<std::uint8_t>(1u << i);
            if ((offeredMask & bit) != 0)
            {
                ++offered[i];
            }
            if ((wonMask & bit) != 0)
            {
                ++won[i];
            }
        }
    }

    [[nodiscard]] auto line() const -> std::string
    {
        std::string text = std::to_string(plans) + " plans";
        for (std::size_t i = 0; i < kEdgeKinds; ++i)
        {
            text += i == 0 ? "; " : ", ";
            text += std::string(edgeName(static_cast<EdgeKind>(i))) + " " + std::to_string(edges[i]) + "/" + std::to_string(offered[i]) + "/" +
                    std::to_string(won[i]);
        }
        text += " (edges priced / plans offered one / plans that took one)";
        return text;
    }

    auto take() -> std::string
    {
        auto text = line();
        *this     = EdgeCensus{};
        return text;
    }
};

} // namespace bots::travelplan
