#pragma once

// S415 R23. The party's ready check before every pull, the healer's MP pacing, and the linking-pack rule. No server
// types: tests/party_ready_test.cc compiles this header alone. All of it is read only with PARTY_LOCAL_FIRST on.
//
// - Ready check (bot_pull.cpp waitingOn, every pull, not only after a heavy one): every healer present (a member
//   whose job casts Cure: WHM, RDM, SCH, PLD, and the party's healer) at kHealerFloorMPP or more MP, the main tank at
//   kTankFloorHPP or more HP, and nobody fresh at camp: a member who was dead or out of the camp zone (a homepoint,
//   a zone-in, a new member) counts as arrived when it next stands at camp and settles kSettleMs; a new camp settles
//   kNewCampSettleMs after the party first gathers there. Current bars, not the projection the older waits use.
//   A failed MP/HP floor kneels the party (the R19 rest machinery); the whole hold is capped at kRestCapMs.
// - Healer dry (Outbound): a healer under kHealerOutMPP or short of its cheapest Cure ends the pull on its way out.
// - Cure pacing: a low-level main healer (under kLowHealerLevel) cures a member at 50% or more with its cheapest Cure,
//   and keeps its MP for cures (WHM: Dia only at kEnfeebleMPP or more, no Slow/Paralyze; RDM: debuffs and nukes only
//   at kEnfeebleMPP or more).
// - Linking packs (pickTarget): a mob with a roaming camp-mate that would link (linkBeside's test) is skipped by a
//   party with fewer than six present. S415 R24: a full party skips only a pack of more than half of those present, or
//   a mob above its top pull level - 2; and after 4 min with nothing pullable the rule lifts at that camp (LinkStall).

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace bots::partyready
{

inline constexpr int          kHealerFloorMPP   = 60;
inline constexpr int          kTankFloorHPP     = 80;
inline constexpr std::int64_t kSettleMs         = 30 * 1000;
inline constexpr std::int64_t kNewCampSettleMs  = 45 * 1000;
inline constexpr std::int64_t kReadyCapMs       = 5 * 60 * 1000; // the R19 rest cap
inline constexpr std::int64_t kReadyCapPassMs   = 60 * 1000;     // R24 audit: the capped pass lasts at most this
inline constexpr int          kHealerOutMPP     = 15;
inline constexpr int          kLowHealerLevel   = 30;
inline constexpr int          kEnfeebleMPP      = 70;
inline constexpr int          kFullParty        = 6;

// ---- Arrival at camp ----

// away: dead or out of the camp zone since it last stood at camp (or never seen). since: when it arrived.
struct Arrival
{
    bool         away{ true };
    std::int64_t since{};
};

// gone: dead, or not in the camp zone. atCamp: standing within the gather range of the camp.
// S415 R24: true when this member has just become away (was back at camp, now dead or out of the zone): the caller
// clears a capped ready hold (readyCapped), so the new arrival is waited on again.
inline auto noteArrival(Arrival& a, const bool gone, const bool atCamp, const std::int64_t now) -> bool
{
    if (gone)
    {
        const bool newly = !a.away;
        a.away           = true;
        return newly;
    }
    if (a.away && atCamp)
    {
        a.away  = false;
        a.since = now;
    }
    return false;
}

// ms left before this member is settled at camp; 0 settled; -1 not back at camp yet.
inline auto settleLeft(const Arrival& a, const std::int64_t now) -> std::int64_t
{
    if (a.away)
    {
        return -1;
    }
    const auto left = a.since + kSettleMs - now;
    return left > 0 ? left : 0;
}

// The cap ran out on a member who is still on the way or settling: treat it as settled.
inline void settleNow(Arrival& a, const std::int64_t now)
{
    a.away  = false;
    a.since = now - kSettleMs;
}

// A new camp: the first moment at least half the party (rounded up, at least one) stands at it. 0: not yet.
inline auto campGathered(const std::int64_t campAt, const int present, const int size, const std::int64_t now) -> std::int64_t
{
    if (campAt != 0)
    {
        return campAt;
    }
    const int need = size <= 1 ? 1 : (size + 1) / 2;
    return present >= need ? now : 0;
}

// ms left of the new camp's settle; kNewCampSettleMs while not gathered yet.
inline auto campLeft(const std::int64_t campAt, const std::int64_t now) -> std::int64_t
{
    if (campAt == 0)
    {
        return kNewCampSettleMs;
    }
    const auto left = campAt + kNewCampSettleMs - now;
    return left > 0 ? left : 0;
}

// ---- Ready check ----

struct ReadyMember
{
    std::string  name;
    bool         healer{}; // its job casts Cure
    bool         tank{};   // the main tank
    int          hpp{ 100 };
    int          mpp{ 100 };
    bool         hasMP{ true };
    bool         dead{};
    bool         weak{};
    std::int64_t settle{}; // settleLeft
    bool         atCamp{ true }; // S415 R36: standing at the camp anchor (standsAtCamp); read for healers only
};

enum class Hold : std::uint8_t
{
    None,
    Dead,
    Weak,
    NewCamp,
    NotAtCamp,
    Settling,
    HealerMP,
    TankHP,
};

struct Verdict
{
    Hold         hold{ Hold::None };
    std::size_t  who{};   // index into the members (not for None/NewCamp)
    int          value{}; // the bar for HealerMP/TankHP
    std::int64_t left{};  // ms for NewCamp/Settling
};

// The holds that kneel the party (the R19 rest machinery).
inline auto kneels(const Hold h) -> bool
{
    return h == Hold::HealerMP || h == Hold::TankHP;
}

// S415 R36: the healer MP floor by the next pull's con. Enoch's full party (avg 11) pulled Hill_Lizard lv16 (Very Tough
// / Incredibly Tough, allowed for Full) with its healer just over 60%; the healer ran dry in that fight and the party
// wiped. hard: the next pull checks Very Tough or harder against the party. Tough and easier keep kHealerFloorMPP.
inline constexpr int kHardHealerFloorMPP = 70;

// S415 R53 (WIPE_GUARD): a party held by the composition cap over a low healer (an RDM10-14 or WHM10-12 with a melee
// tank, the Ghelsba orc wipes: 21 of 60 wipes on 41.5.32 were "healer out of MP") waits for kLowHealerFloorMPP. Its
// pool is small (60% of an RDM10 is ~4 Cures), so the next fight starts with what one Tough fight plus an add needs;
// the same small pool refills those extra points in a tick or two of rest. lowHealer false: the R36 floors.
inline constexpr int kLowHealerFloorMPP = 90;

inline constexpr auto healerFloorFor(const bool hard, const bool lowHealer = false) -> int
{
    return lowHealer ? kLowHealerFloorMPP : hard ? kHardHealerFloorMPP : kHealerFloorMPP;
}

// S415 R36b: whether the R36 range hold (a healer off the camp anchor: NotAtCamp) applies to this member. Never the
// puller (it leaves camp on every pull), never a real player, nor anyone in a party with a real player (as
// memberHoldCapped, R26: a real player stands where it likes and the party must not stall 5 min per pull on it).
inline constexpr auto rangeHolds(const bool healer, const bool puller, const bool realInParty, const bool realMember) -> bool
{
    return healer && !puller && !realInParty && !realMember;
}

// S415 R36d: the capped pass is over (cappedAtMs older than kReadyCapPassMs): the ready check runs again. Asked at the
// start of the Waiting look too (before capPassSoftOnly): a look that returns before waitingOn must not keep the pass on.
inline constexpr auto capPassOver(const bool capped, const std::int64_t cappedAtMs, const std::int64_t now) -> bool
{
    return capped && now - cappedAtMs > kReadyCapPassMs;
}

// S415 R36b: the ready cap's pass (readyCapped: no ready check for 60 s) never waives the hard floor. capped: the pass is
// on; hard: the target checks Very Tough or harder; lowestHealerMpp: the lowest present healer's MP% (100 with none).
// S415 R36c: only healers that can rest count (bot healers): a real player's or a trust's MP is not the bots' to wait on,
// and a party with a real player is exempt (as rangeHolds / R26); the caller passes 100 for those.
// True: the puller may take only a Tough-or-easier target this pull, and the healer-dry abort stays on (no afterCap).
inline constexpr auto capPassSoftOnly(const bool capped, const bool hard, const int lowestHealerMpp) -> bool
{
    return capped && hard && lowestHealerMpp < kHardHealerFloorMPP;
}

// The first reason the party is not ready for a pull, in this order: a death, weakness, a new camp still settling,
// a healer under the MP floor (healerFloor, healerFloorFor), a member not back at camp (S415 R36: or a healer alive in
// the camp zone but not standing at camp), a member still settling, the tank under the HP floor.
// S415 R36b: the healer's MP comes before NotAtCamp: an off-camp healer low on MP is a HealerMP hold (it kneels, by
// partyRestAsked, once back within the camp spread), and its 5-min cap runs on the MP key, not hidden behind the range.
inline auto readyCheck(const std::vector<ReadyMember>& members, const std::int64_t campLeftMs, const int healerFloor = kHealerFloorMPP) -> Verdict
{
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].dead)
        {
            return { Hold::Dead, i, 0, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].weak)
        {
            return { Hold::Weak, i, 0, 0 };
        }
    }
    if (campLeftMs > 0)
    {
        return { Hold::NewCamp, 0, 0, campLeftMs };
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].healer && members[i].hasMP && members[i].mpp < healerFloor)
        {
            return { Hold::HealerMP, i, members[i].mpp, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].settle < 0 || (members[i].healer && !members[i].atCamp))
        {
            return { Hold::NotAtCamp, i, 0, 0 };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].settle > 0)
        {
            return { Hold::Settling, i, 0, members[i].settle };
        }
    }
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        if (members[i].tank && members[i].hpp < kTankFloorHPP)
        {
            return { Hold::TankHP, i, members[i].hpp, 0 };
        }
    }
    return {};
}

