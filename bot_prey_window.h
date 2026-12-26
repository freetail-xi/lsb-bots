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
//   S415 R42 (R38's "6+ with a low healer is Full, uncapped" is gone since R41): "low" is per job
//   (bot_party_comp.h healerLowAt); 6+ with only a low healer gets healerCapOver avg + kLowHealerFullOver (1), so it
//   is Mid, with the link rule kept on and no linking packs as camp prey (bot_pull.cpp pullLevels / partyPreyFit).
// - Camp window: the tier's window cut at the party's own caps before any stall releases them (bot_pull_cap.h
//   shortCapOver, bot_party_comp.h healerCapOver). A camp row is picked only when a family it lists, spawned in that
//   zone, has levels inside it (preyFits). A party with fewer than six (or no healer) does not count linking packs.
// - Con is the server's: /check grades the base exp (charutils::GetBaseExp) on the curve of
//   scripts/globals/exp_difficulty_curve.lua (kConCurve below). The caller passes the exp function.

#include "bot_party_ready.h"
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
// with a melee tank; S415 R42: with 6+ here and fullOk, kLowHealerFullOver, also 1), so a low-healer party is never
// Full (R38's nullopt for 6+ is gone since R41).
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
    Window win;            // the camp window: prey levels this party camps on (S415 R35b: it RANKS camps and spots only)
    Window con;            // the tier's con window: no escape goes above con.hi
    bool   packsOk{ true }; // linking packs count as prey
    Tier   tier{ Tier::Full };
    // S415 R35b: the pull window before any stall (the pull's weak side, kLiveUnder, up to win.hi: the con top where no
    // cap holds). A camp row, a spot and the stay are LIVE when they hold prey here (preyFits, mobFits, noteSeen,
    // pickLiveSpot): a full party's narrow VT..IT window must not empty a spot that holds Tough prey it pulls.
    Window live;
};

// The pull's weak side below the average (bot_pull.cpp kWeakestGap): what the puller takes when nothing tougher is near.
inline constexpr int kLiveUnder = -3;
// A real player's / farm party's pull ceiling over the average: the camp band (pullcap::kBandOver).
inline constexpr int kExemptOver = pullcap::kBandOver;

// The party's fit when it picks (or re-checks) a camp. level: its average. exempt (S415 R35b): a real player's party or a
// farm (compCapOver's exemptions; compOver is nullopt): its pull is never raised past the camp band (conRaise false), so
// its camp window is cut there too: [min(con lo, L+1), min(con top, L+kExemptOver)], and a short one camps on its short
// pull window (the weak side up to its short cap), not [L,L].
template <typename ExpFn>
inline auto fitFor(const int level, const int present, const std::optional<int> compOver, ExpFn&& exp, const bool exempt = false) -> Fit
{
    Fit out;
    out.tier = tierOf(present, compOver);
    out.con  = conWindow(out.tier, level, exp);
    out.win  = out.con;
    const auto over = baseOver(present, compOver);
    if (exempt)
    {
        out.win.hi = std::min(out.con.hi, level + kExemptOver);
        out.win.lo = std::min(out.con.lo, level + 1);
        if (over)
        {
            out.win.hi = std::min(out.win.hi, level + *over);
            out.win.lo = level + kLiveUnder; // the short party's whole pull window
        }
        out.win.lo = std::min(out.win.lo, out.win.hi);
    }
    else if (over)
    {
        out.win.hi = std::min(out.win.hi, level + *over);
        out.win.lo = std::min(out.win.lo, out.win.hi);
    }
    out.live = Window{ std::min(out.win.lo, level + kLiveUnder), out.win.hi };
    // Packs count as camp prey only for a Full tier: the link rule refuses any pack to a short party, and a full party's
    // pack above its top - 2 (bot_party_ready.h linkRule High), which is all of a low-healer party's window.
    out.packsOk = out.tier == Tier::Full;
    return out;
}

