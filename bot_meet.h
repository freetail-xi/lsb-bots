//
// Party-meet and no-vendor decisions with no server types.
// tests/meet_test.cc compiles this header on its own.
// bot_ai.cpp and bot_shop.cpp are the callers.
//

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <utility>
#include <vector>

namespace bots
{

// Three failed walks, then the meet gives up. 225ec8d parks it for the hop window;
// MEET_FIX travel()s instead, so the bot does not stay in town.
inline constexpr int kPartyMeetFails = 3;

// MEET_FIX: this long with no hop list in hand, and the meet travel()s.
// The module never refuses a meet on its own clock; this is the only clock, and it moves the bot.
inline constexpr std::int64_t kMeetNoHopSec = 10 * 60;

// MEET_FIX: this long with the reason still "search queue" (the search never got a plan slot),
// and the meet travel()s. The owner wants the bot out of town; the instant move is acceptable.
inline constexpr std::int64_t kMeetQueueSec = 3 * 60;

// One failed party walk (routeToZone returned Failed) under MOVE_PARTY.
enum class MeetFail : std::uint8_t
{
    Retry = 0, // stand out the 60s closed hold and walk again
    HoldDeny,  // a hop deny is recorded: hold the meet until it ends
    Park,      // MEET_FIX off: third failure, hold the meet for MOVE_HOP_MINUTES
    Travel,    // MEET_FIX on: third failure, travel() instead of parking
};

// `fails` counts this failure. Same counting and deny hold as 225ec8d.
// Only the third failure differs: MEET_FIX travels where 225ec8d parked.
inline auto decideMeetFail(const bool meetFix, const bool hopDeny, const int fails) -> MeetFail
{
    if (hopDeny)
    {
        return MeetFail::HoldDeny;
    }
    if (fails < kPartyMeetFails)
    {
        return MeetFail::Retry;
    }
    return meetFix ? MeetFail::Travel : MeetFail::Park;
}

// No-hop clock for one meet assignment. `progress` is a hop list in hand or a voyage under way.
// Wall time since the assignment (meetClockStart) or the last progress. A gap between two visits
// (a fight, a shop trip, a slow think) does not restart it: a2a7dc7 restarted it after 60 s, and
// a bot that was away that long between visits never reached ten minutes. Any search is never
// refused: the answer is true when the meet should travel() instead of standing.
struct MeetHopClock
{
    std::int64_t since{};  // last progress, or when the meet was assigned; 0 is not running
    std::int64_t queued{}; // when the reason became "search queue"; 0 is not in the queue
    std::int64_t held{};   // last fight tick that paused the clocks; 0 is not in a fight
};

// The assignment starts the clock, before the first visit.
inline void meetClockStart(MeetHopClock& clock, const std::int64_t nowSec)
{
    clock       = {};
    clock.since = nowSec > 0 ? nowSec : 1;
}

// A fight on the meet returns before meetWatch, so the clock would keep running and travel().
// The first fight tick keeps the wait so far. Later fight ticks move both clocks forward by
// the gap, so fight time does not count. A clock that was never started stays stopped.
// meetNoHopDue clears the mark, so the quiet time after the fight counts again.
inline void meetHopHold(MeetHopClock& clock, const std::int64_t nowSec)
{
    std::int64_t now = nowSec;
    if (now <= 0)
    {
        now = 1;
    }
    if (clock.held > 0 && now >= clock.held)
    {
        const std::int64_t gap = now - clock.held;
        if (clock.since > 0)
        {
            clock.since += gap;
        }
        if (clock.queued > 0)
        {
            clock.queued += gap;
        }
    }
    if (clock.since > 0 || clock.queued > 0)
    {
        clock.held = now;
    }
}

inline auto meetNoHopDue(MeetHopClock& clock, const std::int64_t nowSec, const bool progress) -> bool
{
    clock.held = 0;
    const std::int64_t now = nowSec > 0 ? nowSec : 1;
    if (progress || clock.since <= 0 || now < clock.since)
    {
        clock.since = now;
        return false;
    }
    return now - clock.since >= kMeetNoHopSec;
}

// True once the reason has been "search queue" for kMeetQueueSec of wall time. Any other reason,
// or none (walking, riding), stops that count; a gap between visits does not.
inline auto meetQueueDue(MeetHopClock& clock, const std::int64_t nowSec, const bool inQueue) -> bool
{
    const std::int64_t now = nowSec > 0 ? nowSec : 1;
    if (!inQueue)
    {
        clock.queued = 0;
        return false;
    }
    if (clock.queued <= 0 || now < clock.queued)
    {
        clock.queued = now;
        return false;
    }
    return now - clock.queued >= kMeetQueueSec;
}

// Why a meet is not walking yet. Logged once per change as "meet waiting: <reason>".
// nullptr: nothing to say (walking, riding, or no search in hand).
inline auto meetWaitWhy(const bool stepping, const bool deck, const bool closedHold, const bool searching, const bool served) -> const char*
{
    if (stepping || deck)
    {
        return nullptr;
    }
    if (closedHold)
    {
        return "closed hold";
    }
    if (searching)
    {
        return served ? "route search" : "search queue";
    }
    return nullptr;
}

// Seconds after the first "no vendor" before that item is asked again.
inline constexpr std::int64_t kNoVendorBackoffSec = 6 * 60 * 60;

// notedAtSec 0 has never been logged. True while now is still inside the 6 hour backoff.
inline auto vendorBackedOff(const std::int64_t notedAtSec, const std::int64_t nowSec) -> bool
{
    if (notedAtSec <= 0 || nowSec < notedAtSec)
    {
        return false;
    }
    return nowSec < notedAtSec + kNoVendorBackoffSec;
}

// The 6 hour skip is part of MEET_FIX. Off keeps asking every shop slot.
// A craft-rank or nation-rank change clears the note: the shelf that was closed may be open.
inline auto vendorRankChanged(const std::int64_t seenCraft, const std::int64_t seenNation, const std::int64_t craft, const std::int64_t nation) -> bool
{
    return seenCraft != craft || seenNation != nation;
}

// All three conquest places. Banish is stocked from the vendor's nation, not the buyer's.
// A nation that stays third still changes this word when the tie breaks and another nation leaves third.
inline auto nationRankWord(const int sandoria, const int bastok, const int windurst) -> std::int64_t
{
    return (static_cast<std::int64_t>(sandoria) & 0xff) | ((static_cast<std::int64_t>(bastok) & 0xff) << 8) |
           ((static_cast<std::int64_t>(windurst) & 0xff) << 16);
}

inline auto vendorSkipOn(const bool meetFix, const bool rankChanged, const bool backedOff) -> bool
{
    return meetFix && !rankChanged && backedOff;
}

// No-vendor notes over the cap. Rows past their 6 hours go first, then the oldest notes,
// until the table is back at the cap. The row just written is the newest and stays,
// so the other bots' backoffs do not all reset at once.
inline void trimVendorRows(std::map<std::uint64_t, std::int64_t>& rows, const std::size_t cap, const std::int64_t nowSec)
{
    if (rows.size() <= cap)
    {
        return;
    }
    for (auto it = rows.begin(); it != rows.end();)
    {
        it = vendorBackedOff(it->second, nowSec) ? std::next(it) : rows.erase(it);
    }
    if (rows.size() <= cap)
    {
        return;
    }
    std::vector<std::pair<std::int64_t, std::uint64_t>> byAge;
    byAge.reserve(rows.size());
    for (const auto& [key, at] : rows)
    {
        byAge.emplace_back(at, key);
    }
    const auto drop = rows.size() - cap;
    std::nth_element(byAge.begin(), byAge.begin() + static_cast<std::ptrdiff_t>(drop), byAge.end());
    for (std::size_t i = 0; i < drop; ++i)
    {
        rows.erase(byAge[i].second);
    }
}

} // namespace bots
