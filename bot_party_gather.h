//
// PARTY_GATHER: a fresh bot party waits at its camp for its members before the first pull, and a
// party that formed in its band's meet town prefers a present-day camp over a [S] one.
// No server types: tests/party_gather_test.cc compiles this on its own. Off, every function below
// answers what 54082621 did (pull now, keep every camp).
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstdint>

namespace bots
{

// N: at most three members, never more than the party has. A party of one or two waits for itself.
inline constexpr int kGatherMost = 3;
// The leader pulls anyway this long after "heading to camp" (or a wipe's "heading back").
inline constexpr auto kGatherWait = std::chrono::minutes(4);
// A member counts as at camp inside this many yalms of the camp spot, in the camp zone.
inline constexpr float kGatherRange = 40.0f;

inline auto gatherNeed(const int partySize) -> int
{
    return std::clamp(partySize, 1, kGatherMost);
}

enum class GatherStep : std::uint8_t
{
    Pull = 0, // off, exempt, or enough members at camp
    Wait,     // hold the pull
    Late,     // kGatherWait has passed: pull anyway
};

// on: the switch. exempt: a real player in the party, or "pull anyway". atCamp counts the leader.
// waited: since the clock started (the head-out, the wipe return, or the first pull look).
inline auto gatherStep(const bool on, const bool exempt, const int partySize, const int atCamp, const std::chrono::seconds waited) -> GatherStep
{
    if (!on || exempt)
    {
        return GatherStep::Pull;
    }
    if (atCamp >= gatherNeed(partySize))
    {
        return GatherStep::Pull;
    }
    if (waited >= kGatherWait)
    {
        return GatherStep::Late;
    }
    return GatherStep::Wait;
}

// "waits for the party (k/N at camp)" once per change of k or N. A fresh clock starts at -1/-1.
struct GatherSaid
{
    int k{ -1 };
    int n{ -1 };
};

inline auto gatherSayDue(GatherSaid& said, const int k, const int n) -> bool
{
    if (said.k == k && said.n == n)
    {
        return false;
    }
    said.k = k;
    said.n = n;
    return true;
}

// Camp choice for a party leaving its band's meet town. Only then, and only with the switch on,
// a [S] camp loses to any present-day camp that also fits. No present-day camp: the [S] camp stays.
enum class PastCampWhy : std::uint8_t
{
    Off = 0,     // switch off: every camp stays (54082621)
    NotMeetTown, // not leaving the meet town: every camp stays
    NoPast,      // nothing to drop
    PresentFits, // the [S] camps are dropped
    OnlyPast,    // only [S] camps fit: they stay
};

inline auto pastCampWhy(const bool on, const bool atMeetTown, const int pastCamps, const int presentCamps) -> PastCampWhy
{
    if (!on)
    {
        return PastCampWhy::Off;
    }
    if (!atMeetTown)
    {
        return PastCampWhy::NotMeetTown;
    }
    if (pastCamps == 0)
    {
        return PastCampWhy::NoPast;
    }
    if (presentCamps == 0)
    {
        return PastCampWhy::OnlyPast;
    }
    return PastCampWhy::PresentFits;
}

inline auto dropPastCamps(const PastCampWhy why) -> bool
{
    return why == PastCampWhy::PresentFits;
}

inline constexpr auto pastCampText(const PastCampWhy why) -> const char*
{
    switch (why)
    {
        case PastCampWhy::NoPast: return "no [S] camp fits";
        case PastCampWhy::PresentFits: return "present-day camp preferred over [S]";
        case PastCampWhy::OnlyPast: return "only [S] camps fit";
        case PastCampWhy::Off:
        case PastCampWhy::NotMeetTown: break;
    }
    return "";
}

} // namespace bots