// The ready hold's cap clock (the R19 rest cap): since 0 = not started. Over when the cap has run out.
inline auto readyClock(const std::int64_t since, const std::int64_t now) -> std::int64_t
{
    return since == 0 ? now : since;
}

inline auto readyCapped(const std::int64_t since, const std::int64_t now) -> bool
{
    return since != 0 && now - since >= kReadyCapMs;
}

// S415 R25/R26: one look at a ready hold. hold: the hold's key (its reason and member, "" when the party is ready).
// The clock restarts when the key changes (another member, or another reason), so each hold gets its own 5 minutes;
// R25's one clock across reasons let a hold on one member run out on the clock another member's hold had started.
// True: the cap ran out at this look. Only soft holds are timed (softHold, memberHoldCapped); a dead or weakened
// member is waited on, untimed, and the next timed hold starts a new clock (its key differs).
inline auto readyHoldStep(std::int64_t& since, std::string& key, const std::string& hold, const std::int64_t now) -> bool
{
    if (hold.empty())
    {
        since = 0;
        key.clear();
        return false;
    }
    if (since == 0 || key != hold)
    {
        since = now;
        key   = hold;
    }
    return readyCapped(since, now);
}

// S415 R26: the ready check's holds the 5-minute cap may run out on: a new camp settling, a member not back at camp
// (alive) or settling after it arrived, a healer's MP, the tank's HP. A death or weakness is never capped (Dead/Weak).
inline auto softHold(const Hold h) -> bool
{
    switch (h)
    {
        case Hold::NewCamp:
        case Hold::NotAtCamp:
        case Hold::Settling:
        case Hold::HealerMP:
        case Hold::TankHP: return true;
        case Hold::None:
        case Hold::Dead:
        case Hold::Weak: return false;
    }
    return false;
}

