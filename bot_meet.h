//
// Party-meet and no-vendor decisions with no server types.
// tests/meet_test.cc compiles this header on its own.
// bot_ai.cpp and bot_shop.cpp are the callers.
//

#pragma once

#include <cstdint>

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

} // namespace bots
