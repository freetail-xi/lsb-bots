// KAZHAM_RIDE (default false). Two things, both needed before a bot party can camp in Yuhtunga Jungle:
// 1. The sea guard. Holding the Kazham airship pass used to turn "stand and wait" into an instant travel() over the sea.
//    A bot this feature gave the pass to is marked (char var kMark) and is never moved across the sea by travel(), a map
//    handoff or a login placement again, whether the switch is on or off. Another holder is guarded only while it is on,
//    and only on the moves the pass causes.
// 2. The round trip. One bot at a time rides Port Jeuno -> Kazham, walks to Yuhtunga G-6, and comes home the same way.
// No server types, so tests/kazham_ride_test.cc compiles with -I. only.
#pragma once

#include <array>
#include <cstdint>
#include <string_view>

namespace bots::kazhamride
{

inline constexpr const char* kMark  = "bot-kazham-pass"; // char var: this feature granted the pass
inline constexpr const char* kLabel = "kazham";          // the trip's route label: a closed trip, no warps, no instant hop

inline constexpr std::uint16_t kPortJeuno = 246;
inline constexpr std::uint16_t kAirship   = 226;
inline constexpr std::uint16_t kKazham    = 250;
inline constexpr std::uint16_t kYuhtunga  = 123;

// Elshimo. No zone line reaches Quon or Mindartia. The Kazham airship is the bridge.
inline constexpr std::array<std::uint16_t, 11> kElshimo{ 123, 124, 159, 160, 163, 176, 205, 207, 211, 250, 252 };

inline constexpr auto elshimo(const std::uint16_t zone) -> bool
{
    for (const auto one : kElshimo)
    {
        if (one == zone)
        {
            return true;
        }
    }
    return false;
}

enum class Side : std::uint8_t
{
    Mainland,
    Elshimo,
    Aboard, // the Kazham airship: leaving it by anything but its own arrival is a sea jump too
};

inline constexpr auto sideOf(const std::uint16_t zone) -> Side
{
    if (zone == kAirship)
    {
        return Side::Aboard;
    }
    return elshimo(zone) ? Side::Elshimo : Side::Mainland;
}

inline constexpr auto seaCrossing(const std::uint16_t from, const std::uint16_t to) -> bool
{
    return sideOf(from) != sideOf(to);
}

// travel() callers that cross with or without the pass. Only a marked bot is refused there.
inline constexpr auto passFree(const std::string_view source) -> bool
{
    return source == "home" || source == "starter" || source == "balance" || source == "filler" || source == "subhelp" || source == "harem" ||
           source == "bst" || source == "crafter" || source == "dynamis" || source == "login";
}

// The one rule for every instant move. marked: kMark is set. holds: the pass is held.
inline constexpr auto refuses(const std::uint16_t from, const std::uint16_t to, const bool marked, const bool holds, const bool switchOn,
                              const std::string_view source) -> bool
{
    if (!seaCrossing(from, to))
    {
        return false;
    }
    return marked || (switchOn && holds && !passFree(source));
}

struct Spot
{
    float x{};
    float y{};
    float z{};
};

// Where a player boards. The zones' `dock` point (what kRides stands at) is the middle of the ship itself, where the navmesh
// has a hole or an island. A player waits on the pier, and once the ship is in, walks through its gate onto the deck.
// The deck is one yalm above the ship's point, and the boarding box is that deck.
//   Kazham: ship (-4, -3.497, 32.125), gate _6ys at z 16.1, box z 16.0 to 48.3, pier at the landing spot (z 14).
//   Port Jeuno: ship (-4, 10.45, 117), gate _6uv at x -20.9, box x -20.1 to 12.1, pier at the landing spot (x -24).
// Each deck point keeps the route's 4 yalms (kLineStand) inside the box on every side.
struct Berth
{
    Spot wait{};  // on the pier, outside the box
    Spot board{}; // on the deck, inside it
};

inline constexpr float kStandSlack = 4.0f;

// Seconds into the ship's cycle that a rider spends on the deck. The server boards on the tick at or after departAt, so the
// rider stays a little past it: turning back on that very second could walk it out of the box before a slow tick.
inline constexpr std::uint32_t kDeckStaySec = 5;

inline constexpr auto deckTime(const std::uint32_t into, const std::uint32_t dockStart, const std::uint32_t departAt) -> bool
{
    return into >= dockStart && into < departAt + kDeckStaySec;
}

inline constexpr auto berthOf(const std::uint16_t from) -> Berth
{
    if (from == kKazham)
    {
        return { { -4.0f, -3.0f, 14.0f }, { -3.0f, -2.5f, 24.0f } };
    }
    return { { -24.0f, 12.0f, 116.0f }, { -12.0f, 11.45f, 118.0f } };
}

// Port Jeuno's way to the Kazham pier is a paid door: _6u8 "Departures Exit" at (-13, 6.45, 57.8). With the pass and 200 gil
// it plays event 37, which takes the player through; the script then charges 200 gil if they stand at z 58 to 61. A bot
// has no client to be taken, so it walks through while the event is open, and ends the event on the far side.
inline constexpr const char*   kGate      = "_6u8";
inline constexpr std::uint16_t kGateEvent = 37;
inline constexpr std::uint32_t kGateGil   = 200;
inline constexpr float         kGateZ     = 57.8f;
inline constexpr Spot          kGateStand{ -13.0f, 8.0f, 55.5f };
inline constexpr Spot          kGateInside{ -13.0f, 8.0f, 59.5f };
inline constexpr int           kGateTries = 5;

// Standing where the script charges.
inline constexpr auto gatePays(const float z) -> bool
{
    return z >= 58.2f && z <= 60.8f;
}

// Already on the Kazham pier. The floor under it (y 4) and the San d'Oria pier (x -60 and beyond) are not it.
inline constexpr auto pastGate(const float x, const float y, const float z) -> bool
{
    return z >= 58.0f && y > 7.0f && x > -40.0f && x < 20.0f;
}

// Every walk of the trip that has to exist before a bot is sent, from the zones' own landing points.
struct Leg
{
    std::uint16_t zone{};
    const char*   name{};
    Spot          from{};
    Spot          to{};
};

inline constexpr std::array<Leg, 9> kLegs{ {
    { kPortJeuno, "Lower Jeuno line to the departures door", { -150.73f, -3.9f, -19.9f }, kGateStand },
    { kPortJeuno, "through the departures door", kGateStand, kGateInside },
    { kPortJeuno, "departures door to the pier", kGateInside, berthOf(kPortJeuno).wait },
    { kPortJeuno, "pier to the deck", berthOf(kPortJeuno).wait, berthOf(kPortJeuno).board },
    { kKazham, "landing to the Yuhtunga gate", berthOf(kKazham).wait, { -49.5f, -10.2f, -110.0f } },
    { kKazham, "Yuhtunga gate to the pier", { -52.0f, -11.66f, -106.25f }, berthOf(kKazham).wait },
    { kKazham, "pier to the deck", berthOf(kKazham).wait, berthOf(kKazham).board },
    { kYuhtunga, "Kazham gate to G-6", { -239.66f, -1.58f, 528.07f }, { -221.0f, 0.2f, 405.0f } },
    { kYuhtunga, "G-6 to the Kazham gate", { -221.0f, 0.2f, 405.0f }, { -241.0f, -1.5f, 529.0f } },
} };

// Yuhtunga G-6: the middle of spawn region n_11 (two Mandragoras, one Goblin Smithy), 125 yalms from the Kazham line.
inline constexpr float kCampX    = -221.0f;
inline constexpr float kCampY    = 0.2f;
inline constexpr float kCampZ    = 405.0f;
inline constexpr float kCampNear = 6.0f;

// Mobs only start a fight on their own while they still give experience. The Smithies by the camp reach 37, which gives
// none from level 53 (tests/base_exp_table.h).
inline constexpr int kSmithyTop = 37;
inline constexpr int kMinLevel  = 53;
inline constexpr int kMaxHops   = 3; // zone lines to Port Jeuno at the start

enum class Stage : std::uint8_t
{
    ToDock,     // on foot to Port Jeuno
    Board,      // walk into the berth and wait for the ship
    VoyageOut,
    ToCamp,     // Kazham dock to G-6
    Stay,
    HomeWalk,   // from anywhere in Elshimo to Kazham
    HomeBoard,  // in Kazham: walk to the berth and wait
    VoyageHome,
    Done,
};

inline constexpr auto stageText(const Stage stage) -> const char*
{
    switch (stage)
    {
        case Stage::ToDock: return "walk to Port Jeuno";
        case Stage::Board: return "Port Jeuno berth and wait";
        case Stage::VoyageOut: return "airship to Kazham";
        case Stage::ToCamp: return "walk to Yuhtunga G-6";
        case Stage::Stay: return "stay at G-6";
        case Stage::HomeWalk: return "walk back to Kazham";
        case Stage::HomeBoard: return "Kazham berth and wait";
        case Stage::VoyageHome: return "airship to Port Jeuno";
        case Stage::Done: return "done";
    }
    return "";
}

inline constexpr auto goingHome(const Stage stage) -> bool
{
    return stage == Stage::HomeWalk || stage == Stage::HomeBoard || stage == Stage::VoyageHome;
}

inline constexpr std::int64_t kMinute = 60'000;

// The ship leaves every 864 s: a Board limit covers two sailings and the walk through the zone.
inline constexpr auto limitMs(const Stage stage) -> std::int64_t
{
    switch (stage)
    {
        case Stage::ToDock: return 40 * kMinute;
        case Stage::Board: return 35 * kMinute;
        case Stage::VoyageOut: return 10 * kMinute;
        case Stage::ToCamp: return 25 * kMinute;
        case Stage::Stay: return 3 * kMinute;
        default: return 0; // home has no end: kScrollAfterMs opens the last resort
    }
}

inline constexpr std::uint16_t kInstantWarp = 4181; // Scroll of Instant Warp: to the user's home point

// The bag purge keeps the trip's last way home. After the trip it is loot like any other.
inline constexpr auto keepsScroll(const std::uint16_t item, const bool onTrip) -> bool
{
    return onTrip && item == kInstantWarp;
}

inline constexpr std::int64_t kScrollAfterMs = 60 * kMinute; // the dock route home has failed this long

struct Trip
{
    Stage        stage{ Stage::ToDock };
    std::int64_t stageMs{}; // when this stage began
    std::int64_t startMs{};
    std::int64_t homeMs{};  // when the way home began; 0 not yet
    const char*  failed{};  // why the trip did not go as planned; null while it has
};

struct Facts
{
    std::uint16_t zone{};
    bool          atCamp{};
    bool          switchOn{ true };
    std::int64_t  nowMs{};
};

// One look. A caller compares the stage before and after; Done ends the trip.
inline constexpr auto step(Trip trip, const Facts& facts) -> Trip
{
    const auto side = sideOf(facts.zone);
    const auto go   = [&](const Stage next)
    {
        if (goingHome(next) && trip.homeMs == 0)
        {
            trip.homeMs = facts.nowMs;
        }
        trip.stage   = next;
        trip.stageMs = facts.nowMs;
    };
    const auto fail = [&](const char* why)
    {
        if (trip.failed == nullptr)
        {
            trip.failed = why;
        }
    };
    if (goingHome(trip.stage) && trip.homeMs == 0)
    {
        trip.homeMs = facts.nowMs;
    }
    const bool late = limitMs(trip.stage) > 0 && facts.nowMs - trip.stageMs >= limitMs(trip.stage);

    switch (trip.stage)
    {
        case Stage::ToDock:
        case Stage::Board:
            if (side == Side::Aboard)
            {
                go(Stage::VoyageOut);
            }
            else if (side == Side::Elshimo)
            {
                go(Stage::ToCamp);
            }
            else if (!facts.switchOn)
            {
                fail("KAZHAM_RIDE turned off");
                go(Stage::Done);
            }
            else if (late)
            {
                fail(trip.stage == Stage::ToDock ? "did not reach Port Jeuno in time" : "no boarding in two sailings");
                go(Stage::Done);
            }
            else if (trip.stage == Stage::ToDock && facts.zone == kPortJeuno)
            {
                go(Stage::Board);
            }
            break;
        case Stage::VoyageOut:
            if (side == Side::Elshimo)
            {
                go(facts.switchOn && trip.failed == nullptr ? Stage::ToCamp : Stage::HomeWalk);
            }
            else if (side == Side::Mainland)
            {
                fail("off the ship on the mainland");
                go(Stage::Done);
            }
            else if (late)
            {
                fail("the voyage did not end in time"); // still aboard: only the ship can land it
            }
            break;
        case Stage::ToCamp:
        case Stage::Stay:
            if (side == Side::Mainland)
            {
                fail("back on the mainland without the ship (a death or a warp)");
                go(Stage::Done);
            }
            else if (side == Side::Aboard)
            {
                fail("back aboard before G-6");
                go(Stage::VoyageHome);
            }
            else if (!facts.switchOn)
            {
                fail("KAZHAM_RIDE turned off");
                go(Stage::HomeWalk);
            }
            else if (trip.stage == Stage::Stay)
            {
                if (late)
                {
                    go(Stage::HomeWalk);
                }
            }
            else if (facts.atCamp)
            {
                go(Stage::Stay);
            }
            else if (late)
            {
                fail("did not reach G-6 in time");
                go(Stage::HomeWalk);
            }
            break;
        case Stage::HomeWalk:
        case Stage::HomeBoard:
            if (side == Side::Aboard)
            {
                go(Stage::VoyageHome);
            }
            else if (side == Side::Mainland)
            {
                fail("home without the ship (a death or a warp)");
                go(Stage::Done);
            }
            else if (trip.stage == Stage::HomeWalk && facts.zone == kKazham)
            {
                go(Stage::HomeBoard);
            }
            else if (trip.stage == Stage::HomeBoard && facts.zone != kKazham)
            {
                go(Stage::HomeWalk);
            }
            break;
        case Stage::VoyageHome:
            if (side == Side::Mainland)
            {
                if (facts.zone != kPortJeuno)
                {
                    fail("home without the ship (a death or a warp)");
                }
                go(Stage::Done);
            }
            else if (side == Side::Elshimo)
            {
                go(Stage::HomeWalk); // it landed in Kazham: the next ship
            }
            break;
        case Stage::Done:
            break;
    }
    return trip;
}

// The way home of a bot found over the sea with no trip in hand (a restart, a logout, a party that ended).
inline constexpr auto homeTrip(const std::uint16_t zone, const std::int64_t nowMs) -> Trip
{
    Trip trip;
    trip.stage   = sideOf(zone) == Side::Aboard ? Stage::VoyageHome : Stage::HomeWalk;
    trip.stageMs = nowMs;
    trip.startMs = nowMs;
    trip.homeMs  = nowMs;
    trip.failed  = "found over the sea without a trip";
    return trip;
}

// The Instant Warp scroll: over the sea on land, and the dock route has failed for kScrollAfterMs. At once when no ship
// can take the bot (MOVE_SHIPS off, or no pass).
inline constexpr auto scrollDue(const Trip& trip, const std::uint16_t zone, const std::int64_t nowMs, const bool canShip) -> bool
{
    return goingHome(trip.stage) && sideOf(zone) == Side::Elshimo && (!canShip || (trip.homeMs > 0 && nowMs - trip.homeMs >= kScrollAfterMs));
}

// A fight holds the trip only while a mob is really on the bot, and at most kFightMaxMs in a row. Then the trip walks for
// kFightFreeMs whatever is hitting it, so nothing can stop it for good.
inline constexpr std::int64_t kFightMaxMs  = 3 * kMinute;
inline constexpr std::int64_t kFightFreeMs = 1 * kMinute;
inline constexpr std::int64_t kFightCalmMs = 10'000; // a fight that comes back within this is the same fight

struct FightGate
{
    std::int64_t sinceMs{}; // 0: no fight
    std::int64_t lastMs{};  // the last look with a mob on the bot
    std::int64_t freeMs{};  // walking until this
};

struct GateLook
{
    FightGate gate{};
    bool      fights{}; // this tick is the fight's; false: the trip drives
};

inline constexpr auto stepGate(FightGate gate, const bool foe, const std::int64_t nowMs) -> GateLook
{
    if (nowMs < gate.freeMs)
    {
        return { gate, false };
    }
    if (!foe)
    {
        if (gate.sinceMs != 0 && nowMs - gate.lastMs >= kFightCalmMs)
        {
            gate = FightGate{};
        }
        return { gate, false };
    }
    if (gate.sinceMs == 0)
    {
        gate.sinceMs = nowMs;
    }
    gate.lastMs = nowMs;
    if (nowMs - gate.sinceMs >= kFightMaxMs)
    {
        gate = FightGate{ 0, 0, nowMs + kFightFreeMs };
        return { gate, false };
    }
    return { gate, true };
}

inline constexpr int kStopAfterFails = 3; // in a row, then none until the map restarts

// Why no trip may start; null when one may. rides: trips and ways home in this process. overSea: marked bots saved over
// the sea that are not online here (a restart or a logout). hasScroll: the last resort is already in the picked bot's bag.
inline constexpr auto startBlocked(const int rides, const int overSea, const int fails, const bool hasScroll) -> const char*
{
    if (rides > 0)
    {
        return "a bot is on a trip or on its way home";
    }
    if (overSea > 0)
    {
        return "a bot of an earlier trip is offline over the sea";
    }
    if (fails >= kStopAfterFails)
    {
        return "three failed trips in a row";
    }
    return hasScroll ? nullptr : "the picked bot has no Scroll of Instant Warp (bag full, or UNBLOCK_GRANTS off)";
}

// Minutes until the next trip: half an hour after a clean one, two hours after a failed one. Three failures in a row
// stop it until the map restarts (startBlocked).

inline constexpr auto nextTripMs(const bool clean) -> std::int64_t
{
    return (clean ? 30 : 120) * kMinute;
}

} // namespace bots::kazhamride
