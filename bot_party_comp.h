#pragma once

// S415 R25 (PARTY_LOCAL_FIRST). Party composition: who counts as a healer, the pull cap for a party without one (or
// with only a low-level one and a melee tank), the recruit seat kept for a healer, and the head-out hold. No server
// types: tests/party_comp_test.cc compiles this header alone.
//
// - Healer: a member (bot, player or trust) whose MAIN job casts Cure at its level: WHM 1, RDM 3, PLD 5, SCH 5.
//   Jobs are the xi::Job numbers (WAR 1 ... RUN 22), read from the member's actual main job.
// - Cap (bot_pull.cpp pullLevels): no healer: pulls up to the present average (avg + 0); only low healers (S415 R42, by
//   job: healerLowAt) and a melee tank (the tank mainTank would pick cannot cure): avg + 1 (a Full party: R41 avg +
//   kLowHealerFullOver). Otherwise none.
// - Recruit (bot_module.cpp formParties): a party with no healer (S415 R42: or only low ones) looks for one first (local, then the far bands under
//   the far cap); the last open seat (kFullParty - 1 members) is kept for a healer.
// - Head-out (bot_ai.cpp startHeadOut): a party with no healer does not head out while it has recruited for less than
//   kHealerWaitSec; after that it goes, capped (the cap above), and keeps recruiting one.
// - S415 R44: a party with a real player follows the same cap and recruit hunt (realPlayerExempt): it is exempt only
//   when no cap applies (a healer that is not low) or the player said "pull anyway" (bot_pull.cpp pullAnyway). Under the
//   cap no new pull leaves while the party has a monster on it (chainPullOk). Party chat about healing is answered
//   (healAsk / healAnswerDue / healReplyText).

