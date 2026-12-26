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
// - S415 R22: the short cap limits itself. Nothing pullable for 2 min under it: one level more (the step-up); still
//   nothing for 2 more min: the cap is lifted for that party at that spot (the pre-R19 window under the camp band)
//   until more members stand at camp (the tier goes up) or the camp moves. Present is the max over the last 10 s.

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
// S415 R22: present is smoothed over this window (the max seen), so one member stepping out of the gather range for a
// moment does not change the cap or its tier.
inline constexpr std::int64_t kPresentWindowMs = 10 * 1000;

// Levels above the present average a party with `present` members at camp may pull; nullopt: not short (as before).
// <= 3: the average (Easy Prey to Even Match by con); 4: +1; 5: +2. Never past kShortNever.
// S415 R47c (41.5.28 Fort Ghelsba: Yseult WAR13 / Wendell WAR15 / Edwin THF10 / Wilonelle RDM10, 4 here, pulled an
// Orcish_Neckchopper lv13 at avg+1, an add joined, the RDM10 ran dry in ~3 min, 3 of 4 died): lowHealerOnly (the party's
// only healers at camp are low with a melee tank: bot_party_comp.h healerCapOver's low branch) makes 4 here the average
// too. 5 here stays +2 (the composition cap holds it at +1). The step-up and lift are the R22 ones, unchanged.
inline auto shortCapOver(const int present, const bool lowHealerOnly = false) -> std::optional<int>
{
    if (present >= kFullParty)
    {
        return std::nullopt;
    }
    const int over = present <= 3 || (present == 4 && lowHealerOnly) ? 0 : present == 4 ? 1 : 2;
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
    bool isShort{};     // S415 R22: the short cap would apply (in force, or lifted)
    // S415 R25 (PARTY_LOCAL_FIRST): the composition cap (bot_party_comp.h): no healer, or only a low one with a melee
    // tank. beforeHealer: toughest without it (the short cap's own top, for the skip lines and the short stall).
    bool healerCapped{}; // the composition cap lowered toughest
    int  beforeHealer{};
    // S415 R32 (PARTY_LOCAL_FIRST): a released window (the short cap's step-up or lift, the composition escape) is bounded
    // (releaseBoundOver). boundCapped: the bound lowered toughest; beforeBound: toughest without it (the skip window).
    bool boundCapped{};
    int  beforeBound{};
    // S415 R37b/c: 6+ at camp with a real healer and no family mark here (pullclock::linkFree, exempt and
    // set_camp parties too): the link rule is off. Always false when party-local is off.
    bool linkFree{};
    // R38 final audit: a Full party whose healer is low (lv<=12 with a melee tank): no linking pack at all (LinkRule::Short).
    bool linksNone{};
    // S415 R47c: the short cap's lowHealerOnly made it lower (4 here: avg + 0, not + 1); the skip line says "low healer".
    bool lowHealerShort{};
    // PULLSAFE (bot_pull_safe.h): the top without the healer ceiling when that ceiling lowered the con top and the con top
    // is what limits the pull (0: it did not). Census only.
    int healerSafeFrom{};
    // LINKSAFE (PULL_SAFE): the main healer's level the con top was sized with (0: none or the rule is off), for the
    // Full window line's note (pullsafe::sizedNote).
    int healerAt{};
};

// ---- S415 R32 (PARTY_LOCAL_FIRST): the bound on a released window ----
// R22's lift and R26's step 2 handed a stalled party the full window (levelOf + sizeGap, up to avg + 5): Lirasha's
// party (5 here, avg 12, a lv10 healer with a melee tank) went from lv13 to a lv17 pull and wiped. Whenever a stall has
// released a cap (the short cap's step-up or lift, the composition cap's escape at any step), the top is at most the
// present average + kReleaseShortOver for a short party (fewer than kFullParty present) or a party with no / a low
// healer, and + kReleaseFullOver for a full party with a real healer. The camp band (avg + kBandOver) stays for a full
// party with a healer that no cap ever held.
inline constexpr int kReleaseShortOver = 2;
inline constexpr int kReleaseFullOver  = 3;
// S415 R35: how far above the con top a refused mob still counts as "prey here, but above our window" (the dry clock).
inline constexpr int kConSkipOver = 3;

// healerOk: no composition cap applies (a real healer, or an exempt party: a real player's, a farm).
inline auto releaseBoundOver(const int present, const bool healerOk) -> int
{
    return present < kFullParty || !healerOk ? kReleaseShortOver : kReleaseFullOver;
}

