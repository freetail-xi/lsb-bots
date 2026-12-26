//
// PARTY_COHESION (default false). A camping bot party keeps working when its leader dies or a
// member drifts.
// 1. Leader down and away: the leader of a bot-only party with a camp (or a head-out) is on
//    another map than the camp for 45 s (not zoning, not in an event), the party is at its camp, and
//    3 or more members stand at the camp. The lead goes to the
//    member at camp who fits best (a healer or a tank first, then the highest level) by the
//    existing 0x077 hand (handPartyLead). The camp stays; the old leader walks back as a member.
//    At most one hand-off per party per 10 minutes. Nobody at camp who can lead: unchanged.
// 2. No drift: a member of a camped bot party (recruit row at camp) does not start a solo errand
//    (the GIL_WAGE between-pulls shop trip, a farm, a citizen trip, a walk to another zone such
//    as an outpost supply run or the chocobo licence). A real player in the party: unchanged.
//    IDLEPARTY: the same blocks for a member on the head-out walk to the party's picked camp.
// 3. One hour line: hand-offs, distinct bots with a blocked drift by kind, split at camp / head-out.
// Off: every rule here answers "today's behaviour".
// No server types: tests/party_cohesion_test.cc compiles this header alone.
//

#pragma once

#include <array>
#include <cstdint>
#include <set>
#include <string>
#include <vector>

namespace bots::cohesion
{

inline constexpr int          kMinAtCamp = 3;
inline constexpr std::int64_t kHandGapMs = 10LL * 60 * 1000;
inline constexpr std::int64_t kSettleMs  = 45LL * 1000; // the leader away from the camp zone this long first

struct HandFacts
{
    bool         on{};          // PARTY_COHESION
    bool         botOnly{};     // no real player in the party, the leader is not with a player
    bool         campHeld{};    // recruit row with a camp picked (campAvg) and at camp (atCamp)
    bool         leaderAway{};  // the leader is on another map than the camp (a homepoint lands there)
    bool         leaderReady{}; // status Normal, not in an event, not zoning: the server takes the 0x077
    std::int64_t awayMs{};      // how long the leader has been away (AwayClock)
    int          atCamp{};      // members standing at the camp, alive, not zoning
    std::int64_t nowMs{};
    std::int64_t lastHandMs{}; // this party's last hand-off, 0 never
};

inline auto handDue(const HandFacts& f) -> bool
{
    if (!f.on || !f.botOnly || !f.campHeld || !f.leaderAway || !f.leaderReady || f.awayMs < kSettleMs || f.atCamp < kMinAtCamp)
    {
        return false;
    }
    return f.lastHandMs <= 0 || f.nowMs - f.lastHandMs >= kHandGapMs;
}

// The leader's away clock. Started on the first away look, kept while away, cleared when back.
struct AwayClock
{
    std::int64_t sinceMs{}; // 0 when not away
};

inline auto stepAway(const AwayClock& prior, const bool awayNow, const std::int64_t nowMs) -> AwayClock
{
    if (!awayNow)
    {
        return {};
    }
    if (prior.sinceMs > 0)
    {
        return prior;
    }
    return AwayClock{ nowMs > 0 ? nowMs : 1 };
}

inline auto awayAgeMs(const AwayClock& c, const std::int64_t nowMs) -> std::int64_t
{
    if (c.sinceMs <= 0 || nowMs < c.sinceMs)
    {
        return 0;
    }
    return nowMs - c.sinceMs;
}

// After the 0x077 send: only a changed leader is a hand-off. Still leading: no cleanup, no stamp, no log.
inline auto handLanded(const bool stillLeader) -> bool
{
    return !stillLeader;
}

// The GIL_WAGE between-pulls trip is built only when nothing holds it. A camped member is refused before
// shopWageIfNeeded builds anything, so a release never runs (it would clear the scroll earmark).
inline auto wageMayBuild(const bool wageBetween, const bool hasShop, const bool cohesionHeld) -> bool
{
    return wageBetween && !hasShop && !cohesionHeld;
}

struct Heir
{
    std::uint32_t id{};
    int           level{};
    bool          healer{};
    bool          tank{};
    bool          ok{}; // a pool bot at camp, alive, not zoning, may lead
};

// 0: nobody at camp can lead. A healer or a tank first, then the highest level, then the lower id.
inline auto pickHeir(const std::vector<Heir>& atCamp) -> std::uint32_t
{
    const Heir* best = nullptr;
    for (const auto& h : atCamp)
    {
        if (!h.ok || h.id == 0)
        {
            continue;
        }
        if (best == nullptr)
        {
            best = &h;
            continue;
        }
        const bool roleH = h.healer || h.tank;
        const bool roleB = best->healer || best->tank;
        if (roleH != roleB)
        {
            if (roleH)
            {
                best = &h;
            }
            continue;
        }
        if (h.level != best->level)
        {
            if (h.level > best->level)
            {
                best = &h;
            }
            continue;
        }
        if (h.id < best->id)
        {
            best = &h;
        }
    }
    return best != nullptr ? best->id : 0;
}

enum class Drift : std::uint8_t
{
    Shop = 0, // GIL_WAGE between-pulls vendor walk
    Farm,
    Citizen,
    Zone, // a walk to another zone: outpost supply, chocobo licence
    Count,
};

struct DriftFacts
{
    bool  on{};         // PARTY_COHESION
    bool  camped{};     // bot party, recruit row with a camp, at camp
    bool  heading{};    // bot party, recruit row with a camp picked, this member on the head-out walk to it (41.5.77 Meina, Reiru)
    bool  realPlayer{}; // a real player in the party, or this bot is with one
    bool  helper{};     // subjob help or a player-follow errand
    Drift kind{ Drift::Shop };
};

inline auto driftBlocked(const DriftFacts& f) -> bool
{
    return f.on && (f.camped || f.heading) && !f.realPlayer && !f.helper;
}

// SMALLFIX: distinct bots per kind per hour (a set of char ids, cleared hourly), not every blocked call (.76 counted
// "shop 1203, zone 604" from a few bots asking every tick). The split says where the blocked bots stood: at the
// camp or on the head-out walk to it.
struct Hour
{
    int                                                                 hands{};
    std::array<std::set<std::uint32_t>, static_cast<std::size_t>(Drift::Count)> drifts{};
    std::set<std::uint32_t>                                             atCamp{};
    std::set<std::uint32_t>                                             headOut{};

    void noteHand()
    {
        ++hands;
    }
    void noteDrift(const Drift kind, const std::uint32_t charId, const bool heading)
    {
        if (kind < Drift::Count)
        {
            drifts[static_cast<std::size_t>(kind)].insert(charId);
            (heading ? headOut : atCamp).insert(charId);
        }
    }
    void clear()
    {
        *this = Hour{};
    }
};

inline auto hourLine(const Hour& h) -> std::string
{
    const auto n = [&](const Drift k) { return std::to_string(h.drifts[static_cast<std::size_t>(k)].size()); };
    return "bots: party cohesion hour: hand-offs " + std::to_string(h.hands) + ", blocked drifts shop " + n(Drift::Shop) + " farm " +
           n(Drift::Farm) + " citizen " + n(Drift::Citizen) + " zone " + n(Drift::Zone) + " (bots at camp " + std::to_string(h.atCamp.size()) +
           ", head-out " + std::to_string(h.headOut.size()) + ")";
}

// SMALLFIX: the blocked-errand line names where the party is: at its camp, or heading out to it.
inline auto driftWhere(const bool heading) -> const char*
{
    return heading ? "is heading out" : "is camped";
}

} // namespace bots::cohesion