// S415 R26: waitingOn's member holds before the ready check.
enum class MemberHold : std::uint8_t
{
    Dead,  // a dead member (the puller's healer among them): waited on, never waived
    Away,  // alive, out of the camp zone
    Weak,  // weakened (the puller too): waited on, never waived
};

// The cap may run out on (and waive) only an away member that is alive, and never in a party with a real player
// (there the pre-R25 wait holds for absent and dead members alike). realPlayer: this member is a real player.
inline auto memberHoldCapped(const MemberHold h, const bool realPlayerParty, const bool realPlayer) -> bool
{
    return h == MemberHold::Away && !realPlayerParty && !realPlayer;
}

// WALKS2 A (PULL_WITHOUT_FAR, default false): an away member the cap could run out on (memberHoldCapped: alive, a bot,
// no real player in the party) does not hold the pull at all once kFarFreeAtCamp members stand at camp and one of those
// can heal. 41.5.38: Yajhi's party, 5 at camp, stopped for 300 s (and its camp clock with it) the second Torgar joined
// from Southern San d'Oria; each later far joiner is a new hold key and a new 5 minutes. The pull is already sized by
// who stands at camp (pullLevels' present), and the member is waited on like any arrival once it is in the camp zone
// (the ready check's NotAtCamp / Settling). Off, or fewer at camp, or no healer there: the R25/R26 hold as before.
inline constexpr int kFarFreeAtCamp = 4;

inline constexpr auto farMemberFree(const bool on, const MemberHold h, const bool holdCapped, const int atCamp, const bool healerAtCamp) -> bool
{
    return on && h == MemberHold::Away && holdCapped && atCamp >= kFarFreeAtCamp && healerAtCamp;
}

// Fix round. Who counts toward kFarFreeAtCamp: a bot member standing at camp (a trust does not). Which of those is the
// healer at camp: the party's chosen healer, or a WHM, RDM or SCH with MP. A PLD alone is not one (castsCure counts it;
// the module never takes a PLD as the party's healer).
inline constexpr auto farCounts(const bool atCamp, const bool bot) -> bool
{
    return atCamp && bot;
}

inline constexpr auto farHealerCounts(const bool chosenHealer, const bool whmRdmSch, const bool hasMP) -> bool
{
    return hasMP && (chosenHealer || whmRdmSch);
}

// Fix round: a far member that DIED on the road. Its "dead:" hold is untimed, and nobody at camp can raise it in another
// zone. In another zone it is treated as the away member it was (farMemberFree with the Away hold's cap test); a dead
// member in the camp zone, a real player's party and the switch-off path keep the untimed hold.
inline constexpr auto farDeadFree(const bool on, const bool otherZone, const bool awayHoldCapped, const int atCamp, const bool healerAtCamp) -> bool
{
    return otherZone && farMemberFree(on, MemberHold::Away, awayHoldCapped, atCamp, healerAtCamp);
}