// level: levelOf() (highest; lowest with a real player). size: the party as before (with trusts). avgAll: the party's
// average. present/presentAvg: members (and trusts) at camp (alive, in the camp zone, within the gather range of the
// camp: membersAtCamp's test), and their average level. notch (S415 R20): the short cap has left nothing pullable for
// kShortDryMs, so it allows one level more (still never past kShortNever). lifted (S415 R22): the step-up found
// nothing either, so the short cap is off for this party at this spot: the window before R19 (size, levelOf), still
// under the camp band (avg + kBandOver).
// S415 R35: conTop (PARTY_LOCAL_FIRST): the top of the party's con window (bot_prey_window.h conWindow().hi). It replaces
// the camp band (avg + kBandOver) and the size gap as the window's ceiling: a full party with a real healer pulls up to
// Incredibly Tough, and no stall's release (step-up, lift, composition escape) ever goes above it. conRaise false (a
// real player's party, a farm): the con top only lowers the old window (band and size gap stay), it never raises it.
inline constexpr int kConGapAny = 99; // with conTop, the size gap does not limit (the ceiling does)

// sizeByPresent: an arrival pull. The gap and the short cap use `present` even when localFirst
// is off, so a far member's level does not size the pull. An established camp passes false.
inline auto pullLevelsBase(const int level, const int size, const int avgAll, const bool localFirst, const int present, const int presentAvg,
                           const bool notch, const bool lifted, const std::optional<int> conTop = std::nullopt, const bool conRaise = true,
                           const bool lowHealerOnly = false, const bool sizeByPresent = false) -> PullLevels
{
    PullLevels out;
    out.present    = present;
    out.presentAvg = presentAvg;
    const bool con     = localFirst && conTop.has_value();
    const bool raise   = con && conRaise;
    const int  ceiling = raise ? *conTop : con ? std::min(*conTop, avgAll + kBandOver) : avgAll + kBandOver;
    const auto gapOf   = [&](const int n) { return raise ? kConGapAny : sizeGap(n); };
    // The highest member so far above the average that the ceiling sits under its own level: measure from the
    // average, or the weak side would be empty too and nothing could be pulled.
    const bool byHere = sizeByPresent && present > 0;
    const auto counted = [&]() -> int
    {
        if (byHere)
        {
            return present;
        }
        return size;
    }();
    const bool sizing = localFirst || byHere;
    out.level   = ceiling < level ? avgAll : level;
    out.isShort = sizing && presentAvg > 0 && shortCapOver(present).has_value();
    if (!sizing || (out.isShort && lifted))
    {
        out.toughest = std::min(gapOf(counted), ceiling - out.level);
        out.uncapped = out.toughest;
        return out;
    }
    const auto over = shortCapOver(present, lowHealerOnly);
    // The lifted (pre-R19) window's top, measured before the short cap moves the base: a mob above the cap but inside
    // this window must count as skipped, or the stall clock never starts and the lift never fires (R22 audit).
    const int liftedTop = out.level + std::min(gapOf(counted), ceiling - out.level);
    // A short party measures from its present average when that is lower, so the weak side follows the cap down.
    if (over && presentAvg > 0)
    {
        out.level = std::min(out.level, presentAvg);
    }
    out.uncapped = std::min(gapOf(present), ceiling - out.level);
    out.toughest = out.uncapped;
    if (over && presentAvg > 0)
    {
        out.uncapped = std::max(out.uncapped, liftedTop - out.level);
    }
    if (over && presentAvg > 0)
    {
        const int capOver = notch ? std::min(*over + 1, kShortNever) : *over;
        out.toughest    = std::min(out.toughest, presentAvg + capOver - out.level);
        out.shortCapped = true;
        out.lowHealerShort = *over < shortCapOver(present).value_or(*over);
    }
    return out;
}

