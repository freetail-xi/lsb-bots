#pragma once

// CAMPDANGER (CAMP_DANGER, default false). Four rounds of pick-time snapshot rules (PULLSAFE, LINKSAFE, WIPEFIX,
// WIPES74) still left 41.5.76 h2 with 4 wipes and 38 multi-monster moments. This judges a camp spot by what happens
// there, caps risky long pulls, and sizes the window on the members who will fight.
// 1. Pull distance cap: a party pull target whose family links, or with an aggressive mob within link range of it,
//    must stand within kMaxPullYalms of camp (Vinard's Diving_Beetle from 57 yalms, Huvra's Grave_Bat from 67). Other
//    targets keep today's reach; the cap holds in every pass, so a refused nearer target never widens it.
// 2. Camp spot danger memory: per camp spot id, links/adds at camp (more than one monster at camp, not both pulled by
//    the puller) and wipes over a rolling 30 min. 2+ events or 1 wipe: the spot is hot for 60 min. Hot spots are
//    skipped by the pick and a party on one moves to the next spot of the row; every spot hot: today's pick.
// 3. Window on the fighters: for the Full window average, a member 10+ levels above the next-highest counts as that
//    next-highest + 3 (Grak WAR75 with five lv18-21: 20, not 28).
// 4. One hourly "bots: campdanger hour:" census line.
// CAMP_HOT_BINDING (default false; needs CAMP_DANGER): wipes are remembered longer and hot is binding (section 5).
// CAMP_HOT_WIDER (default false; needs CAMP_HOT_BINDING): a wipe counts for every camp near its dead (section 6).
// No server types: tests/campdanger_test.cc and tests/camphot_test.cc compile this header alone.

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bots::campdanger
{

// ---- 1. Pull distance cap ----
inline constexpr float kMaxPullYalms = 45.0f;

// True when the target must not be pulled: on, farther than the cap from camp, and its family links or an aggressive
// mob stands within link range of it. Anything else keeps today's reach.
inline auto pullCapRefuses(const bool on, const float awayYalms, const bool familyLinks, const bool aggroNear) -> bool
{
    return on && awayYalms > kMaxPullYalms && (familyLinks || aggroNear);
}

// ---- 2. Camp spot danger memory ----
inline constexpr std::int64_t kWindowMs     = 30LL * 60 * 1000; // events and wipes counted over this
inline constexpr std::int64_t kHotMs        = 60LL * 60 * 1000; // a spot stays hot this long after its last qualifying event
inline constexpr std::int64_t kKeepMs       = 60LL * 60 * 1000; // an entry with nothing newer than this (and not hot) is dropped
inline constexpr std::int64_t kWipeDedupeMs = 3LL * 60 * 1000;  // watchWipe and the spread-wipe mark of one wipe
inline constexpr int          kHotEvents    = 2;
inline constexpr int          kHotWipes     = 1;
// CAMP_HOT_BINDING: a second wipe on one spot within kRepeatWipeMs keeps it hot kRepeatHotMs.
inline constexpr std::int64_t kRepeatWipeMs = 8LL * 60 * 60 * 1000;
inline constexpr std::int64_t kRepeatHotMs  = 6LL * 60 * 60 * 1000;
inline constexpr std::int64_t kWipeLogMs    = kRepeatWipeMs + kRepeatHotMs;

struct SpotEntry
{
    std::uint16_t             zone{};
    std::vector<std::int64_t> events; // links/adds at camp, ms
    std::vector<std::int64_t> wipes;  // ms
    std::int64_t              hotUntil{};
    std::int64_t              lastMs{};
    std::vector<std::int64_t> wipeLog; // CAMP_HOT_BINDING only: this spot's wipes, ms, kept kWipeLogMs (empty when off)
    std::vector<std::int64_t> nearLog; // CAMP_HOT_WIDER only: wipes whose dead lay within kWipeReach, ms (empty when off)
};

using Book = std::map<std::uint32_t, SpotEntry>; // by camp spot id

struct Noted
{
    bool turnedHot{}; // this note made the spot hot (it was not before): log it once
    int  events{};    // in the last 30 min
    int  wipes{};
};

inline void pruneEntry(SpotEntry& e, const std::int64_t now)
{
    std::erase_if(e.events, [&](const std::int64_t at) { return now - at > kWindowMs; });
    std::erase_if(e.wipes, [&](const std::int64_t at) { return now - at > kWindowMs; });
    std::erase_if(e.wipeLog, [&](const std::int64_t at) { return now - at > kWipeLogMs; });
    std::erase_if(e.nearLog, [&](const std::int64_t at) { return now - at > kWipeLogMs; });
}

// Bounded: entries with nothing in the last 60 min and no hot time left are dropped; the rest lose events past 30 min.
inline void prune(Book& book, const std::int64_t now)
{
    for (auto it = book.begin(); it != book.end();)
    {
        pruneEntry(it->second, now);
        if (it->second.hotUntil <= now && now - it->second.lastMs >= kKeepMs && it->second.wipeLog.empty() && it->second.nearLog.empty())
        {
            it = book.erase(it);
            continue;
        }
        ++it;
    }
}

inline auto isHot(const Book& book, const std::uint32_t spotId, const std::int64_t now) -> bool
{
    const auto it = book.find(spotId);
    return spotId != 0 && it != book.end() && it->second.hotUntil > now;
}

// One link/add (wipe false) or one wipe at a camp spot. A second wipe note within kWipeDedupeMs is the same wipe.
inline auto note(Book& book, const std::uint32_t spotId, const std::uint16_t zone, const bool wipe, const std::int64_t now) -> Noted
{
    Noted out;
    if (spotId == 0)
    {
        return out;
    }
    prune(book, now);
    auto&      e      = book[spotId];
    const bool wasHot = e.hotUntil > now;
    e.zone            = zone;
    e.lastMs          = now;
    pruneEntry(e, now);
    if (wipe)
    {
        if (e.wipes.empty() || now - e.wipes.back() > kWipeDedupeMs)
        {
            e.wipes.push_back(now);
        }
    }
    else
    {
        e.events.push_back(now);
    }
    out.events = static_cast<int>(e.events.size());
    out.wipes  = static_cast<int>(e.wipes.size());
    if (out.events >= kHotEvents || out.wipes >= kHotWipes)
    {
        e.hotUntil    = now + kHotMs;
        out.turnedHot = !wasHot;
    }
    return out;
}

inline auto isCell(std::uint32_t id) -> bool;
inline auto spotText(std::uint32_t id) -> std::string;

inline auto hotText(const std::string& zone, const std::uint32_t spotId, const Noted& n) -> std::string
{
    return "bots: camp spot " + zone + " " + (isCell(spotId) ? spotText(spotId) : std::to_string(spotId)) + " hot (" + std::to_string(n.events) + " links/adds, " + std::to_string(n.wipes) +
           " wipes in 30 min)";
}

// The pick skips hot spots: `pick` runs on the spots that are not hot (after every other filter the caller applied); if
// that finds nothing (`found` false), or nothing was hot, it runs on all of them (today's result). Fix round item 2:
// dropping hot spots before the other filters left {B current, A hot, C tried} with nothing.
template <typename T, typename IdOf, typename Pick, typename Found>
auto pickCoolFirst(const std::vector<T>& spots, const bool on, const Book& book, const std::int64_t now, IdOf&& idOf, Pick&& pick, Found&& found)
{
    if (on)
    {
        std::vector<T> cool = spots;
        std::erase_if(cool, [&](const T& s) { return isHot(book, static_cast<std::uint32_t>(idOf(s)), now); });
        if (cool.size() != spots.size())
        {
            auto out = pick(cool);
            if (found(out))
            {
                return out;
            }
        }
    }
    return pick(spots);
}

// A "more than one monster at camp" moment: 2+ monsters on the party at camp and one of them neither sent out by the
// party's pulls nor already counted (a link or an add; the puller's own chain pull is not one). Returns the ids it counts
// now (the caller adds them to `counted`); empty: no new moment. Fix round item 1: a link L that outlives its puller's
// mob A, then a chain pull B, was counted again ({L, B}); L is in `counted` now.
inline auto newDangerAtCamp(const std::vector<std::uint32_t>& atCamp, const std::vector<std::uint32_t>& pulledRecently,
                            const std::vector<std::uint32_t>& counted) -> std::vector<std::uint32_t>
{
    std::vector<std::uint32_t> out;
    if (atCamp.size() < 2)
    {
        return out;
    }
    for (const std::uint32_t id : atCamp)
    {
        if (std::ranges::find(pulledRecently, id) == pulledRecently.end() && std::ranges::find(counted, id) == counted.end())
        {
            out.push_back(id);
        }
    }
    return out;
}

// Fix round item 4: a spread wipe (deaths over 15 min) is the camp spot's only when at least half the dead died within
// kSpreadNearYalms of camp. nearFlags: one per distinct dead member in the window, true when it died near camp.
inline constexpr float kSpreadNearYalms = 30.0f;
// CAMP_HOT_WIDER: a puller looks for a monster within 50 yalms of camp first (bot_pull.cpp kPullNear), so a pull that goes
// wrong leaves its dead that far out (41.5.97 h2: Edwin's party 34-39 yalms, Cesaire's 5, 46, 47 and 46).
inline constexpr float kSpreadNearWideYalms = 50.0f;

inline auto spreadWipeAtCamp(const std::vector<bool>& nearFlags) -> bool
{
    if (nearFlags.empty())
    {
        return false;
    }
    const auto near = std::ranges::count(nearFlags, true);
    return near * 2 >= static_cast<std::ptrdiff_t>(nearFlags.size());
}

// ---- 5. CAMP_HOT_BINDING: a hot spot is not offered while a cooler camp is left ----

// A wipe in the long log (this process's, or a row of the bot_camp_wipes table). One wipe marked twice, or read back from
// the table, is within kWipeDedupeMs of itself and counted once. False: it was there already.
inline auto noteWipe(Book& book, const std::uint32_t spotId, const std::uint16_t zone, const std::int64_t at) -> bool
{
    if (spotId == 0)
    {
        return false;
    }
    auto& e = book[spotId];
    if (std::ranges::any_of(e.wipeLog, [&](const std::int64_t w) { return std::abs(w - at) <= kWipeDedupeMs; }))
    {
        return false;
    }
    if (e.zone == 0)
    {
        e.zone   = zone;
        e.lastMs = at;
    }
    e.wipeLog.push_back(at);
    std::ranges::sort(e.wipeLog);
    return true;
}

// Until when these wipes (oldest first) keep a place hot (nullopt: no wipe). Each wipe: 60 min, or 6 h when another one
// came before it within 8 h.
inline auto hotUntilOf(const std::vector<std::int64_t>& wipes) -> std::optional<std::int64_t>
{
    std::optional<std::int64_t> until;
    for (std::size_t i = 0; i < wipes.size(); ++i)
    {
        const bool repeat = i > 0 && wipes[i] - wipes[i - 1] <= kRepeatWipeMs;
        const auto end    = wipes[i] + (repeat ? kRepeatHotMs : kHotMs);
        until             = until ? std::max(*until, end) : end;
    }
    return until;
}

// The place's own log and the wipes near it (CAMP_HOT_WIDER). A wipe in both is counted once.
inline auto mergedWipes(const std::vector<std::int64_t>& own, std::vector<std::int64_t> near) -> std::vector<std::int64_t>
{
    const auto known = near;
    for (const std::int64_t at : own)
    {
        if (std::ranges::none_of(known, [&](const std::int64_t w) { return std::abs(w - at) <= kWipeDedupeMs; }))
        {
            near.push_back(at);
        }
    }
    std::ranges::sort(near);
    return near;
}

inline auto wipeHotUntil(const SpotEntry& e) -> std::optional<std::int64_t>
{
    return e.nearLog.empty() ? hotUntilOf(e.wipeLog) : hotUntilOf(mergedWipes(e.wipeLog, e.nearLog));
}

inline auto isWipeHot(const Book& book, const std::uint32_t spotId, const std::int64_t now) -> bool
{
    const auto it = book.find(spotId);
    if (spotId == 0 || it == book.end())
    {
        return false;
    }
    const auto until = wipeHotUntil(it->second);
    return until && *until > now;
}

// Hot by links/adds or a wipe in the last hour (isHot), or by the longer wipe memory.
inline auto isBoundHot(const Book& book, const std::uint32_t spotId, const std::int64_t now) -> bool
{
    return isHot(book, spotId, now) || isWipeHot(book, spotId, now);
}

// How far a pick may fall back when no cool spot is left.
enum class HotFall : std::uint8_t
{
    CoolOnly, // the row is passed over like a full one
    NotWiped, // a spot hot only from links/adds may do; one that wiped a party never
    Any,      // nothing else is left anywhere: today's fallback, a wipe-hot spot last
};

// The pick on the cool spots, then as far down as `fall` allows. `none` is returned when nothing was found on the spots
// that may be used.
template <typename T, typename R, typename IdOf, typename Pick, typename Found>
auto pickBound(const std::vector<T>& spots, const HotFall fall, const Book& book, const std::int64_t now, R none, IdOf&& idOf, Pick&& pick, Found&& found) -> R
{
    const auto without = [&](auto&& hot)
    {
        std::vector<T> out = spots;
        std::erase_if(out, [&](const T& s) { return hot(static_cast<std::uint32_t>(idOf(s))); });
        return out;
    };
    const auto cool = without([&](const std::uint32_t id) { return isBoundHot(book, id, now); });
    if (auto out = pick(cool); found(out) || cool.size() == spots.size())
    {
        return out;
    }
    if (fall == HotFall::CoolOnly)
    {
        return none;
    }
    const auto unwiped = without([&](const std::uint32_t id) { return isWipeHot(book, id, now); });
    if (auto out = pick(unwiped); found(out) || unwiped.size() == spots.size())
    {
        return out;
    }
    return fall == HotFall::Any ? pick(spots) : none;
}

// True when a pick that may fall back as far as `fall` must not use this spot (or cell).
inline auto heatRefuses(const Book& book, const std::uint32_t spotId, const std::int64_t now, const HotFall fall) -> bool
{
    return fall == HotFall::CoolOnly ? isBoundHot(book, spotId, now) : fall == HotFall::NotWiped && isWipeHot(book, spotId, now);
}

// Who is asking for a table camp.
enum class HeatAsk : std::uint8_t
{
    HeadOut, // any party that needs a camp: always gets one
    Chain,   // a walk that ran out asks for its own camp again: links do not turn it away, a wipe does
    Leave,   // a party on a spot that wiped a party: only a free, cool camp is worth the walk
};

// The table pick's runs, pick(fall, skipFull), the first camp found wins: free and cool; free and hot only from links;
// every spot taken (the crowd at the row's mobs), still never a spot that wiped a party; anything (that spot last).
// beyond (CAMP_HOT_WIDER): asked after those and before a spot that wiped a party: a cool camp past the head-out's walk limit.
template <typename Pick, typename Beyond>
auto heatRuns(const HeatAsk ask, Pick&& pick, Beyond&& beyond) -> decltype(pick(HotFall::Any, false))
{
    if (auto got = pick(HotFall::CoolOnly, true); got || ask == HeatAsk::Leave)
    {
        return got;
    }
    if (auto got = pick(HotFall::NotWiped, true))
    {
        return got;
    }
    if (auto got = pick(HotFall::NotWiped, false); got || ask == HeatAsk::Chain)
    {
        return got;
    }
    if (decltype(pick(HotFall::Any, false)) got = beyond())
    {
        return got;
    }
    return pick(HotFall::Any, false);
}

template <typename Pick>
auto heatRuns(const HeatAsk ask, Pick&& pick) -> decltype(pick(HotFall::Any, false))
{
    return heatRuns(ask, pick, [] { return std::nullopt; });
}

// The live cluster of a row with no built spot left, at(fall): cool ground, then hot only from links, then any, as far as
// this pass may go. CAMP_HOT_WIDER asks it for a row with a spot too hot for the pass as well (the spot is hot, not the
// row); without the switch that row is passed over.
template <typename At>
auto coolestCluster(const HotFall heat, At&& at) -> decltype(at(heat))
{
    for (const auto fall : { HotFall::CoolOnly, HotFall::NotWiped, HotFall::Any })
    {
        if (fall <= heat)
        {
            if (auto got = at(fall))
            {
                return got;
            }
        }
    }
    return std::nullopt;
}

// A party leaves the zone only from a spot that wiped a party, never for links alone, and not in its first 10 min there.
inline constexpr std::int64_t kLeaveAfterMs = 10LL * 60 * 1000;

inline auto leavesZone(const Book& book, const std::uint32_t spotId, const std::int64_t now, const std::int64_t hereMs) -> bool
{
    return hereMs >= kLeaveAfterMs && isWipeHot(book, spotId, now);
}

// A camp given as coordinates (no built spot): its memory is the zone and a 40-yalm cell, 20 yalms high (Gusgen Mines and
// other dungeons stack floors 20 apart). Built spot ids are under 2^26 and GM marks have bit 31, so bit 30 is a cell.
inline constexpr float         kCellYalms  = 40.0f;
inline constexpr float         kCellHeight = 20.0f;
inline constexpr float         kCellEdge   = 6.0f; // a camp this close to a cell's edge asks the next cell too
inline constexpr std::uint32_t kCellBit    = 1U << 30;

inline auto cellId(const std::uint16_t zone, const float x, const float y, const float z) -> std::uint32_t
{
    const auto part = [](const float v, const float size, const int half)
    { return static_cast<std::uint32_t>(std::clamp(static_cast<int>(std::floor(v / size + 0.5f)) + half, 0, 2 * half - 1)); };
    return kCellBit | (static_cast<std::uint32_t>(zone & 0x3FF) << 20) | (part(y, kCellHeight, 32) << 14) | (part(x, kCellYalms, 64) << 7) |
           part(z, kCellYalms, 64);
}

inline auto isCell(const std::uint32_t id) -> bool
{
    return (id & (3U << 30)) == kCellBit;
}

// Any cell the point lies in, or within kCellEdge yalms of, is hot.
inline auto cellHot(const Book& book, const std::uint16_t zone, const float x, const float y, const float z, const std::int64_t now,
                    const HotFall fall = HotFall::CoolOnly) -> bool
{
    // The usual case: no hot cell at all, or none in this zone (cell ids are the book's high keys, sorted by zone).
    const auto first = kCellBit | (static_cast<std::uint32_t>(zone & 0x3FF) << 20);
    if (const auto it = book.lower_bound(first); it == book.end() || it->first >= first + (1U << 20))
    {
        return false;
    }
    for (const float dx : { -kCellEdge, kCellEdge })
    {
        for (const float dy : { -2.0f, 2.0f })
        {
            for (const float dz : { -kCellEdge, kCellEdge })
            {
                if (heatRefuses(book, cellId(zone, x + dx, y + dy, z + dz), now, fall))
                {
                    return true;
                }
            }
        }
    }
    return false;
}

// "spot 132579", or "cell 0,-40,160" (the cell's middle: x,y,z).
inline auto spotText(const std::uint32_t id) -> std::string
{
    if (!isCell(id))
    {
        return "spot " + std::to_string(id);
    }
    const auto at = [&](const int shift, const std::uint32_t mask, const int half, const float size)
    { return std::to_string((static_cast<int>((id >> shift) & mask) - half) * static_cast<int>(size)); };
    return "cell " + at(7, 0x7F, 64, kCellYalms) + "," + at(14, 0x3F, 32, kCellHeight) + "," + at(0, 0x7F, 64, kCellYalms);
}

// A camp's dangerous neighbour (logged only): an aggressive mob this far over the party, this close to the camp.
inline constexpr int   kNeighbourOver   = 10;
inline constexpr float kNeighbourYalms  = 30.0f;

inline auto dangerousNeighbour(const bool aggressive, const int mobLevel, const int partyAvg, const float away) -> bool
{
    return aggressive && mobLevel >= partyAvg + kNeighbourOver && away <= kNeighbourYalms;
}

// ---- 6. CAMP_HOT_WIDER: a wipe counts for every camp near its dead ----

// 41.5.97 h3, Gusgen Mines: Kelric's, Sasabe's and Kroei's parties wiped in one room in 16 min and each marked only its own
// 40-yalm cell. From the dead of one wipe to the next party's camp or dead was 3 to 17 yalms there, and Edwin's dead of 40
// min before lay 23 to 33 from those camps. 40 covers that, is the distance at which two camps are one spot (campBlocked)
// and stays under the 50 a puller goes, so a camp in the next room (Cesaire's, 96 yalms off) stays open.
inline constexpr float kWipeReach  = 40.0f;
inline constexpr float kWipeFloor  = 10.0f; // more height than this between them: another floor (dungeons stack them 20 apart)
inline constexpr float kGroundFold = 5.0f;  // dead this close together are one place

struct Ground
{
    float x{};
    float y{};
    float z{};
};

inline auto flatAway(const Ground& a, const Ground& b) -> float
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

inline auto inWipeReach(const Ground& dead, const Ground& camp) -> bool
{
    return std::abs(dead.y - camp.y) <= kWipeFloor && flatAway(dead, camp) <= kWipeReach;
}

// A death that belongs to this camp: up to a puller's reach away, on its floor.
inline auto diedNearCamp(const Ground& dead, const Ground& camp) -> bool
{
    return std::abs(dead.y - camp.y) <= kWipeFloor && flatAway(dead, camp) <= kSpreadNearWideYalms;
}

// True: a new place.
inline auto foldGround(std::vector<Ground>& ground, const Ground& at) -> bool
{
    if (std::ranges::any_of(ground, [&](const Ground& g) { return std::abs(g.y - at.y) <= kGroundFold && flatAway(g, at) <= kGroundFold; }))
    {
        return false;
    }
    ground.push_back(at);
    return true;
}

// Where a wipe's dead lay, for a wipe booked to this camp: those that died near it (one that died on its way back, or on
// another floor, marks nothing). Empty: only the camp's own spot or cell is hot.
inline auto wipeGround(const std::vector<Ground>& dead, const Ground& camp) -> std::vector<Ground>
{
    std::vector<Ground> out;
    for (const auto& at : dead)
    {
        if (diedNearCamp(at, camp))
        {
            foldGround(out, at);
        }
    }
    return out;
}

struct Wipe
{
    std::int64_t        at{}; // ms
    std::uint32_t       party{}; // the leader's id: two parties wiping within minutes are two wipes
    std::uint32_t       spot{};  // the camp it was booked to (spot or cell id)
    std::string         who;     // the leader's name, for the log
    std::vector<Ground> ground;
};

using Wipes = std::map<std::uint16_t, std::vector<Wipe>>; // by zone

struct WideNoted
{
    Wipe wipe{};  // as it is known now
    bool fresh{}; // it was not known
    bool grew{};  // it was, without some of these places
};

// One wipe, whole or some of its places. The same party within kWipeDedupeMs is the same wipe. fresh or grew: the caller
// marks the built spots (noteNear) with the wipe returned.
inline auto noteWideWipe(Wipes& wipes, const std::uint16_t zone, const Wipe& wipe) -> WideNoted
{
    auto& rows = wipes[zone];
    for (auto& w : rows)
    {
        if (w.party == wipe.party && std::abs(w.at - wipe.at) <= kWipeDedupeMs)
        {
            bool grew = false;
            for (const auto& at : wipe.ground)
            {
                grew = foldGround(w.ground, at) || grew;
            }
            return { w, false, grew };
        }
    }
    rows.push_back(wipe);
    std::ranges::sort(rows, {}, &Wipe::at);
    return { wipe, true, false };
}

inline void pruneWipes(Wipes& wipes, const std::int64_t now)
{
    for (auto& [zone, rows] : wipes)
    {
        std::erase_if(rows, [&](const Wipe& w) { return now - w.at > kWipeLogMs; });
    }
    std::erase_if(wipes, [](const auto& row) { return row.second.empty(); });
}

inline auto wipeReaches(const Wipe& wipe, const Ground& camp) -> bool
{
    return std::ranges::any_of(wipe.ground, [&](const Ground& g) { return inWipeReach(g, camp); });
}

// The latest wipe that reaches this camp, for the log (nullptr: none).
inline auto lastWipeNear(const Wipes& wipes, const std::uint16_t zone, const std::uint32_t spot, const Ground& camp) -> const Wipe*
{
    const Wipe* out = nullptr;
    if (const auto it = wipes.find(zone); it != wipes.end())
    {
        for (const auto& w : it->second)
        {
            if ((spot != 0 && w.spot == spot) || wipeReaches(w, camp))
            {
                out = &w;
            }
        }
    }
    return out;
}

// One wipe onto a built spot's record, once however often it is asked. The caller asks every built spot of the zone when
// the wipe is new or grew.
inline auto noteNear(Book& book, const Wipe& wipe, const std::uint16_t zone, const std::uint32_t spotId, const Ground& center) -> bool
{
    if (spotId == 0 || (wipe.spot != spotId && !wipeReaches(wipe, center)))
    {
        return false;
    }
    auto& e = book[spotId];
    if (e.zone == 0)
    {
        e.zone   = zone;
        e.lastMs = wipe.at;
    }
    if (std::ranges::find(e.nearLog, wipe.at) != e.nearLog.end())
    {
        return false;
    }
    e.nearLog.push_back(wipe.at);
    std::ranges::sort(e.nearLog);
    return true;
}

// Until when wipes keep a camp given as coordinates hot (nullopt: they do not, now): the wipes that reach it, and the older
// memory of its own cells (cellHot's).
inline auto pointHotUntil(const Book& book, const Wipes& wipes, const std::uint16_t zone, const Ground& at, const std::int64_t now) -> std::optional<std::int64_t>
{
    std::vector<std::int64_t> near;
    if (const auto it = wipes.find(zone); it != wipes.end())
    {
        for (const auto& w : it->second)
        {
            if (wipeReaches(w, at))
            {
                near.push_back(w.at);
            }
        }
    }
    auto until = hotUntilOf(near);
    if (cellHot(book, zone, at.x, at.y, at.z, now, HotFall::NotWiped))
    {
        for (const float dx : { -kCellEdge, kCellEdge })
        {
            for (const float dy : { -2.0f, 2.0f })
            {
                for (const float dz : { -kCellEdge, kCellEdge })
                {
                    if (const auto cell = book.find(cellId(zone, at.x + dx, at.y + dy, at.z + dz)); cell != book.end())
                    {
                        const auto end = hotUntilOf(mergedWipes(cell->second.wipeLog, near));
                        until          = std::max(until, end); // nullopt sorts first
                    }
                }
            }
        }
    }
    return until && *until > now ? until : std::nullopt;
}

// The switch went off: nothing of it is left in the book.
inline void dropWider(Book& book, Wipes& wipes)
{
    wipes.clear();
    for (auto& [id, e] : book)
    {
        e.nearLog.clear();
    }
}

// A camp that wiped a party is asked about again once: `asked` is what was asked last (the camp, walking to it or on it, and
// until when it was hot then). A newer wipe there, or arriving, asks again.
struct HotAsked
{
    std::uint32_t camp{};
    bool          here{};
    std::int64_t  until{};
};

enum class HotStep : std::uint8_t
{
    None,
    Wait, // a fight, or not rested yet at camp
    Ask,
};

inline auto hotStep(const HotAsked& asked, const std::uint32_t camp, const bool here, const std::optional<std::int64_t> until, const bool busy, const bool rested) -> HotStep
{
    if (!until || (asked.camp == camp && asked.here == here && *until <= asked.until + kWipeDedupeMs))
    {
        return HotStep::None;
    }
    return busy || (here && !rested) ? HotStep::Wait : HotStep::Ask;
}

// A camped party's move to a cool camp, found and not yet begun.
enum class LeaveStep : std::uint8_t
{
    Cancel, // too late, or the leader that asked is gone: the party stays, with nothing left of the request
    Wait,   // a mob on the party, the puller out, or not rested
    Go,
};

inline auto leaveStep(const bool live, const bool ownLeader, const bool busy, const bool rested) -> LeaveStep
{
    return !live || !ownLeader ? LeaveStep::Cancel : busy || !rested ? LeaveStep::Wait : LeaveStep::Go;
}

// Somebody besides the leader is still in the party that asked. asked: its members then (the leader alone: still that party).
inline auto sameParty(const std::vector<std::uint32_t>& asked, const std::vector<std::uint32_t>& now, const std::uint32_t leader) -> bool
{
    const auto other = [&](const std::uint32_t id) { return id != leader; };
    return std::ranges::none_of(asked, other) || std::ranges::any_of(asked, [&](const std::uint32_t id) { return other(id) && std::ranges::find(now, id) != now.end(); });
}

// A move found earlier, looked at again as it begins. bandOk: the band rows' own rules (a real player in the zone, the party
// limit, the guards); lo..hi: the row's levels (0..0: a camp with no table row).
inline auto leaveStillGood(const bool open, const bool cool, const bool bandOk, const int average, const int lo, const int hi) -> bool
{
    return open && cool && bandOk && ((lo == 0 && hi == 0) || (average >= lo && average <= hi));
}

// Seconds to the next look at a leader's camp: soon while a pull, a fight or a rest holds the ask, or the gap is missed.
inline constexpr auto lookAgainSec(const HotStep step) -> int
{
    return step == HotStep::Wait ? 2 : 10;
}

// The farthest a cool camp may be when only its distance keeps a party off it: two head-outs of 2 zone lines each.
inline constexpr int kFarCoolLines = 4;

inline auto farCoolFits(const int hops) -> bool
{
    return hops >= 0 && hops <= kFarCoolLines;
}

// "Kelric's wipe 17 min ago"
inline auto wipeText(const Wipe& w, const std::int64_t now) -> std::string
{
    return w.who + "'s wipe " + std::to_string(std::max<std::int64_t>(0, now - w.at) / 60'000) + " min ago";
}

// ---- 3. Window on the fighters ----
inline constexpr int kOutlierGap  = 10; // a member this far above the next-highest
inline constexpr int kOutlierOver = 3;  // counts as the next-highest + this

struct FighterAvg
{
    int  avg{};
    bool capped{};
};

// The present average (rounded as pullLevels rounds: (sum + n/2) / n) with the top member capped at the next-highest +
// kOutlierOver when it is kOutlierGap or more above it.
inline auto fighterAvg(std::vector<int> levels) -> FighterAvg
{
    FighterAvg out;
    if (levels.empty())
    {
        return out;
    }
    std::ranges::sort(levels, std::greater<>{});
    if (levels.size() >= 2 && levels[0] - levels[1] >= kOutlierGap)
    {
        levels[0]  = levels[1] + kOutlierOver;
        out.capped = true;
    }
    int sum = 0;
    for (const int l : levels)
    {
        sum += l;
    }
    const int n = static_cast<int>(levels.size());
    out.avg     = (sum + n / 2) / n;
    return out;
}

// ---- 4. The hourly census ----
inline constexpr std::int64_t kCensusMs = 60LL * 60 * 1000;

struct Census
{
    bool                         on{};
    std::int64_t                 startMs{};
    std::set<std::uint32_t>      capRefused; // distinct mobs refused by the pull distance cap
    std::set<std::uint32_t>      hotSpots;   // distinct spots that turned hot
    int                          movesOff{}; // parties moved off a hot spot
    std::set<std::uint32_t>      outliers;   // distinct parties (leader id) whose window was outlier-capped
    // CAMP_HOT_WIDER, distinct parties (leader id): a pick passed over a camp that wiped a party, a party left one or turned
    // off its way to one, a party went to one because nothing else was left.
    std::set<std::uint32_t>      turnedAway;
    std::set<std::uint32_t>      moved;
    std::set<std::uint32_t>      tookWiped;
};

inline auto censusDue(Census& c, const std::int64_t now) -> bool
{
    if (c.startMs == 0)
    {
        c.startMs = now > 0 ? now : 1;
        return false;
    }
    return now - c.startMs >= kCensusMs;
}

inline void censusReset(Census& c, const std::int64_t now)
{
    const bool on = c.on;
    c             = {};
    c.on          = on;
    c.startMs     = now > 0 ? now : 1;
}

// The hour starts over when the switch turns on.
inline void censusSwitch(Census& c, const bool on, const std::int64_t now)
{
    if (on && !c.on)
    {
        c.on = true;
        censusReset(c, now);
    }
    c.on = on;
}

inline auto censusText(const Census& c) -> std::string
{
    return "bots: campdanger hour: pulls refused by the distance cap " + std::to_string(c.capRefused.size()) + ", hot spots " +
           std::to_string(c.hotSpots.size()) + ", moves off hot spots " + std::to_string(c.movesOff) + ", outlier-capped windows " +
           std::to_string(c.outliers.size());
}

inline auto widerText(const Census& c) -> std::string
{
    return "bots: hot camps hour: parties turned away from a camp that wiped a party " + std::to_string(c.turnedAway.size()) + ", moved off or away from one " +
           std::to_string(c.moved.size()) + ", still took one " + std::to_string(c.tookWiped.size());
}

// One book and one census per process (every translation unit shares these).
inline auto book() -> Book&
{
    static Book b;
    return b;
}

inline auto wideWipes() -> Wipes&
{
    static Wipes w;
    return w;
}

inline auto census() -> Census&
{
    static Census c;
    return c;
}

} // namespace bots::campdanger
