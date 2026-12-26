//
// SAND1_FARM_FIX. A region spawner (data/zones/*/mobs.yaml `region:`) has no spawn point until its first Spawn() picks
// one, so the farm index skipped it. Night-only region droppers (King Ranperre's Tomb Ding Bats, the only source of
// Orcish Mail Scales 1112 for San d'Oria 1-2) were therefore missing for the whole process life, and every Bat Hunt bot
// sat on "mission waiting on farm 1112". The index now keeps such a mob (one that respawns on its own) as unplaced and
// promotes it into the item's list once the mob has a point. A wait that still finds no source is capped and the trip
// stops with a named reason; the second such stop for the same item parks that bot's farm of it for 6 hours.
// tests/farm_unplaced_test.cc compiles this alone.
//

#pragma once

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::farmunplaced
{

// One Vana'diel day is 57.6 real minutes. The Ding Bats' windows (king_ranperres_tomb/mobs.yaml) are 18-4, 19-5 and
// 20-6 VT, so none is up from 06:00 to 18:00: 12 VT hours = 28.8 real minutes. The cap outlasts that.
inline constexpr auto kWaitCap = std::chrono::minutes(40);
// The second capped stop for the same item parks that bot's farm of it this long.
inline constexpr auto kParkFor = std::chrono::hours(6);
inline constexpr int  kParkAfter = 2;
inline constexpr std::size_t kBotCap = 512;
// One item's unplaced mobs are looked at no more often than this.
inline constexpr auto kLookGap = std::chrono::seconds(30);

using Clock     = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

// item -> mob ids of region droppers with no spawn point yet, and when that item was last looked at.
struct Unplaced
{
    std::map<std::uint16_t, std::vector<std::uint32_t>> byItem;
    std::map<std::uint16_t, TimePoint>                  looked;
};

inline void keep(Unplaced& book, const std::uint16_t itemId, const std::uint32_t mobId)
{
    book.byItem[itemId].push_back(mobId);
}

inline auto knows(const Unplaced& book, const std::uint16_t itemId) -> bool
{
    const auto it = book.byItem.find(itemId);
    return it != book.byItem.end() && !it->second.empty();
}

// Only itemId's mobs, at most once per kLookGap. place(id) answers "has this mob a spawn point now"; a placed mob goes
// to add(id) and leaves the list. Returns how many moved.
template <class Place, class Add>
inline auto promote(Unplaced& book, const std::uint16_t itemId, const TimePoint now, Place place, Add add) -> int
{
    const auto it = book.byItem.find(itemId);
    if (it == book.byItem.end() || it->second.empty())
    {
        return 0;
    }
    auto& last = book.looked[itemId];
    if (last != TimePoint{} && now - last < kLookGap)
    {
        return 0;
    }
    last      = now;
    int moved = 0;
    auto& ids = it->second;
    for (auto at = ids.begin(); at != ids.end();)
    {
        if (!place(*at))
        {
            ++at;
            continue;
        }
        add(*at);
        ++moved;
        at = ids.erase(at);
    }
    return moved;
}

// One promote() call's placed mobs, grouped by name and zone in first-seen order, for ONE log line per call
// (SAND1B: the per-mob line printed up to 34 copies of the same mob/zone, 496 lines an hour).
struct PlacedTally
{
    std::vector<std::pair<std::string, std::uint16_t>> keys;
    std::vector<int>                                   counts;
    int                                                total{};
};

inline void tally(PlacedTally& out, const std::string_view name, const std::uint16_t zone)
{
    ++out.total;
    for (std::size_t i = 0; i < out.keys.size(); ++i)
    {
        if (out.keys[i].second == zone && out.keys[i].first == name)
        {
            ++out.counts[i];
            return;
        }
    }
    out.keys.emplace_back(std::string(name), zone);
    out.counts.push_back(1);
}

// "farm source <item> placed: <n> mobs (<name> zone <z> xK, ...)". Empty when nothing moved.
inline auto placedLine(const std::uint16_t itemId, const PlacedTally& placed) -> std::string
{
    if (placed.total == 0)
    {
        return {};
    }
    std::string line = "farm source " + std::to_string(itemId) + " placed: " + std::to_string(placed.total) + (placed.total == 1 ? " mob (" : " mobs (");
    for (std::size_t i = 0; i < placed.keys.size(); ++i)
    {
        if (i > 0)
        {
            line += ", ";
        }
        line += placed.keys[i].first + " zone " + std::to_string(placed.keys[i].second) + " x" + std::to_string(placed.counts[i]);
    }
    line += ")";
    return line;
}

// SAND1B: the farm leg's walk toward a dropper keeps its trip clock (Walk::started) while the leg waits for the next
// spawn window, because the leg stops driving the route but the walk is only replaced when its goal zone changes. The
// next window re-asks the same goal zone, the kept walk is already past MOVE_HOP_MINUTES, and the route fails
// "over the hop cap" on the first tick. A wait that starts while this trip's own walk is still held ends that walk,
// so the next window plans a fresh one (same planner, same travel paths, a fresh clock). Off: as before.
inline auto waitEndsWalk(const bool fixOn, const bool waitStarts, const bool tripOwnsWalk) -> bool
{
    return fixOn && waitStarts && tripOwnsWalk;
}

// The no-source wait started at `since` (a zero time point: not waiting). Over the cap: give up for now.
inline auto waitCapped(const TimePoint since, const TimePoint now) -> bool
{
    return since != TimePoint{} && now - since >= kWaitCap;
}

// The stop line's reason: droppers are known but none is up, or none is known at all.
inline auto stopWhy(const bool known) -> const char*
{
    return known ? "no source up" : "no source known";
}

struct ParkRow
{
    std::uint16_t item{};
    int           stops{};
    TimePoint     until{};
    std::uint64_t touched{};
};

struct ParkBook
{
    std::map<std::uint32_t, ParkRow> bots;
    std::uint64_t                    seq{};
};

// One capped no-source stop. Returns the time the item's farm is parked until when this stop parks it, else {}.
inline auto noteStop(ParkBook& book, const std::uint32_t charId, const std::uint16_t itemId, const TimePoint now) -> TimePoint
{
    if (!book.bots.contains(charId) && book.bots.size() >= kBotCap)
    {
        const auto oldest = std::ranges::min_element(book.bots, {}, [](const auto& row) { return row.second.touched; });
        book.bots.erase(oldest);
    }
    auto& row = book.bots[charId];
    if (row.item != itemId)
    {
        row = ParkRow{ itemId, 0, {}, 0 };
    }
    row.touched = ++book.seq;
    ++row.stops;
    if (row.stops < kParkAfter)
    {
        return {};
    }
    row.stops = 0;
    row.until = now + kParkFor;
    return row.until;
}

// That bot's farm of itemId is parked now.
inline auto parked(const ParkBook& book, const std::uint32_t charId, const std::uint16_t itemId, const TimePoint now) -> bool
{
    const auto it = book.bots.find(charId);
    return it != book.bots.end() && it->second.item == itemId && it->second.until != TimePoint{} && now < it->second.until;
}

inline void forget(ParkBook& book, const std::uint32_t charId)
{
    book.bots.erase(charId);
}

} // namespace bots::farmunplaced