// S415 R25: healerTop (bot_party_comp.h healerCapTop): the highest mob level the composition cap allows; nullopt: none.
// Applied after every other rule, the lifted short cap included (the lift is the short cap's, not this one's). The
// weakest side is measured from `level`, so a cap under it leaves toughest negative only when the camp has nothing
// at or under the average; then the gap is 0 (an even match).
// S415 R32: released: a stall has released a cap (the short step-up or lift, the composition escape's step > 0); healerOk:
// no composition cap applies. A released window is bounded at (present average, or avgAll with nobody at camp) +
// releaseBoundOver, after every other rule.
inline auto pullLevels(const int level, const int size, const int avgAll, const bool localFirst, const int present, const int presentAvg,
                       const bool notch = false, const bool lifted = false, const std::optional<int> healerTop = std::nullopt,
                       const bool released = false, const bool healerOk = true, const std::optional<int> conTop = std::nullopt,
                       const bool conRaise = true, const bool lowHealerOnly = false, const bool sizeByPresent = false) -> PullLevels
{
    auto out         = pullLevelsBase(level, size, avgAll, localFirst, present, presentAvg, notch, lifted, conTop, conRaise, lowHealerOnly, sizeByPresent);
    out.beforeHealer = out.toughest;
    if (localFirst && healerTop)
    {
        // A cap under the measuring level moves the level down to it, as the short cap does with presentAvg.
        if (*healerTop < out.level)
        {
            out.uncapped += out.level - *healerTop;
            out.beforeHealer += out.level - *healerTop;
            out.level = *healerTop;
        }
        const int top = *healerTop - out.level;
        if (top < out.toughest)
        {
            out.toughest     = top;
            out.healerCapped = true;
        }
    }
    out.beforeBound = out.toughest;
    if (localFirst && conTop)
    {
        // S415 R35: the con top is the ceiling (above). With no cap left in force it is what limits: a mob up to
        // kConSkipOver above it counts as refused by the bound (the dry clock: the party moves, never widens).
        // S415 R35b: after any release (step-up, lift, composition escape) a party that is not Full at camp (fewer than
        // kFullParty here, or no real healer) is held at min(con top, present average + releaseBoundOver), R32's bound:
        // only a full party with a real healer reaches its con top. A mob above the bound up to the con top + kConSkipOver
        // counts as refused by it.
        out.boundCapped = !out.shortCapped && !out.healerCapped;
        int skipTop     = out.toughest + (out.boundCapped ? kConSkipOver : 0);
        if (released && (present < kFullParty || !healerOk))
        {
            const int boundTop = (presentAvg > 0 ? presentAvg : avgAll) + releaseBoundOver(present, healerOk);
            if (boundTop < out.level)
            {
                const int down = out.level - boundTop;
                out.uncapped += down;
                out.beforeHealer += down;
                skipTop += down;
                out.level       = boundTop;
                out.boundCapped = true;
            }
            if (boundTop - out.level < out.toughest)
            {
                out.toughest    = boundTop - out.level;
                out.boundCapped = true;
            }
            skipTop = std::max(skipTop, out.toughest + (out.boundCapped ? kConSkipOver : 0));
        }
        out.beforeBound = skipTop;
        return out;
    }
    if (localFirst && released)
    {
        const int boundTop = (presentAvg > 0 ? presentAvg : avgAll) + releaseBoundOver(present, healerOk);
        if (boundTop < out.level)
        {
            const int down = out.level - boundTop;
            out.uncapped += down;
            out.beforeHealer += down;
            out.beforeBound += down;
            out.level = boundTop;
            out.boundCapped = true; // R33 audit: lowering the level alone is a bound (toughest may already be 0)
        }
        if (boundTop - out.level < out.toughest)
        {
            out.toughest    = boundTop - out.level;
            out.boundCapped = true;
        }
    }
    return out;
}

// The highest mob level a pull may take under these levels.
inline auto maxPullLevel(const PullLevels& lv) -> int
{
    return lv.level + lv.toughest;
}

// The level test of bot_pull.cpp unpullable: gap (mob level - the measuring level) inside [weakest, toughest], or a mob
// the party named (asked: pulled at any level; S415 R44: also under the composition cap of a real player's party).
inline auto levelPullable(const int gap, const int weakest, const int toughest, const bool asked) -> bool
{
    return asked || (gap >= weakest && gap <= toughest);
}

// S415 R20: the short cap has refused every mob in reach since `since` (ms, 0: not dry): the notch is due.
inline auto shortNotchDue(const std::int64_t since, const std::int64_t now) -> bool
{
    return since != 0 && now - since >= kShortDryMs;
}

// S415 R22: present smoothed: the max present seen within kPresentWindowMs (with that sample's average). rows is
// kept strictly decreasing in present from the oldest (a newer sample at or above an older one replaces it), so it holds
// at most one row per count and the front is the max.
struct PresentSample
{
    std::int64_t at{};
    int          present{};
    int          avg{};
};

inline auto smoothPresent(std::vector<PresentSample>& rows, const std::int64_t now, const int present, const int avg) -> PresentSample
{
    std::erase_if(rows, [&](const PresentSample& r) { return now - r.at >= kPresentWindowMs || r.present <= present; });
    rows.push_back(PresentSample{ now, present, avg });
    return rows.front();
}

