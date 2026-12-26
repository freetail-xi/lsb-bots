#pragma once

// PULLSAFE (PULL_SAFE, default false; PARTY_LOCAL_FIRST on). A full party keeps the owner's rule ("a full party can pull
// an IT mob") but stops wiping on IT pulls that drag a link or an add, and on pulls a weak healer cannot carry
// (41.5.65: Avoye at Gusgen Mines, Fly_Agaric lv23 brought 2 linking agarics; Dunwin at Valkurm, Thread_Leech lv23, not a
// row target, brought a Goblin_Leecher).
// 1. IT pulls need link safety: an Incredibly Tough target (above Very Tough, by con to the present average) is pulled
//    only with no linking mob on its pull path (bot_pull.cpp linkersOnPath, the link rule's own scan) and no aggressive
//    mob within link range of it. The Full window turns the link rule off (pullclock::linkFree); this check does not.
// 2. The healer sets the ceiling: the con window's top is sized from min(level, main healer + kHealerOver). The main
//    healer is the highest-level WHM at camp; with none, the highest RDM or SCH.
// 3. Only row targets above VT: at a table camp, a mob that is not in the row's target list is pulled only at VT or lower.
// 4. Census: one hourly line, censusText.
// LINKSAFE (same switch): rule 1's scan also runs for a linking family (m_Link) at Tough and VT (needsScan's 3-arg form);
// the Full window line shows the healer note (sizedNote) and is said again when its top moves (windowLineDue); the census
// splits link refusals by con.
// No server types: tests/pullsafe_test.cc compiles this header alone.

