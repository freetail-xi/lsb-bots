#pragma once

// CAMP_STALL_GUARD (default false). A camp's clock steps only while its named puller is inside pull().
// These decisions are the guard's: a puller who cannot look, a look that has gone quiet, and a head-out
// that ran out of time inside the camp zone. The header compiles alone (tests/camp_stall_test.cc).

#include <cstdint>
#include <span>
#include <string>

namespace bots::campstall
{

inline constexpr std::int64_t kNoLookMs = 10 * 60 * 1000;

// One party member, as the puller's camp sees them. inZone: standing in the Pull's zone.
struct Member
{
    std::uint32_t id{};
    bool          alive{};
    bool          zoning{};
    bool          inZone{};
};

// A member pull() can run for: alive, not zoning, in the Pull's zone.
inline auto memberReady(const Member& member) -> bool
{
    return member.id != 0 && member.alive && !member.zoning && member.inZone;
}

// The named puller is not a member pull() will run for. Id 0, and an id that is not in the party, are stale.
inline auto pullerStale(const std::uint32_t pullerId, const std::span<const Member> members) -> bool
{
    if (pullerId == 0)
    {
        return true;
    }
    for (const auto& member : members)
    {
        if (member.id != pullerId)
        {
            continue;
        }
        return !memberReady(member);
    }
    return true;
}

// The idle line's "(why)" when no fresher hold explains the camp. Empty is not used: a present puller
// who has not judged a wait in the fresh window is "no Waiting look".
inline auto lookWhy(const std::uint32_t pullerId, const std::span<const Member> members) -> std::string
{
    if (pullerId == 0)
    {
        return "no puller";
    }
    for (const auto& member : members)
    {
        if (member.id != pullerId)
        {
            continue;
        }
        if (!member.alive)
        {
            return "dead";
        }
        if (member.zoning)
        {
            return "zoning";
        }
        if (!member.inZone)
        {
            return "other zone";
        }
        return "no Waiting look";
    }
    return "missing";
}

// True when the stall guard should drop the camp. lookAt is the last stage stamp (0: none). since is the
// anchor when lookAt is 0 (the camp gathered, or when the puller was named); 0 with lookAt 0 is not stale.
// since < 0: a pull is out, which is never a stalled look. Exactly kNoLookMs is not stale (the drop is
// "last look > 10 min"). Off is never stale.
inline auto lookStale(const std::int64_t now, const std::int64_t lookAt, const std::int64_t since, const bool on) -> bool
{
    if (!on || since < 0)
    {
        return false;
    }
    auto at = lookAt;
    if (at <= 0)
    {
        at = since;
    }
    if (at <= 0 || now <= at)
    {
        return false;
    }
    return now - at > kNoLookMs;
}

// A head-out that hits its cap inside the camp zone, short of the spot. Off: that cap was counted as
// arrived, so the two-failure re-pick never saw it. On: it is a failed walk.
inline auto inZoneCapFails(const bool on, const bool capped, const bool arrived, const bool inZone) -> bool
{
    if (!on)
    {
        return false;
    }
    return capped && !arrived && inZone;
}

// A stale puller is renamed only for a bot-only party whose camp was not ordered. A real player's
// puller, and a set_camp pull, stay as they are.
inline auto replaceStalePuller(const bool on, const bool stale, const bool realPlayer, const bool ordered) -> bool
{
    if (!on || !stale || realPlayer || ordered)
    {
        return false;
    }
    return true;
}

// Fighting, raising or resting refreshes the look, so the 10 minutes start when the party is free.
inline auto refreshLook(const bool on, const bool busy) -> bool
{
    return on && busy;
}

inline auto lookStampWhileBusy(const std::int64_t now, const std::int64_t lookAt, const bool busy, const bool on) -> std::int64_t
{
    if (refreshLook(on, busy))
    {
        return now;
    }
    return lookAt;
}

// An in-zone cap failure is not an arrival. Clear the camp average so the later arrival block does not
// set atCamp, and let the next head-out look run now. A walk that ended outside and then landed still marks.
struct InZoneSettle
{
    bool clearCampAvg{};
    bool headOutNow{};
    bool markAtCamp{};
};

inline auto settleInZoneCap(const bool inZoneFail, const bool campNamed, const bool returnUnset, const bool inZone) -> InZoneSettle
{
    InZoneSettle out;
    if (inZoneFail)
    {
        out.clearCampAvg = true;
        out.headOutNow   = true;
        return out;
    }
    out.markAtCamp = campNamed && returnUnset && inZone;
    return out;
}

} // namespace bots::campstall