// S415 R25: a member the ready cap waived (R26: alive and away at the cap) is waited on again once it stands at camp
// alive, in the zone and without weakness.
inline auto waiverEnds(const bool gone, const bool atCamp, const bool weak) -> bool
{
    return !gone && atCamp && !weak;
}

// S415 R24: a camp that really moved (another zone, or more than kCampMoved away): the new camp settles again, and a
// capped ready hold is cleared (readyCapped / readySinceMs), so the cap does not carry over to the new camp.
inline constexpr float kCampMoved = 10.0f;

inline auto campMoved(const bool otherZone, const float distance) -> bool
{
    return otherZone || distance > kCampMoved;
}

// ---- Healer pacing ----

// A healer this low ends a pull on its way out: under kHealerOutMPP, or short of its cheapest Cure (cureCost 0: none known).
inline auto healerDry(const int mpp, const int mp, const int cureCost) -> bool
{
    return mpp < kHealerOutMPP || (cureCost > 0 && mp < cureCost);
}

// S415 R24: how far from the camp a member kneels to rest (bot_ai.cpp kCampSpread). Only a healer this close can
// rest its MP back, so only such a healer ends a pull on its way out.
inline constexpr float kKneelSpread = 6.0f;

// S415 R24: the healer-dry Outbound abort. Not on the first pull after a capped ready hold (the cap let it go on
// purpose: aborting would undo it), and only for a healer that can rest (kneels within kKneelSpread of camp).
inline auto dryAborts(const bool afterCap, const bool canRest, const bool dry) -> bool
{
    return !afterCap && canRest && dry;
}

// HP a cure is chosen to cover. Before R23 (and above kLowHealerLevel, or under 50% HP): half the missing HP at 50% or
// more, 70% of it below. A low-level main healer covers 1 at 50% or more, so the cheapest Cure is chosen.
inline auto cureNeed(const int hpp, const int missing, const bool lowPace) -> int
{
    if (lowPace && hpp >= 50)
    {
        return missing > 0 ? 1 : 0;
    }
    return hpp >= 50 ? (missing + 1) / 2 : missing * 7 / 10;
}

// The low-level pacing applies: switch on, the party's main healer, under kLowHealerLevel.
inline auto lowPace(const bool on, const bool mainHealer, const int level) -> bool
{
    return on && mainHealer && level < kLowHealerLevel;
}

// A paced healer's enfeebles (WHM Dia, RDM debuffs and nukes) wait for kEnfeebleMPP.
inline auto enfeebleOk(const bool paced, const int mpp) -> bool
{
    return !paced || mpp >= kEnfeebleMPP;
}

// ---- Linking packs ----

enum class LinkRule : std::uint8_t
{
    Ok,
    Short, // fewer than six present: no linking pack
    Pack,  // S415 R24, a full party: the pack (1 + linkers) is more than half of those present
    High,  // S415 R24, a full party: a pack of a mob above the top pull level - kPackTopUnder
};

// S415 R24: a full party takes a linking pack of a mob no higher than this under its top pull level.
inline constexpr int kPackTopUnder = 2;

// linkers: roaming camp-mates that would link (linkBeside's test, counted). maxPull: the party's top pull level.
// lifted (S415 R24): nothing pullable for kLinkLiftMs with the rule refusing packs: the rule is off (LinkStall).
// S415 R24: a full party is refused only a pack bigger than half of those present, or a mob above top - 2; the old
// (1 + linkers) x level against the top refused nearly every pack.
inline auto linkRule(const int present, const int linkers, const int mobLevel, const int maxPull, const bool lifted = false) -> LinkRule
{
    if (linkers <= 0 || lifted)
    {
        return LinkRule::Ok;
    }
    if (present < kFullParty)
    {
        return LinkRule::Short;
    }
    if (linkers + 1 > present / 2)
    {
        return LinkRule::Pack;
    }
    return mobLevel > maxPull - kPackTopUnder ? LinkRule::High : LinkRule::Ok;
}

// ---- S415 R53 (WIPE_GUARD): links along the pull ----
// The server links for the whole fight, not at the pick: CMobController::DoCombatTick calls TryLink every combat tick
// (the party scan every other tick), from the pulled mob's position at that moment, and CMobEntity::CanLink's facing
// test (sight-only linkers) is re-run each time a roaming mate turns. The pick's linkersBeside asks once, at the
// target's spawn spot, with the linker's facing at that instant. pickTarget (WIPE_GUARD) counts instead a roaming mate
// within its link radius of the pull's path (the target to the camp, flat x/z), whatever way it faces.
// S415 R52c: where along the segment (ax, az)-(bx, bz) the nearest flat point to (px, pz) lies, 0..1 (0 for a zero-length
// segment). pathDist2 and linkersOnPath's height test share it.
inline auto pathT(const float px, const float pz, const float ax, const float az, const float bx, const float bz) -> float
{
    const float dx  = bx - ax;
    const float dz  = bz - az;
    const float len = dx * dx + dz * dz;
    return len > 0.0f ? std::clamp(((px - ax) * dx + (pz - az) * dz) / len, 0.0f, 1.0f) : 0.0f;
}