// S415 R21/R22: the short party's stall, one step per Waiting check. Step-up (notch): the cap has refused a mob and
// nothing was pullable for kShortDryMs, so one level more. Lift: with the step-up in force, still nothing pullable for
// kShortDryMs more, so the short cap is lifted for this party at this spot (pullLevels' `lifted`). The lift holds until
// the present tier goes up (shortCapOver larger, or not short at all) or the camp moves (the caller resets the stall).
// R22: the clocks and the step-up are kept across tier changes; the step-up's level is re-derived from the new tier.
struct ShortStall
{
    std::int64_t drySince{};    // ms the cap first left nothing pullable (0: not running)
    bool         notch{};       // the step-up is in force
    std::int64_t stuckSince{};  // ms the step-up has had nothing pullable since (0: not running)
    int          liftTier{ -1 }; // shortCapOver tier while lifted (follows it down), -1: not lifted
};

inline auto shortLifted(const ShortStall& s) -> bool
{
    return s.liftTier >= 0;
}

enum class StallEvent
{
    None,
    Notch,
    Lift,
};

// isShort: the short cap applies (in force or lifted: PullLevels::isShort); present: members at camp (smoothed; its
// tier is shortCapOver(present)); pullable: a mob was picked; skipped: the cap kept the puller off a mob this look. A
// clock keeps running while the skipped mob is briefly missing (not pullable, nothing skipped); only something
// pullable stops it.
inline auto shortStallStep(ShortStall& s, const bool isShort, const int present, const bool pullable, const bool skipped, const std::int64_t now)
    -> StallEvent
{
    const auto over = shortCapOver(present);
    if (!isShort || !over)
    {
        s = ShortStall{};
        return StallEvent::None;
    }
    if (shortLifted(s))
    {
        if (*over <= s.liftTier)
        {
            s.liftTier = *over; // a lower tier keeps the lift; coming back up from it ends it
            return StallEvent::None;
        }
        // More members at camp: the cap (with the step-up, re-derived) applies again; a new 2-min clock to the lift.
        s.liftTier   = -1;
        s.drySince   = 0;
        s.stuckSince = 0;
    }
    if (pullable)
    {
        s.drySince   = 0;
        s.stuckSince = 0;
        return StallEvent::None;
    }
    if (!s.notch)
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
        s.notch      = true;
        s.drySince   = 0;
        s.stuckSince = now;
        return StallEvent::Notch;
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
    s.stuckSince = 0;
    s.liftTier   = *over;
    return StallEvent::Lift;
}

// ---- S415 R26 (PARTY_LOCAL_FIRST): the composition cap's stall ----
// The composition cap (bot_party_comp.h: no healer avg + 0, a low healer with a melee tank avg + 1) gets the short cap's
// escape: its refusals (the mob only it kept the puller off) feed a clock; nothing pullable for kCompDryMs: one level
// more (step 1); still nothing for kCompDryMs more: the composition cap allows up to the short cap's window (step 2:
// shortCapOver(present), with the short cap's step-up, never past kShortNever; a full party: kShortNever). The
// stall starts over when the camp moves (the caller resets it) or the cap itself changes (a healer arrives or leaves).
inline constexpr std::int64_t kCompDryMs = 4 * 60 * 1000;

struct CompStall
{
    std::int64_t since{};     // ms the composition cap first left nothing pullable at this step (0: not running)
    int          step{};      // 0: the cap as is; 1: one level more; 2: up to the short cap's window
    int          over{ -1 };  // the cap's own over this stall runs for (-1: no cap)
};

// The short cap's window over the present average: what step 2 allows.
inline auto shortWindowOver(const int present, const bool notch) -> int
{
    const auto over = shortCapOver(present);
    if (!over)
    {
        return kShortNever;
    }
    return std::min(*over + (notch ? 1 : 0), kShortNever);
}

// The composition cap's over after its stall's step. nullopt in, nullopt out. Never below the cap's own over, and the
// steps never past the short cap's window.
inline auto compStallOver(const std::optional<int> over, const int step, const int present, const bool notch) -> std::optional<int>
{
    if (!over || step <= 0)
    {
        return over;
    }
    // R26 audit: step 2 takes the composition cap off entirely (the other caps - short cap, lift, camp band - still
    // apply), so a no-healer party at a camp of +1..+5 prey always gets to pull in the end.
    (void)present;
    (void)notch;
    return step == 1 ? std::optional<int>{ *over + 1 } : std::nullopt;
}

