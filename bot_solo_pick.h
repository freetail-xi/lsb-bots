//
// Who an unpartied bot may choose to attack, and the mobs it will not pick again
// right after one of them killed it. SAFE_SOLO_PICKS off: each function that takes
// `safe` returns the answer from before that gate. No server types: tests/solo_pick_test.cc
// compiles this on its own. The hunt applies it; a party pull does not.
//

#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots
{

// Same order as EMobDifficulty. CheckMob's uint8 is passed straight through.
enum class SoloCon : std::uint8_t
{
    TooWeak = 0,
    IncrediblyEasyPrey,
    EasyPrey,
    DecentChallenge,
    EvenMatch,
    Tough,
    VeryTough,
    IncrediblyTough,
};

// An unpartied bot that was not told to attack stops at Even Match.
// Tough is one level up on the experience table (base exp 220) through level 75,
// and a level 10 against a level 13 is still only Tough (260). Very Tough is 350.
// A party, or an attack order, is not this gate.
inline auto soloConAllowed(const std::uint8_t con, const bool party, const bool ordered) -> bool
{
    if (party || ordered)
    {
        return true;
    }
    return con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
}

// LVL18_FIX road hunt. Even Match and easier. Tough and worse stay refused.
// A mob above the bot's level is refused even when the con table is kinder.
// botLevel 0 means the caller did not fill the levels, so only the con applies.
inline auto roadConAllowed(const std::uint8_t con) -> bool
{
    return con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
}

inline auto roadPickRefused(const std::uint8_t con, const int mobLevel, const int botLevel) -> bool
{
    if (!roadConAllowed(con))
    {
        return true;
    }
    if (botLevel <= 0)
    {
        return false;
    }
    return mobLevel > botLevel;
}

// SAFE_SOLO_PICKS off does not waive a road hunt. Not a road pick: the caller keeps that switch's old answer.
inline auto lvl18RoadGate(const bool road, const std::uint8_t con, const int mobLevel, const int botLevel) -> bool
{
    return road && roadPickRefused(con, mobLevel, botLevel);
}

// SAFE_SOLO_PICKS off is the old answer for every function below. The switch lives in settings;
// these functions only see the bool, so the header test can lock the off path.

// crowdPick's high side. Off: +1, or 0 when the caller already treats the mob as weak.
// On: 0. This pick is only the unpartied starter hunt.
inline auto crowdPickHi(const bool weakOrLowMage, const bool safe) -> int
{
    if (!safe)
    {
        return weakOrLowMage ? 0 : 1;
    }
    return 0;
}

// huntTarget's high side before the spell-less and low-mage force to 0.
// Off: +3 for a party of three or more, otherwise +1, including an unpartied bot.
// On: +3 for that large party, +1 for a smaller party, 0 unpartied.
inline auto huntToughest(const bool party, const bool bigParty, const bool safe) -> int
{
    if (party && bigParty)
    {
        return 3;
    }
    if (!party && safe)
    {
        return 0;
    }
    return 1;
}

// The Even Match cap for a caller that is about to pick a mob. soloGaps does not use this.
// Off, or a party: the high side it was given. On and unpartied: stop at 0.
// A high side that is already negative (a low mage above level 1) stays tighter.
inline auto pickingHi(const int hi, const bool unpartied, const bool safe) -> int
{
    if (safe && unpartied)
    {
        return std::min(hi, 0);
    }
    return hi;
}

// Who takes that cap. A den, a solo start, and seeking send the bot to a place
// the hunt then picks from, so they use the same high side as the hunt.
// Weights, supply, auction, grass, and the farm window stay wide: a +1 there
// is still a supply decision, and the farm fight keeps the window it walked in on.
// 16ad477 left Den, SoloStart, and Seeking wide, so the hunt arrived and swung at nothing.
enum class GapCaller : std::uint8_t
{
    Weights = 0,
    Supply,
    Auction,
    GrassAsk,
    GrassStart,
    FarmStart,
    FarmHunt,
    Den,
    SoloStart,
    Seeking,
    Hunt,
};

inline constexpr auto usesPickCap(const GapCaller caller) -> bool
{
    switch (caller)
    {
        case GapCaller::Den:
        case GapCaller::SoloStart:
        case GapCaller::Seeking:
        case GapCaller::Hunt:
            return true;
        default:
            return false;
    }
}

// A charmed pet's high side. Off: +2. On: 0 when the bot is unpartied, +2 in a party.
inline auto charmedHi(const bool unpartied, const bool safe) -> int
{
    if (safe && unpartied)
    {
        return 0;
    }
    return 2;
}

// An attack order counts only when it names this mob. Focus 0 is not an order,
// and a pending order for a different mob does not open the gate.
inline auto orderedThisMob(const std::uint32_t orderedFocus, const std::uint32_t mobId) -> bool
{
    return mobId != 0 && orderedFocus == mobId;
}

// The pick gate. Off: every mob is allowed, which is the path before this gate existed.
// On: a party, or an order for this mob, is allowed. An NM name skips the con check
// and still loses to the death book. Anything else stops at Even Match, and a death-book name is refused.
inline auto preyPickOk(const bool safe, const bool party, const bool orderedThis, const std::uint8_t con, const bool avoided, const bool nmNamed) -> bool
{
    if (!safe || party || orderedThis)
    {
        return true;
    }
    if (avoided)
    {
        return false;
    }
    if (nmNamed)
    {
        return true;
    }
    return soloConAllowed(con, false, false);
}

// S415 R1. A mob typed notorious, battlefield or event (Fodderchief Vokdek is all three) is never an unpartied
// pick while the switch is on. An order for this mob, a party, and a farm that named the NM (nmNamed) are not
// this gate. Off: never refused (the gate before this round).
inline auto notoriousRefused(const bool safe, const bool party, const bool orderedThis, const bool nmNamed, const bool notorious) -> bool
{
    return safe && !party && !orderedThis && !nmNamed && notorious;
}

// S415 R1. Where a notorious mob hit an unpartied bot (aggro, or a death to it), solo picks keep away for a while:
// every bot, since the NM roams there for all of them. Process-wide, a few rows, flat distance on x/z.
inline constexpr float kNmDangerYalms = 50.0f;
inline constexpr auto  kNmDangerFor   = std::chrono::minutes(30);
inline constexpr std::size_t kNmDangerCap = 64;

class NmDanger
{
public:
    explicit NmDanger(const std::size_t cap = kNmDangerCap)
    : cap_(cap == 0 ? 1 : cap)
    {
    }

    // A row within kNmDangerYalms of an existing one in the same zone moves that row and renews it.
    void remember(const std::uint16_t zone, const float x, const float z, const std::chrono::steady_clock::time_point now)
    {
        std::erase_if(rows_, [&](const Row& row) { return row.until <= now; });
        const auto until = now + kNmDangerFor;
        for (auto& row : rows_)
        {
            if (row.zone == zone && within(row, x, z))
            {
                row.x     = x;
                row.z     = z;
                row.until = until;
                return;
            }
        }
        if (rows_.size() >= cap_)
        {
            rows_.erase(rows_.begin());
        }
        rows_.push_back(Row{ zone, x, z, until });
    }

    // No rows in this zone (the usual case): one pass over a handful of rows, no math.
    auto near(const std::uint16_t zone, const float x, const float z, const std::chrono::steady_clock::time_point now) const -> bool
    {
        return std::ranges::any_of(rows_, [&](const Row& row) { return row.zone == zone && row.until > now && within(row, x, z); });
    }

    auto size() const -> std::size_t
    {
        return rows_.size();
    }

private:
    struct Row
    {
        std::uint16_t                         zone{};
        float                                 x{};
        float                                 z{};
        std::chrono::steady_clock::time_point until{};
    };

    static auto within(const Row& row, const float x, const float z) -> bool
    {
        const float dx = row.x - x;
        const float dz = row.z - z;
        return dx * dx + dz * dz <= kNmDangerYalms * kNmDangerYalms;
    }

    std::size_t      cap_;
    std::vector<Row> rows_;
};

inline auto nmDangerBook() -> NmDanger&
{
    static NmDanger book;
    return book;
}

// The last check before an unpartied bot starts a fight on its own focus (think, just before
// the SOLO_LOG "engages" line). Every picker is capped already; this catches a focus that
// reached the fight without one: a focus chosen while the bot was still in a party (+1, or +3
// for a party of three) that the party breaking left in place, or any picker a later change adds.
// Same con as the engage line: CheckMob(bot level, mob).
// Not refused: the switch off (a2a7dc7), a party, an attack order for this mob, a mob that is
// not the focus (combatTarget's self-defence pick), a mob already on the bot or its pet
// (refusing that fight does not stop it; fleeOvermatch is the answer), a call for help or a hunt
// help (a real player's mob), a mission, hourglass, or battlefield fight, a real player's company,
// and the farm, which keeps the window it walked in on (runFarm: capping that fight alone walks
// the bot to a Tough spawn and then stops the trip as "no mob").
struct ToughPickFacts
{
    bool         safe{};
    bool         party{};
    bool         ordered{};
    bool         focus{};    // the target is bot.focusTarget
    bool         onBot{};    // the mob's battle target is this bot or its pet
    bool         helping{};  // call for help, or hunt help
    bool         scripted{}; // mission, hourglass, battlefield
    bool         company{};  // with a real player
    bool         farm{};     // Activity::Farm
    // S415 R10: scripted comes from a nation-mission trip alone (not a battlefield, an hourglass, or a job, subjob or
    // limit-break runner). That exemption no longer covers Incredibly Tough (missionFightRefused).
    bool         tripOwned{};
    std::uint8_t con{};
    // Label only. A subjob trip kept by the scripted exemption says "subjob errand" instead of "mission".
    bool         subjobErrand{};
    // LVL18_FIX: unpartied, on the meet walk, no party in this zone. Tough is not kept.
    // mobLevel and botLevel are the engage check's own levels. 0 leaves the level compare off.
    bool         road{};
    int          mobLevel{};
    int          botLevel{};
    // SUBJOB_FARM_SAFE: the road cap (Tough, or a higher level) applies only to a subjob errand, and to
    // that errand's item farm. A battlefield, an hourglass, a nation NM, and a job or limit-break runner
    // keep the old fight. allowTough (SUBJOB_LEVEL_FIRST at the solo level) skips the cap.
    bool         subjobFarmSafe{};
    bool         subjobItemFarm{};
    bool         allowTough{};
};

// S415 R10 (SAFE_SOLO_PICKS). Warchief Vatgit lv16 killed three unpartied bots: a nation mission's NM leg (walkNm)
// set the focus and the engage check kept the fight as "(kept: mission)". An unpartied nation-mission bot that was
// not ordered at that mob no longer takes an Incredibly Tough fight: walkHunt stops the step like a battlefield
// below its solo floor (stopTrip, then the backoff), and the engage check refuses it. Tough and Very Tough mission
// fights are kept as before. Off, a party, an attack order for the mob, or a job / subjob / limit-break runner: kept.
inline auto missionFightRefused(const bool safe, const bool party, const bool runner, const bool ordered, const std::uint8_t con) -> bool
{
    return safe && !party && !runner && !ordered && con >= static_cast<std::uint8_t>(SoloCon::IncrediblyTough);
}

// Why the engage-point check kept a fight. Refused is the only answer that drops it. The order is
// the order the check reads the facts, so each kept fight names the first exemption that held it.
enum class EngageKept : std::uint8_t
{
    Refused = 0,
    Off,       // SAFE_SOLO_PICKS false
    Party,     // in a party
    Ordered,   // an attack order for this mob
    NotChosen, // not the focus: combatTarget's self-defence pick
    OnBot,     // the mob is already on the bot or its pet
    Helping,   // call for help, or hunt help
    Scripted,  // mission fight, hourglass, battlefield
    Company,   // with a real player
    Farm,      // Activity::Farm
    Weak,      // Even Match or easier
    Road,      // unused: a road hunt no longer keeps Tough. The label stays so an old line still reads.
};

inline auto toughPickKept(const ToughPickFacts& f) -> EngageKept
{
    // SAFE_SOLO_PICKS off keeps the old fight, except a road hunt and SUBJOB_FARM_SAFE: those still
    // refuse Tough and a mob above this bot. A party, an order, and a mob already on the bot are read first.
    if (!f.safe && !f.road && !f.subjobFarmSafe)
    {
        return EngageKept::Off;
    }
    if (f.party)
    {
        return EngageKept::Party;
    }
    if (f.ordered)
    {
        return EngageKept::Ordered;
    }
    if (!f.focus)
    {
        return EngageKept::NotChosen;
    }
    if (f.onBot)
    {
        return EngageKept::OnBot;
    }
    if (f.helping)
    {
        return EngageKept::Helping;
    }
    // S415 R10: a nation-mission trip's own fight is not kept at Incredibly Tough (party and order already returned).
    // SUBJOB_FARM_SAFE: only a subjob errand loses this keep. Every other scripted fight stays.
    if (f.scripted && !(f.tripOwned && missionFightRefused(f.safe, f.party, false, f.ordered, f.con)))
    {
        if (f.subjobFarmSafe && f.subjobErrand && !f.allowTough && roadPickRefused(f.con, f.mobLevel, f.botLevel))
        {
            return EngageKept::Refused;
        }
        return EngageKept::Scripted;
    }
    if (f.company)
    {
        return EngageKept::Company;
    }
    if (f.farm)
    {
        if (f.subjobFarmSafe && f.subjobItemFarm && !f.allowTough && roadPickRefused(f.con, f.mobLevel, f.botLevel))
        {
            return EngageKept::Refused;
        }
        return EngageKept::Farm;
    }
    // After the exemptions that are not a road pick (a mob already on the bot, help, a party).
    // kept: lvl18 cannot hold a Tough fight or a mob above this bot.
    if (f.road && roadPickRefused(f.con, f.mobLevel, f.botLevel))
    {
        return EngageKept::Refused;
    }
    if (!f.safe)
    {
        return EngageKept::Off;
    }
    if (f.con < static_cast<std::uint8_t>(SoloCon::Tough))
    {
        return EngageKept::Weak;
    }
    return EngageKept::Refused;
}

inline auto refuseToughPick(const ToughPickFacts& f) -> bool
{
    return toughPickKept(f) == EngageKept::Refused;
}

inline constexpr auto engageKeptLabel(const EngageKept kept) -> const char*
{
    switch (kept)
    {
        case EngageKept::Off: return "switch off";
        case EngageKept::Party: return "party";
        case EngageKept::Ordered: return "ordered";
        case EngageKept::NotChosen: return "not chosen";
        case EngageKept::OnBot: return "on the bot";
        case EngageKept::Helping: return "help";
        case EngageKept::Scripted: return "mission";
        case EngageKept::Company: return "company";
        case EngageKept::Farm: return "farm";
        case EngageKept::Weak: return "even or easier";
        case EngageKept::Road: return "lvl18";
        case EngageKept::Refused: break;
    }
    return "";
}

// The SOLO_LOG engage line's last word. One rule for the line and the check: a fight the bot chose
// (its focus, or an order) is a pick even once the mob turned on it; a mob already swinging at the
// bot that it had not chosen is aggro; anything else is a pick. Same answer as 54082621's line.
inline auto engageLabel(const bool picked, const bool hitsBot) -> const char*
{
    return !picked && hitsBot ? "aggro" : "pick";
}

// What the engage line adds after a kept Tough-or-worse pick, so the log names the exemption that
// held it: "(kept: mission)". Empty when the switch is off (the line is 54082621's), in a party,
// under Tough, on an aggro line, or when the check refused the fight (no line is printed then).
inline auto engageKeptNote(const ToughPickFacts& f, const char* label) -> const char*
{
    if (!f.safe || f.party || f.con < static_cast<std::uint8_t>(SoloCon::Tough) || label == nullptr || std::string_view(label) != "pick")
    {
        return "";
    }
    const auto kept = toughPickKept(f);
    if (kept == EngageKept::Refused)
    {
        return "";
    }
    if (kept == EngageKept::Scripted && f.subjobErrand)
    {
        return "subjob errand";
    }
    return engageKeptLabel(kept);
}

// Which trips count as a scripted fight for the check. A battlefield and an hourglass always do.
// A mission trip does only while its runner owns the fight: a farm, NM, or slay leg (act Farm), a
// battlefield leg (act Bcnm), or a job, subjob, or limit-break trip (their runners set the focus
// themselves). A nation trip on a walk or follow leg sets no focus; any fight it carries came from
// somewhere else, and 54082621 still kept it because bot.mission merely existed.
//
// S4142R: a mission farm leg (a Kind::Farm fact, act Farm) kills ordinary mobs for a drop. It is
// not the mission's own target the way an NM (walkNm, Kind::Nm), a slay count (Kind::Slay), or a
// battlefield is, so it is no longer a scripted fight: an unpartied bot's Tough-or-worse farm mob
// is refused like any pick. 78ee617 kept it ("(kept: mission)", Onyx Quadav lv14 for L10 bots on
// Bastok 1-3's fetich farm). A job, subjob, or limit-break runner's farm stays exempt (tripRunner).
struct ScriptFacts
{
    bool battlefield{};
    bool hourglass{};
    bool trip{};        // bot.mission is set
    bool tripFight{};   // act Farm or Bcnm
    bool tripRunner{};  // job, subjob, or limit-break trip
    bool tripFarmLeg{}; // the current fact is a Kind::Farm drop leg (ordinary mobs)
};

inline auto scriptedFight(const ScriptFacts& s) -> bool
{
    return s.battlefield || s.hourglass || (s.trip && (s.tripRunner || (s.tripFight && !s.tripFarmLeg)));
}

// The farm exemption (Activity::Farm keeps the window it walked in on) does not cover a mission
// farm leg's mob: that focus is the mission's, and the leg is capped at its own picker.
inline auto activityFarmKeeps(const bool activityFarm, const bool missionFarmLeg) -> bool
{
    return activityFarm && !missionFarmLeg;
}

// The mission farm leg's picker (missionFarmSpot) and its arrival check. Capped only with the
// switch on, unpartied, and not a job, subjob, or limit-break runner. Off: no cap, 303cbe3's pick.
inline auto missionFarmCapped(const bool safe, const bool party, const bool runner) -> bool
{
    return safe && !party && !runner;
}

// A capped leg takes Even Match or easier. Same con as the engage line: CheckMob(bot level, mob).
inline auto missionFarmConOk(const bool capped, const std::uint8_t con) -> bool
{
    return !capped || con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
}

// What the farm leg does with its lookup. Found: walk to it. NoSource: no loaded dropper at all,
// the old "mission waiting on farm" wait. TooHardSolo: droppers exist but every one is above Even
// Match for this unpartied bot: the step fails ("mission farm too hard solo: <mob>", then stopTrip
// and the 5/10/20/40-minute backoff), so the bot is free to level, join a party, and come back.
enum class MissionFarmPick : std::uint8_t
{
    Found = 0,
    NoSource,
    TooHardSolo,
};

inline auto missionFarmPick(const bool found, const bool sawTooHard) -> MissionFarmPick
{
    if (found)
    {
        return MissionFarmPick::Found;
    }
    return sawTooHard ? MissionFarmPick::TooHardSolo : MissionFarmPick::NoSource;
}

// "mission farm too hard solo: <mob>" once per bot and mob: a backoff retry that finds the same mob
// prints only the stop line. last is that bot's last printed name.
inline auto missionFarmHardSayDue(std::string& last, const std::string_view mob) -> bool
{
    if (last == mob)
    {
        return false;
    }
    last = std::string(mob);
    return true;
}

// S415 R2. The con cap alone still sent L10 bots into Palborough Mines for Bastok 1-3's fetiches. With
// Onyx Quadav (lv 13-15, Tough) refused, the capped pick became an Amber Quadav (lv 3-10, Even Match or
// easier). Every Amber Quadav spawns in a linking camp of two or three: a Young Quadav (WAR), an Amber
// Quadav (BLM), often an Amethyst Quadav (WHM), at the same level in the same region. Pulling the Amber
// pulled the camp, so a L10 WAR fought three Even Matches and died to "easy" mobs. Qu'Vho Deathhurler
// (notorious, lv ~17, aggressive) roams the same tunnels, and the NM book was not read by this leg.
// A capped farm leg now passes over a dropper that:
//   - is above Even Match (TooHard, the S4142R cap);
//   - stands within the NM book's reach of a spot where an NM hit or killed an unpartied bot (NmNear);
//   - has a roaming camp member that would link (Links; linkBeside, TryLink's own test);
//   - has an aggressive mob 3+ levels over the bot within 18 yalms (AggroNear; higherAggroNear).
// Not capped (switch off, a party, a job/subjob/limit-break runner): Ok, nothing is read.
enum class FarmSpotRisk : std::uint8_t
{
    Ok = 0,
    TooHard,
    NmNear,
    Links,
    AggroNear,
};

struct FarmSpotFacts
{
    bool         capped{};
    std::uint8_t con{};
    bool         nmNear{};
    bool         linker{};
    bool         higherAggro{};
};

inline auto missionFarmRisk(const FarmSpotFacts& f) -> FarmSpotRisk
{
    if (!f.capped)
    {
        return FarmSpotRisk::Ok;
    }
    if (!missionFarmConOk(true, f.con))
    {
        return FarmSpotRisk::TooHard;
    }
    if (f.nmNear)
    {
        return FarmSpotRisk::NmNear;
    }
    if (f.linker)
    {
        return FarmSpotRisk::Links;
    }
    if (f.higherAggro)
    {
        return FarmSpotRisk::AggroNear;
    }
    return FarmSpotRisk::Ok;
}

// What "mission farm too hard solo: <mob>" adds after the name. S415 R4: the con cap says " (con)" so the lines
// split by cause (it was empty before).
inline constexpr auto farmSpotRiskNote(const FarmSpotRisk risk) -> const char*
{
    switch (risk)
    {
        case FarmSpotRisk::TooHard: return " (con)";
        case FarmSpotRisk::NmNear: return " (NM near)";
        case FarmSpotRisk::Links: return " (links)";
        case FarmSpotRisk::AggroNear: return " (aggro near)";
        case FarmSpotRisk::Ok: break;
    }
    return "";
}

// S415 R4. Two solo paths still put unpartied L8-10 bots on Palborough's Amber Quadav camps (every Amber stands
// with a Young and often an Amethyst Quadav, all linking):
//   - the live solo pick (huntTarget / crowdPick) asked linkBeside only of a spell-less melee or a low mage, so a
//     WAR/MNK/THF left alone in Palborough (a party camp there broke up, Party camp choice "all Palborough Mines")
//     took an Even Match Amber and pulled its camp;
//   - the item farm (Activity::Farm, pickFarmPlace / runFarm) picks any dropper in the solo window with no look at
//     its camp, the NM book, or a higher aggressive mob beside it (the mission farm's R2 rules).
// soloLinkRefused: the live pick asks linkBeside of every unpartied bot with SAFE_SOLO_PICKS on (an ordered mob is
// still taken). Off, or a party: the old rule (spell-less melee and low mages only).
inline auto soloLinkRefused(const bool weak, const bool lowMage, const bool safe, const bool party, const bool ordered) -> bool
{
    return weak || lowMage || (safe && !party && !ordered);
}

// SUBJOB_FARM_SAFE. A runner target is a link risk when another mob of the same family is within link range of it
// now. Sharing a spawn is not the test: a mate that has roamed out of range is not a pack. Off, or a party: false.
inline auto runnerPackLinks(const bool on, const bool unpartied, const bool sameFamily, const bool withinRangeNow) -> bool
{
    if (!on || !unpartied)
    {
        return false;
    }
    return sameFamily && withinRangeNow;
}

inline auto runnerPackRisk(const bool on, const bool unpartied, const bool sameFamily, const bool withinRangeNow) -> FarmSpotRisk
{
    if (runnerPackLinks(on, unpartied, sameFamily, withinRangeNow))
    {
        return FarmSpotRisk::Links;
    }
    return FarmSpotRisk::Ok;
}

// Unpartied, with an MP pool, under 10% MP and 50% HP, while the mob is still over 50% HP.
inline auto noMpBail(const bool unpartied, const bool hasMpPool, const int mpp, const int hpp, const int mobHpp) -> bool
{
    if (!unpartied || !hasMpPool)
    {
        return false;
    }
    return mpp < 10 && hpp < 50 && mobHpp > 50;
}

// The no-MP escape. A subjob trip may take it. An unpartied fight that is not a mission trip may take it.
// A nation mission, a job or limit-break runner, and a mob whose battle target is the pet: never.
inline auto noMpBailApplies(const bool subjobTrip, const bool missionTrip, const bool unpartied, const bool targetIsBot) -> bool
{
    if (!unpartied || !targetIsBot)
    {
        return false;
    }
    if (subjobTrip)
    {
        return true;
    }
    return !missionTrip;
}

// RUNNER_FARM_EVEN_ONLY at the engage. Only an unpartied subjob runner, and not when allowTough.
// Tough and worse are refused. A battlefield, a nation mission, a job or a limit-break runner is not this rule.
inline auto runnerEvenEngageRefused(const bool tripRunner, const bool subjob, const bool unpartied, const bool evenOnly, const bool allowTough, const std::uint8_t con) -> bool
{
    if (!tripRunner || !subjob || !unpartied || !evenOnly || allowTough)
    {
        return false;
    }
    return con >= static_cast<std::uint8_t>(SoloCon::Tough);
}

// A farm is not started with a nearly full bag. runFarm would stop it on the same tick.
inline auto farmStartAllowed(const bool bagFull) -> bool
{
    return !bagFull;
}

// After a farm stops, the same item is not taken up again for a minute. A different item is free.
inline constexpr int kFarmRetakeSec = 60;

inline auto farmRetakeReady(const int secondsSinceStop, const bool sameItem) -> bool
{
    if (!sameItem)
    {
        return true;
    }
    if (secondsSinceStop < 0)
    {
        return false;
    }
    return secondsSinceStop >= kFarmRetakeSec;
}

// Why a subjob farm pick found nothing. The wait line uses these words.
enum class FarmMiss : std::uint8_t
{
    Empty = 0,
    Pack,
    EvenOnly,
};

inline auto farmMissOf(const bool pack, const bool evenOnly) -> FarmMiss
{
    if (pack)
    {
        return FarmMiss::Pack;
    }
    if (evenOnly)
    {
        return FarmMiss::EvenOnly;
    }
    return FarmMiss::Empty;
}

inline auto subjobFarmMissText(const FarmMiss miss) -> const char*
{
    switch (miss)
    {
        case FarmMiss::Pack: return "linking pack";
        case FarmMiss::EvenOnly: return "even match only";
        case FarmMiss::Empty: break;
    }
    return "no source";
}

// Two "waits: linking pack" results, then ask a player or level instead of another hour.
inline auto subjobPackWaitAsks(const int priorWaits) -> bool
{
    return priorWaits >= 2;
}

// The engage line's MP token. Switch on and no MP pool: "mp -". Otherwise the old percent.
inline auto soloMpText(const bool on, const int maxMp, const int mpp) -> std::string
{
    if (on && maxMp <= 0)
    {
        return "-";
    }
    return std::to_string(mpp) + "%";
}

// soloFarmRisk: the item farm's check on one dropper (no con cap here: the farm's level window is its own, and the
// engage gate still refuses Tough). Off, a party, or an NM row: Ok, nothing is read.
inline auto soloFarmRisk(const bool safe, const bool party, const bool nmRow, const bool nmNear, const bool linker, const bool higherAggro) -> FarmSpotRisk
{
    if (!safe || party || nmRow)
    {
        return FarmSpotRisk::Ok;
    }
    if (nmNear)
    {
        return FarmSpotRisk::NmNear;
    }
    if (linker)
    {
        return FarmSpotRisk::Links;
    }
    if (higherAggro)
    {
        return FarmSpotRisk::AggroNear;
    }
    return FarmSpotRisk::Ok;
}

// S415 R2. A nation-mission battlefield an unpartied bot would enter alone. Save the Children (San d'Oria 1-3,
// Ghelsba Outpost) is Fodderchief Vokdek lv 8, Sureshot Snatgat lv 6 and Strongarm Zodvad lv 6 at once:
// unpartied L6-10 bots entered with minPlayers 1 and died. Refused with the switch on, unpartied, not a job,
// subjob, or limit-break runner (their fights have their own rules), below the circle's solo floor.
// floor 0: no floor. Off: never refused (the entry before this round).
inline auto soloBattlefieldRefused(const bool safe, const bool party, const bool runner, const int level, const int floor) -> bool
{
    return safe && !party && !runner && floor > 0 && level < floor;
}

// The solo floor per nation battlefield, by the arena's battlefield id and zone. A level the fight is
// Too Weak to Easy Prey at, so one bot survives three adds; a fight built for a party of its cap is
// party-only below 75. Unknown circles (the job, subjob and limit-break rows) have no floor.
inline constexpr auto soloBattlefieldFloor(const std::uint16_t bcnmId, const std::uint16_t zone) -> int
{
    if (bcnmId == 32 && zone == 140) // save the children, Ghelsba Outpost (enemies lv 6-8)
    {
        return 15;
    }
    if ((bcnmId == 0 && zone == 139) || (bcnmId == 64 && zone == 144) || (bcnmId == 96 && zone == 146)) // rank 2 Horlais / Waughroon / Balgas
    {
        return 40;
    }
    if ((bcnmId == 512 && zone == 206) || (bcnmId == 160 && zone == 165)) // rank 5 Qu'Bia, the Shadow Lord
    {
        return 75;
    }
    return 0;
}

// Camp and spot lists. Off: a death-book name still counts as prey. On: it does not.
inline auto campPreyCounts(const bool safe, const bool avoided) -> bool
{
    return !safe || !avoided;
}

// Where a death-book name is refused. Only the plain unpartied solo hunt:
// its live pick (huntTarget, crowdPick, huntCamp's per-mob pick) and the
// cluster pickSoloCamp / runSolo stand on for that same hunt.
// The farm start, a farm fight, blue, seeking, supply, the auction, crafting,
// selling, missions, and both grass paths do not read it. 2dfadcf still read
// it on the farm start and the craft farm fight, so one death stopped a
// supply farm and left an NM camp standing on the placeholders it needed.
enum class BookCaller : std::uint8_t
{
    CanFarm = 0,
    SupplyZone,
    Auction,
    Craft,
    Sell,
    Mission,
    GrassAsk,
    GrassStart,
    FarmStart,
    FarmHunt,
    GrassFight,
    LivePick,
    Blue,
    Seeking,
    SoloCluster,
};

inline constexpr auto readsDeathBook(const BookCaller caller) -> bool
{
    switch (caller)
    {
        case BookCaller::LivePick:
        case BookCaller::SoloCluster:
            return true;
        default:
            return false;
    }
}

// soloMob already asked for this mob. A later prey check or the cluster list
// must not ask again. 2dfadcf folded the names and walked the book twice.
inline constexpr auto askDeathBook(const BookCaller caller, const bool alreadyAsked) -> bool
{
    return readsDeathBook(caller) && !alreadyAsked;
}

// The cluster stands on positions. soloMob folded a booked name once, when the
// book is on and this bot has rows. Copying the packet and script names onto
// the list was the 2dfadcf cost, including the switch-off path that never read them.
// lookOn and holds are the old decision; the list does not keep the names either way.
inline constexpr auto copyClusterNames(const bool lookOn, const bool holds) -> bool
{
    (void)lookOn;
    (void)holds;
    return false;
}

// Folds of one mob's names on a path that is allowed to read. Off, or a bot
// with no rows: none. On: one, inside soloMob or the live pick. Never two.
inline constexpr auto foldsPerMob(const bool lookOn, const bool holds) -> int
{
    if (!lookOn || !holds)
    {
        return 0;
    }
    return 1;
}

// farmSpawns stores a placeholder and its NM under the same item. The farm
// fight does not read the book, so a booked placeholder is still killed.
// 2dfadcf refused it and the NM camp wandered until the timer.
inline constexpr auto farmKillsBookedPlaceholder(const bool booked) -> bool
{
    return !booked || !readsDeathBook(BookCaller::FarmHunt);
}

// A plain unpartied death clears the hunt focus only while the switch is on.
inline auto clearHuntFocus(const bool safe, const bool party, const bool ordered, const bool help, const bool charmAsk, const bool mission, const bool hourglass) -> bool
{
    return safe && !party && !ordered && !help && !charmAsk && !mission && !hourglass;
}

// The death book is written only while the switch is on, and never for a party.
inline auto rememberDeath(const bool safe, const bool party) -> bool
{
    return safe && !party;
}

// Which fight to write. The killer (last attacker) is the only name when it
// resolves. The battle target, the logged solo mob, and hot mobs are the
// fallback, and the hunt focus only when those named nothing. 2dfadcf also
// wrote the battle target after the killer had already resolved, so a safe
// camp was booked beside the add that landed the hit.
enum class DeathSource : std::uint8_t
{
    Killer = 0,
    Battle,
    Solo,
    Hot,
    Focus,
};

inline constexpr auto noteDeathSource(const DeathSource source, const bool killerResolved, const bool fallbackNamed) -> bool
{
    if (killerResolved)
    {
        return source == DeathSource::Killer;
    }
    if (source == DeathSource::Focus)
    {
        return !fallbackNamed;
    }
    return source != DeathSource::Killer;
}

// How long a death keeps that mob's name out of this bot's picks in that zone.
inline constexpr auto kSoloDeathFor = std::chrono::minutes(30);

// Process-wide book. Tests build their own with a smaller cap.
inline constexpr std::size_t kSoloDeathCap = 2048; // ~700 bots online: rows must outlive 30 min

// How many names were folded and how many book walks a lookup did.
// nameAvoided leaves both at 0 when this bot has no rows. One mob is one walk.
struct SoloLookup
{
    std::size_t norms{ 0 };
    std::size_t scans{ 0 };
};

inline auto soloLookup() -> SoloLookup&
{
    static SoloLookup stats;
    return stats;
}

// "Onyx Quadav" and "Onyx_Quadav" are the same key. The whole name, not the
// species: an Amethyst Quadav is not an Onyx Quadav.
inline auto soloDeathName(const std::string_view raw) -> std::string
{
    ++soloLookup().norms;
    std::string out;
    out.reserve(raw.size());
    bool spaced = false;
    for (const char ch : raw)
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '_' || c == '-' || std::isspace(c) != 0)
        {
            if (!out.empty() && !spaced)
            {
                out.push_back(' ');
                spaced = true;
            }
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
        spaced = false;
    }
    while (!out.empty() && out.back() == ' ')
    {
        out.pop_back();
    }
    return out;
}

