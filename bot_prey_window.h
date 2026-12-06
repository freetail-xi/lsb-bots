#pragma once

// S415 R35 (PARTY_LOCAL_FIRST). The prey window: which mob levels a party may camp on and pull, by /check con, and
// whether a camp row has such prey at all. No server types: tests/prey_window_test.cc compiles this header alone.
//
// Root cause this replaces (JOB_S415_R35_NOTES.md): camp choice tested a fixed band (the party average +1..+5, campMob)
// while the pull rules allowed a much lower window (short cap avg+0..+2, composition cap avg+0..+1). A party was sent
// to camps whose only prey sat above what it may pull, and every stall escape (step-up, lift, composition escape, link
// lift, "the bound is off") then widened the window until something wiped it. Now one window, by con, sizes both:
//
// - Tier (who is at camp): Full = 6+ present with a real healer: Very Tough .. Incredibly Tough (the owner: "a full pt
//   should pull VT to IT"). Mid = 5 present with a real healer, or 6+ with only a low healer: Tough. Low = no healer,
//   or 4 or fewer present: Even Match .. Tough. Every escape ends at the tier's top (conWindow().hi); none goes past it.
// - Camp window: the tier's window cut at the party's own caps before any stall releases them (bot_pull_cap.h
//   shortCapOver, bot_party_comp.h healerCapOver). A camp row is picked only when a family it lists, spawned in that
//   zone, has levels inside it (preyFits). A party with fewer than six (or no healer) does not count linking packs.
// - Con is the server's: /check grades the base exp (charutils::GetBaseExp) on the curve of
//   scripts/globals/exp_difficulty_curve.lua (kConCurve below). The caller passes the exp function.