// One step per Waiting check. over: the composition cap's own over (nullopt: none); pullable: a mob was picked;
// skipped: the composition cap kept the puller off a mob this look. Returns the new step when it goes up (1 or 2),
// else 0. A clock keeps running while the refused mob is briefly missing; only something pullable stops it.
inline auto compStallStep(CompStall& s, const std::optional<int> over, const bool pullable, const bool skipped, const std::int64_t now) -> int
{
    // R26 audit: key on whether the cap applies at all, not its value - a low healer stepping in and out of the
    // gather range flips the value (1 <-> 0) and must not restart the clock.
    const int key = over ? 1 : -1;
    if (key != s.over)
    {
        s      = CompStall{};
        s.over = key;
    }
    if (!over || s.step >= 2)
    {
        return 0;
    }
    if (pullable)
    {
        s.since = 0;
        return 0;
    }
    if (s.since == 0)
    {
        s.since = skipped ? now : 0;
        return 0;
    }
    if (now - s.since < kCompDryMs)
    {
        return 0;
    }
    ++s.step;
    s.since = s.step < 2 ? now : 0;
    return s.step;
}

// ---- S415 R32 (PARTY_LOCAL_FIRST): a released party with only prey above the bound: the spot is dry ----
// After a lift (the short cap lifted, or the composition escape at step 2), the bounded window found nothing pullable
// while the bound kept the puller off a mob for kBoundDryMs: the spot is dry (watchCampLevel moves the party to another
// spot of the row it has not left dry, or, none left, to another camp). The clock keeps running while the refused mob
// is briefly missing; something pullable clears it (and an earlier dry), the end of the lift resets it.
inline constexpr std::int64_t kBoundDryMs = 60 * 1000;

struct BoundDry
{
    std::int64_t since{}; // ms the bound first left nothing pullable after the lift (0: not running)
    bool         dry{};   // the spot is dry (until something is pullable, the lift ends, or the camp moves)
    // S415 R33: the dry mark held kBoundGiveUpMs with no move (no other spot, no camp pin, a head-out that went nowhere):
    // the bound is off (the pre-R32 lifted window) until the lift ends or the camp moves (moveCamp / setCamp, clearCapDry).
    std::int64_t drySince{}; // ms the spot went dry
    bool         gaveUp{};
    std::int64_t aggroAtMs{}; // S415 R49c/R49e: last aggro refusal (ms, 0: none); the dry clock runs on it for preywin::kAggroLatchMs
};

// lifted: the short cap is lifted or the composition escape is at step 2. Returns true once, when the spot goes dry.
// S415 R35: needMs: how long (bot_prey_window.h dryAfterMs: R35b 6 min, longer than a respawn).
inline auto boundDryStep(BoundDry& s, const bool lifted, const bool pullable, const bool skipped, const std::int64_t now,
                         const std::int64_t needMs = kBoundDryMs) -> bool
{
    if (!lifted)
    {
        s = BoundDry{};
        return false;
    }
    if (s.gaveUp) // R33: the bound is off until the lift ends or the camp moves (a pull does not bring it back)
    {
        return false;
    }
    if (pullable)
    {
        s = BoundDry{};
        return false;
    }
    if (s.dry)
    {
        return false;
    }
    if (s.since == 0)
    {
        s.since = skipped ? now : 0;
        return false;
    }
    if (now - s.since < needMs)
    {
        return false;
    }
    s.dry      = true;
    s.drySince = now;
    return true;
}

// ---- S415 R33 (PARTY_LOCAL_FIRST): where the bound applies, and its give-up ----
// R32's bound stranded parties nothing moves on a dry mark (a farm row, a non-table camp, CAMP_TABLE off, a set_camp
// order, a party with a real player): the bound applies only to a bot-only party on an active table-camp stay
// (CAMP_TABLE on, not a farm row, not an ordered camp). Everywhere else a release opens the pre-R32 window (camp band).
struct BoundFacts
{
    bool on{};         // PARTY_LOCAL_FIRST
    bool tableStay{};  // CAMP_TABLE on and the party has an active TableStay
    bool farm{};       // the recruit row is a farm row (or the leader's endgame farm)
    bool ordered{};    // a set_camp camp
    bool realPlayer{}; // a real player in the party, or the leader bot is with a player
};

inline auto boundApplies(const BoundFacts& f) -> bool
{
    return f.on && f.tableStay && !f.farm && !f.ordered && !f.realPlayer;
}

// Even at a table camp: a dry mark that held kBoundGiveUpMs (5 min) means no spot or camp move happened (no pin, a
// head-out that went nowhere). The bound goes (s.gaveUp, the dry mark ends) and the lifted window applies. True once.
inline constexpr std::int64_t kBoundGiveUpMs = 5 * 60 * 1000;