// One bot, one zone, one mob name. Oldest row drops when the book is full.
// Expired rows are dropped on the next remember, so a full book of old deaths
// does not block a new one.
class SoloDeaths
{
public:
    explicit SoloDeaths(const std::size_t cap = kSoloDeathCap)
    : cap_(cap == 0 ? 1 : cap)
    {
    }

    // False when the name is empty or the bot is 0, so a blank label is not "found".
    auto remember(const uint32_t bot, const uint16_t zone, const std::string_view name, const std::chrono::steady_clock::time_point now) -> bool
    {
        const auto key = soloDeathName(name);
        if (bot == 0 || key.empty())
        {
            return false;
        }
        std::erase_if(rows_, [&](const Row& row) { return row.until <= now; });
        const auto it = std::ranges::find_if(rows_, [&](const Row& row) { return row.bot == bot && row.zone == zone && row.name == key; });
        const auto until = now + kSoloDeathFor;
        if (it != rows_.end())
        {
            Row kept = std::move(*it);
            rows_.erase(it);
            kept.until = until;
            rows_.push_back(std::move(kept));
        }
        else
        {
            if (rows_.size() >= cap_)
            {
                rows_.erase(rows_.begin());
            }
            rows_.push_back(Row{ bot, zone, key, until });
        }
        reindex();
        return true;
    }

