//
// QUEST_TRUSTS: whether a dropped mission still walks its nation trust quest, whether the
// server will offer that quest, and the option the registrar cutscene actually accepts.
// No server types. The scripts are Gondebaud, Clarion Star, and Wetata: option 2 accepts.
//

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>

namespace bots::trustwalk
{

enum class Block : std::uint8_t
{
    None = 0,
    Level,
    QuestsDisabled,
    Registrar,
    Completed,
};

enum class Stop : std::uint8_t
{
    Walk = 0,
    Prerequisite,
    Cooldown,
};

enum class Rc : std::uint8_t
{
    None = 0,
    Armed,
    Called,
    Waiting,
    Yield,
    Routing,
    Walking,
    Talking,
    Missing,
    Register,
    Teacher,
    BlockLevel,
    BlockQuests,
    BlockRegistrar,
    BlockDone,
    BlockNation,
    Cooldown,
    Talks,
    GaveUp,
    Done,
    WaitingFiller,
    WaitingFollow,
    WaitingRecruit,
    WaitingHold,
    WaitingPartyCamp,
    WaitingCohort,
    WaitingMissions,
    WaitingEvent,
    WaitingBcnm,
    WaitingPresence,
    WaitingHourglass,
    YieldFight,
};

// Quest status values from the server: 0 available, 1 accepted, 2 completed.
inline constexpr int kQuestAvailable = 0;
inline constexpr int kQuestAccepted  = 1;
inline constexpr int kQuestCompleted = 2;

// Same mission is not stopped for a trust again inside this window.
inline constexpr std::int64_t kStopCooldownSec = 6 * 60 * 60;

// An accepted quest walks to the teacher. The Lua accepted section checks status only, so
// level and ENABLE_TRUST_QUESTS do not apply. Available is offered only when both other
// nations are still available, or one of them is already complete. Otherwise the registrar
// starts no accept cutscene (the outer if matched, and neither inner branch did).
inline auto trustBlock(const int level, const bool questsEnabled, const int own, const int otherA, const int otherB) -> Block
{
    if (own == kQuestAccepted)
    {
        return Block::None;
    }
    if (level < 5)
    {
        return Block::Level;
    }
    if (!questsEnabled)
    {
        return Block::QuestsDisabled;
    }
    if (own == kQuestCompleted)
    {
        return Block::Completed;
    }
    const bool bothOpen = otherA == kQuestAvailable && otherB == kQuestAvailable;
    const bool oneDone  = otherA == kQuestCompleted || otherB == kQuestCompleted;
    if (own == kQuestAvailable && (bothOpen || oneDone))
    {
        return Block::None;
    }
    return Block::Registrar;
}

// sinceSec < 0: this mission has not been stopped for a trust.
inline auto trustStop(const Block block, const bool sameMission, const std::int64_t sinceSec) -> Stop
{
    if (block != Block::None)
    {
        return Stop::Prerequisite;
    }
    if (sameMission && sinceSec >= 0 && sinceSec < kStopCooldownSec)
    {
        return Stop::Cooldown;
    }
    return Stop::Walk;
}

inline auto blockRc(const Block block) -> Rc
{
    switch (block)
    {
        case Block::None:
            return Rc::None;
        case Block::Level:
            return Rc::BlockLevel;
        case Block::QuestsDisabled:
            return Rc::BlockQuests;
        case Block::Registrar:
            return Rc::BlockRegistrar;
        case Block::Completed:
            return Rc::BlockDone;
    }
    return Rc::None;
}

inline auto blockLine(const Block block) -> const char*
{
    switch (block)
    {
        case Block::None:
            return "";
        case Block::Level:
            return "trust quest not offered: under level 5; trip stopped, quest gate armed";
        case Block::QuestsDisabled:
            return "trust quest not offered: ENABLE_TRUST_QUESTS off; trip stopped, quest gate armed";
        case Block::Registrar:
            return "trust quest not offered: another nation's trust is still accepted; trip stopped, quest gate armed";
        case Block::Completed:
            return "trust quest not offered: already complete; trip stopped, quest gate armed";
    }
    return "";
}

// Registrar accept cutscenes read option 2. Any other cutscene, including the teacher, is 0.
inline auto registerOption(const std::uint16_t eventId, const std::uint16_t reg, const std::uint16_t reg2) -> std::uint32_t
{
    if (eventId == reg || eventId == reg2)
    {
        return 2;
    }
    return 0;
}

inline auto isRegisterEvent(const std::uint16_t eventId, const std::uint16_t reg, const std::uint16_t reg2) -> bool
{
    return eventId == reg || eventId == reg2;
}

// Pre-fix think() idle stand. A pool bot with the mission already dropped, in an empty zone,
// with no town activity, returns before onMission. The walk is never called.
inline auto idleSwallowedTrust(const bool armed, const bool hasMission, const bool zoneActive, const bool townActivity, const bool endgame,
                               const bool missionsOn) -> bool
{
    if (!armed || hasMission || zoneActive || townActivity)
    {
        return false;
    }
    if (endgame && missionsOn)
    {
        return false;
    }
    return true;
}

// The appetite gate skips onMission when nothing is holding a camp and nation missions are not due.
inline auto nationGateSkipsMission(const bool campHold, const bool nationRuns) -> bool
{
    return !campHold && !nationRuns;
}

// An armed walk owns the tick. It does not need the mission, the appetite gate, or a player in the zone.
inline auto trustOwnsTick(const bool armed, const bool ownMove, const bool filler) -> bool
{
    return armed && ownMove && !filler;
}

// Engaged, or already under attack. The walk returns false and this tick falls through to the fight.
inline auto fightYieldsWalk(const bool underAttack, const bool engaged) -> bool
{
    return underAttack || engaged;
}

// QUEST_TRUSTS on and the walk armed. formParties treats that bot as busy.
inline auto trustArmedBusy(const bool trustsOn, const std::uint8_t trustQuest) -> bool
{
    return trustsOn && trustQuest != 0;
}

// A recruit row whose party has not accepted yet. The walk waits so the leader does not leave the invitees.
inline auto recruitLeaderWaits(const bool recruitRow, const bool hasParty) -> bool
{
    return recruitRow && !hasParty;
}

// Cheap onMission gates, in that function's order. The first match is why this tick does not walk.
struct WalkGates
{
    bool partyCamp{};
    bool campHold{};
    bool recruiting{};
    bool cohort{};
    bool missionsOn{ true };
    bool eventArea{};
    bool bcnmRest{};
    bool presence{};
    bool hourglass{};
};

enum class Wait : std::uint8_t
{
    None = 0,
    PartyCamp,
    MissionsOff,
    CampHold,
    Cohort,
    Recruit,
    Hourglass,
    Presence,
    EventArea,
    BcnmRest,
};

// A fight is not a wait. The walk still runs so the 30-minute check and the fight yield can clear the path.
inline auto waitHolds(const Wait why, const bool fight) -> bool
{
    return why != Wait::None && !fight;
}

inline auto trustWalkWait(const WalkGates& gates) -> Wait
{
    if (gates.partyCamp)
    {
        return Wait::PartyCamp;
    }
    if (!gates.missionsOn)
    {
        return Wait::MissionsOff;
    }
    if (gates.campHold)
    {
        return Wait::CampHold;
    }
    if (gates.cohort)
    {
        return Wait::Cohort;
    }
    if (gates.recruiting)
    {
        return Wait::Recruit;
    }
    if (gates.hourglass)
    {
        return Wait::Hourglass;
    }
    if (gates.presence)
    {
        return Wait::Presence;
    }
    if (gates.eventArea)
    {
        return Wait::EventArea;
    }
    if (gates.bcnmRest)
    {
        return Wait::BcnmRest;
    }
    return Wait::None;
}

inline auto waitRc(const Wait why) -> Rc
{
    switch (why)
    {
        case Wait::None:
            return Rc::None;
        case Wait::PartyCamp:
            return Rc::WaitingPartyCamp;
        case Wait::MissionsOff:
            return Rc::WaitingMissions;
        case Wait::CampHold:
            return Rc::WaitingHold;
        case Wait::Cohort:
            return Rc::WaitingCohort;
        case Wait::Recruit:
            return Rc::WaitingRecruit;
        case Wait::Hourglass:
            return Rc::WaitingHourglass;
        case Wait::Presence:
            return Rc::WaitingPresence;
        case Wait::EventArea:
            return Rc::WaitingEvent;
        case Wait::BcnmRest:
            return Rc::WaitingBcnm;
    }
    return Rc::None;
}

inline auto waitLine(const Wait why) -> const char*
{
    switch (why)
    {
        case Wait::None:
            return "";
        case Wait::PartyCamp:
            return "walk waiting (party camp)";
        case Wait::MissionsOff:
            return "walk waiting (missions off)";
        case Wait::CampHold:
            return "walk waiting (camp hold)";
        case Wait::Cohort:
            return "walk waiting (cohort meet)";
        case Wait::Recruit:
            return "walk waiting (recruiting)";
        case Wait::Hourglass:
            return "walk waiting (hourglass)";
        case Wait::Presence:
            return "walk waiting (presence)";
        case Wait::EventArea:
            return "walk waiting (event area)";
        case Wait::BcnmRest:
            return "walk waiting (bcnm rest)";
    }
    return "";
}

inline auto isWaitState(const Rc state) -> bool
{
    switch (state)
    {
        case Rc::Waiting:
        case Rc::WaitingFiller:
        case Rc::WaitingFollow:
        case Rc::WaitingRecruit:
        case Rc::WaitingHold:
        case Rc::WaitingPartyCamp:
        case Rc::WaitingCohort:
        case Rc::WaitingMissions:
        case Rc::WaitingEvent:
        case Rc::WaitingBcnm:
        case Rc::WaitingPresence:
        case Rc::WaitingHourglass:
            return true;
        default:
            return false;
    }
}

// None, armed, or any wait. A walk that starts again after a wait logs "walk called from think".
inline auto logsWalkCalled(const Rc state) -> bool
{
    return state == Rc::None || state == Rc::Armed || isWaitState(state);
}

// Option 2 only when this cutscene's target is the registrar. The same csid on another npc is not.
enum class Scene : std::uint8_t
{
    Other = 0,
    Register,
    Teacher,
};

inline auto trustScene(const std::uint32_t targetId, const std::uint32_t regNpc, const std::uint32_t teaNpc, const std::uint16_t eventId,
                       const std::uint16_t reg, const std::uint16_t reg2) -> Scene
{
    if (targetId == regNpc && isRegisterEvent(eventId, reg, reg2))
    {
        return Scene::Register;
    }
    if (targetId == teaNpc)
    {
        return Scene::Teacher;
    }
    return Scene::Other;
}

// The trust walk's budget is the hop cap (MOVE_HOP_MINUTES, 30). A road priced over it is not started.
inline constexpr int kBudgetMin = 30;
inline constexpr int kTalkLimit = 8;
inline constexpr int kRouteFailLimit = 3;
inline constexpr std::int64_t kPriceGapSec = 10 * 60;

// Same zone ids neighborZones uses for the three nations. A neighbouring field is one of those.
inline constexpr std::array<std::uint16_t, 4> kSandoriaCity{ 230, 231, 232, 233 };
inline constexpr std::array<std::uint16_t, 4> kSandoriaBeside{ 100, 101, 102, 140 };
inline constexpr std::array<std::uint16_t, 4> kBastokCity{ 234, 235, 236, 237 };
inline constexpr std::array<std::uint16_t, 5> kBastokBeside{ 106, 107, 108, 109, 172 };
inline constexpr std::array<std::uint16_t, 5> kWindurstCity{ 238, 239, 240, 241, 242 };
inline constexpr std::array<std::uint16_t, 6> kWindurstBeside{ 115, 116, 117, 118, 145, 192 };

enum class Arm : std::uint8_t
{
    Skip = 0, // no price this tick: do not arm, do not log
    TooFar,
    Walk,
};

enum class Stuck : std::uint8_t
{
    None = 0,
    Grant,       // eight real talks, and the quest was not accepted
    RouteGiveUp, // route failures: give up, do not grant
};

template <std::size_t N>
inline auto listed(const std::uint16_t zone, const std::array<std::uint16_t, N>& rows) -> bool
{
    for (const auto row : rows)
    {
        if (row == zone)
        {
            return true;
        }
    }
    return false;
}

// In the nation's city, or a field zone beside it. Ghelsba is beside San d'Oria, not Windurst.
inline auto nearNation(const std::uint8_t nation, const std::uint16_t zone) -> bool
{
    switch (nation)
    {
        case 0:
            return listed(zone, kSandoriaCity) || listed(zone, kSandoriaBeside);
        case 1:
            return listed(zone, kBastokCity) || listed(zone, kBastokBeside);
        case 2:
            return listed(zone, kWindurstCity) || listed(zone, kWindurstBeside);
        default:
            return false;
    }
}

// sinceSec < 0: this bot has not priced a trust walk yet. The first ask runs wherever it stands.
// After that, a cold table is filled only near the nation (kPriceGapSec no longer gates that case).
inline auto trustMayFill(const std::int64_t sinceSec, const bool nearNation) -> bool
{
    // In or next to its own nation a bot may always fill: those cold zones are only the nation's 8-11, and a bot that
    // priced somewhere else a few minutes ago must still be able to arm at home.
    if (sinceSec < 0 || nearNation)
    {
        return true;
    }
    return false;
}

// sec > cap is the planner's "over the hop cap" test. The cap itself still arms.
inline auto priceOverSec(const float sec, const float capSec) -> bool
{
    return sec > capSec;
}

inline auto priceMinutes(const float sec) -> int
{
    if (sec <= 0.0f)
    {
        return 0;
    }
    return static_cast<int>(sec / 60.0f + 0.5f);
}

inline auto trustArmFromPrice(const bool known, const bool over) -> Arm
{
    if (!known)
    {
        return Arm::Skip;
    }
    if (over)
    {
        return Arm::TooFar;
    }
    return Arm::Walk;
}

// One too-far line per zone. A later zone logs its own price.
inline auto trustLogTooFar(const std::uint16_t loggedZone, const std::uint16_t here) -> bool
{
    return loggedZone != here;
}

// Route failures are not talks. Three of them give up. Eight talks can grant; route failures cannot.
inline auto trustStuck(const int talks, const int routeFails) -> Stuck
{
    if (routeFails >= kRouteFailLimit)
    {
        return Stuck::RouteGiveUp;
    }
    if (talks >= kTalkLimit)
    {
        return Stuck::Grant;
    }
    return Stuck::None;
}

// 41.5.62: six San d'Oria walks from Jeuno gave up at the 30-minute mark while still walking (Batallia alone took one
// 19 min), with no route failure: the foot price is under 30, the walk is not. Past kQuestSoftMin the quest gives up only
// when no zone was entered for kQuestStillMin, and always at kQuestHardMin. Minutes since arm / since the last zone-in.
inline constexpr int kQuestSoftMin  = 30;
inline constexpr int kQuestHardMin  = 60;
inline constexpr int kQuestStillMin = 15;

inline auto questExpired(const int sinceArmMin, const int sinceZoneMin) -> bool
{
    if (sinceArmMin >= kQuestHardMin)
    {
        return true;
    }
    return sinceArmMin >= kQuestSoftMin && sinceZoneMin >= kQuestStillMin;
}

// TRUST_UNLOCK (owner, 2026-12-17). About 1 in 4 bots, fixed per character, still walk the quest as cover.
inline auto coverWalk(const std::uint32_t charId) -> bool
{
    return charId % 4 == 0;
}

// Server-time calendar month as yyyymm. The last granted month is kept in a char var, so a restart or relog does not grant again.
inline auto monthKey(const int year, const int month) -> std::int32_t
{
    return static_cast<std::int32_t>(year * 100 + month);
}

// Due only for a later month. A stamp from a later month (the clock went back) waits for that month.
inline auto cipherMonthDue(const std::int32_t lastMonth, const std::int32_t nowMonth) -> bool
{
    return nowMonth > lastMonth;
}

// xi.trust.onTradeCipher (scripts/globals/trust.lua): ciphers are items 10112-10193.
inline auto isCipher(const std::uint16_t itemId) -> bool
{
    return itemId >= 10112 && itemId <= 10193;
}

// Not a cipher, or one whose trade LSB blocks: Ark Angel 10188-10192 open the refusal cutscene. trust.lua's ROV TODO
// (rovBlock = false) names no item, so no ROV cipher is skipped here.
inline auto cipherSkipped(const std::uint16_t itemId) -> bool
{
    return !isCipher(itemId) || (itemId >= 10188 && itemId <= 10192);
}

// The bottom 12 bits of the cipher's subId are the spell it teaches; the top 4 are cutscene flags.
inline auto cipherSpell(const std::uint16_t subId) -> std::uint16_t
{
    return static_cast<std::uint16_t>(subId & 0x0FFF);
}

// Copied from scripts/events/login_campaign_data.lua, 2026-12 (the uncommented cipher rows of prize [5]):
// CIPHER_OF_NAJAS_ALTER_EGO 10118, CIPHER_OF_LEHKOS_ALTER_EGO 10120. The file has no month field: it is the current
// campaign. Update this list when that file changes.
inline constexpr std::array<std::uint16_t, 2> kLoginCiphers{ 10118, 10120 };

inline constexpr int          kCipherFailLimit = 3;
inline constexpr int          kCipherWalkMin   = 20; // one trade attempt, walk included
inline constexpr std::int64_t kCipherDropSec   = 24 * 60 * 60;

enum class CipherStep : std::uint8_t
{
    Go = 0,
    Drop, // log once, no attempt at this cipher for kCipherDropSec
};

inline auto cipherTrade(const int fails, const bool npcMissing, const int sinceStartMin) -> CipherStep
{
    if (npcMissing || fails >= kCipherFailLimit || sinceStartMin >= kCipherWalkMin)
    {
        return CipherStep::Drop;
    }
    return CipherStep::Go;
}

// Idle for a cipher trade: no party, no mission or errand, no activity, no trust walk.
inline auto cipherIdle(const bool party, const bool errand, const bool activity, const bool trustWalk) -> bool
{
    return !party && !errand && !activity && !trustWalk;
}

// A bot without a permit that knows its nation's starter spell gets its quest completed (permit, card, title) so it can
// trade ciphers. Accepted counts only when no walk is running: old QUEST_TRUSTS walks stopped at the teacher's first
// cutscene (Excenmille 893, Kupipi 435), with the quest still Accepted.
inline auto permitQuestDue(const bool hasPermit, const bool knowsSpell, const int status, const bool walking) -> bool
{
    if (hasPermit || !knowsSpell)
    {
        return false;
    }
    return status != kQuestAccepted || !walking;
}

// The nation whose registrar takes ciphers in this city zone (Gondebaud, Clarion Star, Wetata), or 0xFF.
inline auto cipherCity(const std::uint16_t zone) -> std::uint8_t
{
    if (listed(zone, kSandoriaCity))
    {
        return 0;
    }
    if (listed(zone, kBastokCity))
    {
        return 1;
    }
    if (listed(zone, kWindurstCity))
    {
        return 2;
    }
    return 0xFF;
}

} // namespace bots::trustwalk
