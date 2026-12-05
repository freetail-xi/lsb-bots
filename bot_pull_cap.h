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
//   at camp left standing, marks the camp zone unsafe for that level and below for kUnsafeMs. S415 R20: the process
//   table, plus char vars on the party's bots (packMark/carriedLeft) so a head-out on another map process sees it.
//   S415 R21: the mark is that party's only (the table is keyed by its leader's id), never zone-wide.

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

namespace bots::pullcap
{

inline constexpr int kFullParty = 6;
inline constexpr int kBandOver  = 5; // the camp band's top above the party average
inline constexpr int kShortNever = 3; // a short party never pulls above its present average + this
// S415 R20: nothing pullable under the short cap for this long allows one more level (the notch).
inline constexpr std::int64_t kShortDryMs = 2 * 60 * 1000;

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
// average. present/presentAvg: members (and trusts) at camp (alive, in the camp zone, within the gather range of the
// camp: membersAtCamp's test), and their average level. notch (S415 R20): the short cap has left nothing pullable for
// kShortDryMs, so it allows one level more (still never past kShortNever).
inline auto pullLevels(const int level, const int size, const int avgAll, const bool localFirst, const int present, const int presentAvg,
                       const bool notch = false) -> PullLevels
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
        const int capOver = notch ? std::min(*over + 1, kShortNever) : *over;
        out.toughest    = std::min(out.toughest, presentAvg + capOver - out.level);
        out.shortCapped = true;
    }
    return out;
}

// The highest mob level a pull may take under these levels.
inline auto maxPullLevel(const PullLevels& lv) -> int
{
    return lv.level + lv.toughest;
}

// S415 R20: the short cap has refused every mob in reach since `since` (ms, 0: not dry): the notch is due.
inline auto shortNotchDue(const std::int64_t since, const std::int64_t now) -> bool
{
    return since != 0 && now - since >= kShortDryMs;
}

// S415 R21: the short party's stall, one step per Waiting check. Notch: the cap has refused a mob and nothing was
// pullable for kShortDryMs, so one level more. Dry: with the notch in force, still nothing pullable for kShortDryMs
// more, so the spot counts as dry (watchCampLevel moves the party to another spot or camp).
struct ShortStall
{
    std::int64_t drySince{};   // ms the cap first left nothing pullable (0: not running)
    int          notchTier{-1}; // shortCapOver tier the notch was given for, -1: no notch
    std::int64_t stuckSince{}; // ms the notch has had nothing pullable since (0: not running)
    bool         dry{};        // the spot is dry for this short party
};

enum class StallEvent
{
    None,
    Notch,
    Dry,
};