    // One walk for both keys. An empty key is skipped. The second key is skipped
    // when it folds to the same name as the first, so one mob is not scanned twice.
    auto avoidsKeys(const uint32_t bot, const uint16_t zone, const std::string_view packetKey, const std::string_view scriptKey, const std::chrono::steady_clock::time_point now) const -> bool
    {
        if (bot == 0)
        {
            return false;
        }
        const bool left  = !packetKey.empty();
        const bool right = !scriptKey.empty() && scriptKey != packetKey;
        if (!left && !right)
        {
            return false;
        }
        ++soloLookup().scans;
        return std::ranges::any_of(rows_, [&](const Row& row)
                                   { return row.bot == bot && row.zone == zone && row.until > now && ((left && row.name == packetKey) || (right && row.name == scriptKey)); });
    }

    auto avoids(const uint32_t bot, const uint16_t zone, const std::string_view name, const std::chrono::steady_clock::time_point now) const -> bool
    {
        const auto key = soloDeathName(name);
        if (bot == 0 || key.empty())
        {
            return false;
        }
        return avoidsKeys(bot, zone, key, std::string_view{}, now);
    }

    // Rows this bot still has, including ones that have not been purged yet.
    // Zero is the early return: a camp walk does not fold names or scan the book.
    auto rowsFor(const uint32_t bot) const -> uint32_t
    {
        const auto it = std::ranges::find_if(bots_, [&](const BotRows& row) { return row.bot == bot; });
        return it == bots_.end() ? 0u : it->n;
    }