#include <algorithm>
#include <cstdint>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace bots::partycomp
{

inline constexpr std::uint8_t kWAR = 1;
inline constexpr std::uint8_t kWHM = 3;
inline constexpr std::uint8_t kRDM = 5;
inline constexpr std::uint8_t kPLD = 7;
inline constexpr std::uint8_t kNIN = 13;
inline constexpr std::uint8_t kSCH = 20;
inline constexpr std::uint8_t kRUN = 22;

inline constexpr int          kFullParty     = 6;
inline constexpr int          kLowHealerTop  = 12;      // a healer at this level or under is "low"
// R41 set 3; S415 R42 (41.5.24: two avg-12 Full parties with an RDM11-12 and a melee tank, capped at lv15, wiped to
// Sand_Bats lv13 and Hill_Lizard lv15): back to avg + 1, the R25 limit. Still sized Mid (tierOf) with no linking packs.
inline constexpr int          kLowHealerFullOver = 1;
// S415 R42 (owner, 2026-12-06: "RDMs can't handle solo healing until around the mid 30s"): RDM and SCH under this level
// are low healers. SCH shares RDM's level: the module ranks it with RDM as a healer (bot_module.cpp healerRank 1) and
// its Cure line comes later than RDM's (server spell_list: Cure II 17 / III 30 vs RDM 14 / 26).
inline constexpr int          kLowHalfHealerUnder = 35;
inline constexpr std::int64_t kHealerWaitSec = 10 * 60; // a forming party waits this long for a healer before leaving

// The level a main job learns Cure (0: never).
inline auto cureLevel(const std::uint8_t job) -> int
{
    switch (job)
    {
        case kWHM: return 1;
        case kRDM: return 3;
        case kPLD:
        case kSCH: return 5;
        default: return 0;
    }
}

inline auto castsCureAt(const std::uint8_t job, const int level) -> bool
{
    const int at = cureLevel(job);
    return at > 0 && level >= at;
}

// S415 R42: a healer (castsCureAt) that cannot heal a party on its own at this level. WHM: kLowHealerTop or under (as
// before R42). RDM / SCH: under kLowHalfHealerUnder. PLD: always (the module never takes a PLD as a party's healer,
// bot_module.cpp healerRank 0; a curing PLD is the tank and the melee-tank condition exempts it, compOf).
inline auto healerLowAt(const std::uint8_t job, const int level) -> bool
{
    switch (job)
    {
        case kWHM: return level <= kLowHealerTop;
        case kRDM:
        case kSCH: return level < kLowHalfHealerUnder;
        default: return true;
    }
}

// For log lines: the healer jobs' short names.
inline auto healerName(const std::uint8_t job) -> const char*
{
    switch (job)
    {
        case kWHM: return "WHM";
        case kRDM: return "RDM";
        case kPLD: return "PLD";
        case kSCH: return "SCH";
        default: return "?";
    }
}

// mainTank's order: PLD, then NIN/RUN, then WAR; 0 is not a tank.
inline auto tankRank(const std::uint8_t job) -> int
{
    switch (job)
    {
        case kPLD: return 3;
        case kNIN:
        case kRUN: return 2;
        case kWAR: return 1;
        default: return 0;
    }
}

struct Member
{
    std::uint8_t job{};
    int          level{};
    // S415 R26: counts as a healer only when true. The composition cap and its log pass "alive and standing at camp"
    // (bot_pull.cpp standsAtCamp), so a dead healer or one still on its way does not lift the cap. Recruit and head-out
    // keep counting every member (true).
    bool         healerHere{ true };
};

struct Comp
{
    bool healer{};      // someone casts Cure at its level
    int  healerTop{};   // the highest such member's level (0: none)
    bool lowHealer{};   // S415 R42: healer, and every healer here is low by its job (healerLowAt)
    std::uint8_t healerJob{}; // S415 R42: the healer the log names: a non-low one first, then the highest level (0: none)
    bool meleeTank{};   // the tank mainTank would pick cannot cure
    int  members{};
    int  here{};        // S415 R38: members counted here (Member::healerHere: at camp for a pull, everyone for camp pick)
};

inline auto compOf(const std::vector<Member>& members) -> Comp
{
    Comp         out;
    const Member* tank   = nullptr;
    const Member* named  = nullptr; // the healer healerJob names
    bool          strong = false;   // a healer here that is not low
    for (const auto& m : members)
    {
        ++out.members;
        out.here += m.healerHere ? 1 : 0;
        if (m.healerHere && castsCureAt(m.job, m.level))
        {
            out.healer    = true;
            out.healerTop = std::max(out.healerTop, m.level);
            const bool low = healerLowAt(m.job, m.level);
            if (named == nullptr || (!low && healerLowAt(named->job, named->level)) ||
                (low == healerLowAt(named->job, named->level) && m.level > named->level))
            {
                named = &m;
            }
            strong = strong || !low;
        }
        const int rank = tankRank(m.job);
        if (rank > 0 && (tank == nullptr || rank > tankRank(tank->job) || (rank == tankRank(tank->job) && m.level > tank->level)))
        {
            tank = &m;
        }
    }
    out.meleeTank = tank != nullptr && !castsCureAt(tank->job, tank->level);
    out.lowHealer = out.healer && !strong;
    out.healerJob = named != nullptr ? named->job : 0;
    return out;
}

enum class CapWhy : std::uint8_t
{
    None,
    NoHealer,
    LowHealer,
};

// A Full party (kFullParty or more counted here) whose every healer is low by its job (S415 R42: healerLowAt) with a
// melee tank. S415 R38 left it uncapped; since R41 it is capped (healerCapOver with fullOk: avg + kLowHealerFullOver,
// 1 since R42), sized Mid (tierOf), and the link rule stays on (R38b: bot_pull.cpp pullLevels' linkFree,
// partyPreyFit's packsOk): no linking packs. exempt (a real player's party, a farm): never (they have no composition
// cap; R37c's link rule for them is unchanged).
inline auto lowHealerFull(const Comp& c, const bool exempt) -> bool
{
    return !exempt && c.healer && c.here >= kFullParty && c.lowHealer && c.meleeTank;
}

// Levels above the present average the party may pull (nullopt: no composition cap). fullOk (S415 R38, PULL_CLOCK_V2):
// a Full party's low healer caps it at kLowHealerFullOver (R41; 1 since R42, the same as a short party). false: avg + 1.
inline auto healerCapOver(const Comp& c, const bool fullOk = false) -> std::optional<int>
{
    if (!c.healer)
    {
        return 0;
    }
    // S415 R42: "low" is per job (healerLowAt: RDM / SCH under 35, WHM 12 or under), every healer here low. The melee
    // tank condition stays: a curing PLD tank keeps itself up, so its support healer is not healing the party alone.
    if (c.lowHealer && c.meleeTank)
    {
        // R41 (41.5.23: 9 Valkurm deaths, Harman's all-lv10 party wiped on lv15-16 lizards with an RDM10): a Full party
        // with a low healer is no longer uncapped (R38) but capped at avg + kLowHealerFullOver, sized Mid (Tough).
        // S415 R42: kLowHealerFullOver is 1 again (41.5.24: avg+3 wiped two avg-12 parties on lv13 bats / lv15 lizards),
        // so a Full low-healer party pulls like a short one (avg + 1) but keeps the Mid size and no linking packs.
        // Parties of 5 or fewer: avg + 1.
        return fullOk && c.here >= kFullParty ? kLowHealerFullOver : 1;
    }
    return std::nullopt;
}

// S415 R38b: whether the healer at camp counts as a real one for the link rule (pullclock::linkFree). rawOver: the
// party's compCapOver (healerCapOver with fullOk). Exempt: healerCapOver without fullOk (R37c). Otherwise no cap AND
// not a Full party over a low healer (S415 R42: per-job healerLowAt).
inline auto linkRealHealer(const Comp& c, const std::optional<int> rawOver, const bool exempt) -> bool
{
    if (exempt)
    {
        return !healerCapOver(c, false).has_value();
    }
    return !rawOver.has_value() && !lowHealerFull(c, false);
}

inline auto capWhy(const Comp& c, const bool fullOk = false) -> CapWhy
{
    if (!c.healer)
    {
        return CapWhy::NoHealer;
    }
    return healerCapOver(c, fullOk).has_value() ? CapWhy::LowHealer : CapWhy::None;
}

// The highest mob level allowed by the composition cap: the present average (the whole party's when nobody is at
// camp yet) plus the over. nullopt: no cap.
inline auto healerCapTop(const std::optional<int> over, const int presentAvg, const int avgAll) -> std::optional<int>
{
    if (!over)
    {
        return std::nullopt;
    }
    return (presentAvg > 0 ? presentAvg : avgAll) + *over;
}

// The recruit pass looks for a healer before any other role. S415 R42: also when every healer is low (an RDM20 alone):
// it looks for one that is not (healerWanted; a WHM ranks first), and fills other roles when none is free. The last seat
// is still held only for a party with no healer (seatHeldForHealer).
inline auto healerFirst(const Comp& c) -> bool
{
    return !c.healer || c.lowHealer;
}

// S415 R42b: the lowest level at which any healer job is not low (WHM kLowHealerTop + 1; RDM / SCH kLowHalfHealerUnder).
inline constexpr int kFirstStrongHealer = kLowHealerTop + 1;

// S415 R42b: the healer hunt runs for a party with no healer, or with only low ones when the band's top level
// (bandTop: the highest level a candidate may have) reaches kFirstStrongHealer; below it no candidate can lift the
// low healer, so the hunt would only scan.
inline auto healerHuntUseful(const Comp& c, const int bandTop) -> bool
{
    return !c.healer || (c.lowHealer && bandTop >= kFirstStrongHealer);
}

// S415 R42: whether the healer hunt takes this candidate: any healer for a party with none, only one that is not low
// for a party whose healers are all low.
inline auto healerWanted(const Comp& c, const std::uint8_t job, const int level) -> bool
{
    return castsCureAt(job, level) && (!c.healer || !healerLowAt(job, level));
}

// The last open seat is a healer's: a non-healer is not invited into it.
inline auto seatHeldForHealer(const Comp& c, const int count) -> bool
{
    return !c.healer && count >= kFullParty - 1 && count < kFullParty;
}

// A forming party with no healer waits (up to kHealerWaitSec of recruiting) before it heads out.
inline auto headOutWaitsForHealer(const Comp& c, const std::int64_t recruitingSec) -> bool
{
    return !c.healer && recruitingSec < kHealerWaitSec;
}

// S415 R44 (owner, 2026-12-06 Valkurm: a THF player in a no-healer party pulled VT/IT lizards): a real player's party is
// no longer exempt from the composition cap as such. It is exempt (the R35 rule: the con top only lowers its window) when
// no cap applies to the whole party (a healer that is not low, or a low one beside a curing tank) or when the player
// waived it ("pull anyway"). Otherwise it is capped like a bot-only party: avg + 0 with no healer, avg + 1 and no linking
// packs with only low healers. fullOk: PULL_CLOCK_V2 (healerCapOver).
inline auto realPlayerExempt(const Comp& whole, const bool fullOk, const bool waived) -> bool
{
    return waived || !healerCapOver(whole, fullOk).has_value();
}

// S415 R44: under the composition cap (compOver set: no healer, or only low ones) no new pull leaves while the party has a
// monster on it (bot_pull.cpp waitingOn): the chain pull (the next one timed to land as the current one dies) is for a
// party with a real healer. 41.5.26: a no-healer party had a Hill_Lizard lv15 and a Goblin_Tinkerer lv17 on it at once.
inline auto chainPullOk(const std::optional<int> compOver) -> bool
{
    return !compOver.has_value();
}

// S415 R44: what a party line says about healing. Healer: asks about a (better) healer ("healer", "whm", "white mage").
// Heal: any other healing word ("heal", "cure", "rdm", ...; "rdm, cure me" is an order for a party's own RDM). lower:
// lower case; whole words only.
enum class HealAsk : std::uint8_t
{
    None,
    Heal,
    Healer,
};

inline auto saysWord(const std::string& text, const std::string_view word) -> bool
{
    for (auto at = text.find(word); at != std::string::npos; at = text.find(word, at + 1))
    {
        const auto end = at + word.size();
        if ((at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]))) && (end >= text.size() || !std::isalpha(static_cast<unsigned char>(text[end]))))
        {
            return true;
        }
    }
    return false;
}