// Squared flat distance from (px, pz) to the segment (ax, az)-(bx, bz).
inline auto pathDist2(const float px, const float pz, const float ax, const float az, const float bx, const float bz) -> float
{
    const float t  = pathT(px, pz, ax, az, bx, bz);
    const float cx = ax + t * (bx - ax) - px;
    const float cz = az + t * (bz - az) - pz;
    return cx * cx + cz * cz;
}

// S415 R52c (agy R53 #3): the mate's height over the path at its nearest point (the path's y interpolated there), not
// over the nearer end: on a ramp a mate standing on the path is 0 up, and one under the ramp is caught.
inline auto pathRise(const float py, const float t, const float ay, const float by) -> float
{
    return py - (ay + t * (by - ay));
}

// S415 R52c (agy R53 #4): the linker count at which linkRule's answer can no longer change, so linkersOnPath stops
// counting (and raycasting) there. A short party, or linksNone: one linker refuses. A full party: the Pack threshold
// (linkers + 1 > present / 2); below it the count is exact, so High and Ok are judged as before.
inline auto linkCountLimit(const bool linksNone, const int present) -> int
{
    if (linksNone || present < kFullParty)
    {
        return 1;
    }
    return std::max(1, present / 2);
}

// The pull's path link test: within linkRadius of the path (pathDist2), and within kLinkPathRise up or down of the
// path at that point (pathRise; a mate on a ledge above the path does not reach it).
inline constexpr float kLinkPathRise = 8.0f;

inline auto linksOnPath(const float dist2, const float linkRadius, const float rise) -> bool
{
    return linkRadius > 0.0f && dist2 <= linkRadius * linkRadius && rise <= kLinkPathRise && -rise <= kLinkPathRise;
}

// ---- S415 R49 item 2: an aggressive mob beside the target ----
// LSB's aggro (server src/map/zone_entities.cpp CZoneEntities::tapMobAggro -> CMobController::CanAggroTarget ->
// CanDetectTarget, src/map/ai/controllers/mob_controller.cpp):
// - tapMobAggro: a Follow-roam mob never aggroes; validAggro = CheckMob(char level, mob) > TooWeak, or the char sits, or
//   the mob has MobMod::AlwaysAggro.
// - CanAggroTarget: aggressive = (m_Aggro or AlwaysAggro) and not m_neutral, not dead, no MobMod::NoAggro; not a pet, spawned,
//   not engaged.
// - CanDetectTarget: Sight (Detects::Sight) under MobMod::SightRange (default 15) and facing; Hearing under
//   MobMod::SoundRange (default 8); AggroAmbush under 3; (Magic / LowHP / Ability: casts, < 75% HP, a WS: not counted here).
// The puller walks up to the target, so a mob whose reach covers the target adds to the pull. R49b: sight counts only when
// the mob faces the target (the server's facing(mob, target, 64)); LOS is not judged. 41.5.31: Amore (no healer, pulls up to lv15) pulled Night_Bats lv15 with Star_Bat lv19 (hearing)
// 0 yalms from it; 5 of 5 died.
struct AggroFacts
{
    bool  aggressive{};  // m_Aggro or AlwaysAggro, not neutral, no NoAggro, not Follow-roam, roaming (not engaged, no master)
    bool  alwaysAggro{}; // MobMod::AlwaysAggro: aggroes even a char it cons Too Weak to
    bool  tooWeak{};     // CheckMob(puller level, mob) == TooWeak
    int   level{};       // the mob's level
    float away{};        // from the target
    float sight{};       // SightRange when it detects by sight, else 0
    bool  facing{ true }; // R49b: the mob faces the target (facing(mob, target, 64)): sight needs it
    float sound{};       // SoundRange when it detects by hearing, else 0
    bool  ambush{};      // Behavior::AggroAmbush (3 yalms)
};

inline constexpr float kAmbushRange = 3.0f;

inline auto aggroReach(const AggroFacts& f) -> float
{
    return std::max({ f.facing ? f.sight : 0.0f, f.sound, f.ambush ? kAmbushRange : 0.0f });
}

// maxPull: the party's top pull level. Refused: an aggressive mob above it that would aggro the puller at the target.
inline auto aggroBesideRefuses(const AggroFacts& f, const int maxPull) -> bool
{
    if (!f.aggressive || f.level <= maxPull || (f.tooWeak && !f.alwaysAggro))
    {
        return false;
    }
    return f.away < aggroReach(f); // the server's range tests are strict (<)
}