// DELKFUTT_TOUGH_26 (bot_band_camps.h toughAllowed decides the row and the level): a Full party's camp window starts at
// level + over instead of Very Tough. Only the preference and the row's rank move: the pull window (live) and every top
// (win.hi, con.hi, the caps) stay.
inline auto allowTough(Fit fit, const int level, const int over) -> Fit
{
    if (fit.tier == Tier::Full)
    {
        fit.win.lo = std::min(fit.win.lo, level + over);
    }
    return fit;
}

// PARTY_LOCAL_FIRST off: the band camp choice always used (the average +1..+5), packs counted.
inline auto legacyFit(const int level) -> Fit
{
    Fit out;
    out.win  = Window{ level + 1, level + 5 };
    out.con  = out.win;
    out.live = out.win;
    return out;
}

// One live mob against a fit: its level inside the LIVE (pull) window, and not a pack the party must not take.
// S415 R35b: liveness (a spot, the stay's seen list, a row's live check) is judged here, not on the narrow camp window.
inline auto mobFits(const Fit& fit, const int mobLevel, const bool packed) -> bool
{
    return fit.live.has(mobLevel) && (fit.packsOk || !packed);
}

// The same on the narrow camp window: a mob the party prefers (campPreferredMob ranks it first).
inline auto mobRanks(const Fit& fit, const int mobLevel, const bool packed) -> bool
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