    auto holds(const uint32_t bot) const -> bool
    {
        return rowsFor(bot) != 0;
    }

    auto size() const -> std::size_t
    {
        return rows_.size();
    }

    auto cap() const -> std::size_t
    {
        return cap_;
    }

private:
    struct Row
    {
        uint32_t                              bot{};
        uint16_t                              zone{};
        std::string                           name;
        std::chrono::steady_clock::time_point until{};
    };

    struct BotRows
    {
        uint32_t bot{};
        uint32_t n{};
    };

    // Counts follow the rows that are still stored, including ones past their time
    // that the next remember has not purged. A bot missing here has nothing to scan.
    void reindex()
    {
        bots_.clear();
        for (const auto& row : rows_)
        {
            const auto it = std::ranges::find_if(bots_, [&](const BotRows& have) { return have.bot == row.bot; });
            if (it == bots_.end())
            {
                bots_.push_back(BotRows{ row.bot, 1 });
            }
            else
            {
                ++it->n;
            }
        }
    }

    std::size_t          cap_;
    std::vector<Row>     rows_;
    std::vector<BotRows> bots_;
};

inline auto soloDeathBook() -> SoloDeaths&
{
    static SoloDeaths book;
    return book;
}

// Camp and spot choice. on is false when the switch is off or the bot is in a party,
// and then the name check does not read the book.
struct DeathLook
{
    bool                                  on{ false };
    std::uint32_t                         bot{ 0 };
    std::chrono::steady_clock::time_point tick{};
};

inline auto nameAvoided(const DeathLook& look, const std::uint16_t zone, const std::string_view packet, const std::string_view script) -> bool
{
    if (!look.on || look.bot == 0)
    {
        return false;
    }
    const auto& book = soloDeathBook();
    // No rows for this bot: do not fold either name and do not walk the book.
    if (!book.holds(look.bot))
    {
        return false;
    }
    const auto packetKey = soloDeathName(packet);
    const auto scriptKey = packet == script ? packetKey : soloDeathName(script);
    return book.avoidsKeys(look.bot, zone, packetKey, scriptKey, look.tick);
}

} // namespace bots