inline auto boundGiveUpStep(BoundDry& s, const std::int64_t now) -> bool
{
    if (!s.dry || s.gaveUp || now - s.drySince < kBoundGiveUpMs)
    {
        return false;
    }
    s.gaveUp = true;
    s.dry    = false;
    return true;
}

// ---- S415 R33 (PARTY_LOCAL_FIRST): camp rows a party left bound-dry ----
// A new TableStay starts leftDry empty, so A (dry) -> B (dry) -> A looped. The rows a party left as bound-dry are kept
// for kDryRowMs (as campUnsafeFor keeps a wipe); CampAvoid / pickTableCamp leave them out.
// The map key is whoever leads right now. SetLeader rewrites the party id to the new leader's char id, so a key of
// "party id" would move with them and drop the rows. takeDryRows carries the rows across that change (recruitFor).
inline constexpr std::int64_t kDryRowMs = 30 * 60 * 1000;

using DryRows = std::map<std::uint32_t, std::map<std::uint16_t, std::int64_t>>; // current leader -> camp row -> until (ms)

// QUFIM: a longer mark already on the row (a dry row ban, noteDryRowFor) is kept. Without one this is now + kDryRowMs, as before.
inline void noteDryRowFor(DryRows& rows, const std::uint32_t leader, const std::uint16_t row, const std::int64_t now, const std::int64_t ms)
{
    auto& until = rows[leader][row];
    until       = std::max(until, now + ms);
}

inline void noteDryRow(DryRows& rows, const std::uint32_t leader, const std::uint16_t row, const std::int64_t now)
{
    noteDryRowFor(rows, leader, row, now, kDryRowMs);
}

// The lead changed. The party's dry camps move to the new leader. A row both keys have keeps the later expiry.
// from or to 0, or the same id: nothing moves.
inline void takeDryRows(DryRows& rows, const std::uint32_t from, const std::uint32_t to)
{
    if (from == 0 || to == 0 || from == to)
    {
        return;
    }
    const auto it = rows.find(from);
    if (it == rows.end())
    {
        return;
    }
    auto& dest = rows[to];
    for (const auto& [camp, until] : it->second)
    {
        const auto have = dest.find(camp);
        if (have == dest.end() || until > have->second)
        {
            dest[camp] = until;
        }
    }
    rows.erase(it);
}

// ms left on the row's mark for this leader (0: none). Expired marks are dropped.
inline auto dryRowLeft(DryRows& rows, const std::uint32_t leader, const std::uint16_t row, const std::int64_t now) -> std::int64_t
{
    const auto it = rows.find(leader);
    if (it == rows.end())
    {
        return 0;
    }
    std::erase_if(it->second, [&](const auto& kv) { return kv.second <= now; });
    if (it->second.empty())
    {
        rows.erase(it);
        return 0;
    }
    const auto at = it->second.find(row);
    return at != it->second.end() ? at->second - now : 0;
}