// capped: the short cap is in force; present: members at camp (its tier is shortCapOver(present)); pullable: a mob was
// picked; skipped: the cap kept the puller off a mob this look. A clock keeps running while the skipped mob is briefly
// missing (not pullable, nothing skipped); only something pullable stops it. The notch (and the dry mark) reset when
// the cap stops applying or its tier changes, not when the raw count changes inside one tier.
inline auto shortStallStep(ShortStall& s, const bool capped, const int present, const bool pullable, const bool skipped, const std::int64_t now)
    -> StallEvent
{
    const auto over = shortCapOver(present);
    if (!capped || !over)
    {
        s = ShortStall{};
        return StallEvent::None;
    }
    if (s.notchTier >= 0 && s.notchTier != *over)
    {
        s = ShortStall{};
    }
    if (pullable)
    {
        s.drySince   = 0;
        s.stuckSince = 0;
        s.dry        = false;
        return StallEvent::None;
    }
    if (s.notchTier < 0)
    {
        if (s.drySince == 0)
        {
            s.drySince = skipped ? now : 0;
            return StallEvent::None;
        }
        if (!shortNotchDue(s.drySince, now))
        {
            return StallEvent::None;
        }
        s.notchTier  = *over;
        s.drySince   = 0;
        s.stuckSince = now;
        return StallEvent::Notch;
    }
    if (s.dry)
    {
        return StallEvent::None;
    }
    if (s.stuckSince == 0)
    {
        s.stuckSince = skipped ? now : 0;
        return StallEvent::None;
    }
    if (!shortNotchDue(s.stuckSince, now))
    {
        return StallEvent::None;
    }
    s.dry = true;
    return StallEvent::Dry;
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

// S415 R20: the cap clock starts the first time the rest is actually judged (waitingOn gets past the dead and the weak),
// not when the heavy pull ended. since: 0 when not started yet.
inline auto restClock(const std::int64_t since, const std::int64_t now) -> std::int64_t
{
    return since == 0 ? now : since;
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

// S415 R21: one member seen this check. A death is recorded once per body: `recorded` holds the ids already recorded
// and still dead, so a body still lying there when its death ages out of the window is not recorded again (which
// re-marked the wipe at the 3-min prune). Seen alive, the id leaves `recorded`; a later death counts again.
inline void noteMember(std::map<std::uint32_t, std::int64_t>& deaths, std::set<std::uint32_t>& recorded, const std::uint32_t id, const bool dead,
                       const std::int64_t now)
{
    if (!dead)
    {
        recorded.erase(id);
        return;
    }
    if (recorded.insert(id).second)
    {
        deaths.try_emplace(id, now);
    }
}

// S415 R20: one check of the wipe watch, after the deaths were pruned. True: mark the camp now. Once per wipe: `wiped`
// stays set until no recorded death is left in the window (the raised or homepointed dead stay recorded until then).
// S415 R21: and nobody in the zone is still dead (stillDead), so bodies left lying past the window do not clear it.
inline auto wipeStep(bool& wiped, const int involved, const int dead, const bool stillDead = false) -> bool
{
    if (dead == 0)
    {
        if (!stillDead)
        {
            wiped = false;
        }
        return false;
    }
    if (wiped || !isWipe(involved, dead))
    {
        return false;
    }
    wiped = true;
    return true;
}

// S415 R20: the mark's level. partyAvg is the whole party's average (averageLevel, what startHeadOut asks with: a
// member away from camp raises it); campAvg the average of those in the camp zone. The higher one, so the party that
// wiped is always covered.
inline auto wipeMarkLevel(const int partyAvg, const int campAvg) -> int
{
    return std::max(partyAvg, campAvg);
}

// Deaths by member id (ms when first seen dead); entries older than the window are dropped.
inline void pruneDeaths(std::map<std::uint32_t, std::int64_t>& deaths, const std::int64_t now)
{
    std::erase_if(deaths, [&](const auto& kv) { return now - kv.second > kWipeWindowMs; });
}

// S415 R21: a mark belongs to the party that wiped (party: its leader's id at the wipe). Only that party's head-out
// leaves the zone out; other parties on the process are not affected.
struct UnsafeCamp
{
    std::uint32_t party{};
    std::uint16_t zone{};
    int           level{}; // unsafe for parties at this average level and below
    std::int64_t  until{};
};

inline auto unsafeCamps() -> std::vector<UnsafeCamp>&
{
    static std::vector<UnsafeCamp> rows;
    return rows;
}

inline void markUnsafe(std::vector<UnsafeCamp>& rows, const std::uint32_t party, const std::uint16_t zone, const int level, const std::int64_t now)
{
    std::erase_if(rows, [&](const UnsafeCamp& r) { return r.until <= now || (r.party == party && r.zone == zone && r.level <= level); });
    rows.push_back(UnsafeCamp{ party, zone, level, now + kUnsafeMs });
}

// Ms left on this party's mark that covers this zone for its `level`, 0 when none. Other parties' marks do not count.
inline auto unsafeLeft(const std::vector<UnsafeCamp>& rows, const std::uint32_t party, const std::uint16_t zone, const int level, const std::int64_t now)
    -> std::int64_t
{
    std::int64_t left = 0;
    for (const auto& r : rows)
    {
        if (r.party == party && r.zone == zone && level <= r.level && r.until > now)
        {
            left = std::max(left, r.until - now);
        }
    }
    return left;
}

// ---- S415 R20: the mark carried on the party's characters (char vars), for a head-out on another map process ----
// value: zone << 8 | level; until: unix seconds. Both char vars expire with the mark.

inline auto packMark(const std::uint16_t zone, const int level) -> std::int32_t
{
    return (static_cast<std::int32_t>(zone) << 8) | std::clamp(level, 0, 255);
}

// Ms left on a carried mark for this zone and a party of `level`, 0 when none (or another zone, or expired).
inline auto carriedLeft(const std::int32_t packed, const std::int64_t untilUnix, const std::uint16_t zone, const int level, const std::int64_t nowUnix)
    -> std::int64_t
{
    if (packed <= 0 || untilUnix <= nowUnix)
    {
        return 0;
    }
    const auto markZone  = static_cast<std::uint16_t>(packed >> 8);
    const int  markLevel = packed & 0xFF;
    return markZone == zone && level <= markLevel ? (untilUnix - nowUnix) * 1000 : 0;
}

} // namespace bots::pullcap
