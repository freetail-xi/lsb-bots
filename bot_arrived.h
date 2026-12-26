#pragma once

// A party that has reached its camp zone with members still on the road (always on since 41.5.57).
// partyReady (every member within 15 yalms) never opens a Pull in that state.
// A healer and min(3, size) members at the spot is enough to camp and pull with who is there (the same
// healer bar as pull-without-far; four at camp, or min(3, size) only when the healer is one of them). An
// established camp, an ordered camp, a mission pull and a real player's party stay on the old wait.
// No server types: tests/arrived_camp_test.cc compiles this header alone.

#include <algorithm>
#include <cstdint>

namespace bots::arrived
{

// At most three, never more than the party has. A party of one or two waits for itself.
inline constexpr int kAtSpotMost = 3;

// pull-without-far's minimum (partyready::kFarFreeAtCamp). A smaller party uses min(3, size) instead,
// and only when a healer is standing with them.
inline constexpr int kFarAtCamp = 4;

// No Pull this long after arrival: drop the camp.
inline constexpr std::int64_t kNoPullMs = 20LL * 60 * 1000;

// A gap this long since the leader was last seen in this state starts the 20 minutes over (stepEpisode's gap).
inline constexpr std::int64_t kStampGapMs = 5LL * 1000;

// pull() pauses once the leader is farther than this from the camp (bot_pull.cpp kCampDrift).
inline constexpr float kSpotDrift = 20.0f;

inline auto atSpotNeed(const int partySize) -> int
{
    return std::clamp(partySize, 1, kAtSpotMost);
}

// Healer at the spot, and either four there or min(3, size) with that healer. Not a second, lower bar.
inline auto presentBar(const int partySize, const int atSpot, const bool healerAtCamp) -> bool
{
    if (!healerAtCamp || partySize < 1 || atSpot < 1)
    {
        return false;
    }
    if (atSpot >= kFarAtCamp)
    {
        return true;
    }
    return atSpot >= atSpotNeed(partySize);
}

// Post-arrival, no established pull: at camp after a head-out, not a farm, not ordered, not a mission,
// not a real player's party. campSet is the recruit row's camp average (an alliance refill is 0).
inline auto postArrival(const bool atCamp, const bool farm, const bool campSet, const bool ordered, const bool mission,
                        const bool realPlayerParty) -> bool
{
    return atCamp && !farm && campSet && !ordered && !mission && !realPlayerParty;
}

// Arrived, and the healer bar: open a Pull. Still on the road, or a real player's party: no.
inline auto pullWithPresent(const bool arrived, const bool realPlayerParty, const int partySize, const int atSpot,
                            const bool healerAtCamp) -> bool
{
    if (!postArrival(arrived, false, true, false, false, realPlayerParty))
    {
        return false;
    }
    return presentBar(partySize, atSpot, healerAtCamp);
}

// The pull-without-far skip, only while this pull was opened for that arrival. A real player's party waits.
// An established camp (arrivedState false) keeps today's hold, including when its healer is on the way back.
inline auto skipFarHold(const bool arrivedState, const bool realPlayerParty, const bool otherZone, const int partySize, const int atSpot,
                        const bool healerAtCamp) -> bool
{
    if (!arrivedState || realPlayerParty || !otherZone)
    {
        return false;
    }
    return presentBar(partySize, atSpot, healerAtCamp);
}

// Not yet arrived: do not refuse (the old invite rules). Arrived: same zone always.
// On foot (MOVE_PARTY): a walk the hop cap accepts. Warping (MOVE_PARTY off): a far invite is not refused here.
inline auto inviteOk(const bool arrived, const bool sameZone, const bool onFoot, const bool walkFitsHop) -> bool
{
    if (!arrived || sameZone || !onFoot)
    {
        return true;
    }
    return walkFitsHop;
}

// Arrived, still no Pull, calm, waited at least 20 minutes. Fighting, resting and raising are not calm.
inline auto noPullDropDue(const bool arrived, const bool hasPull, const std::int64_t waitedMs, const bool calm) -> bool
{
    if (!arrived || hasPull || !calm)
    {
        return false;
    }
    return waitedMs >= kNoPullMs;
}

// The 20-minute row is dropped when this bot is not the leader, or it has no party.
inline auto dropNoPullRow(const bool leader, const bool inParty) -> bool
{
    return !leader || !inParty;
}

// Who may be named puller: a living member in the camp zone, at the spot.
inline auto pullerOk(const bool inZone, const bool alive, const bool atSpot) -> bool
{
    return inZone && alive && atSpot;
}

// The rank winner cannot pull, and nobody at the spot can either: leave the party with no Pull.
// winnerCanPull includes standing at the spot. An in-zone winner who is not at the spot is not one.
inline auto unnamedPuller(const bool winnerCanPull, const bool someoneHere) -> bool
{
    return !winnerCanPull && !someoneHere;
}

// A table spot the leader cannot stand on (farther than the drift) must not become a Pull. No table spot:
// the recruit point is where the party stopped, and that pull can open.
inline auto spotNearEnough(const bool tableSpot, const float leaderDist) -> bool
{
    if (!tableSpot)
    {
        return true;
    }
    return leaderDist <= kSpotDrift;
}

// Feed pullLevelsBase the present count only for a pull this arrival opened. An established camp stays on
// the party's old size.
inline auto sizeByPresent(const bool arrivedPull) -> bool
{
    return arrivedPull;
}

// The arrival clock. partyId and zone restart it; a gap since seenMs longer than kStampGapMs does too.
// active false: the episode ended (the row is cleared). A tick that does not look leaves the row alone,
// and the next look restarts it when the gap has passed.
struct NoPullStamp
{
    std::uint32_t partyId{};
    std::uint16_t zone{};
    std::int64_t  sinceMs{};
    std::int64_t  seenMs{};
};

inline auto stepNoPull(NoPullStamp stamp, const bool active, const std::uint32_t partyId, const std::uint16_t zone, const std::int64_t nowMs) -> NoPullStamp
{
    if (!active)
    {
        return {};
    }
    const bool gap = stamp.seenMs <= 0 || nowMs - stamp.seenMs > kStampGapMs;
    if (gap || stamp.partyId != partyId || stamp.zone != zone)
    {
        stamp.sinceMs = nowMs;
    }
    stamp.partyId = partyId;
    stamp.zone    = zone;
    stamp.seenMs  = nowMs;
    return stamp;
}

inline auto noPullAgeMs(const NoPullStamp& stamp, const std::int64_t nowMs) -> std::int64_t
{
    if (stamp.sinceMs <= 0 || nowMs < stamp.sinceMs)
    {
        return 0;
    }
    return nowMs - stamp.sinceMs;
}

} // namespace bots::arrived