// S415 R24: the link rule's stall, one step per Waiting check (the short cap's two 2-min clocks, pullcap::kShortDryMs x 2).
// The rule refused a pack and nothing was pullable since `since`; after kLinkLiftMs the rule lifts for this party at
// this camp until the camp moves (the caller resets it). A clock keeps running while the refused mob is briefly
// missing; only something pullable stops it.
inline constexpr std::int64_t kLinkLiftMs = 4 * 60 * 1000;

struct LinkStall
{
    std::int64_t since{};  // ms the link rule first left nothing pullable (0: not running)
    bool         lifted{}; // the link rule is off at this camp
};

// pullable: a mob was picked; linkSkipped: the link rule refused a mob this look. True once, when the rule lifts.
inline auto linkStallStep(LinkStall& s, const bool pullable, const bool linkSkipped, const std::int64_t now) -> bool
{
    if (s.lifted)
    {
        return false;
    }
    if (pullable)
    {
        s.since = 0;
        return false;
    }
    if (s.since == 0)
    {
        s.since = linkSkipped ? now : 0;
        return false;
    }
    if (now - s.since < kLinkLiftMs)
    {
        return false;
    }
    s.since  = 0;
    s.lifted = true;
    return true;
}

// ---- S415 R24: the mission hold (bot_mission.cpp onMission) ----

// A hold pushes a "not before" clock out to `until`, never pulls a later one back (a failed step's 5-40 min backoff):
// armMissionWait's extend.
template <typename T>
inline auto extendTo(const T current, const T until) -> T
{
    return current < until ? until : current;
}

// S415 R25 (PARTY_LOCAL_FIRST): a party member's mission trip, "following" ones included, waits while its party holds
// a camp (anywhere: a just-joined member still walking to it too) unless its leader is on a mission itself: a bot
// leader with a trip of its own, or a leader actually at its next mission's circle (in that circle's zone). member: not
// the leader.
inline auto memberTripHeld(const bool member, const bool camped, const bool leaderTrip, const bool leaderAtCircle) -> bool
{
    return member && camped && !leaderTrip && !leaderAtCircle;
}

// S415 R28 (Part B 3, PARTY_LOCAL_FIRST): R25's member hold extended to the leader and to a party still forming. A
// camp party (a recruit row that is not a farm, a Pull, or a head-out / walk back under way) with no real player:
// - its bot leader starts no mission trip, and drops one it is on (missions resume once the party ends);
// - a member starts no trip and drops one of its own unless its leader is on a mission (R25's leaderTrip /
//   leaderAtCircle).
// inFight: inside a battlefield or a cutscene: a trip already there is left alone.
// S415 R29 (6): campParty leaves out a Pull or recruit row made while the leader bot was on its trip (autoCamp's Pull on a
// pause outdoors, a cohort party forming: the caller's job); leaderKeeps: the bot leader's own trip is a cohort party's
// (holdsCohortParty) or heads for a battlefield: never held or dropped, and its members keep following it.
// S415 R29 (7): remoteUnseen: split mode, the party has more members (LoadPartySize) than this process lists: a real
// player or the bot leader may be on another map process, as pullcap::tooFewExempt: exempt.
struct TripFacts
{
    bool leader{};      // this bot leads the party
    bool campParty{};   // forming / heading out / camped (see above)
    bool realPlayer{};  // a real player in the party or alliance
    bool leaderTrip{};  // (member) the bot leader has a trip of its own
    bool leaderAtCircle{};
    bool leaderKeeps{};  // R29: (leader) a cohort party's or a battlefield-bound trip
    bool remoteUnseen{}; // R29: split mode, members on another process
};

inline auto partyTripHeld(const TripFacts& f) -> bool
{
    if (!f.campParty || f.realPlayer || f.remoteUnseen)
    {
        return false;
    }
    if (f.leader)
    {
        return !f.leaderKeeps;
    }
    return !f.leaderTrip && !f.leaderAtCircle;
}

// A trip already under way is dropped when the hold applies (a member's "following" trip too: the hold applies only
// when its leader is on no mission), unless the bot is inside a battlefield or an event.
inline auto partyTripDrops(const TripFacts& f, const bool hasTrip, const bool inFight) -> bool
{
    return hasTrip && !inFight && partyTripHeld(f);
}

// A leader of a forming or formed camp party holds a personal mission trip the way a member does, and resumes it
// when the party is over. A cohort endgame event, a quest group, or a shared battlefield does not: those parties
// are on that step together. A Keystone, Yamato, or Famiglia camp (a recruit row or a camp, including a row opened
// while a nation trip was already set) is a camp party.
// memberJoined: someone has already joined, counting a member still in the party on another map or in transit.
// The party ending is memberJoined false (nobody else is left). campParty: a non-farm recruit row, a head-out,
// a walk back, or a camp pull, and not an endgame event.
struct LeaderMissionFacts
{
    bool leads{};
    bool memberJoined{};
    bool campParty{};
    bool realPlayer{};
    bool remoteUnseen{};
    bool cohortMission{};      // the cohort is on an endgame event together, not a camp
    bool questMission{};       // a quest-group or artifact party on this step together
    bool battlefieldMission{}; // shared circle, a limit-break party fight, or already on the trip's mob
};