inline auto healAsk(const std::string& lower) -> HealAsk
{
    for (const auto word : { "healer", "healers", "whm", "white mage", "whitemage" })
    {
        if (saysWord(lower, word))
        {
            return HealAsk::Healer;
        }
    }
    for (const auto word : { "heal", "heals", "healing", "healed", "cure", "cures", "curing", "cured", "rdm", "red mage", "redmage" })
    {
        if (saysWord(lower, word))
        {
            return HealAsk::Heal;
        }
    }
    return HealAsk::None;
}

// S415 R44: the party answers a healing line when it has no healer (any healing word), or only low healers and the line
// names a healer (a plain "cure me" is an order for the low healer it has).
inline auto healAnswerDue(const Comp& c, const HealAsk ask) -> bool
{
    if (ask == HealAsk::None)
    {
        return false;
    }
    return !c.healer || (c.lowHealer && ask == HealAsk::Healer);
}

enum class HealReply : std::uint8_t
{
    Hunt,   // a bot leader with a recruit row and a free seat: its recruit pass looks for a healer first
    Full,   // that leader's party is full: a seat must open first
    Invite, // no bot leader recruiting (a player leads, or no recruit row): the party asks for one
};

inline auto healReplyFor(const bool botRecruits, const int members) -> HealReply
{
    if (!botRecruits)
    {
        return HealReply::Invite;
    }
    return members < kFullParty ? HealReply::Hunt : HealReply::Full;
}

// One line, said in party chat.
inline auto healReplyText(const HealReply reply, const Comp& c) -> std::string
{
    const std::string head = c.healer ? std::string("Only a low healer here") : std::string("No healer yet");
    switch (reply)
    {
        case HealReply::Hunt: return head + (c.healer ? " - I'll look for a better one." : " - I'll look for one.");
        case HealReply::Full: return head + " - we're full, so kick one of us and I'll find a WHM/RDM for the seat.";
        case HealReply::Invite: return head + " - invite a WHM/RDM; I'm keeping pulls easy till then.";
    }
    return head + ".";
}

// S415 R44: the party chat line when the composition cap starts for a party with a real player (once per camp).
inline auto capToldText(const Comp& c) -> std::string
{
    if (!c.healer)
    {
        return "No healer here, so I'm keeping pulls easy. Say 'pull anyway' or invite a WHM/RDM.";
    }
    return "Our healer can't carry tough pulls yet, so I'm keeping pulls easy. Say 'pull anyway' or invite a WHM.";
}

} // namespace bots::partycomp
