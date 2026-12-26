// PARTY_CAMP_WALK_FIX (CAMPWALK, Dec 21). Bot parties pick camps they can reach, and the log says what a walk is.
// 41.5.93 h3: two thirds of the idle party-minutes were walks to camp, half of the split ones 3+ zone lines out.
// - The limit-off pick (no camp fits the head-out's walk, or none is in reach) ranked rows by prey tier, parties, band
//   score and a travel value that stops at 2, then took one of the top two at random: 2 and 7 zone lines scored the same.
//   Here: prey tier, then foot hops, then parties and score; the random top two only at equal tier and hops. A row whose
//   spots are all taken is left out while any other row has a free one (freeFirst): hops outrank crowding, so the old
//   fallback to a full row's live mobs would send every further party to the nearest camp.
// - With the limit on, 2-line camps fit too: prey tier, parties, then foot hops, and the same random rule.
// - The log text for camp picks, arrivals and the hourly idle minutes.
// The walk estimate per zone line is bot_camp_reach.h kHopWalkFixMs. No server types: tests/campwalk_test.cc builds with -I. only.
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace bots::campwalk
{

// The pick's own cuts were given up: the walk limit (fit) or the reach test, each after it had left a camp out.
inline constexpr auto limitOff(const bool fit, const bool fitCut, const bool reach, const bool reachCut) -> bool
{
    return (!fit && fitCut) || (!reach && reachCut);
}

// Foot hops for ranking: no known foot road (-1) comes last.
inline constexpr auto hopRank(const int hops) -> int
{
    return hops < 0 ? 1'000'000 : hops;
}

struct FarKey
{
    int tier{}; // preywin::rankTier
    int hops{ -1 };
    int parties{};
    int grow{};
};

inline constexpr auto farBefore(const FarKey& a, const FarKey& b) -> bool
{
    if (a.tier != b.tier)
    {
        return a.tier < b.tier;
    }
    if (hopRank(a.hops) != hopRank(b.hops))
    {
        return hopRank(a.hops) < hopRank(b.hops);
    }
    if (a.parties != b.parties)
    {
        return a.parties < b.parties;
    }
    return a.grow < b.grow;
}

// The limit is on: fewest parties first, as before, then the nearer camp, then the score.
inline constexpr auto nearBefore(const FarKey& a, const FarKey& b) -> bool
{
    if (a.tier != b.tier)
    {
        return a.tier < b.tier;
    }
    if (a.parties != b.parties)
    {
        return a.parties < b.parties;
    }
    if (hopRank(a.hops) != hopRank(b.hops))
    {
        return hopRank(a.hops) < hopRank(b.hops);
    }
    return a.grow < b.grow;
}

// The random top two is kept only between these.
inline constexpr auto farTie(const FarKey& a, const FarKey& b) -> bool
{
    return a.tier == b.tier && hopRank(a.hops) == hopRank(b.hops);
}

// Orders the candidates and returns the one to take. cands is not empty; random2 returns 0 or 1.
template <typename Cand, typename KeyOf, typename Random2>
auto pickAt(std::vector<Cand>& cands, const bool farPick, KeyOf&& keyOf, Random2&& random2) -> std::size_t
{
    std::ranges::stable_sort(cands, [&](const Cand& a, const Cand& b) { return farPick ? farBefore(keyOf(a), keyOf(b)) : nearBefore(keyOf(a), keyOf(b)); });
    return cands.size() >= 2 && farTie(keyOf(cands[0]), keyOf(cands[1])) ? static_cast<std::size_t>(random2()) : 0;
}

// A row with built spots of which the party got none: all taken. hadSpots: the row had any before the spot pick.
inline constexpr auto leavesOutFull(const bool skipFull, const bool hadSpots, const bool gotSpot) -> bool
{
    return skipFull && hadSpots && !gotSpot;
}

// pick(skipFull) over every row: the rows with a free spot first; only when none is left, the pick with the full rows'
// live-mob fallback. on false: that pick alone, as before.
template <typename Pick>
auto freeFirst(const bool on, Pick&& pick) -> decltype(pick(false))
{
    if (on)
    {
        if (auto got = pick(true))
        {
            return got;
        }
    }
    return pick(false);
}

// ---- The pick line ----

// What one pick saw, kept with the pin until the head-out says it.
struct PickNote
{
    bool          limitOff{};
    std::uint16_t nextZone{}; // the runner-up's zone (0: no other camp was a candidate)
    int           nextHops{ -1 };
};

inline auto hopsText(const int hops) -> std::string
{
    return hops < 0 ? std::string("hops unknown") : std::to_string(hops) + (hops == 1 ? " hop" : " hops");
}

// The tail of "bots: camp pick: <leader> avg <n> from <zone> to <zone>, ".
inline auto pickText(const int hops, const bool limitOff, const std::string& nextName, const int nextHops, const char* source) -> std::string
{
    return hopsText(hops) + ", limit " + (limitOff ? "off" : "on") + ", runner-up " +
           (nextName.empty() ? std::string("none") : nextName + " " + hopsText(nextHops)) + " (" + source + ")";
}

// ---- The arrival line ----

// A leader's walk to one camp zone, from its first head-out through every chained one.
struct Trip
{
    std::uint16_t camp{};
    std::uint16_t from{};
    int           hops{ -1 };
    int           chained{};
    std::int64_t  startMs{};
    std::int64_t  lastMs{}; // the latest head-out of this walk
};

struct TripBook
{
    std::unordered_map<std::uint32_t, Trip> rows;

    // A head-out began. chainedOn: it goes on to the same camp as the walk that ran out.
    void start(const std::uint32_t leader, const std::uint16_t camp, const std::uint16_t from, const int hops, const bool chainedOn, const std::int64_t nowMs,
               const std::int64_t keepMs)
    {
        if (auto it = rows.find(leader); chainedOn && it != rows.end() && it->second.camp == camp && nowMs - it->second.lastMs <= keepMs)
        {
            ++it->second.chained;
            it->second.lastMs = nowMs;
            return;
        }
        rows[leader] = Trip{ camp, from, hops, 0, nowMs, nowMs };
        if (rows.size() > 4096)
        {
            std::erase_if(rows, [&](const auto& row) { return nowMs - row.second.lastMs > keepMs; });
        }
    }

    // The leader stands at its camp. False: no walk to this camp is on record, or it is older than one head-out can be.
    // One-shot: the record is gone afterwards.
    auto arrive(const std::uint32_t leader, const std::uint16_t camp, const std::int64_t nowMs, const std::int64_t keepMs, Trip& out) -> bool
    {
        const auto it = rows.find(leader);
        if (it == rows.end())
        {
            return false;
        }
        out = it->second;
        rows.erase(it);
        return out.camp == camp && nowMs - out.lastMs <= keepMs;
    }
};

inline auto arriveText(const Trip& trip, const std::int64_t nowMs) -> std::string
{
    return "after " + std::to_string((nowMs - trip.startMs) / 60'000) + " min, " + hopsText(trip.hops) + ", " + std::to_string(trip.chained) + " chained walks";
}

} // namespace bots::campwalk