// The row's spots a bound-dry move may pick: the spots this stay already left dry are out (R21 moved between two dry
// spots of a row and back). None left: pickLivePartySpot finds nothing and the camp is outgrown (a new camp is picked).
// Spot: anything with an `id` (camps::Spot).
template <typename Spot>
inline void dropTriedSpots(std::vector<Spot>& spots, const std::set<std::uint32_t>& leftDry)
{
    std::erase_if(spots, [&](const Spot& sp) { return leftDry.contains(static_cast<std::uint32_t>(sp.id)); });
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

// S415 R53: forMs (default kUnsafeMs) is the repeat-wipe guard's longer mark (kRepeatGuardMs). A row of this party and
// zone at this level or below that outlives the new one is kept (a 30-min mark never shortens the guard's).
inline void markUnsafe(std::vector<UnsafeCamp>& rows, const std::uint32_t party, const std::uint16_t zone, const int level, const std::int64_t now,
                       const std::int64_t forMs = kUnsafeMs)
{
    const auto until = now + forMs;
    std::erase_if(rows, [&](const UnsafeCamp& r)
                  { return r.until <= now || (r.party == party && r.zone == zone && r.level <= level && r.until <= until); });
    rows.push_back(UnsafeCamp{ party, zone, level, until });
}

// ---- S415 R53: a repeat wipe at one camp ----
// 41.5.32: Kaffokiffa's party wiped 6 times in ~2.5 h in West Sarutabaruta [S] (Crawler lv18-19 aggro, avg 14-15). The
// 30-min mark expired between wipes (12:17 -> 12:47 -> 12:57). kRepeatWipes wipes of one party in one zone within
// kRepeatWindowMs mark that zone for kRepeatGuardMs at the party's level + kRepeatGuardLevelOver and below (it keeps
// levelling there). Two marks of one wipe (the 3-min watch and the 15-min spread rule, R36b) are one: a wipe within
// kRepeatSameMs of the last one noted is not counted again.
inline constexpr int          kRepeatWipes          = 2;
inline constexpr std::int64_t kRepeatWindowMs       = 60 * 60 * 1000;
inline constexpr std::int64_t kRepeatGuardMs        = 3 * 60 * 60 * 1000;
inline constexpr std::int64_t kRepeatSameMs         = 5 * 60 * 1000;
inline constexpr int          kRepeatGuardLevelOver = 5;

struct WipeRow
{
    std::uint32_t party{};
    std::uint16_t zone{};
    std::int64_t  at{};
};

// One wipe mark of this party in this zone. Returns this party's wipes in this zone within kRepeatWindowMs, this one
// included. S415 R52c (agy R53 #5, review 13): a mark within kRepeatSameMs of the last noted one is the same wipe: not
// added, and 0 is returned, so the guard (and its line and char-var writes) fires once per wipe, not again for the
// spread-wipe mark of the same wipe.
inline auto noteRepeatWipe(std::vector<WipeRow>& rows, const std::uint32_t party, const std::uint16_t zone, const std::int64_t now) -> int
{
    std::erase_if(rows, [&](const WipeRow& r) { return now - r.at > kRepeatWindowMs; });
    const auto same = [&](const WipeRow& r) { return r.party == party && r.zone == zone; };
    const bool again = std::ranges::any_of(rows, [&](const WipeRow& r) { return same(r) && now - r.at < kRepeatSameMs; });
    if (again)
    {
        return 0;
    }
    rows.push_back(WipeRow{ party, zone, now });
    return static_cast<int>(std::ranges::count_if(rows, same));
}

// The guard fires on exactly the kRepeatWipes-th wipe in the window (later ones renew it through the caller's mark).
inline auto repeatWipe(const int count) -> bool
{
    return count >= kRepeatWipes;
}

inline auto repeatGuardLevel(const int level) -> int
{
    return level + kRepeatGuardLevelOver;
}

inline auto wipeRows() -> std::vector<WipeRow>&
{
    static std::vector<WipeRow> rows;
    return rows;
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

// S415 R22: the carried mark names the leader it was set under (char var bot-wipe-party). It counts for the asking
// party only when that leader leads it now or is still one of its members, so a bot that left for a new party does not
// bring the mark along. 0 (a mark from before R22): never matches.
inline auto carriedForParty(const std::uint32_t markLeader, const std::uint32_t leader, const std::vector<std::uint32_t>& members) -> bool
{
    return markLeader != 0 && (markLeader == leader || std::ranges::find(members, markLeader) != members.end());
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

// ---- S415 R27 (PARTY_LOCAL_FIRST): too few at camp ----
// A party with fewer than kTooFewMin present at camp (the short cap's present: alive, standing at camp, trusts count,
// smoothed over kPresentWindowMs) does not pull at all. No stall releases it (not the short cap's lift, the composition
// cap's escape or the ready-check cap). Under kTooFewMin for kTooFewBreakMs with no member on the way back (alive in
// another zone or zoning), the leader breaks the party up. A real player's party and a farm party are exempt.
inline constexpr int          kTooFewMin     = 3;
inline constexpr std::int64_t kTooFewBreakMs = 10 * 60 * 1000;

inline auto tooFewHolds(const bool on, const bool exempt, const int present) -> bool
{
    return on && !exempt && present < kTooFewMin;
}

struct TooFew
{
    std::int64_t since{}; // ms the party first had fewer than kTooFewMin present (0: not under)
};

enum class TooFewStep
{
    None,    // enough here (or exempt / switch off): the clock is cleared
    Hold,    // too few: no pull; the clock runs
    BreakUp, // too few for kTooFewBreakMs and nobody on the way back: the leader breaks the party up
};

// S415 R28 (A3): a member on the way holds the break-up for at most this long from the clock's start.
inline constexpr std::int64_t kTooFewWayCapMs = 20 * 60 * 1000;

// One look. A member on the way back holds the break-up but not the clock (the apart rules drop one that never
// arrives, and then the party breaks up at once). Enough present again clears the clock. R28 (A3): the apart rules do
// not judge every member (no recruit row, a held leader, the odd-one-out hold), so "on the way" holds the break-up for
// at most kTooFewWayCapMs from s.since; after that the party breaks up anyway.
inline auto tooFewStep(TooFew& s, const bool on, const bool exempt, const int present, const bool onTheWay, const std::int64_t now) -> TooFewStep
{
    if (!tooFewHolds(on, exempt, present))
    {
        s.since = 0;
        return TooFewStep::None;
    }
    if (s.since == 0)
    {
        s.since = now;
    }
    const auto under = now - s.since;
    return under >= kTooFewBreakMs && (!onTheWay || under >= kTooFewWayCapMs) ? TooFewStep::BreakUp : TooFewStep::Hold;
}

// S415 R28 (A1, A4): who the too-few hold and break-up leave alone. Exempt: the switch off, no party, a real player in
// the party (listed here, or this leader's withPlayer), a split party with members this process does not list
// (LoadPartySize above the local count: a real player or a bot on another map), an endgame farm, and a party with no
// camp picked yet (no recruit row, or one with campAvg 0 and not at camp: still forming, it recruits as before).
struct TooFewFacts
{
    bool on{};
    bool partied{};
    bool realPlayer{};   // partyHasRealPlayer over the listed members
    bool withPlayer{};   // the leader bot's withPlayer
    bool remoteUnseen{}; // split mode and LoadPartySize() > members listed here
    bool farm{};
    bool hasCamp{};      // recruit row with campAvg > 0 or atCamp
};

inline auto tooFewExempt(const TooFewFacts& f) -> bool
{
    return !f.on || !f.partied || f.realPlayer || f.withPlayer || f.remoteUnseen || f.farm || !f.hasCamp;
}

// S415 R27 (PARTY_LOCAL_FIRST): a partied bot starts no solo fight (hunt, prey seek, wander) outside its party's camp
// zone. hasCamp: the party has picked a camp (its recruit row's zone is that camp's). A fight on the bot is still fought
// (the combat path runs before the hunt).
// S415 R28 (A2): and only while the walk to the camp zone can run (walkable: not a split-mode zone this process can't
// walk to, not held after a failed recruit route, no real player in the party or the alliance).
inline auto huntHeldAway(const bool on, const bool partied, const bool hasCamp, const bool inCampZone, const bool walkable = true,
                         const bool realPlayer = false) -> bool
{
    return on && partied && hasCamp && !inCampZone && walkable && !realPlayer;
}

// S415 R28 (A2): the hunt hold has a time limit. Held for kHuntHoldDropMs without a break (the leader still outside
// the camp zone): the leader drops the camp (breakCamp, the recruit row back to no camp, the zone avoided 30 min), so
// it can hunt or pick another camp. Any tick not held clears the clock.
// S415 R29 (3): the hold is only seen on ticks that reach the hunt code; a walk along the camp route, a fight, a rest or
// a mission / shop branch returns earlier and never clears it. A hold not seen for more than kHuntHoldGapMs is a new
// hold: its clock restarts (a leader held 1 min, then walking 9 min, is not dropped at once when the walk pauses).
// S415 R30 (4): the gap is bot_stall.h's stallGapMs rule, max(2 x think cadence, kHuntHoldGapMs): a held leader is seen
// once per think (AWAY_THINK_EVERY x 400 ms), so with a fixed 5 s a cadence over 5 s restarted the clock on every think
// and the 10 min drop never fired.
inline constexpr std::int64_t kHuntHoldDropMs = 10 * 60 * 1000;
inline constexpr std::int64_t kHuntHoldGapMs  = 5 * 1000;

inline auto huntHoldGapMs(const std::int64_t thinkMs) -> std::int64_t
{
    return thinkMs * 2 > kHuntHoldGapMs ? thinkMs * 2 : kHuntHoldGapMs;
}

struct HuntHold
{
    std::int64_t since{}; // ms the hold started (0: not held)
    std::int64_t seen{};  // ms of the last tick the hold was seen (R29)
};

enum class HuntHoldStep
{
    None, // not held: the clock is cleared
    Hold, // held: no hunt
    Drop, // held for kHuntHoldDropMs: drop the camp (the clock is cleared)
};

inline auto huntHoldStep(HuntHold& s, const bool held, const std::int64_t now, const std::int64_t thinkMs) -> HuntHoldStep
{
    if (!held)
    {
        s.since = 0;
        s.seen  = 0;
        return HuntHoldStep::None;
    }
    if (s.since == 0 || now - s.seen > huntHoldGapMs(thinkMs))
    {
        s.since = now;
    }
    s.seen = now;
    if (now - s.since >= kHuntHoldDropMs)
    {
        s.since = 0;
        s.seen  = 0;
        return HuntHoldStep::Drop;
    }
    return HuntHoldStep::Hold;
}

} // namespace bots::pullcap