inline auto leaderHoldsMissionTrip(const LeaderMissionFacts& f) -> bool
{
    if (!f.leads || !f.memberJoined || !f.campParty || f.realPlayer || f.remoteUnseen)
    {
        return false;
    }
    if (f.cohortMission || f.questMission || f.battlefieldMission)
    {
        return false;
    }
    return true;
}

// What the caller observed. decideLeaderHold turns it into the hold. A mate on another map or crossing a zone
// line counts in accounted, not only in listed: PopMember takes them off the member vector while the party row stays.
struct LeaderHoldWorld
{
    bool partyLocal{};
    bool party{};
    bool leads{};     // this bot leads right now. A handover is just the next tick's answer.
    int  listed{};    // PParty->members
    int  accounted{}; // listed, plus members still in this party on another map or in transit
    bool realPlayer{};
    bool remoteUnseen{};

    bool recruit{};       // a non-farm recruit row
    bool recruitOnTrip{}; // that row was opened while a trip was set (a camp row still; not an event)
    bool cohortLeader{};  // the row's leader is an endgame cohort, not Vanadiel's Harem
    bool cohortParty{};   // that leader's party is its cohort, counting a mate in transit
    bool cohortEvent{};   // endgame farm, event zone, or battlefield: cohort business, not a camp
    bool walking{};
    bool heading{};
    bool campPull{};
    bool campInZone{}; // the camp pull is in this zone (the log line)

    bool questTogether{};   // afGrouped, or a questGrouped mark that is still this party and this fact
    bool sharedCircle{};    // the party is walking or standing at this trip's circle together
    bool limitPartyFight{}; // a limit-break party fight the members follow
    bool engagedMob{};      // engaged with, or targeting, the trip's mob

    bool leaderHasTrip{};  // member path: the bot leader has a trip
    bool leaderAtCircle{}; // member path: that leader is at its circle

    bool wasHeld{};    // this bot's trip was already held
    bool wasLeader{};  // the last real hold was this bot leading, not only a member
    int  clearTicks{}; // off ticks already counted. One sticks; the next releases.
};

struct LeaderHoldView
{
    bool        hold{};
    bool        leads{};
    bool        memberJoined{};
    bool        campParty{};
    bool        cohortMission{};
    bool        questMission{};
    bool        battlefieldMission{};
    bool        memberHeld{}; // a member of this camp party holds its own trip
    bool        stuck{};      // held only so one empty observation does not resume the trip
    const char* reason{};
};

// A bot that was never held is not remembered. A real hold sets wasHeld. One off tick
// sticks. The next off tick, or a real release, clears the row. wasLeader is only a
// real leader hold, so a one-tick gap can keep that hold and a member tick does not.
struct LeaderHoldMemory
{
    bool wasHeld{};
    bool wasLeader{};
    int  clearTicks{};
};

inline auto noteLeaderHold(LeaderHoldMemory mem, const LeaderHoldView& view) -> LeaderHoldMemory
{
    // Never held, the second off tick, or a real release. Counting those used to mark
    // every bot held and insert a row on one tick and erase it on the next.
    if (!view.stuck && !view.hold && !view.memberHeld)
    {
        return {};
    }
    if (view.stuck)
    {
        mem.wasHeld = true;
        mem.clearTicks += 1;
        return mem;
    }
    mem.wasHeld    = true;
    mem.wasLeader  = view.leads && view.hold;
    mem.clearTicks = 0;
    return mem;
}

// Scheduled Sky, Sea, or Dynamis gathering walks home even while a camp hold is set.
// onMission has already dropped the nation trip on this tick.
inline auto eventGatherWalkHome(const bool campHeld) -> bool
{
    // The camp hold is not a reason to stay. Both values walk home.
    (void)campHeld;
    return true;
}

