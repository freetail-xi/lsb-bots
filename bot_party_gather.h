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
#include <vector>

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

// S415 R48 item 4 (b): where the kGatherWait clock runs from. It ran from the heading (noteCampHeading), so a walk longer
// than 4 min (every far camp: 41.5.29 Valkurm -> Ghelsba Outpost 50-60 min) reached camp already Late: the first look
// pulled at once with the stragglers still on the road and said "stops waiting", never "is gathered at camp". With
// PARTY_LOCAL_FIRST (`fromCamp`) the clock runs from the leader's first pull look at camp (`firstLook`). Off: the heading.
template <typename TimePoint>
inline auto gatherWaitFrom(const bool fromCamp, const TimePoint heading, const TimePoint firstLook) -> TimePoint
{
    return fromCamp ? firstLook : heading;
}

// The gate holds only the first pull after a heading ("heading to camp", "heads to a new camp", or
// a wipe's "heading back"; each clears done). Once it lets a pull through (enough at camp, Late, or
// exempt), done is set and later pulls at that camp do not wait: a member dying mid-camp does not
// stall the party. Off: Pull, done untouched.
inline auto gatherGate(const bool on, bool& done, const bool exempt, const int partySize, const int atCamp, const std::chrono::seconds waited) -> GatherStep
{
    if (!on || done)
    {
        return GatherStep::Pull;
    }
    const auto step = gatherStep(true, exempt, partySize, atCamp, waited);
    if (step != GatherStep::Wait)
    {
        done = true;
    }
    return step;
}

// S4142R. The party size N is read from. CParty::members holds only the members on this map process:
// in split mode a member still on another map (a meet town, a remote zone) is not in it, so a leader
// landing first saw a party of one and pulled at once. known is the size across processes taken at
// the heading (accounts_parties, split only; 0 when unknown or one map). One map: the live count.
inline auto gatherSize(const int localMembers, const int known) -> int
{
    return std::max(localMembers, known);
}

// The gate's only log lines were Wait and Late, so a gate that let every first pull through with the
// party already at camp printed nothing (sync41.4.2: 0 lines while 126 bots were partied). The first
// pull after a heading that finds enough members now says so once: "<leader>'s party is gathered at
// camp (k/N after S s)". wasDone: the gate had already passed since this heading. Exempt (a real
// player, "pull anyway") and Late say nothing here (Late has its own line). Off: never.
inline auto gatherPassSay(const bool on, const bool wasDone, const bool exempt, const GatherStep step) -> bool
{
    return on && !wasDone && !exempt && step == GatherStep::Pull;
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

// One candidate list (the local camps, or the remote ones): drops its [S] rows when pastCampWhy
// says so and returns that reason. isPast reads a row. Off: the list is untouched.
template <typename T, typename IsPast>
auto preferPresentRows(const bool on, const bool atMeetTown, std::vector<T>& rows, IsPast isPast) -> PastCampWhy
{
    if (!on)
    {
        return PastCampWhy::Off;
    }
    int past = 0;
    for (const auto& row : rows)
    {
        if (isPast(row))
        {
            ++past;
        }
    }
    const auto why = pastCampWhy(true, atMeetTown, past, static_cast<int>(rows.size()) - past);
    if (dropPastCamps(why))
    {
        std::erase_if(rows, [&](const T& row) { return isPast(row); });
    }
    return why;
}

// The reason logged for the camp a pick returned, from the reason of the list it came from.
// A silent list reason (Off, NotMeetTown) stays silent. A returned [S] camp is "only [S] camps fit".
inline auto returnedCampWhy(const PastCampWhy listWhy, const bool returnedPast) -> PastCampWhy
{
    if (listWhy == PastCampWhy::Off || listWhy == PastCampWhy::NotMeetTown)
    {
        return listWhy;
    }
    if (returnedPast)
    {
        return PastCampWhy::OnlyPast;
    }
    return listWhy == PastCampWhy::PresentFits ? PastCampWhy::PresentFits : PastCampWhy::NoPast;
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
