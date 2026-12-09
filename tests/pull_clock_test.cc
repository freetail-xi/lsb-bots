// S415 R37 (PULL_CLOCK_V2): the one camp-stay clock (bot_pull_clock.h), and every documented case replayed through it:
// the party moves, and no window ever widens (R37b: a Full party has VT..IT from the start, a family mark drops it to Mid). Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/pull_clock_test.cc -o /tmp/pull_clock_test && /tmp/pull_clock_test

#include "bot_party_comp.h"
#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_pull_cap.h"
#include "bot_pull_clock.h"
#include "tests/base_exp_table.h"

#include <array>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots;
using namespace bots::pullclock;
using testexp::baseExp;

constexpr std::int64_t kMin  = 60 * 1000;
constexpr std::int64_t kLook = 5 * 1000; // a Waiting look every 5 s
constexpr int kWeakestGap   = -9;        // bot_pull.cpp kFallbackGap: the puller's weakest pass

// ---- A look, as bot_pull.cpp's Waiting look classifies it (pickTarget's refusals, with the switch on) ----

struct Party
{
    const char*        name{};
    int                avg{};
    int                present{};
    std::optional<int> compOver; // bot_party_comp.h healerCapOver at camp (nullopt: a real healer, or exempt)
    bool               exempt{};  // a real player's party or a farm (capExempt)
    bool               realPlayer{};
    bool               ordered{};
    bool               table{};
    bool               farm{};
    bool               noHealer{}; // R37c: an exempt party's composition has no real healer (its compOver is nullopt anyway)
};

struct Mob
{
    int  level{};
    int  linkers{}; // roaming camp-mates that would link
    bool marked{};  // its family is marked for this party here (bot_party_deaths.h)
};

struct LookOut
{
    Reason reason{};
    int    top{};
    int    pulled{-1}; // the level picked (-1: none)
};

auto lookOf(const Party& p, const std::vector<Mob>& prey, const bool marksHere) -> LookOut
{
    // bot_pull.cpp conTopAt / pullLevels with the switch on: the tier (a marked Full party sized as Mid), and the link rule
    // off for an unmarked Full party (PullLevels::fullOpen).
    const auto tier  = tierWith(p.present, p.compOver, marksHere);
    // R37c: the link rule is off for 6+ here with a real healer and no mark, exempt / set_camp parties included.
    const bool open  = linkFree(p.present, !p.compOver.has_value() && !p.noHealer, marksHere);
    const int  top   = preywin::conWindow(tier, p.avg, baseExp).hi;
    // No stall ever releases a cap with the switch on (notch / lift / released all false).
    const auto lv = pullcap::pullLevels(p.avg, p.present, p.avg, true, p.present, p.avg, false, false, partycomp::healerCapTop(p.compOver, p.avg, p.avg),
                                        false, !p.compOver.has_value(), top, !p.exempt);
    const int maxPull = pullcap::maxPullLevel(lv);
    const int weakest = lv.level + kWeakestGap;
    LookFacts f;
    LookOut   out;
    out.top = maxPull;
    for (const auto& m : prey)
    {
        const bool inWindow = m.level >= weakest && m.level <= maxPull;
        if (m.marked)
        {
            f.unsafeSkipped = f.unsafeSkipped || inWindow;
            continue;
        }
        if (!inWindow)
        {
            f.outsideSeen   = true;
            f.windowSkipped = f.windowSkipped || (m.level > maxPull && m.level <= lv.level + lv.beforeBound);
            continue;
        }
        // The link rule is off only for 6+ here with a real healer and no mark (pickTarget: !lv.linkFree).
        if (partyready::linkRule(p.present, m.linkers, m.level, maxPull, open) != partyready::LinkRule::Ok)
        {
            f.unsafeSkipped = true;
            continue;
        }
        f.pullable = true;
        out.pulled = std::max(out.pulled, m.level);
    }
    out.reason = reasonOfLook(f);
    return out;
}

struct Run
{
    std::int64_t movedAt{ -1 };  // ms the move fell due
    std::int64_t gaveUpAt{ -1 }; // ms the give-up fell due
    int          firstTop{ -1 };
    bool         topRose{};     // the window's top ever went above its first look's (a widening)
    int          pulls{};
    int          maxPulled{ -1 };
    MoveKind     kind{};
    Reason       lastReason{};
};

