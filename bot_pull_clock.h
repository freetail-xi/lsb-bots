#pragma once

// S415 R37 (PULL_CLOCK_V2, default off; needs PARTY_LOCAL_FIRST). One camp-stay clock in place of the stall escapes
// (R20-R22 step-up / lift, R24 link lift, R26 composition escape, R32-R35c dry clock and give-up, R36c cap-stuck
// give-up). No server types: tests/pull_clock_test.cc compiles this header alone.
//
// Each Waiting look of the puller says why nothing went out (Reason). One clock per stay (Clock::idleMs) advances only
// when prey is the problem (NoPreyInWindow, OnlyUnsafe, NothingUp), pauses (never resets) while the party rests or
// waits for its members, and resets when a pull leaves or the camp / spot moves. At kMoveAfterMs (longer than a 5-min
// respawn) the party moves: the next spot, the next camp (DryRows 30 min), then, kGiveUpAfterMs later with no move,
// the camp is dropped and the head-out re-picks (table row, low camp, or none: it holds in town). A non-table camp
// drops at once (moveKindFor). A Full party (6 at camp with a real healer, not exempt) pulls Very Tough .. Incredibly
// Tough from the start; a family mark (bot_party_deaths.h) active for it in the zone drops it to the Mid window. No
// party ever widens. A non-table camp the clock dropped is held out for 30 min (DroppedSpots): no new camp there, and
// with no other spot the party holds instead of dropping again (R37b).

#include "bot_prey_window.h"

#include <cstdint>
#include <map>
#include <vector>
#include <optional>
#include <string_view>