#include "bot_party_comp.h"
#include "bot_party_ready.h"
#include "bot_solo_pick.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace bots::pullsafe
{

inline constexpr int kHealerOver = 2; // the window is sized as for a party at most this far over its main healer
// Review fix: the ceiling lowers the level by at most this much. An avg-30 party with a WHM18 sized as for 20 would read
// every camp as dry (all prey under its weak side) and hop camps without pulling.
inline constexpr int kHealerMaxDrop = 2;
// Review fix: a main healer that just left the count (died, stepped off camp) is still used this long, while `present`
// is the smoothed (pre-death) count. Freeze, don't release on a transient (JOB_FINDINGS).
inline constexpr std::int64_t kHealerHoldMs = 10'000;

// The main healer's level: the highest WHM here (Member::healerHere), else the highest RDM or SCH. nullopt: none (the
// composition cap holds a party with no healer).
inline auto mainHealerLevel(const std::vector<partycomp::Member>& members) -> std::optional<int>
{
    std::optional<int> whm;
    std::optional<int> half;
    for (const auto& m : members)
    {
        if (!m.healerHere || !partycomp::castsCureAt(m.job, m.level))
        {
            continue;
        }
        if (m.job == partycomp::kWHM)
        {
            whm = std::max(whm.value_or(m.level), m.level);
        }
        else if (m.job == partycomp::kRDM || m.job == partycomp::kSCH)
        {
            half = std::max(half.value_or(m.level), m.level);
        }
    }
    return whm ? whm : half;
}

// The level the con window is sized from: never above the main healer + kHealerOver, and never more than kHealerMaxDrop
// under the level. It only lowers.
inline auto ceilingLevel(const int level, const std::optional<int> healer) -> int
{
    return healer ? std::max(std::min(level, *healer + kHealerOver), level - kHealerMaxDrop) : level;
}

// The last main healer seen for one party: its level and when.
struct HealerMemo
{
    int          level{};
    std::int64_t atMs{}; // 0: never seen
};

// The main healer for the ceiling: the one seen now (remembered), or the remembered one for kHealerHoldMs after it
// disappears; then nullopt.
inline auto healerHeld(HealerMemo& m, const std::optional<int> now, const std::int64_t nowMs) -> std::optional<int>
{
    if (now)
    {
        m.level = *now;
        m.atMs  = nowMs > 0 ? nowMs : 1;
        return now;
    }
    if (m.atMs != 0 && nowMs - m.atMs <= kHealerHoldMs)
    {
        return m.level;
    }
    return std::nullopt;
}

// For the census: a mob refused for its level only because of the healer ceiling. top: the pull's top level now;
// uncut: the top without the ceiling when the ceiling lowered it (0: it did not).
inline auto healerCut(const int mobLevel, const int top, const int uncut) -> bool
{
    return uncut > top && mobLevel > top && mobLevel <= uncut;
}

// Above Very Tough: an IT target.
inline auto aboveVT(const SoloCon con) -> bool
{
    return con > SoloCon::VeryTough;
}

// Whether a would-be target needs this rule's checks (and the link scan): only IT targets with the switch on.
inline auto needsScan(const bool on, const SoloCon con) -> bool
{
    return on && aboveVT(con);
}

// LINKSAFE: a target whose family links (server mob data `links: true`, CMobEntity::m_Link) gets the same scan at every
// con above Even Match (41.5.67: Rauois's party pulled a VT Damselfly lv20 at Valkurm, a second one linked, the WHM ran
// dry and 5 of 6 died). An unlinked family keeps the IT-only rule.
// LINK_SCAN_ALL: linkAll (nobody in the party can sleep a second monster now): a linking family at every con. Sadfly
// lv27 is Even Match to an average of 28, so the link rule alone let two mates come along (Gusgen, Dec 22).
inline auto needsScan(const bool on, const SoloCon con, const bool familyLinks, const bool linkAll = false) -> bool
{
    return needsScan(on, con) || (on && familyLinks && (linkAll || con > SoloCon::EvenMatch));
}

// LINK_SCAN_ALL never starves a party. The camp clock's idle time (pullclock::Clock) spent on looks where only this rule's
// refusals were left adds up; at kLinkDryMs the old rule is back until the stay ends. A landed pull starts it over.
inline constexpr std::int64_t kLinkDryMs = 3 * 60 * 1000;

struct LinkDry
{
    std::int64_t ms{};
    std::int64_t idleMs{}; // the camp clock at the last look
    bool         lifted{};
};

// Whether the time since the last look is this rule's. dropped: it ended the last pull at the opening. hidden: the target it
// dropped is still left alone (kGiveUpFor), so the look does not see it to refuse it.
inline auto linkRefused(const bool dropped, const bool picked, const bool refusedNow, const bool hidden) -> bool
{
    return dropped || (!picked && (refusedNow || hidden));
}

// True once, when the rule is lifted. refused: linkRefused.
inline auto linkDryStep(LinkDry& d, const bool refused, const std::int64_t idleMs) -> bool
{
    if (d.lifted)
    {
        return false;
    }
    if (idleMs < d.idleMs)
    {
        d.ms = 0;
    }
    else if (refused)
    {
        d.ms += idleMs - d.idleMs;
    }
    d.idleMs = idleMs;
    d.lifted = d.ms >= kLinkDryMs;
    return d.lifted;
}

// WIPES74 (41.5.74 h2, Liley at Gusgen): the aggressive-neighbour check (aggroNear) runs for every target above Even
// Match, linking family or not. Skeleton_Warrior (aggressive, no `links`) lv16 is Tough at avg 15: neither the link scan
// (needsScan) nor R49's aggroBeside (only mobs above the top) looked at the skeleton 5 yalms from it, and both came to
// camp on the WHM18. The link scan keeps needsScan's scope: a non-linking family's mates are not linkers.
inline auto needsAggroScan(const bool on, const SoloCon con, const bool familyLinks) -> bool
{
    return needsScan(on, con, familyLinks) || (on && con > SoloCon::EvenMatch);
}

// WIPES74 (41.5.74 h2, Genevieve at Carpenters Landing): the pick's link scan is one snapshot, and a far pull opens
// long after it (Bokuza picked Diving_Beetle lv28 51 yalms out at 06:58:00 and opened on it at 06:58:52; a lv29 beetle
// came with it). A target the PULL_SAFE link scan judged (scanned: needsScan at pick) is scanned again once, as the
// puller is about to open; a linking mob on its path now drops the pull. Off, or a target never scanned: no re-check.
inline auto recheckDrops(const bool on, const bool scanned, const int linkersNow) -> bool
{
    return on && scanned && linkersNow > 0;
}

// LINKSAFE: the window line's healer note: ", healer lv13: sized as avg 15" when the healer ceiling lowered the level the
// window is sized from, else empty.
inline auto sizedNote(const int level, const std::optional<int> healer) -> std::string
{
    const int at = ceilingLevel(level, healer);
    if (!healer || at >= level)
    {
        return {};
    }
    return ", healer lv" + std::to_string(*healer) + ": sized as avg " + std::to_string(at);
}

// LINKSAFE: the Full window line is said when the state opens or closes (R37b), and with the switch on also when the top
// moves while Full (a healer lost or levelled, the average moved), so the line always shows the top in force.
// full: 0 not Full, 1 open, 2 marked; fullSaid -1: never said. top / topSaid: maxPullLevel now / when last said.
// Review fix: a top move is said at most once per kWindowRelogMs per party (saidMs: when the line was last said);
// opening and closing are always said at once.
inline constexpr std::int64_t kWindowRelogMs = 60'000;

inline auto windowLineDue(const bool on, const int fullSaid, const int full, const int topSaid, const int top, const std::int64_t saidMs,
                          const std::int64_t nowMs) -> bool
{
    if (full != fullSaid && (full != 0 || fullSaid > 0))
    {
        return true;
    }
    return on && full == 1 && fullSaid == 1 && top != topSaid && nowMs - saidMs >= kWindowRelogMs;
}

enum class Refuse : std::uint8_t
{
    None,
    Link,   // a linking mob on the pull's path
    Aggro,  // an aggressive mob within link range of the target
    OffRow, // a table camp's non-row mob above VT
};

inline auto nameOf(const Refuse r) -> const char*
{
    switch (r)
    {
        case Refuse::None: return "ok";
        case Refuse::Link: return "an IT pull with a linking mob on its path";
        case Refuse::Aggro: return "an IT pull with an aggressive mob in link range";
        case Refuse::OffRow: return "not a target of this camp's row, above VT";
    }
    return "?";
}

// LINKSAFE: the skip line's reason with the con: an IT refusal reads as before; below IT it is a linking family's.
inline auto refuseText(const Refuse r, const SoloCon con) -> const char*
{
    if (aboveVT(con) || (r != Refuse::Link && r != Refuse::Aggro))
    {
        return nameOf(r);
    }
    const bool vt = con == SoloCon::VeryTough;
    if (r == Refuse::Link && con <= SoloCon::EvenMatch) // LINK_SCAN_ALL only
    {
        return "a pull of a linking family with a linking mob on its path, and nobody here can sleep one";
    }
    if (r == Refuse::Link)
    {
        return vt ? "a VT pull of a linking family with a linking mob on its path" : "a T pull of a linking family with a linking mob on its path";
    }
    return vt ? "a VT pull of a linking family with an aggressive mob in link range" : "a T pull of a linking family with an aggressive mob in link range";
}

// WIPES74: an aggressive-neighbour refusal below IT of a non-linking family reads without "of a linking family".
inline auto refuseText(const Refuse r, const SoloCon con, const bool familyLinks) -> const char*
{
    if (familyLinks || aboveVT(con) || r != Refuse::Aggro)
    {
        return refuseText(r, con);
    }
    return con == SoloCon::VeryTough ? "a VT pull with an aggressive mob in link range" : "a T pull with an aggressive mob in link range";
}

struct TargetFacts
{
    bool    on{};        // PULL_SAFE (and party-local) on, not asked for, not "pull anyway"
    SoloCon con{};       // the target's con to the present average
    bool    tableCamp{}; // the party is camped on a table row (kCamps / kWikiCamps)
    bool    rowTarget{}; // the mob is in that row's target list
    int     linkers{};   // linking mobs on the pull's path (linkersOnPath, limit 1)
    bool    aggroNear{}; // an aggressive mob within link range of the target (aggroNearRefuses)
    bool    familyLinks{}; // LINKSAFE: the target's family links (m_Link): scanned at every con above Even Match
    bool    linkAll{};     // LINK_SCAN_ALL: and at every con below, nobody can sleep a second monster
};

// Off-row is judged first (no scan needed); the caller fills linkers / aggroNear only when it is None so far.
// WIPES74: a target above Even Match that needsScan leaves out (a non-linking family at T/VT) is judged on aggroNear
// only (needsAggroScan); its linkers do not count.
inline auto refuseOf(const TargetFacts& f) -> Refuse
{
    const bool aggro = needsAggroScan(f.on, f.con, f.familyLinks);
    const bool link  = needsScan(f.on, f.con, f.familyLinks, f.linkAll);
    if (!aggro && !link)
    {
        return Refuse::None;
    }
    if (aboveVT(f.con) && f.tableCamp && !f.rowTarget)
    {
        return Refuse::OffRow;
    }
    if (link && f.linkers > 0)
    {
        return Refuse::Link;
    }
    return aggro && f.aggroNear ? Refuse::Aggro : Refuse::None;
}

// An aggressive mob that would aggro the puller at the target: within linkRadius of it (any level; a Too Weak one only
// with AlwaysAggro, as the server's tapMobAggro).
inline auto aggroNearRefuses(const partyready::AggroFacts& f, const float linkRadius) -> bool
{
    return f.aggressive && !(f.tooWeak && !f.alwaysAggro) && f.away < linkRadius;
}

// ---- The hourly census ----
inline constexpr std::int64_t kCensusMs = 60 * 60 * 1000;

struct Census
{
    bool                    on{}; // the switch as last seen (censusSwitch)
    std::int64_t            startMs{};
    int                     itPulls{};
    std::set<std::uint32_t> link;   // distinct mobs refused by rule 1 (links or an aggressive neighbour)
    std::set<std::uint32_t> linkT;  // LINKSAFE: of those, by con to the present average (Tough, VT, IT)
    std::set<std::uint32_t> linkVT;
    std::set<std::uint32_t> linkIT;
    std::set<std::uint32_t> healer; // distinct mobs refused only by the healer ceiling
    std::set<std::uint32_t> offRow; // distinct mobs refused by rule 3
    std::map<std::uint16_t, std::set<std::uint32_t>> linkAll; // LINK_SCAN_ALL: family -> distinct mobs only it refused
    int                     linkLifts{}; // camps where it was lifted
};

inline void noteRefusal(Census& c, const Refuse r, const std::uint32_t mobId, const SoloCon con = SoloCon::IncrediblyTough)
{
    switch (r)
    {
        case Refuse::Link:
        case Refuse::Aggro:
            c.link.insert(mobId);
            (aboveVT(con) ? c.linkIT : con == SoloCon::VeryTough ? c.linkVT : c.linkT).insert(mobId);
            break;
        case Refuse::OffRow: c.offRow.insert(mobId); break;
        case Refuse::None: break;
    }
}

inline void noteHealerCut(Census& c, const std::uint32_t mobId)
{
    c.healer.insert(mobId);
}

// The first call starts the hour; true once an hour has passed (the caller logs, then censusReset).
inline auto censusDue(Census& c, const std::int64_t now) -> bool
{
    if (c.startMs == 0)
    {
        c.startMs = now > 0 ? now : 1;
        return false;
    }
    return now - c.startMs >= kCensusMs;
}

inline auto censusText(const Census& c) -> std::string
{
    return "bots: pullsafe hour: it-pulls " + std::to_string(c.itPulls) + ", refused link " + std::to_string(c.link.size()) + " (T " +
           std::to_string(c.linkT.size()) + ", VT " + std::to_string(c.linkVT.size()) + ", IT " + std::to_string(c.linkIT.size()) + "), healer cap " +
           std::to_string(c.healer.size()) + ", off-row " + std::to_string(c.offRow.size());
}

// LINK_SCAN_ALL's own line. label: family id -> name.
template <typename Label>
inline auto linkScanText(const Census& c, Label&& label) -> std::string
{
    std::string rows;
    for (const auto& [family, mobs] : c.linkAll)
    {
        rows += (rows.empty() ? "" : ", ") + label(family) + " " + std::to_string(mobs.size());
    }
    return "bots: linkscan hour: refused " + (rows.empty() ? std::string("none") : rows) + "; lifted at " + std::to_string(c.linkLifts) + " camps";
}

inline void censusReset(Census& c, const std::int64_t now)
{
    const bool on = c.on;
    c             = {};
    c.on          = on;
    c.startMs     = now > 0 ? now : 1;
}

// Review fix: the hour starts over when the switch turns on (no hour that began while it was off).
inline void censusSwitch(Census& c, const bool on, const std::int64_t now)
{
    if (on && !c.on)
    {
        c.on = true;
        censusReset(c, now);
    }
    c.on = on;
}

// WIPEFIX (41.5.73 h1, Marcus at Valkurm): no chain pull of a Very Tough or harder target. The Full window (a real
// healer, VT..IT) let the next pull leave while the last one was still on the tank at camp: Damselfly lv21 went out 9 s
// after Snipper lv20 landed, both were on the party at once, the WHM18 ran dry and 5 of 6 died. A VT+ target now waits
// until no monster is on the party at camp (bot_pull.cpp waitingOn, the composition cap's chain hold). next: the target's
// con to the present average; nearMobs: monsters on the party at camp. Tough and easier still chain; off: as before.
inline auto hardChainHolds(const bool on, const SoloCon next, const int nearMobs) -> bool
{
    return on && next >= SoloCon::VeryTough && nearMobs > 0;
}

// WIPEFIX (41.5.73 h1, Munakumanuka at Sauromugue): rule 1's scan is one snapshot at pick time, but the server links on
// every combat tick from wherever the tank holds the pulled mob (TryLink, JOB_FINDINGS R53), and a roaming mate moves.
// Diving_Beetle lv27 (17 yalms out) passed the scan at 04:03:26; 32 s later its mate was on the tank 10 yalms from camp,
// 7 from the first. The PULL_SAFE scan counts a mate within its link radius + kLinkRoamMargin of the path (the tank holds
// a mob up to ~8 yalms off the camp point, and mates roam meanwhile). The link rule's own scan is unchanged.
inline constexpr float kLinkRoamMargin = 8.0f;

inline auto scanRadius(const bool on, const float linkRadius) -> float
{
    return on && linkRadius > 0.0f ? linkRadius + kLinkRoamMargin : linkRadius;
}

// Review fix: an IT pull counts only when the rules judged it (not "pull anyway", not an asked-for mob, not exempt).
inline auto countsItPull(const bool on, const SoloCon con, const bool force, const bool asked, const bool exempt) -> bool
{
    return needsScan(on, con) && !force && !asked && !exempt;
}

} // namespace bots::pullsafe