// Runs looks for `minutes` (a pull, when one goes, takes 2 min and resets the clock; the prey stays up).
auto replay(const Party& p, const std::vector<Mob>& prey, const int minutes, const bool marksHere = false) -> Run
{
    Run   r;
    Clock c;
    r.kind            = moveKindFor(p.table, p.realPlayer, p.ordered, p.farm);
    std::int64_t now  = 1'000;
    const auto   end  = now + minutes * kMin;
    while (now < end)
    {
        const auto look = lookOf(p, prey, marksHere);
        r.firstTop      = r.firstTop < 0 ? look.top : r.firstTop;
        r.topRose       = r.topRose || look.top > r.firstTop;
        step(c, look.reason, now);
        r.lastReason = look.reason;
        if (look.reason == Reason::Pulled)
        {
            ++r.pulls;
            r.maxPulled = std::max(r.maxPulled, look.pulled);
            now += 2 * kMin; // out on the pull, then the fight: no looks
            continue;
        }
        if (dueOf(c) == Due::Move && r.movedAt < 0)
        {
            r.movedAt = now;
        }
        if (dueOf(c) == Due::GiveUp && r.gaveUpAt < 0)
        {
            r.gaveUpAt = now;
        }
        now += kLook;
    }
    return r;
}

auto near(const std::int64_t at, const std::int64_t want) -> bool
{
    return at >= want && at <= want + 2 * kLook;
}

// Valkurm Dunes as the server spawns it (R35 row: Hill_Lizard 15-19, Snipper 18-22, Beach_Pugil 23-26).
const std::vector<Mob> kValkurm{ { 15 }, { 16 }, { 17 }, { 18 }, { 19 }, { 18 }, { 20 }, { 22 }, { 23 }, { 26 } };
// Before R35 (the families seen live): Sand/Night_Bats 12-15 that link, hares and lizards 15+.
const std::vector<Mob> kValkurmOld{ { 12, 2 }, { 13, 2 }, { 14, 2 }, { 15 }, { 16 }, { 18 } };

