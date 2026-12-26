#pragma once

// MISSION_TURNIN_FIRST (default false). FAMWIN item 2: a San d'Oria 1-2 bot holding the Orcish Mail Scales (1112) never
// finished. Goldeth logged in at Southern San d'Oria with the scales and the trade step current; the chocobo licence /
// job unlock runners run before onMission in think, and within a second the Chocobo's Wounds grass farm (534) took the
// bot to Meriphataud (startGausebitFarm also ends a nation walk). The nation trip only restarted 52 min later from
// Sauromugue, a 40+ min walk that the next normal logout cut. With the switch on, a bot whose current nation step is a
// turn-in it already holds (a GuardTrade or an item Npc step, all items in the bag) does not start a licence or
// job-unlock walk or farm; one already running is left alone.
// FAMWIN fix round: the yield holds only while the nation runner can take the turn-in now (a nation trip is set, or
// the mission backoff is over), and at most kGiveUpMs per (bot, step); then it gives up once, logged. Off: unchanged.
// TURNIN2: a start delay (login stagger, cohort grace, a 30 s gap) is not a failure backoff and does not end the yield
// (nationSoon). A party, camp or real-player hold is no yield and does not run the 20 minutes. No give-up while the
// nation trip is set and still moving.
// No server types: tests/turninfirst_test.cc compiles this header alone.

#include <cstdint>
#include <map>

namespace bots::turninfirst
{

inline constexpr std::int64_t kGiveUpMs = 20LL * 60 * 1000;
// The longest start delay: the login stagger (kPoolStartSpread, asserted in bot_mission.cpp).
inline constexpr std::int64_t kStartDelayMs = 120LL * 1000;
// No yield asked for this long: the bot was held, on another trip or in a backoff meanwhile. That time does not count.
inline constexpr std::int64_t kIdleGapMs = 30LL * 1000;
// A set nation trip that has not gained kProgressYalms or a zone for this long is not making progress.
inline constexpr std::int64_t kNoProgressMs  = 10LL * 60 * 1000;
inline constexpr float        kProgressYalms = 20.0f;

// The nation runner may start now, or only a start delay is left. A stopTrip or farm-park wait (failUntilMs) is a
// failure backoff at any length left; so is any other wait longer than a start delay (the hour after a loss).
inline auto nationSoon(const std::int64_t nowMs, const std::int64_t nextMs, const std::int64_t failUntilMs) -> bool
{
    return nowMs >= nextMs || (nowMs >= failUntilMs && nextMs - nowMs <= kStartDelayMs);
}

struct Look
{
    bool on{};          // MISSION_TURNIN_FIRST
    bool nationRuns{};  // goalMissionRuns: the goal lets nation missions run
    bool errandBot{};   // a pool errand or endgame bot (who runs nation missions), not a citizen
    bool turninStep{};  // the next nation fact is a GuardTrade, or an Npc step with items, not a fork leg
    bool holding{};     // every item of that step is in the inventory
    bool ownRunning{};  // the licence / job-unlock runner (or a subjob, limit break, artifact trip) already has the bot
    bool tripSet{};     // a nation trip is set (not job, subjob, limit break, artifact)
    bool backoffOver{}; // nationSoon: onMission may start the trip now, or after a short start delay
    bool held{};        // a party, camp or real player holds the nation trip: onMission cannot take it
};

// The rule without the clock: the licence / job-unlock runner yields this tick so onMission takes the turn-in.
inline auto yields(const Look& l) -> bool
{
    return l.on && l.nationRuns && l.errandBot && l.turninStep && l.holding && !l.ownRunning && !l.held && (l.tripSet || l.backoffOver);
}

// Where the bot stands, for the progress of a nation trip.
struct Spot
{
    bool          tripSet{};
    std::uint16_t zone{};
    float         x{};
    float         z{};
};

// Per bot: the step it is yielding for and for how long it has. Erased at logout (forget).
struct Row
{
    std::uint16_t step{};
    std::int64_t  usedMs{};
    std::int64_t  lastMs{};
    bool          gaveUp{};
    Spot          anchor{};
    std::int64_t  progressMs{};
};

struct Book
{
    std::map<std::uint32_t, Row> bots;
};

enum class Verdict : std::uint8_t
{
    Yield,      // yield, already said
    YieldFirst, // yield, first time for this step: log the "turns in first" line
    GiveUp,     // past kGiveUpMs: no yield, log the give-up line once
    No,         // no yield (given up earlier on this step)
};

// Called only when yields(look) is true. A new step starts its own clock. Only the time between two calls close
// together counts, so a hold in between stops the clock.
inline auto clock(Book& book, const std::uint32_t charId, const std::uint16_t step, const std::int64_t nowMs, const Spot& at) -> Verdict
{
    auto [it, fresh] = book.bots.try_emplace(charId);
    auto& row        = it->second;
    if (fresh || row.step != step)
    {
        row = Row{ step, 0, nowMs, false, at, nowMs };
        return Verdict::YieldFirst;
    }
    if (row.gaveUp)
    {
        return Verdict::No;
    }
    if (const auto gap = nowMs - row.lastMs; gap <= kIdleGapMs)
    {
        row.usedMs += gap;
    }
    row.lastMs    = nowMs;
    const auto dx = at.x - row.anchor.x;
    const auto dz = at.z - row.anchor.z;
    if (at.tripSet != row.anchor.tripSet || at.zone != row.anchor.zone || dx * dx + dz * dz >= kProgressYalms * kProgressYalms)
    {
        row.anchor     = at;
        row.progressMs = nowMs;
    }
    const bool moving = at.tripSet && nowMs - row.progressMs < kNoProgressMs;
    if (row.usedMs >= kGiveUpMs && !moving)
    {
        row.gaveUp = true;
        return Verdict::GiveUp;
    }
    return Verdict::Yield;
}

inline void forget(Book& book, const std::uint32_t charId)
{
    book.bots.erase(charId);
}

} // namespace bots::turninfirst