inline auto decideLeaderHold(const LeaderHoldWorld& w) -> LeaderHoldView
{
    LeaderHoldView v;
    v.leads        = w.partyLocal && w.party && w.leads;
    v.memberJoined = w.party && w.accounted >= 2;
    // A recruit row opened while a nation trip was set is still a camp. onTrip does not make it cohort business.
    // A battlefield or an event zone is cohort business only for a cohort leader. A pool party there is still a camp.
    const bool campSignal     = w.recruit || w.walking || w.heading || w.campPull;
    const bool cohortBusiness = w.cohortLeader && w.cohortEvent;
    v.campParty          = campSignal && !cohortBusiness;
    v.cohortMission      = cohortBusiness && w.cohortParty;
    v.questMission       = w.questTogether;
    v.battlefieldMission = w.sharedCircle || w.limitPartyFight || w.engagedMob;

    LeaderMissionFacts facts;
    facts.leads              = v.leads;
    facts.memberJoined       = v.memberJoined;
    facts.campParty          = v.campParty;
    facts.realPlayer         = w.realPlayer;
    facts.remoteUnseen       = w.remoteUnseen;
    facts.cohortMission      = v.cohortMission;
    facts.questMission       = v.questMission;
    facts.battlefieldMission = v.battlefieldMission;
    v.hold                   = leaderHoldsMissionTrip(facts);

    if (!w.leads && w.partyLocal && w.party && v.campParty && !w.realPlayer && !w.remoteUnseen && !w.leaderHasTrip && !w.leaderAtCircle)
    {
        v.memberHeld = true;
    }
    // One empty observation does not resume a trip this hold already dropped. An event, a quest, a
    // battlefield, a real player, or the leader's own trip does: that is the hold ending, not a blip.
    const bool raw    = v.hold || v.memberHeld;
    const bool exempt = !w.partyLocal || w.realPlayer || w.remoteUnseen || cohortBusiness || v.questMission ||
                        v.battlefieldMission || w.leaderHasTrip || w.leaderAtCircle;
    if (!raw && w.wasHeld && w.clearTicks < 1 && !exempt)
    {
        v.stuck = true;
        // This bot was the leader: keep the leader hold. memberHeld alone lets a typed trip
        // start, and a tick with no party would log "partied".
        if (w.leads || w.wasLeader)
        {
            v.hold = true;
            // Still in the party, but not leading this tick. onMission follows memberHeld
            // unless this bot is GetLeader, so the leader hold alone would not block the trip.
            if (!w.leads && w.party)
            {
                v.memberHeld = true;
            }
        }
        else if (w.party)
        {
            v.memberHeld = true;
        }
    }
    else if (v.memberHeld && w.wasLeader && w.clearTicks < 1 && !v.questMission && !v.battlefieldMission && !cohortBusiness)
    {
        // The lead moved for one tick. The camp party is still here.
        v.hold = true;
    }
    if (v.hold || v.memberHeld)
    {
        if (w.walking)
        {
            v.reason = "walking back to camp";
        }
        else if (w.heading)
        {
            v.reason = "heading out to camp";
        }
        else if (w.campPull && w.campInZone)
        {
            v.reason = "party camped";
        }
        else if (w.campPull)
        {
            v.reason = "party camped elsewhere (walking to it)";
        }
        else if (w.leads)
        {
            v.reason = "leading a party that is forming";
        }
        else
        {
            v.reason = "party forming";
        }
    }
    return v;
}

// The quest-group mark is live only while this bot is still in that party on that fact. A mate crossing a zone
// line does not end the party. Missions or pool errands off, a typed trip, a different party, or the step moving
// on, does. selfZoning keeps the mark: this bot's own PopMember clears the party pointer for the crossing.
struct QuestMarkFacts
{
    bool   marked{};
    std::uint32_t markParty{};
    std::uint32_t partyId{};
    bool   inParty{};
    bool   partyTogether{}; // two or more, counting a mate on another map or in transit
    bool   handoverSame{};  // the party id changed; the id stored on the mark is still in this party
    bool   selfZoning{};
    bool   missionsOn{};
    bool   poolErrands{};
    bool   questGroups{};
    bool   typedTrip{};
    bool   tripSet{};
    bool   factMatches{};
};

inline auto questMarkLive(const QuestMarkFacts& m) -> bool
{
    if (!m.marked || !m.missionsOn || !m.poolErrands || !m.questGroups || m.typedTrip)
    {
        return false;
    }
    if (m.selfZoning)
    {
        return true;
    }
    if (!m.inParty || !m.partyTogether || m.markParty == 0)
    {
        return false;
    }
    if (m.markParty != m.partyId && !m.handoverSame)
    {
        return false;
    }
    if (!m.tripSet && !m.factMatches)
    {
        return false;
    }
    return true;
}

// S415 R26: leaderAtCircle (bot_mission.cpp). Standing in the circle's zone is not enough (a camp in that zone): the
// leader is inside a battlefield there, or within kAtCircleRange of the circle's door.
inline constexpr float kAtCircleRange = 25.0f;

inline auto atCircle(const bool circleZone, const bool inBattlefield, const float doorDistance) -> bool
{
    return circleZone && (inBattlefield || doorDistance <= kAtCircleRange);
}

// ---- S415 R24: the camp rule in combatTarget ----

// camped: the party holds a camp (a Pull) in this bot's zone, not a city. leaderNear: the leader within the camp drift
// (campSpot's test). leaderPulls: the leader is the party's puller (its drift on a pull does not pause the camp).
// assistOrder: the bot was told to assist a member (bot.assistId): that order beats the camp rule.
inline auto campRuleHolds(const bool camped, const bool leaderNear, const bool leaderPulls, const bool assistOrder) -> bool
{
    return camped && !assistOrder && (leaderNear || leaderPulls);
}

} // namespace bots::partyready