// Families whose spawn span meets the LIVE window (packs only when they count). S415 R35b: admission is over the pull
// window; the narrow camp window only ranks (fitScore / rankScore).
inline auto preyCount(const RowPrey& row, const Fit& fit) -> int
{
    if (fit.live.empty())
    {
        return 0;
    }
    return static_cast<int>(std::ranges::count_if(row.families, [&](const Family& f)
                                                  { return (fit.packsOk || !f.packed) && f.hi >= fit.live.lo && f.lo <= fit.live.hi; }));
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

// How far the best fitting family's levels (clipped to `in`) sit from the middle of the camp window, in half levels
// (0: centred). -1: none meets `in`.
inline auto scoreIn(const RowPrey& row, const Fit& fit, const Window in) -> int
{
    int best = -1;
    for (const auto& f : row.families)
    {
        if ((!fit.packsOk && f.packed) || f.hi < in.lo || f.lo > in.hi)
        {
            continue;
        }
        const int lo    = std::max(f.lo, in.lo);
        const int hi    = std::min(f.hi, in.hi);
        const int score = std::abs((lo + hi) - (fit.win.lo + fit.win.hi));
        if (best < 0 || score < best)
        {
            best = score;
        }
    }
    return best;
}

// Prey inside the narrow camp window, centred: the smaller the better. -1: none in the camp window.
inline auto fitScore(const RowPrey& row, const Fit& fit) -> int
{
    return scoreIn(row, fit, fit.win);
}

// ---- S415 R35b: one ranking scale for pickTableCamp (smaller first) ----
// Known prey in the camp window: fitScore. Known prey only in the live (pull) window: after every camp-window row
// (kOffWindow + its distance). Unknown prey (rowPrey nullptr: a zone with no mob list yet): after every known row
// (kUnknownPrey + the old metric: a row middle a little above the level first, a row below it last). Known rows add an
// outgrow penalty: a row the party leaves within kOutgrowSoon levels (its hi) ranks behind one it stays in.
// -1: known prey and none in the live window (not a camp for this party).
inline constexpr int kOffWindow    = 100;
inline constexpr int kUnknownPrey  = 1000;
inline constexpr int kOutgrowSoon  = 3;
inline constexpr int kOutgrowStep  = 2; // half levels per level short of kOutgrowSoon

inline auto legacyGrow(const int level, const int rowLo, const int rowHi) -> int
{
    const int mid = (rowLo + rowHi) / 2;
    return mid > level ? mid - level : 100 + (level - mid);
}

inline auto outgrowPenalty(const int level, const int rowHi) -> int
{
    return kOutgrowStep * std::max(0, kOutgrowSoon - (rowHi - level));
}

inline auto rankScore(const RowPrey* prey, const Fit& fit, const int level, const int rowLo, const int rowHi) -> int
{
    if (prey == nullptr)
    {
        return kUnknownPrey + legacyGrow(level, rowLo, rowHi);
    }
    if (const int in = fitScore(*prey, fit); in >= 0)
    {
        return in + outgrowPenalty(level, rowHi);
    }
    if (const int off = scoreIn(*prey, fit, fit.live); off >= 0)
    {
        return kOffWindow + off + outgrowPenalty(level, rowHi);
    }
    return -1;
}

// ---- At camp: the stall answer ----
// The window can widen no further: no short cap or composition cap is left in force (none applies, or a stall has
// released it). From here a stall with prey only above the con top marks the spot dry and the party moves.
inline auto windowExhausted(const bool shortCapped, const bool healerCapped) -> bool
{
    return !shortCapped && !healerCapped;
}

// How long a party with only prey above its window waits before the spot is dry. S415 R35b: the clock runs only after a
// stall released a cap (bot_pull.cpp), and it is longer than a respawn cycle (5 min): a spot the party just cleared is
// not dry while its kills come back.
inline constexpr std::int64_t kWindowDryMs = 6 * 60 * 1000;

inline auto dryAfterMs() -> std::int64_t
{
    return kWindowDryMs;
}

// ---- S415 R35b: fewer at camp than the tier the party picked its camp for ----
// A member dead, weakened or lagging drops the present tier below the camp's (pick-time) tier, and the camp's prey sits
// above the narrower window for a while. That must not feed the stall clocks or the dry clock (which would drop a good
// camp): the party holds them, pulling what its present window allows, for at most kBelowTierHoldMs (a raise, a walk
// back); after that it is the party it is and the clocks run as usual. R35c: belowHoldStep (debounced, budget per stay).
inline constexpr std::int64_t kBelowTierHoldMs = 5 * 60 * 1000;

inline auto belowTier(const Tier present, const Tier picked) -> bool
{
    return static_cast<int>(present) < static_cast<int>(picked);
}

// S415 R35c: the hold, debounced and budgeted per stay. Below must hold kBelowDebounceMs in a row before the hold starts
// (a blink of the present count holds nothing); the hold is capped at kBelowTierHoldMs IN TOTAL per stay (stay: the
// table stay's serial, a new stay starts a new budget), so dips do not re-arm it.
inline constexpr std::int64_t kBelowDebounceMs = 30 * 1000;

struct BelowHold
{
    std::uint32_t stay{};      // the stay this budget belongs to
    std::int64_t  belowSince{}; // ms below began (0: not below)
    std::int64_t  holdStart{};  // ms the current hold began (0: not holding)
    std::int64_t  usedMs{};     // hold time spent this stay, closed holds
};

// True while the clocks hold.
inline auto belowHoldStep(BelowHold& s, const std::uint32_t stay, const bool below, const std::int64_t now) -> bool
{
    if (stay != s.stay)
    {
        s      = BelowHold{};
        s.stay = stay;
    }
    if (!below)
    {
        if (s.holdStart != 0)
        {
            s.usedMs += now - s.holdStart;
        }
        s.holdStart  = 0;
        s.belowSince = 0;
        return false;
    }
    if (s.belowSince == 0)
    {
        s.belowSince = std::max<std::int64_t>(now, 1);
    }
    if (now - s.belowSince < kBelowDebounceMs)
    {
        return false;
    }
    if (s.holdStart == 0)
    {
        s.holdStart = std::max<std::int64_t>(now, 1);
    }
    return s.usedMs + (now - s.holdStart) < kBelowTierHoldMs;
}

// S415 R35c: what the hold does to the clocks. Running timers stop (they start over after the hold, so a dip never
// fires an escape); a finished escape is kept: the short cap's step-up and lift, the composition step reached, the
// link lift, a dry mark already set.
inline void freezeClocks(pullcap::ShortStall& sh, pullcap::CompStall& comp, partyready::LinkStall& link, pullcap::BoundDry& dry)
{
    sh.drySince   = 0;
    sh.stuckSince = 0;
    comp.since    = 0;
    link.since    = 0;
    if (!dry.dry)
    {
        dry.since     = 0;
        dry.aggroAtMs = 0;
    }
}

// ---- S415 R36b: marked-family prey (bot_party_deaths.h) ----
// A family that killed the party twice here is skipped (pickTarget). When that family's mobs are all that is in the
// window (nothing pullable, one of them refused only for its mark), no stall may widen the window after those deaths:
// the short cap's step-up and lift, the composition escape and the link lift are frozen (freezeStalls: their running
// clocks restart, a finished escape is kept). The dry clock runs instead (familyDryRuns, R35's 6 min) so watchCampLevel
// moves the party, and it runs while the party is held (too few, below tier): deaths from aggro at the camp it is about to
// leave must not keep it there.
// S415 R36c: familyMarks (the zone-wide mark, familyDryRuns' key) holds the stalls too: marked mobs roaming out of
// reach must not let the step-up / lift widen the window while the mark lasts.
inline auto familyOnly(const bool pullable, const bool familySkipped, const bool familyMarks) -> bool
{
    return !pullable && (familySkipped || familyMarks);
}

inline void freezeStalls(pullcap::ShortStall& sh, pullcap::CompStall& comp, partyready::LinkStall& link)
{
    sh.drySince   = 0;
    sh.stuckSince = 0;
    comp.since    = 0;
    link.since    = 0;
}

// S415 R36d: the dry clock's skip under familyDry. The stalls hold on the mark alone (familyOnly), so prey any other
// rule refused (the short / composition cap, the link rule) must start the dry clock too, or the party freezes with
// nothing to move it. familySkipped: a marked mob refused; otherRefused: skipped.mob / healerMob / linkMob.
inline auto familyDrySkips(const bool familyDry, const bool familySkipped, const bool otherRefused) -> bool
{
    return familyDry && (familySkipped || otherRefused);
}

// familyMarks: the party has a family mark in this zone now (the clock keeps running, and a dry mark is kept, while the
// marked mobs are briefly out of the window: dead, claimed or despawned).
inline auto familyDryRuns(const bool boundHere, const bool force, const bool pullable, const bool familySkipped, const bool familyMarks) -> bool
{
    return boundHere && !force && !pullable && (familySkipped || familyMarks);
}

// ---- S415 R49c: aggressive-neighbour refusal for the old dry clock ----
// S415 R49e: one grace window for both. An aggro refusal counts for kAggroLatchMs after the last one (the guarded mob
// roaming out or dying for a tick must not wipe BoundDry through boundDryStep), and no longer (a passing aggressor must
// not mark a healthy spot dry while its kills respawn: R35b). Far shorter than dryAfterMs (6 min).
inline constexpr std::int64_t kAggroLatchMs = 60 * 1000;

inline auto aggroFresh(const std::int64_t aggroAtMs, const std::int64_t nowMs) -> bool
{
    return aggroAtMs != 0 && nowMs - aggroAtMs <= kAggroLatchMs;
}

// Same standing check as familyOnly: while an aggressive mob above the pull cap is what emptied the window (now, or within
// the grace window), freeze short/comp/link stalls so no lift widens into the aggressor.
// S415 R49d: only on a bound table camp (boundHere), where the dry clock moves the party. Elsewhere (a real player's
// party, a farm or ordered camp) nothing moves it, so the stalls run as in R49b.
inline auto aggroOnly(const bool boundHere, const bool pullable, const bool aggroSkipped, const std::int64_t aggroAtMs, const std::int64_t nowMs) -> bool
{
    return boundHere && !pullable && (aggroSkipped || aggroFresh(aggroAtMs, nowMs));
}

// The aggro feed of the bound dry clock. Runs while a refusal is fresh (aggroSkipped refreshes aggroAtMs), or while the
// spot is already dry from it (dryEarned: kept until watchCampLevel moves the party, or a pullable target clears it).
// held (too few / below tier): no run, and the stamp is not expired. Not bound, forced or pullable: cleared.
inline auto aggroDryRuns(std::int64_t& aggroAtMs, const bool dryEarned, const bool boundHere, const bool force, const bool held, const bool pullable,
                         const bool aggroSkipped, const std::int64_t nowMs) -> bool
{
    if (!boundHere || force || pullable)
    {
        aggroAtMs = 0;
        return false;
    }
    if (held)
    {
        return false;
    }
    if (aggroSkipped)
    {
        aggroAtMs = nowMs;
        return true;
    }
    if (aggroAtMs == 0)
    {
        return false;
    }
    if (dryEarned || aggroFresh(aggroAtMs, nowMs))
    {
        return true;
    }
    aggroAtMs = 0;
    return false;
}

// ---- S415 R36c: the capped pass's barred hard target ----
// The capped ready pass may take only a Tough-or-easier target while a bot healer is under the hard floor
// (partyready::capPassSoftOnly). When nothing easier is up the hard target is barred, and it must not count as pullable
// for the dry clock (else the party sits on it forever). CapStuck: since the first barred look (0: not barred); kept
// across the off-pass ticks (the ready check's HealerMP hold) and cleared only when a pull leaves. A table camp moves
// through the dry clock (the barred target is its skip). A non-table camp (farm, ordered, no table stay) has no mover:
// after dryAfterMs + kBoundGiveUpMs barred the no-waive rule gives up there (gaveUp: the capped pass may take the hard
// target as before R36b, with the healer-dry abort on) until a pull leaves.
struct CapStuck
{
    std::int64_t since{};
    bool         gaveUp{};
};

inline auto capStuckGiveUpMs() -> std::int64_t
{
    return dryAfterMs() + pullcap::kBoundGiveUpMs;
}

// hard: the look's target checks Very Tough or harder. True: barred (not pullable for the dry clock).
// S415 R36d: healerLow: capPassSoftOnly's MP test still fails on this look (a bot healer under kHardHealerFloorMPP).
inline auto capHardBarred(const CapStuck& s, const bool hard, const bool healerLow) -> bool
{
    return hard && healerLow && s.since != 0 && !s.gaveUp;
}

// barred: this look's hard target is barred (the soft pass found nothing, or capHardBarred). True once, when a
// non-table camp gives the rule up.
inline auto capStuckStep(CapStuck& s, const bool barred, const bool tableCamp, const std::int64_t now) -> bool
{
    if (!barred || s.gaveUp)
    {
        return false;
    }
    if (s.since == 0)
    {
        s.since = now;
        return false;
    }
    if (tableCamp || now - s.since < capStuckGiveUpMs())
    {
        return false;
    }
    s.gaveUp = true;
    return true;
}

// S415 R35c: whether the dry clock runs this look. held: too few or the below-tier hold. Released (a step-up, lift or
// composition escape) with no cap left in force; or a party the link rule may never lift for (noLift: short, or no healer
// at camp): its refused linking packs feed the clock (the caller passes them as skipped), so a pack-only camp ends in
// a move, not a stand-still.
inline auto dryClockRuns(const bool boundHere, const bool held, const bool released, const bool exhausted, const bool noLift) -> bool
{
    return boundHere && !held && ((released && exhausted) || noLift);
}

// ---- S415 R35c: camp pick order ----
// rankScore's tier: 0 prey in the camp window, 1 prey only in the pull window, 2 unknown prey. pickTableCamp picks from
// the best non-empty tier only (fewest other parties, then score, then travel); its random top-2 stays inside that tier.
inline auto rankTier(const int score) -> int
{
    return score >= kUnknownPrey ? 2 : score >= kOffWindow ? 1 : 0;
}

struct RankKey
{
    int tier{};
    int parties{};
    int grow{};
    int travel{};
};

inline auto rankBefore(const RankKey& a, const RankKey& b) -> bool
{
    if (a.tier != b.tier)
    {
        return a.tier < b.tier;
    }
    if (a.parties != b.parties)
    {
        return a.parties < b.parties;
    }
    if (a.grow != b.grow)
    {
        return a.grow < b.grow;
    }
    return a.travel < b.travel;
}

} // namespace bots::preywin