namespace bots::pullclock
{

enum class Reason : std::uint8_t
{
    Pulled,         // a pull left camp
    Resting,        // healer MP, party HP, a kneel / rest, a fight still on
    WaitingMembers, // too few at camp, a member dead / away / weak / arriving / settling, below the stay's tier
    NoPreyInWindow, // prey is up but all of it outside the party's window (above its top, or under its weak side)
    OnlyUnsafe,     // only prey the party may not take: a family-marked mob, or a linking pack the link rule refuses
    NothingUp,      // nothing up at all (or only claimed / special / out of reach)
};

inline auto nameOf(const Reason r) -> const char*
{
    switch (r)
    {
        case Reason::Pulled: return "pulled";
        case Reason::Resting: return "resting";
        case Reason::WaitingMembers: return "waiting for members";
        case Reason::NoPreyInWindow: return "no prey in the window";
        case Reason::OnlyUnsafe: return "only unsafe prey";
        case Reason::NothingUp: return "nothing up";
    }
    return "?";
}

// The clock counts only these.
inline auto advances(const Reason r) -> bool
{
    return r == Reason::NoPreyInWindow || r == Reason::OnlyUnsafe || r == Reason::NothingUp;
}

inline constexpr std::int64_t kMoveAfterMs   = 6 * 60 * 1000;    // > a 5-min respawn
inline constexpr std::int64_t kGiveUpAfterMs = 5 * 60 * 1000;    // after the move was due with no move: drop the camp
// Two looks further apart than this (the puller was out on a pull, the leader away, a gather wait) do not add the gap.
inline constexpr std::int64_t kMaxLookGapMs = 10 * 1000;

// waitingOn's keys (bot_pull.cpp) and the look's own holds. Members: too few, dead, away, weak, a new camp settling,
// a member off camp or just arrived, the gather wait. Everything else that holds a pull is a rest (MP, HP, a fight on).
inline auto reasonOfWait(const std::string_view key) -> Reason
{
    for (const std::string_view members : { "toofew:", "dead:", "away:", "weak:", "ready:camp", "ready:far:", "ready:settle:", "gather:" })
    {
        if (key.starts_with(members))
        {
            return Reason::WaitingMembers;
        }
    }
    return Reason::Resting;
}

// What the look's pickTarget saw (bot_pull.cpp ShortSkip).
struct LookFacts
{
    bool pullable{};      // a target was picked
    bool belowTier{};     // fewer at camp than the stay's tier (the budgeted below-tier hold, preywin::belowHoldStep)
    bool unsafeSkipped{}; // a mob otherwise in the window refused by its family mark, or a linking pack the link rule refused
    bool windowSkipped{}; // a mob refused only by a cap / the con top (above the window, up to kConSkipOver over it)
    bool outsideSeen{};   // any mob refused for its level
};

inline auto reasonOfLook(const LookFacts& f) -> Reason
{
    if (f.pullable)
    {
        return Reason::Pulled;
    }
    if (f.belowTier)
    {
        return Reason::WaitingMembers;
    }
    if (f.unsafeSkipped)
    {
        return Reason::OnlyUnsafe;
    }
    if (f.windowSkipped || f.outsideSeen)
    {
        return Reason::NoPreyInWindow;
    }
    return Reason::NothingUp;
}

struct Clock
{
    std::int64_t idleMs{};  // prey-problem time at this stay since the last pull
    std::int64_t lastMs{};  // the last look (0: none yet this stay)
    Reason       last{ Reason::Pulled };
    bool         moveSaid{};   // the move line, once per due
    bool         giveUpSaid{}; // the give-up line, once
};

// A pull left camp: the stay's idle time starts over.
inline void onPulled(Clock& c, const std::int64_t now)
{
    c.idleMs     = 0;
    c.lastMs     = now;
    c.last       = Reason::Pulled;
    c.moveSaid   = false;
    c.giveUpSaid = false;
}

// S415 R37c: a pull that left but never landed (gone, taken, out of reach, timed out, called back, the leader left):
// the time out on it counts as NoPreyInWindow (no reset). leftMs: when it left camp.
inline void onPullFailed(Clock& c, const std::int64_t leftMs, const std::int64_t now)
{
    if (leftMs > 0 && now > leftMs)
    {
        c.idleMs += now - leftMs;
    }
    c.lastMs = now;
    c.last   = Reason::NoPreyInWindow;
}

// S415 R37c/d: the reason for a waitingOn hold. Only the healer-MP hold of the pool-bot healer that bars a Very Tough or
// harder target (`barredKey`: "ready:mp:<that healer>", empty when nothing is barred) is OnlyUnsafe, so a healer that
// never reaches the hard floor cannot pause the party forever. Every other hold keeps reasonOfWait (a fight, busy, tank
// HP, the rest to full, ready:hp: stay Resting). The capped pass with nothing easier is the caller's OnlyUnsafe.
inline auto holdReason(const std::string_view key, const std::string_view barredKey) -> Reason
{
    // R37d audit: any healer's MP hold while a pool-bot healer under the hard floor bars the target (the ready check names
    // the FIRST healer under its floor, which need not be the lowest one barredKey was built from).
    return !barredKey.empty() && key.starts_with("ready:mp:") ? Reason::OnlyUnsafe : reasonOfWait(key);
}

// S415 R37c: the first look with the switch on (a live settings reload mid-stay) starts a new stay, so no escape the old
// stalls earned is left behind. seen: Pull::clockOn. True when the caller must reset the stay.
inline auto switchOnStep(bool& seen, const bool v2) -> bool
{
    if (!v2)
    {
        seen = false;
        return false;
    }
    if (seen)
    {
        return false;
    }
    seen = true;
    return true;
}

// One look. Pulled resets; the three prey reasons add the time since the last look (at most kMaxLookGapMs); Resting and
// WaitingMembers pause (nothing added, nothing cleared).
inline void step(Clock& c, const Reason r, const std::int64_t now)
{
    if (r == Reason::Pulled)
    {
        onPulled(c, now);
        return;
    }
    if (advances(r) && c.lastMs != 0 && now > c.lastMs && now - c.lastMs <= kMaxLookGapMs)
    {
        c.idleMs += now - c.lastMs;
    }
    c.lastMs = now;
    c.last   = r;
}

enum class Due : std::uint8_t
{
    None,
    Move,   // the next spot / camp (table stays), drop the camp (non-table, bot-only), or offer (a player's camp)
    GiveUp, // the move was due kGiveUpAfterMs ago and nothing moved: drop the camp (bot-only)
};

inline auto dueOf(const Clock& c) -> Due
{
    if (c.idleMs >= kMoveAfterMs + kGiveUpAfterMs)
    {
        return Due::GiveUp;
    }
    return c.idleMs >= kMoveAfterMs ? Due::Move : Due::None;
}

// S415 R37d: no move falls due while a pull is out (it left and has not landed or failed, or the puller is not Waiting).
inline auto dueNow(const Clock& c, const bool pullOut) -> Due
{
    return pullOut ? Due::None : dueOf(c);
}

// ---- The Full window (rule 4, R37b) ----
// A Full party (6+ at camp with a real healer, not exempt) pulls its whole Very Tough .. Incredibly Tough window from the
// start, and the link rule is off for it. 6+ at camp with only a low healer (S415 R42: per job, healerLowAt) and a melee
// tank is NOT Full (R38 made it Full and uncapped; since R41 healerCapOver's fullOk caps it at avg + kLowHealerFullOver,
// 1 since R42): it is Mid, and the link rule stays ON for it (R38b: linkFree's realHealer is false). A family mark
// active for the party in the zone (or a death: fewer than 6 here)
// drops it to the Mid window (Tough) until the mark ends; then the Full window is back. Every other party keeps its tier's
// window and its caps (no stall releases anything with the switch on). There is no widening step.

inline auto fullFor(const int present, const std::optional<int> compOver, const bool exempt) -> bool
{
    return !exempt && preywin::tierOf(present, compOver) == preywin::Tier::Full;
}

// The Full window (and the link rule off) is in force.
inline auto fullOpen(const int present, const std::optional<int> compOver, const bool exempt, const bool familyMark) -> bool
{
    return fullFor(present, compOver, exempt) && !familyMark;
}

// S415 R37c: the link rule is off for 6+ at camp with a real healer (not a low one with a melee tank) and no family mark
// here, exempt (real player, farm) and set_camp parties included. realHealer: healerCapOver nullopt on the composition at
// camp without fullOk (for an exempt party compCapOver is nullopt whatever its healers, so the caller reads its
// composition). S415 R38b: a Full party whose only healer is low (partycomp::lowHealerFull; S415 R42: per job) is NOT a
// real healer here: the link rule stays on (and since R41 its level cap is avg + kLowHealerFullOver, 1 since R42). Their
// level ceiling is not touched (an exempt party stays at min(con top, avg + 5), R35b).
inline auto linkFree(const int present, const bool realHealer, const bool familyMark) -> bool
{
    return present >= preywin::kFullParty && realHealer && !familyMark;
}

// The tier the pull window is sized by with the switch on: a marked Full party pulls as Mid.
inline auto tierWith(const int present, const std::optional<int> compOver, const bool familyMark) -> preywin::Tier
{
    const auto tier = preywin::tierOf(present, compOver);
    return tier == preywin::Tier::Full && familyMark ? preywin::Tier::Mid : tier;
}

// ---- Moves (rule 3) ----

enum class MoveKind : std::uint8_t
{
    Spot,  // a bot-only table stay: watchCampLevel's ladder (next spot, next camp with DryRows, then the give-up drop)
    Drop,  // a non-table bot-only camp (or a farm): drop the camp, the head-out re-picks
    Offer, // a camp a player put there (set_camp) or a party a real player leads (R44b): said once per due, never forced
    Stay,  // S415 R37c: not a camp (a Pull made on a mission trip, a leader on egSit / mission / hourglass / bag): no move
};

// S415 R37d: the clock does not step while the kind is Stay; leaving Stay (the trip ended, the stop became a camp) starts a
// new stay.
inline auto leavesStay(const MoveKind before, const MoveKind after) -> bool
{
    return before == MoveKind::Stay && after != MoveKind::Stay;
}

// S415 R44b/c: botLeads (a pool bot leads, and the real player is in THIS party: not through the alliance or the leader's
// withPlayer): since R44 such a party is capped like a bot-only one, so on a table stay it is moved like one (Spot: the
// next spot, or a camp pickTableCamp found; bot_ai.cpp says clockMoveText first). R44c: never Drop (a drop only re-picks):
// off a table stay, or player-led, it keeps the Offer (the player moves it, or says "pull anyway"). JOB_FINDINGS R33.
inline auto moveKindFor(const bool tableStay, const bool realPlayer, const bool ordered, const bool farm, const bool notCamp = false,
                        const bool botLeads = false) -> MoveKind
{
    if (notCamp)
    {
        return MoveKind::Stay; // the trip owns the stop; the clock never drops or offers it
    }
    if (ordered)
    {
        return MoveKind::Offer; // the player decides
    }
    if (realPlayer)
    {
        return botLeads && tableStay ? MoveKind::Spot : MoveKind::Offer; // R44c: never Drop
    }
    if (farm)
    {
        return MoveKind::Drop; // watchCampLevel returns early for a farm row
    }
    return tableStay ? MoveKind::Spot : MoveKind::Drop;
}

// S415 R45: the give-up log's verb. A party with a real player is never dropped by the give-up (bot_ai.cpp watchCampLevel
// offers it the move instead), so its give-up line must not say "drops the camp".
inline auto giveUpLogWhat(const bool realPlayer) -> const char*
{
    return realPlayer ? "offers (party with a player)" : "drops the camp";
}

// S415 R45: the give-up offer to a party with a real player (watchCampLevel; a party line only, it moves nobody). Said
// once per give-up; never while fighting, but it does not wait for the rest (a player low on MP still hears it).
// offered resets when the give-up is over (over: capDryGaveUp is false and the clock is no longer idle past the give-up;
// a pull out alone hides the give-up for a moment and must not re-arm the line), so a later give-up in the same stay is
// offered again. Returns true when the line is said now.
inline auto giveUpOfferStep(bool& offered, const bool gaveUp, const bool over, const bool busy) -> bool
{
    if (over)
    {
        offered = false;
    }
    if (!gaveUp || busy || offered)
    {
        return false;
    }
    offered = true;
    return true;
}

// ---- Dropped non-table spots (R37b) ----
// watchPullClock dropped a non-table camp (a farm, a starter / stranger zone spot autoCamp rebuilds): that spot (zone,
// within kDropSpotYalms) is out for this party (leader) for kDropHoldMs, as DryRows keeps a table row. egPlace and
// autoCamp skip it; with no other spot the party holds (said once per dropped spot) and is not dropped again.
inline constexpr std::int64_t kDropHoldMs    = 30 * 60 * 1000;
inline constexpr float        kDropSpotYalms = 30.0f;

struct DroppedSpot
{
    std::uint16_t zone{};
    float         x{};
    float         z{}; // horizontal position (y is height)
    std::int64_t  until{};
    bool          holdSaid{};
};

using DroppedSpots = std::map<std::uint32_t, std::vector<DroppedSpot>>; // leader -> spots

inline void noteDropped(DroppedSpots& t, const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t now)
{
    t[leader].push_back(DroppedSpot{ zone, x, z, now + kDropHoldMs, false });
}

struct DropHeld
{
    bool held{}; // the spot is out for this party
    bool say{};  // first time asked for this dropped spot: log "no other camp, holding" once
};

// Is (zone, x, z) a spot this party dropped within kDropHoldMs? Expired rows are pruned. markSaid: the caller will log
// the hold (say is true once per dropped spot).
inline auto droppedHeld(DroppedSpots& t, const std::uint32_t leader, const std::uint16_t zone, const float x, const float z, const std::int64_t now,
                        const bool markSaid = true) -> DropHeld
{
    const auto it = t.find(leader);
    if (it == t.end())
    {
        return {};
    }
    std::erase_if(it->second, [&](const DroppedSpot& d) { return d.until <= now; });
    if (it->second.empty())
    {
        t.erase(it);
        return {};
    }
    for (auto& d : it->second)
    {
        const float dx = d.x - x;
        const float dz = d.z - z;
        if (d.zone == zone && dx * dx + dz * dz <= kDropSpotYalms * kDropSpotYalms)
        {
            DropHeld out{ true, !d.holdSaid && markSaid };
            d.holdSaid = d.holdSaid || markSaid;
            return out;
        }
    }
    return {};
}

} // namespace bots::pullclock
