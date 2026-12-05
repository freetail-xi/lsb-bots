#pragma once

// S415 R19. What a party puller may take, and the safety after a bad pull. No server types:
// tests/pull_cap_test.cc compiles this header alone.
//
// - Camp band (no switch): a party's pull is never above its average level + kBandOver. That is the top of the band
//   a camp row's targets are built for (tools/build_camps.py: a party of level L fights L+1..L+5), and the top of
//   campPreferredMob. The usual pick measured from levelOf() (the party's HIGHEST level) plus up to 5, so a level 11
//   party with one level 13 member could take a level 18 Goblin Butcher.
// - Short-party cap (PARTY_LOCAL_FIRST): with fewer than kFullParty members present in the camp zone (alive), the
//   pull is capped at the present members' average + shortCapOver(present). Present also sizes the usual gap
//   (sizeGap), which counted absent members.
// - Party rest (PARTY_LOCAL_FIRST): a pull where any member fell under kHeavyHPP (a death counts as 0) has the
//   party rest to full before the next one, for at most kRestCapMs.
// - Wipe (PARTY_LOCAL_FIRST): kWipeDead or more members dead within kWipeWindowMs, with at most one of the party
//   at camp left standing, marks the camp zone unsafe for that level and below for kUnsafeMs.

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace bots::pullcap
{

inline constexpr int kFullParty = 6;
inline constexpr int kBandOver  = 5; // the camp band's top above the party average
inline constexpr int kShortNever = 3; // a short party never pulls above its present average + this

// Levels above the present average a party with `present` members at camp may pull; nullopt: not short (as before).
// <= 3: the average (Easy Prey to Even Match by con); 4: +1; 5: +2. Never past kShortNever.
inline auto shortCapOver(const int present) -> std::optional<int>
{
    if (present >= kFullParty)
    {
        return std::nullopt;
    }
    const int over = present <= 3 ? 0 : present == 4 ? 1 : 2;
    return std::min(over, kShortNever);
}

// toughestGap's size rule: a full party up to very tough, a small one not much past an even match.
inline auto sizeGap(const int size) -> int
{
    return size >= 5 ? 5 : size >= 3 ? 3 : 2;
}

struct PullLevels
{
    int  level{};    // the level the weakest/toughest gaps are measured from
    int  toughest{}; // highest gap allowed above level (all rules)
    int  uncapped{}; // the same without the short-party cap (for the skip line)
    int  present{};
    int  presentAvg{};
    bool shortCapped{}; // the short-party cap is in force
};

// level: levelOf() (highest; lowest with a real player). size: the party as before (with trusts). avgAll: the party's
// average. present/presentAvg: members (and trusts) in the camp zone and alive, and their average level.
inline auto pullLevels(const int level, const int size, const int avgAll, const bool localFirst, const int present, const int presentAvg) -> PullLevels
{
    PullLevels out;
    out.present    = present;
    out.presentAvg = presentAvg;
    const int ceiling = avgAll + kBandOver;
    // The highest member so far above the average that the ceiling sits under its own level: measure from the
    // average, or the weak side would be empty too and nothing could be pulled.
    out.level = ceiling < level ? avgAll : level;
    if (!localFirst)
    {
        out.toughest = std::min(sizeGap(size), ceiling - out.level);
        out.uncapped = out.toughest;
        return out;
    }
    const auto over = shortCapOver(present);
    // A short party measures from its present average when that is lower, so the weak side follows the cap down.
    if (over && presentAvg > 0)
    {
        out.level = std::min(out.level, presentAvg);
    }
    out.uncapped = std::min(sizeGap(present), ceiling - out.level);
    out.toughest = out.uncapped;
    if (over && presentAvg > 0)
    {
        out.toughest    = std::min(out.toughest, presentAvg + *over - out.level);
        out.shortCapped = true;
    }
    return out;
}

// The highest mob level a pull may take under these levels.
inline auto maxPullLevel(const PullLevels& lv) -> int
{
    return lv.level + lv.toughest;
}

// ---- Party rest ----

inline constexpr int          kHeavyHPP  = 25;
inline constexpr int          kHeavyDead = 2;
inline constexpr std::int64_t kRestCapMs = 5 * 60 * 1000;

// lowPct: each sampled member's lowest HP during the pull, percent of max (0 for a death).
inline auto heavyPull(const std::vector<int>& lowPct) -> bool
{
    const auto dead = std::ranges::count(lowPct, 0);
    return dead >= kHeavyDead || std::ranges::any_of(lowPct, [](const int p) { return p < kHeavyHPP; });
}

// The party rest is over: everyone present is full, or the cap has run out.
inline auto restOver(const bool allFull, const std::int64_t since, const std::int64_t now) -> bool
{
    return allFull || now - since >= kRestCapMs;
}

// ---- Wipe ----

inline constexpr int          kWipeDead     = 3;
inline constexpr std::int64_t kWipeWindowMs = 3 * 60 * 1000;
inline constexpr std::int64_t kUnsafeMs     = 30 * 60 * 1000;

// involved: members at camp now plus the recently dead who have left; dead: deaths in the window.
inline auto isWipe(const int involved, const int dead) -> bool
{
    return dead >= kWipeDead && dead >= involved - 1;
}

// Deaths by member id (ms when first seen dead); entries older than the window are dropped.
inline void pruneDeaths(std::map<std::uint32_t, std::int64_t>& deaths, const std::int64_t now)
{
    std::erase_if(deaths, [&](const auto& kv) { return now - kv.second > kWipeWindowMs; });
}

struct UnsafeCamp
{
    std::uint16_t zone{};
    int           level{}; // unsafe for parties at this average level and below
    std::int64_t  until{};
};

inline auto unsafeCamps() -> std::vector<UnsafeCamp>&
{
    static std::vector<UnsafeCamp> rows;
    return rows;
}

inline void markUnsafe(std::vector<UnsafeCamp>& rows, const std::uint16_t zone, const int level, const std::int64_t now)
{
    std::erase_if(rows, [&](const UnsafeCamp& r) { return r.until <= now || (r.zone == zone && r.level <= level); });
    rows.push_back(UnsafeCamp{ zone, level, now + kUnsafeMs });
}

// Ms left on the mark that covers this zone for a party of `level`, 0 when none.
inline auto unsafeLeft(const std::vector<UnsafeCamp>& rows, const std::uint16_t zone, const int level, const std::int64_t now) -> std::int64_t
{
    std::int64_t left = 0;
    for (const auto& r : rows)
    {
        if (r.zone == zone && level <= r.level && r.until > now)
        {
            left = std::max(left, r.until - now);
        }
    }
    return left;
}

} // namespace bots::pullcap