void stateMachine()
{
    // Reasons from waitingOn's keys.
    for (const char* k : { "toofew:2", "dead:Belley", "away:Gumgar", "weak:Madere", "ready:camp", "ready:far:Thaddeus", "ready:settle:Enoch", "gather:3/5" })
    {
        check(reasonOfWait(k) == Reason::WaitingMembers, std::string("wait key ") + k + " = WaitingMembers");
    }
    for (const char* k : { "fight", "busy", "tank:Enoch", "rest full", "HP:Mamhi", "MP:Belley", "ready:mp:Thaddeus", "ready:hp:Enoch", "ready:hardmp" })
    {
        check(reasonOfWait(k) == Reason::Resting, std::string("wait key ") + k + " = Resting");
    }
    check(reasonOfLook({ true, true, true, true, true }) == Reason::Pulled, "look: a target is Pulled whatever else");
    check(reasonOfLook({ false, true, true, false, false }) == Reason::WaitingMembers, "look: below tier pauses before prey reasons");
    check(reasonOfLook({ false, false, true, true, true }) == Reason::OnlyUnsafe, "look: unsafe prey in the window first");
    check(reasonOfLook({ false, false, false, true, false }) == Reason::NoPreyInWindow, "look: prey above the window");
    check(reasonOfLook({ false, false, false, false, true }) == Reason::NoPreyInWindow, "look: prey outside the window");
    check(reasonOfLook({}) == Reason::NothingUp, "look: nothing up");

    // Advance, pause, reset.
    Clock c;
    step(c, Reason::NothingUp, 1'000);
    check(c.idleMs == 0, "first look of a stay adds nothing");
    step(c, Reason::NothingUp, 6'000);
    step(c, Reason::OnlyUnsafe, 11'000);
    step(c, Reason::NoPreyInWindow, 16'000);
    check(c.idleMs == 15'000, "the three prey reasons advance");
    step(c, Reason::Resting, 21'000);
    step(c, Reason::WaitingMembers, 26'000);
    check(c.idleMs == 15'000, "Resting and WaitingMembers pause (nothing added)");
    step(c, Reason::NothingUp, 31'000);
    check(c.idleMs == 20'000, "a pause never resets: idle carries on after it");
    step(c, Reason::NothingUp, 31'000 + kMaxLookGapMs + 1);
    check(c.idleMs == 20'000, "a gap over 10 s between looks (out on a pull, leader away) adds nothing");
    c.moveSaid = true;
    step(c, Reason::Pulled, 50'000);
    check(c.idleMs == 0 && !c.moveSaid, "Pulled resets idle (and the move line)");
    c = Clock{};
    check(c.idleMs == 0 && c.lastMs == 0 && !c.moveSaid && !c.giveUpSaid, "a new stay (resetStay) clears every field");

    // Due.
    Clock d;
    d.idleMs = kMoveAfterMs - 1;
    check(dueOf(d) == Due::None, "due: under 6 min none");
    d.idleMs = kMoveAfterMs;
    check(dueOf(d) == Due::Move, "due: 6 min moves");
    check(kMoveAfterMs > 5 * kMin, "the move time outlasts a 5-min respawn");
    d.idleMs = kMoveAfterMs + kGiveUpAfterMs;
    check(dueOf(d) == Due::GiveUp, "due: 11 min gives up (drops the camp)");

    // The Full window (R37b): from the start, no widening step; a family mark or a death drops it to Mid.
    check(fullFor(6, std::nullopt, false) && !fullFor(6, 1, false) && !fullFor(5, std::nullopt, false) && !fullFor(6, std::nullopt, true),
          "Full = 6 at camp with a real healer, not exempt");
    check(fullOpen(6, std::nullopt, false, false) && !fullOpen(6, std::nullopt, false, true) && !fullOpen(5, std::nullopt, false, false),
          "Full window open: Full and no family mark here");
    check(tierWith(6, std::nullopt, false) == preywin::Tier::Full && tierWith(6, std::nullopt, true) == preywin::Tier::Mid,
          "a family mark sizes a Full party as Mid");
    check(tierWith(5, std::nullopt, true) == preywin::Tier::Mid && tierWith(4, std::nullopt, true) == preywin::Tier::Low,
          "a mark never changes Mid / Low");
    const auto con = preywin::conWindow(preywin::Tier::Full, 11, baseExp);
    const auto mid = preywin::conWindow(preywin::Tier::Mid, 11, baseExp);
    check(con.lo == 16 && con.hi == 17 && mid.hi == 15, "avg 11: Full lv16-17 (VT 16, IT 17), Mid top lv15");

    // Moves.
    check(moveKindFor(true, false, false, false) == MoveKind::Spot, "move: a table stay walks its ladder");
    check(moveKindFor(false, false, false, false) == MoveKind::Drop, "move: a non-table bot camp drops and re-picks");
    check(moveKindFor(false, false, false, true) == MoveKind::Drop, "move: a farm drops and re-picks");
    check(moveKindFor(true, false, true, false) == MoveKind::Offer && moveKindFor(false, true, false, false) == MoveKind::Offer,
          "move: a set_camp camp or a real player's camp is offered");
    check(moveKindFor(true, true, false, false) == MoveKind::Offer, "move: a real player's table stay is offered too (never forced)");
    // S415 R44b: a bot leading a party with a real player moves like a bot-only party (it is capped like one since R44);
    // a set_camp camp and a player-led party keep the Offer.
    check(moveKindFor(true, true, false, false, false, true) == MoveKind::Spot, "R44b move: bot-led party with a player on a table stay: Spot");
    // S415 R44c: never Drop a party with a real player (off a table stay, a farm too): Offer.
    check(moveKindFor(false, true, false, false, false, true) == MoveKind::Offer && moveKindFor(false, true, false, true, false, true) == MoveKind::Offer,
          "R44c move: bot-led party with a player off a table stay (or a farm): Offer, never Drop");
    // R44c: botLeads false (player only in the alliance / leadWithPlayer) keeps the Offer on a table stay.
    check(moveKindFor(true, true, false, false, false, false) == MoveKind::Offer, "R44c move: player not in this party: Offer");
    check(moveKindFor(true, true, true, false, false, true) == MoveKind::Offer && moveKindFor(true, true, false, false, false, false) == MoveKind::Offer,
          "R44b move: set_camp or a player-led party: Offer");
    check(moveKindFor(true, true, false, false, true, true) == MoveKind::Stay, "R44b move: not a camp stays Stay");
}

// The red check: the old stalls widen a non-Full party (R22 lift, R35b bound): Saphvi (4 here, avg 11) gets lv13
// after 4 min of refusals; with the switch on nothing releases, so its top stays lv12.
void legacyRed()
{
    pullcap::ShortStall s;
    bool                lifted = false;
    for (std::int64_t t = 1'000; t < 5 * kMin; t += kLook)
    {
        lifted = pullcap::shortStallStep(s, true, 4, false, true, t) == pullcap::StallEvent::Lift || lifted;
    }
    const auto con    = preywin::conWindow(preywin::Tier::Low, 11, baseExp);
    const auto before = pullcap::maxPullLevel(pullcap::pullLevels(11, 4, 11, true, 4, 11, false, false, std::nullopt, false, true, con.hi));
    const auto after  = pullcap::maxPullLevel(pullcap::pullLevels(11, 4, 11, true, 4, 11, s.notch, pullcap::shortLifted(s), std::nullopt, true, true, con.hi));
    check(lifted && after > before, "red (old): Saphvi's short cap lifts after 4 min and the window widens lv" + std::to_string(before) + " -> lv" +
                                        std::to_string(after));
    const Party saphvi{ "Saphvi", 11, 4, std::nullopt, false, false, false, true, false };
    check(lookOf(saphvi, kValkurm, false).top == before, "v2: Saphvi's top stays lv" + std::to_string(before) + " (no release)");
}

// A party whose window never moves and that never pulls: the move falls due at 6 min.
auto movesNoWiden(const Run& r) -> bool
{
    return r.pulls == 0 && !r.topRose && near(r.movedAt, 1'000 + kMoveAfterMs);
}

void cases()
{
    // Saphvi: 4 here, avg 11, a healer, Valkurm table camp. Died on a VT lv16 hare after the lift (R35).
    {
        const Party p{ "Saphvi", 11, 4, std::nullopt, false, false, false, true, false };
        const auto  r = replay(p, kValkurm, 15);
        check(movesNoWiden(r) && r.firstTop == 12 && r.kind == MoveKind::Spot, "Saphvi: top lv12 throughout, no pull, the spot / camp move at 6 min");
        check(near(r.gaveUpAt, 1'000 + kMoveAfterMs + kGiveUpAfterMs), "Saphvi: no move found -> drops the camp at 11 min");
        const auto o = replay(p, kValkurmOld, 10);
        check(movesNoWiden(o) && o.lastReason == Reason::OnlyUnsafe, "Saphvi (old row, linking bats in the window): only unsafe prey, moves at 6 min");
    }
    // Luluno: 6 here, a low healer with a melee tank: the live Full low-healer cap (healerCapOver with fullOk:
    // partycomp::kLowHealerFullOver, 1 since S415 R42; R41 3, R38 none), so Mid, avg+1. S415 R43: the replay reads the constant.
    {
        static_assert(partycomp::kLowHealerFullOver == 1, "Luluno's top lv12 is avg 11 + 1");
        const auto r = replay(Party{ "Luluno", 11, 6, partycomp::kLowHealerFullOver, false, false, false, true, false }, kValkurm, 10);
        check(movesNoWiden(r) && r.firstTop == 12, "Luluno (low healer): top lv12 throughout, moves at 6 min");
    }
    // Beryl: 4 here, no healer.
    {
        const auto r = replay(Party{ "Beryl", 11, 4, 0, false, false, false, true, false }, kValkurm, 10);
        check(movesNoWiden(r) && r.firstTop == 11, "Beryl (4, no healer): top lv11 throughout, moves at 6 min");
    }
    // Harman: a full six with no healer, avg 10.
    {
        const auto r = replay(Party{ "Harman", 10, 6, 0, false, false, false, true, false }, kValkurm, 10);
        check(movesNoWiden(r) && r.firstTop == 10, "Harman (6, no healer): not Full, top lv10 throughout, moves at 6 min");
    }
    // Lirasha: 5 here, avg 12, a lv10 healer with a melee tank; died on a lv17 after the composition escape (R32).
    {
        const auto r = replay(Party{ "Lirasha", 12, 5, 1, false, false, false, true, false }, { { 17 }, { 18 }, { 19 } }, 10);
        check(movesNoWiden(r) && r.firstTop == 13, "Lirasha (5, low healer): top lv13 throughout, no lv17, moves at 6 min");
    }
    // Mamhi: 3 bots, avg 10, West Sarutabaruta, no table camp; Tiny_Lycopodium lv11 killed all three in a loop (R36).
    {
        const Party p{ "Mamhi", 10, 3, std::nullopt, false, false, false, false, false };
        const auto  look = lookOf(p, { { 11 } }, false);
        check(look.reason == Reason::NoPreyInWindow && look.top == 10, "Mamhi: the lv11 is above the 3-here top (no step-up to lv11)");
        const auto r = replay(p, { { 11, 0, true }, { 10, 0, true }, { 9, 0, true } }, 10, true);
        check(movesNoWiden(r) && r.lastReason == Reason::OnlyUnsafe && r.kind == MoveKind::Drop, "Mamhi: marked family only: no pull, drops the camp at 6 min");
    }
    // Enoch: Full (6 here, a healer), avg 11, Valkurm. Pulled lv16 and wiped on the healer's MP (R36; the 70% gate is kept).
    {
        const Party p{ "Enoch", 11, 6, std::nullopt, false, false, false, true, false };
        const auto  look = lookOf(p, kValkurm, false);
        check(look.reason == Reason::Pulled && look.top == 17 && look.pulled == 17, "Enoch: Full has VT..IT from the start (top lv17)");
        const auto r = replay(p, { { 17 }, { 18 } }, 10);
        check(r.pulls > 0 && r.maxPulled == 17 && !r.topRose && r.movedAt < 0, "Enoch: only IT up: pulls lv17 at once, no idle, no move");
        const auto lizards = replay(p, { { 15, 0, true }, { 16, 0, true }, { 17, 0, true }, { 18 } }, 10, true);
        check(movesNoWiden(lizards) && lizards.firstTop == 15 && lizards.lastReason == Reason::OnlyUnsafe,
              "Enoch, lizards marked: Mid window (top lv15), no pull, moves at 6 min");
        const auto other = replay(p, { { 16 }, { 17 } }, 10, true);
        check(movesNoWiden(other) && other.firstTop == 15, "Enoch, another family marked here: Mid window, no lv16-17, moves at 6 min");
    }
    // The pack-only camp (R35c): only linking packs (a pack of 4).
    {
        const std::vector<Mob> packs{ { 13, 3 }, { 14, 3 }, { 15, 3 }, { 16, 3 } };
        const auto             f = replay(Party{ "pack-only Full", 11, 6, std::nullopt, false, false, false, true, false }, packs, 10);
        check(f.pulls > 0 && f.movedAt < 0 && !f.topRose, "pack-only, Full: the link rule is off from the start, pulls, no move");
        const auto m = replay(Party{ "pack-only Full marked", 11, 6, std::nullopt, false, false, false, true, false }, packs, 10, true);
        check(movesNoWiden(m) && m.lastReason == Reason::OnlyUnsafe, "pack-only, Full with a family mark here: link rule on, moves at 6 min");
        const auto s = replay(Party{ "pack-only 5 here", 11, 5, std::nullopt, false, false, false, true, false }, packs, 10);
        check(movesNoWiden(s) && s.lastReason == Reason::OnlyUnsafe, "pack-only, 5 here: link rule on, moves at 6 min");
    }
    // The farm party (R33): 3 bots, avg 72, farm targets lv75-77, exempt.
    {
        const auto r = replay(Party{ "farm", 72, 3, std::nullopt, true, false, false, false, true }, { { 75 }, { 76 }, { 77 } }, 10);
        check(movesNoWiden(r) && r.kind == MoveKind::Drop, "farm: never reaches lv75-77, drops the camp at 6 min");
    }
    // The trust-healer party: a real player with two trusts (a trust healer), exempt.
    {
        const auto r = replay(Party{ "trust healer", 20, 3, std::nullopt, true, true, false, false, false }, { { 24 }, { 25 } }, 10);
        check(movesNoWiden(r) && r.kind == MoveKind::Offer, "trust healer: the window never moves, the move is offered at 6 min");
    }
    // A real player's full party with a healer: exempt (conRaise false: never past the camp band, no link rule change).
    {
        const auto r = replay(Party{ "real player", 11, 6, std::nullopt, true, true, false, true, false }, { { 17 }, { 18 } }, 10);
        check(!r.topRose && r.kind == MoveKind::Offer, "real player, 6 here, table camp: the window never moves, the move is offered");
        check(replay(Party{ "real player, no table", 11, 6, std::nullopt, true, true, false, false, false }, { { 19 } }, 10).kind == MoveKind::Offer,
              "real player, no table: offered, never dropped");
    }
    // A member death during a link lift: Full pulls a pack (link rule off); a member dies (5 here) and comes back.
    {
        const std::vector<Mob> packs{ { 13, 3 } };
        Party                  p{ "death in lift", 11, 6, std::nullopt, false, false, false, true, false };
        Clock                  c;
        std::int64_t           now = 1'000;
        check(lookOf(p, packs, false).reason == Reason::Pulled, "death in lift: Full pulls the pack (link rule off)");
        step(c, Reason::Pulled, now);
        p.present       = 5; // a member is down
        const auto down = lookOf(p, packs, false);
        check(down.reason == Reason::OnlyUnsafe && down.top < 17, "death in lift: 5 here: the link rule is back, the pack is refused");
        for (int i = 0; i < 24; ++i) // 2 min waiting on the dead member (waitingOn's dead: hold)
        {
            now += kLook;
            step(c, reasonOfWait("dead:Belley"), now);
        }
        check(c.idleMs == 0, "death in lift: the dead hold pauses the clock");
        p.present = 6;
        check(lookOf(p, packs, false).reason == Reason::Pulled && dueOf(c) == Due::None, "death in lift: back to 6: pulls the pack again, no move");
    }
}

// R37b: the drop loop. A non-table camp (a farm cluster, a starter spot autoCamp rebuilds) with nothing to pull: the clock
// drops it at 6 min; the re-pick finds the same spot. Without DroppedSpots it drops every 6 min; with it, the spot is out
// 30 min, the party holds (said once per dropped spot) and drops at most twice an hour.
struct LoopRun
{
    int drops{};
    int holdLines{};
    int heldLooks{};
};

auto dropLoop(const bool table, const float repickX) -> LoopRun
{
    LoopRun      r;
    DroppedSpots spots;
    Clock        c;
    bool         camped = false;
    for (std::int64_t now = 1'000; now < 60 * kMin; now += kLook)
    {
        if (!camped)
        {
            const auto held = table ? droppedHeld(spots, 7, 100, repickX, 3.0f, now, true) : DropHeld{};
            r.holdLines += held.say ? 1 : 0;
            if (held.held)
            {
                ++r.heldLooks; // no camp: no clock, no drop
                continue;
            }
            camped = true;
            c      = Clock{}; // a new stay
        }
        step(c, Reason::NothingUp, now);
        if (dueOf(c) != Due::None)
        {
            if (table)
            {
                noteDropped(spots, 7, 100, 0.0f, 0.0f, now);
            }
            ++r.drops;
            camped = false;
        }
    }
    return r;
}

void dropped()
{
    DroppedSpots t;
    noteDropped(t, 7, 100, 0.0f, 0.0f, 1'000);
    check(droppedHeld(t, 7, 100, 25.0f, 10.0f, 2'000, false).held, "dropped spot: held within 30 yalms");
    check(!droppedHeld(t, 7, 100, 40.0f, 0.0f, 2'000, false).held, "dropped spot: another spot 40 yalms off is free");
    check(!droppedHeld(t, 7, 101, 0.0f, 0.0f, 2'000, false).held, "dropped spot: another zone is free");
    check(!droppedHeld(t, 8, 100, 0.0f, 0.0f, 2'000, false).held, "dropped spot: another party is free");
    const auto first  = droppedHeld(t, 7, 100, 0.0f, 0.0f, 3'000, true);
    const auto second = droppedHeld(t, 7, 100, 0.0f, 0.0f, 4'000, true);
    check(first.held && first.say && second.held && !second.say, "dropped spot: the hold line once");
    check(droppedHeld(t, 7, 100, 0.0f, 0.0f, 1'000 + kDropHoldMs - 1, false).held, "dropped spot: held until 30 min");
    check(!droppedHeld(t, 7, 100, 0.0f, 0.0f, 1'000 + kDropHoldMs, false).held && t.empty(), "dropped spot: free after 30 min (pruned)");

    const auto loop = dropLoop(false, 5.0f);
    check(loop.drops >= 9, "red: without the dropped-spot table the same spot drops every 6 min (" + std::to_string(loop.drops) + "/h)");
    const auto held = dropLoop(true, 5.0f);
    check(held.drops == 2 && held.holdLines == 2 && held.heldLooks > 0,
          "the drop loop: the same spot drops at 6 min, holds 30 min (one line), then once more: " + std::to_string(held.drops) + "/h");
    const auto moved = dropLoop(true, 45.0f);
    check(moved.heldLooks == 0 && moved.holdLines == 0, "a new spot 45 yalms off is not held: the party camps there at once");
}

// ---- R37c (the audit of R37) ----
void r37c()
{
    // 1. A live reload that turns the switch on mid-stay: the first look resets the stay once (the old stalls' lift goes).
    bool seen = false;
    check(!switchOnStep(seen, false) && !seen, "switch-on: off looks never reset");
    check(switchOnStep(seen, true) && seen, "switch-on: the first look with the switch on resets the stay");
    check(!switchOnStep(seen, true), "switch-on: later looks do not");
    check(!switchOnStep(seen, false) && switchOnStep(seen, true), "switch-on: off then on again resets again");
    {
        pullcap::ShortStall s; // Saphvi's stall, lifted before the reload
        for (std::int64_t t = 1'000; t < 5 * kMin; t += kLook)
        {
            pullcap::shortStallStep(s, true, 4, false, true, t);
        }
        const auto con  = preywin::conWindow(preywin::Tier::Low, 11, baseExp);
        const auto old  = pullcap::maxPullLevel(pullcap::pullLevels(11, 4, 11, true, 4, 11, s.notch, pullcap::shortLifted(s), std::nullopt, true, true, con.hi));
        s               = {}; // resetStay
        const auto then = pullcap::maxPullLevel(pullcap::pullLevels(11, 4, 11, true, 4, 11, s.notch, pullcap::shortLifted(s), std::nullopt, false, true, con.hi));
        check(old > then && then == 12, "switch-on: Saphvi's lifted window (lv" + std::to_string(old) + ") is gone after the reset (lv12)");
    }

    // 2. Not a camp: a Pull made on a mission trip, a leader on egSit / mission / hourglass / bag: no drop, no offer.
    check(moveKindFor(false, false, false, false, true) == MoveKind::Stay && moveKindFor(true, true, true, true, true) == MoveKind::Stay,
          "not a camp: no move kind whatever else is true");
    {
        auto r = replay(Party{ "mission stop", 30, 3, std::nullopt, false, false, false, false, false }, { { 40 } }, 10);
        r.kind = moveKindFor(false, false, false, false, true);
        check(r.movedAt > 0 && r.kind != MoveKind::Drop && r.kind != MoveKind::Spot && r.kind != MoveKind::Offer,
              "not a camp: the clock falls due but nothing drops (watchPullClock: Drop only), moves (Spot only) or offers");
    }

    // 3. Exempt or set_camp parties with 6 here and a real healer: the link rule comes off; the ceiling stays the band's.
    {
        const std::vector<Mob> packs{ { 13, 3 }, { 14, 3 } };
        const auto real = lookOf(Party{ "real player 6", 11, 6, std::nullopt, true, true, false, false, false }, packs, false);
        check(real.reason == Reason::Pulled && real.top == 16, "real player, 6 with a healer: takes the pack; top stays min(con top, avg+5) = lv16");
        const auto farm = lookOf(Party{ "farm 6", 11, 6, std::nullopt, true, false, false, false, true }, packs, false);
        check(farm.reason == Reason::Pulled, "farm, 6 with a healer: takes the pack");
        const auto setc = lookOf(Party{ "set_camp 6", 11, 6, std::nullopt, false, false, true, false, false }, packs, false);
        check(setc.reason == Reason::Pulled, "set_camp, 6 with a healer: takes the pack");
        const auto none = lookOf(Party{ "real player 6, no healer", 11, 6, std::nullopt, true, true, false, false, false, true }, packs, false);
        check(none.reason == Reason::OnlyUnsafe, "real player, 6 without a real healer: the link rule stays");
        const auto five = lookOf(Party{ "real player 5", 11, 5, std::nullopt, true, true, false, false, false }, packs, false);
        check(five.reason == Reason::OnlyUnsafe, "real player, 5 here: the link rule stays");
        check(lookOf(Party{ "real player 6 marked", 11, 6, std::nullopt, true, true, false, false, false }, packs, true).reason == Reason::OnlyUnsafe,
              "real player, 6 with a family mark here: the link rule stays");
    }

    // 4. A bot healer that never reaches 70% before a VT+ pull: the hold is OnlyUnsafe (the clock runs), not a rest.
    check(holdReason("ready:mp:Thaddeus", "ready:mp:Thaddeus") == Reason::OnlyUnsafe && holdReason("ready:mp:Thaddeus", "") == Reason::Resting &&
              holdReason("dead:Thaddeus", "ready:mp:Thaddeus") == Reason::WaitingMembers,
          "hold reason: only the barring healer's MP hold is OnlyUnsafe");
    {
        Clock        c;
        std::int64_t movedAt = -1;
        for (std::int64_t now = 1'000; now < 10 * kMin; now += kLook)
        {
            // Full party, Enoch's lizards (VT) in the window, the bot healer stuck at 60%: waitingOn's HealerMP hold, and
            // every 5 min the capped pass's capNone look.
            const bool capNone = (now / kLook) % 60 == 0;
            step(c, capNone ? Reason::OnlyUnsafe : holdReason("ready:mp:Thaddeus", "ready:mp:Thaddeus"), now);
            if (dueOf(c) != Due::None && movedAt < 0)
            {
                movedAt = now;
            }
        }
        check(near(movedAt, 1'000 + kMoveAfterMs), "healer stuck under 70%: the party moves at 6 min (was: paused forever)");
        Clock rest;
        for (std::int64_t now = 1'000; now < 10 * kMin; now += kLook)
        {
            step(rest, holdReason("ready:mp:Thaddeus", ""), now);
        }
        check(rest.idleMs == 0, "a healer rest before a soft pull still pauses");
    }

    // 5. The clock resets when a pull lands; a pull that fails counts its time as NoPreyInWindow.
    {
        Clock c;
        step(c, Reason::NothingUp, 1'000);
        step(c, Reason::NothingUp, 4 * kMin);
        const auto before = c.idleMs;
        onPullFailed(c, 4 * kMin, 4 * kMin + 40'000); // "target taken" after 40 s
        check(c.idleMs == before + 40'000 && c.last == Reason::NoPreyInWindow, "a failed pull adds its time, no reset");
        std::int64_t now = 4 * kMin + 40'000;
        int          fails = 0;
        while (dueOf(c) == Due::None)
        {
            onPullFailed(c, now, now + 30'000); // every pull is taken by another party
            now += 30'000;
            ++fails;
        }
        check(fails == static_cast<int>((kMoveAfterMs - before - 40'000 + 29'999) / 30'000),
              "pulls that never land (30 s each): the move falls due after " + std::to_string(fails) + " of them");
        onPulled(c, now); // one lands
        check(c.idleMs == 0, "a pull that lands resets the clock");
    }

    // 6. egPlace: a dropped cluster (by center) is skipped inside the zone, the next cluster is picked.
    {
        DroppedSpots t;
        noteDropped(t, 7, 200, 100.0f, 100.0f, 1'000);
        const std::array<std::pair<float, float>, 3> centers{ { { 100.0f, 100.0f }, { 104.0f, 110.0f }, { 180.0f, 40.0f } } };
        int picked = -1;
        for (int i = 0; i < static_cast<int>(centers.size()); ++i) // pickCluster's skip, best first
        {
            if (!droppedHeld(t, 7, 200, centers[static_cast<std::size_t>(i)].first, centers[static_cast<std::size_t>(i)].second, 2'000, false).held)
            {
                picked = i;
                break;
            }
        }
        check(picked == 2, "egPlace: the dropped cluster and one within 30 yalms of its center are skipped; the zone's next cluster is picked");
    }
}

// ---- R37d (the re-audit of R37c) ----
void r37d()
{
    const std::string_view barred = "ready:mp:Thaddeus"; // the bot WHM under 70% before a VT+ pull
    // 1. Only the barring healer's MP hold runs the clock; fight, busy, tank:, rest full, ready:hp: stay Resting.
    for (const char* k : { "fight", "busy", "tank:Enoch", "rest full", "ready:hp:Enoch", "HP:Enoch", "MP:Thaddeus" })
    {
        check(holdReason(k, barred) == Reason::Resting, std::string("R37d: ") + k + " stays Resting while the healer bars a VT+ target");
    }
    // R37d audit: the ready check names the FIRST healer under its floor; any healer's MP hold counts while one bars the pull.
    check(holdReason("ready:mp:Kiyoko", barred) == Reason::OnlyUnsafe, "R37d audit: another healer's MP hold runs the clock while one bars a VT+ pull");
    check(holdReason("ready:mp:Kiyoko", "") == Reason::Resting, "R37d audit: an MP hold with nothing barred stays Resting");
    {
        // A Full party, the bot WHM at 40%: a 3-min fight (busy / fight / tank:), then a 3-min rest on its MP hold.
        Clock        c;
        std::int64_t now = 1'000;
        for (; now < 1'000 + 3 * kMin; now += kLook)
        {
            const char* k = (now / kLook) % 3 == 0 ? "fight" : (now / kLook) % 3 == 1 ? "busy" : "tank:Enoch";
            step(c, holdReason(k, barred), now);
        }
        for (; now < 1'000 + 6 * kMin; now += kLook)
        {
            step(c, holdReason("ready:mp:Thaddeus", barred), now);
        }
        check(dueOf(c) == Due::None && c.idleMs < kMoveAfterMs, "R37d: WHM at 40%, 3-min fight + 3-min rest: no move (" + std::to_string(c.idleMs / 1000) + " s idle)");
        Clock        stuck;
        std::int64_t movedAt = -1;
        for (std::int64_t t = 1'000; t < 8 * kMin; t += kLook)
        {
            step(stuck, holdReason("ready:mp:Thaddeus", barred), t);
            movedAt = movedAt < 0 && dueOf(stuck) != Due::None ? t : movedAt;
        }
        check(near(movedAt, 1'000 + kMoveAfterMs), "R37d: a healer stuck under 70% for 6 min still moves");
    }
    // 2. No move falls due while a pull is out.
    {
        Clock c;
        c.idleMs = kMoveAfterMs + 10'000;
        check(dueNow(c, true) == Due::None && dueNow(c, false) == Due::Move, "R37d: a due clock is not due while a pull is out");
        // The pull lands: reset, no move. The pull fails: due again.
        Clock landed = c;
        onPulled(landed, 100'000);
        check(dueNow(landed, false) == Due::None, "R37d: the pull lands: no move");
        Clock failed = c;
        onPullFailed(failed, 100'000, 130'000);
        check(dueNow(failed, false) == Due::Move, "R37d: the pull fails: the move is due again");
        c.idleMs = kMoveAfterMs + kGiveUpAfterMs;
        check(dueNow(c, true) == Due::None, "R37d: nor the give-up while a pull is out");
    }
    // 3. Stay: leaving it starts a new stay.
    check(leavesStay(MoveKind::Stay, MoveKind::Spot) && leavesStay(MoveKind::Stay, MoveKind::Drop) && !leavesStay(MoveKind::Spot, MoveKind::Drop) &&
              !leavesStay(MoveKind::Stay, MoveKind::Stay) && !leavesStay(MoveKind::Spot, MoveKind::Stay),
          "R37d: only leaving Stay resets the stay");
}

// S415 R45: the give-up log verb and the give-up offer's once-per-give-up step.
void r45()
{
    check(std::string(giveUpLogWhat(true)) == "offers (party with a player)" && std::string(giveUpLogWhat(false)) == "drops the camp",
          "R45: a party with a player is logged as offered, never dropped");
    bool offered = false;
    check(!giveUpOfferStep(offered, false, true, false) && !offered, "R45: no give-up: no offer");
    check(!giveUpOfferStep(offered, true, false, true) && !offered, "R45: not while fighting");
    check(giveUpOfferStep(offered, true, false, false) && offered, "R45: the give-up out of a fight is offered (no rest wait)");
    check(!giveUpOfferStep(offered, true, false, false), "R45: once per give-up");
    check(!giveUpOfferStep(offered, false, false, false) && offered, "R45: a pull out hides the give-up: not re-armed");
    check(!giveUpOfferStep(offered, true, false, false), "R45: the same give-up after the pull failed: still once");
    check(!giveUpOfferStep(offered, false, true, false) && !offered, "R45: the give-up is over: re-armed");
    check(giveUpOfferStep(offered, true, false, false), "R45: a later give-up in the same stay is offered again");
}

} // namespace

auto main() -> int
{
    r45();
    stateMachine();
    legacyRed();
    cases();
    dropped();
    r37c();
    r37d();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
