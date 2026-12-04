//
// Party-meet and no-vendor decisions with no server types.
// tests/meet_test.cc compiles this header on its own.
// bot_ai.cpp and bot_shop.cpp are the callers.
//

#pragma once

#include <algorithm>
#include <cstdint>
#include <vector>

namespace bots
{

// How long a meet search may own the bot before it is treated as no route.
// The hop window after a refusal is the caller's: this is only the silent wait.
inline constexpr int kMeetShortWaitSec = 180;

enum class MeetRoute : std::uint8_t
{
    Ok = 0, // a hop list, or a search that should still be started
    OverCap,
    NoRoute,
    Closed,
    Pending, // a search is in hand and has not produced a hop
};

enum class MeetAction : std::uint8_t
{
    Legacy = 0, // MEET_FIX off: the caller keeps today's walk
    StartWalk,
    Refuse,
};

struct MeetFacts
{
    MeetRoute route{ MeetRoute::Ok };
    bool      meetFix{};
    bool      warpsOn{};
    bool      warpsTried{}; // the over-cap answer already considered warps
    bool      stepping{};   // a hop list is already in hand
    int       waitedSec{};
    int       shortSec{ kMeetShortWaitSec };
};

struct MeetChoice
{
    MeetAction  action{ MeetAction::Legacy };
    const char* reason{}; // set on Refuse
};

// route ok starts a walk. Over the hop cap refuses, unless warps are on and this
// answer has not tried them yet. No route and a closed trip refuse. A search that
// is still pending keeps going until shortSec, then refuses.
inline auto decideMeet(const MeetFacts& facts) -> MeetChoice
{
    if (!facts.meetFix)
    {
        return { MeetAction::Legacy, nullptr };
    }
    if (facts.stepping || facts.route == MeetRoute::Ok)
    {
        return { MeetAction::StartWalk, nullptr };
    }
    if (facts.route == MeetRoute::OverCap)
    {
        if (facts.warpsOn && !facts.warpsTried)
        {
            return { MeetAction::StartWalk, nullptr };
        }
        return { MeetAction::Refuse, "over the hop cap" };
    }
    if (facts.route == MeetRoute::NoRoute)
    {
        return { MeetAction::Refuse, "no route" };
    }
    if (facts.route == MeetRoute::Closed)
    {
        return { MeetAction::Refuse, "closed trip" };
    }
    if (facts.route == MeetRoute::Pending && facts.waitedSec < facts.shortSec)
    {
        return { MeetAction::StartWalk, nullptr };
    }
    return { MeetAction::Refuse, "no route" };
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

// Short-wait clock for one meet search. `started` 0 means the clock is not running.
// Stepping (hops in hand) or a new search generation restarts it.
// A search that already produced a hop is not timed: a replan must not inherit the first tick.
struct MeetClock
{
    std::int64_t  started{};
    std::uint32_t gen{};
    bool          sawHop{};
};

inline auto advanceMeetClock(MeetClock& clock, const std::int64_t nowSec, const bool stepping, const bool searching, const std::uint32_t gen) -> int
{
    if (stepping)
    {
        clock.sawHop  = true;
        clock.started = 0;
        if (gen != 0)
        {
            clock.gen = gen;
        }
        return 0;
    }
    if (!searching || gen == 0)
    {
        clock.started = 0;
        clock.gen     = 0;
        clock.sawHop  = false;
        return 0;
    }
    const bool same = clock.gen == gen;
    if (!same || clock.started <= 0)
    {
        if (!same)
        {
            clock.sawHop = false;
        }
        clock.gen = gen;
        if (clock.sawHop)
        {
            clock.started = 0;
            return 0;
        }
        clock.started = nowSec > 0 ? nowSec : 1;
        return 0;
    }
    if (clock.sawHop)
    {
        return 0;
    }
    if (nowSec < clock.started)
    {
        return 0;
    }
    const auto waited = nowSec - clock.started;
    return waited > 100000 ? 100000 : static_cast<int>(waited);
}

// Where 225ec8d called travel(). A closed MOVE_PARTY walk does not.
// A missing pass with no walk switch does not. Everything else still does:
// no zone line (Dynamis, Sky, Sea), warps off, a failed warp search, the MOVE_MISSIONS
// branch, and a hop deny seen before that walk.
struct MeetTravelFacts
{
    bool moveParty{};
    bool moveMissions{};
    bool canWalk{};
    bool shipBlock{};
    bool warpsOn{};
    bool hopHeld{};
    bool searchFailed{};
    bool pendingTimedOut{};
};

inline auto meetTravels(const MeetTravelFacts& facts) -> bool
{
    if (facts.moveParty && facts.canWalk)
    {
        return false;
    }
    if (facts.shipBlock && !facts.moveMissions)
    {
        return false;
    }
    if (!facts.canWalk)
    {
        return true;
    }
    if (facts.hopHeld && !facts.moveParty)
    {
        return true;
    }
    if (facts.moveMissions && (facts.searchFailed || facts.pendingTimedOut || facts.hopHeld))
    {
        return true;
    }
    return !facts.moveParty && !facts.moveMissions;
}

// A finished party search. Over the hop cap holds until the deny already recorded.
// The word is failRoute's reason. "closed trip" is not a stand-in for it.
enum class MeetHold : std::uint8_t
{
    FreshWindow = 0,
    DenyUntil,
};

struct MeetFailFacts
{
    bool        overCap{};
    bool        denyUntil{};
    const char* failWhy{};
};

struct MeetFailChoice
{
    MeetHold    hold{ MeetHold::FreshWindow };
    const char* reason{ "no route" };
};

inline auto decideMeetFail(const MeetFailFacts& facts) -> MeetFailChoice
{
    const char* why = facts.failWhy != nullptr && facts.failWhy[0] != '\0' ? facts.failWhy : nullptr;
    if (facts.overCap)
    {
        return { facts.denyUntil ? MeetHold::DenyUntil : MeetHold::FreshWindow, why != nullptr ? why : "over the hop cap" };
    }
    return { MeetHold::FreshWindow, why != nullptr ? why : "no route" };
}

// A meet search needs one of the reserved slices when the shared window is full,
// or when the path budget is already spent while that window is still open.
inline auto meetReserve(const bool windowFull, const bool budgetOver) -> bool
{
    return windowFull || budgetOver;
}

// True when this search asked on the previous tick. A row left over from a shop, a fight,
// a cutscene, or a bot that did not think does not keep a reserved slice.
inline auto meetShown(const std::int64_t seenTick, const std::int64_t prevTick) -> bool
{
    return prevTick != 0 && seenTick == prevTick;
}

// Oldest `asked` first, then lowest id. Not the order the bots happen to think.
struct MeetCandidate
{
    std::uint32_t id{};
    std::int64_t  asked{};
};

inline auto chooseMeetSlices(const std::vector<MeetCandidate>& rows, const int cap) -> std::vector<std::uint32_t>
{
    std::vector<MeetCandidate> ordered = rows;
    std::sort(ordered.begin(), ordered.end(), [](const MeetCandidate& a, const MeetCandidate& b) {
        if (a.asked != b.asked)
        {
            return a.asked < b.asked;
        }
        return a.id < b.id;
    });
    std::vector<std::uint32_t> ids;
    if (cap <= 0)
    {
        return ids;
    }
    const auto n = std::min(ordered.size(), static_cast<std::size_t>(cap));
    ids.reserve(n);
    for (std::size_t i = 0; i < n; ++i)
    {
        ids.push_back(ordered[i].id);
    }
    return ids;
}

// A search that did not get one of those slices. Not "no route".
inline constexpr const char* kMeetQueueReason = "meet waiting: search queue";

} // namespace bots