#include "bot_pull_cap.h"
#include "bot_solo_pick.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::preywin
{

inline constexpr int kFullParty = 6;

// scripts/globals/exp_difficulty_curve.lua: base exp at or above this value checks as that difficulty.
inline constexpr std::array<std::pair<std::uint32_t, SoloCon>, 6> kConCurve{ {
    { 400, SoloCon::IncrediblyTough },
    { 350, SoloCon::VeryTough },
    { 220, SoloCon::Tough },
    { 200, SoloCon::EvenMatch },
    { 160, SoloCon::DecentChallenge },
    { 60, SoloCon::EasyPrey },
} };

inline auto conOfExp(const std::uint32_t exp) -> SoloCon
{
    for (const auto& [at, con] : kConCurve)
    {
        if (exp >= at)
        {
            return con;
        }
    }
    return SoloCon::TooWeak; // Incredibly Easy Prey (mobs 56+) only matters below Easy Prey: not a camp question
}

// exp(level, mobLevel) -> base exp (charutils::GetBaseExp in the module).
template <typename ExpFn>
inline auto conOf(const int level, const int mobLevel, ExpFn&& exp) -> SoloCon
{
    return conOfExp(static_cast<std::uint32_t>(exp(level, mobLevel)));
}

// The lowest mob level that checks at `con` or tougher for this level (the base exp table spans -44..+15).
template <typename ExpFn>
inline auto firstAt(const int level, const SoloCon con, ExpFn&& exp) -> int
{
    for (int mob = std::max(1, level - 10); mob <= level + 15; ++mob)
    {
        if (conOf(level, mob, exp) >= con)
        {
            return mob;
        }
    }
    return level + 16;
}

enum class Tier : std::uint8_t
{
    Low,  // no healer, or 4 or fewer at camp: Even Match .. Tough
    Mid,  // 5 at camp with a real healer, or 6+ with only a low healer: Tough
    Full, // 6+ at camp with a real healer: Very Tough .. Incredibly Tough
};

// present: members (and trusts) at camp, or the party size when it picks a camp. compOver: bot_party_comp.h
// healerCapOver (nullopt: a real healer, or an exempt party - a real player's, a farm; 0: no healer; 1: a low healer
// with a melee tank).
inline auto tierOf(const int present, const std::optional<int> compOver) -> Tier
{
    if (compOver && *compOver == 0)
    {
        return Tier::Low;
    }
    if (present >= kFullParty)
    {
        return compOver ? Tier::Mid : Tier::Full;
    }
    return present == kFullParty - 1 && !compOver ? Tier::Mid : Tier::Low;
}

struct Window
{
    int lo{};
    int hi{};

    [[nodiscard]] auto empty() const -> bool
    {
        return hi < lo;
    }
    [[nodiscard]] auto has(const int level) const -> bool
    {
        return level >= lo && level <= hi;
    }
};

// The tier's window by con for a party of this level (its present average).
template <typename ExpFn>
inline auto conWindow(const Tier tier, const int level, ExpFn&& exp) -> Window
{
    switch (tier)
    {
        case Tier::Full: return Window{ firstAt(level, SoloCon::VeryTough, exp), firstAt(level, SoloCon::IncrediblyTough, exp) };
        case Tier::Mid: return Window{ firstAt(level, SoloCon::Tough, exp), firstAt(level, SoloCon::VeryTough, exp) - 1 };
        case Tier::Low: break;
    }
    return Window{ firstAt(level, SoloCon::EvenMatch, exp), firstAt(level, SoloCon::VeryTough, exp) - 1 };
}

// The levels over the average the party's own caps allow before a stall releases them: the short cap
// (bot_pull_cap.h shortCapOver) and the composition cap. nullopt: neither applies.
inline auto baseOver(const int present, const std::optional<int> compOver) -> std::optional<int>
{
    auto over = pullcap::shortCapOver(present);
    if (compOver)
    {
        over = over ? std::min(*over, *compOver) : *compOver;
    }
    return over;
}

// The link rule's stall lift (bot_party_ready.h LinkStall) may fire only for a full party with a healer at camp: never
// for a short party (its rule refuses every pack: the bats Saphvi / Beryl met) or one without a healer.
inline auto linkLiftOk(const int present, const std::optional<int> compOver) -> bool
{
    return present >= kFullParty && !(compOver && *compOver == 0);
}

struct Fit
{
    Window win;            // the camp window: prey levels this party camps on
    Window con;            // the tier's con window: no escape goes above con.hi
    bool   packsOk{ true }; // linking packs count as prey
    Tier   tier{ Tier::Full };
};

// The party's fit when it picks (or re-checks) a camp. level: its average.
template <typename ExpFn>
inline auto fitFor(const int level, const int present, const std::optional<int> compOver, ExpFn&& exp) -> Fit
{
    Fit out;
    out.tier = tierOf(present, compOver);
    out.con  = conWindow(out.tier, level, exp);
    out.win  = out.con;
    if (const auto over = baseOver(present, compOver))
    {
        out.win.hi = std::min(out.win.hi, level + *over);
        out.win.lo = std::min(out.win.lo, out.win.hi);
    }
    // Packs count as camp prey only for a Full tier: the link rule refuses any pack to a short party, and a full party's
    // pack above its top - 2 (bot_party_ready.h linkRule High), which is all of a low-healer party's window.
    out.packsOk = out.tier == Tier::Full;
    return out;
}

// PARTY_LOCAL_FIRST off: the band camp choice always used (the average +1..+5), packs counted.
inline auto legacyFit(const int level) -> Fit
{
    Fit out;
    out.win = Window{ level + 1, level + 5 };
    out.con = out.win;
    return out;
}

// One live mob against a fit: its level inside the camp window, and not a pack the party must not take.
inline auto mobFits(const Fit& fit, const int mobLevel, const bool packed) -> bool
{
    return fit.win.has(mobLevel) && (fit.packsOk || !packed);
}

// ---- A camp row's real prey ----
// One listed target family as spawned in the row's zone (normal mobs with a spawn point): its level span, and whether it
// spawns in a pack (a mob party of two or more: linkBeside's precondition). A listed name with no spawn there is left out.
struct Family
{
    std::string_view name;
    int              lo{};
    int              hi{};
    bool             packed{};
    int              spawns{};
};

struct RowPrey
{
    std::vector<Family> families;
};

// Families whose spawn span meets the window (packs only when they count).
inline auto preyCount(const RowPrey& row, const Fit& fit) -> int
{
    if (fit.win.empty())
    {
        return 0;
    }
    return static_cast<int>(std::ranges::count_if(row.families, [&](const Family& f)
                                                  { return (fit.packsOk || !f.packed) && f.hi >= fit.win.lo && f.lo <= fit.win.hi; }));
}

inline auto preyFits(const RowPrey& row, const Fit& fit) -> bool
{
    return preyCount(row, fit) > 0;
}

// The row's lowest prey level this party could count (packs only when they count); 0: none.
inline auto preyFloor(const RowPrey& row, const Fit& fit) -> int
{
    int floor = 0;
    for (const auto& f : row.families)
    {
        if ((fit.packsOk || !f.packed) && (floor == 0 || f.lo < floor))
        {
            floor = f.lo;
        }
    }
    return floor;
}

// How far the best fitting family's levels sit from the middle of the window, in half levels (0: centred). -1: none fits.
// pickTableCamp prefers the smaller (prey mid-window).
inline auto fitScore(const RowPrey& row, const Fit& fit) -> int
{
    int best = -1;
    for (const auto& f : row.families)
    {
        if ((!fit.packsOk && f.packed) || f.hi < fit.win.lo || f.lo > fit.win.hi)
        {
            continue;
        }
        const int lo    = std::max(f.lo, fit.win.lo);
        const int hi    = std::min(f.hi, fit.win.hi);
        const int score = std::abs((lo + hi) - (fit.win.lo + fit.win.hi));
        if (best < 0 || score < best)
        {
            best = score;
        }
    }
    return best;
}

// ---- At camp: the stall answer ----
// The window can widen no further: no short cap or composition cap is left in force (none applies, or a stall has
// released it). From here a stall with prey only above the con top marks the spot dry and the party moves.
inline auto windowExhausted(const bool shortCapped, const bool healerCapped) -> bool
{
    return !shortCapped && !healerCapped;
}

// How long a party with only prey above its window waits before the spot is dry: one minute after a stall released a
// cap (it already waited that stall out: pullcap::kBoundDryMs), four (the link stall's length) when no cap ever held.
inline constexpr std::int64_t kWindowDryMs = 4 * 60 * 1000;

inline auto dryAfterMs(const bool released) -> std::int64_t
{
    return released ? pullcap::kBoundDryMs : kWindowDryMs;
}

} // namespace bots::preywin
