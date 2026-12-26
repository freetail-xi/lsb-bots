//
// Pulling: one bot brings monsters back to camp.
//
//   Camp is where the leader said "camp here", or stood when the first puller was named. Naming a puller again
//   keeps the camp. While the leader is away from it, pulling pauses.
//
//   The puller picks the nearest suitable monster within reach of camp and goes once the party will be ready by the
//   time it gets back with it (HP, MP, the fight at camp over), counting the resting, Refresh and cures in between.
//   Suitable is the party's highest level, or its lowest member when a real player is in the party.
//   On a table camp, a listed target at the party's average +1 to +5 is preferred, and only when these checks still pass.
//   Ready means enough to come through a bad pull, judged by what the last few pulls took out of each member; until it
//   has seen a couple, the fixed lines. A member who is kneeling, or who will, is waited on until full when the party
//   is out of a fight, because that sit stays down until both bars are full. The sit line only decides who kneels.
//   It goes straight out, opens on it and runs back. Whenever it holds off it says why, once. The leader's "pull
//   anyway" skips the waits.
//

#include "bots.h"
#include "bot_sleep_fix.h"
#include "bot_arrived.h"
#include "bot_band_camps.h"
#include "bot_camp_stall.h"
#include "bot_idle_party.h"
#include "bot_party_comp.h"
#include "bot_party_deaths.h"
#include "bot_party_gather.h"
#include "bot_party_ready.h"
#include "bot_pull_cap.h"
#include "bot_pull_clock.h"
#include "bot_pull_safe.h"
#include "bot_camp_danger.h"
#include "bot_no_jugner.h"
#include "bot_family_danger.h"
#include "bot_death_log.h"
#include "bot_prey_window.h"
#include "bot_camp_arrive.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/earth_time.h"
#include "common/logging.h"
#include "common/settings.h"
#include "data/enums/detects.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/trust_entity.h"
#include "map/party.h"
#include "map/recast_container.h"
#include "map/spell.h"
#include "map/status_effect.h"
#include "map/status_effect_container.h"
#include "map/utils/battleutils.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <tuple>
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <mutex>
#include <numeric>
#include <unordered_map>
#include <optional>
#include <ranges>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

// S415 R25: the party and its trusts by main job and level (bot_party_comp.h). With no party, the character alone.
auto partyComp(const CCharEntity* PChar) -> partycomp::Comp
{
    std::vector<partycomp::Member> members;
    if (PChar != nullptr)
    {
        for (const auto* PMember : withTrusts(PChar))
        {
            // A filler is not the party's healer. A synced WHM above 12 would hide the low-healer line.
            if (PMember != nullptr && !(fillerBotsOn() && isFillerChar(PMember->id)))
            {
                members.push_back({ static_cast<std::uint8_t>(PMember->GetMJob()), static_cast<int>(PMember->GetMLevel()) });
            }
        }
    }
    return partycomp::compOf(members);
}

namespace
{

enum class Stage : uint8
{
    Waiting,   // at camp until the party is ready
    Outbound,  // going out to the chosen monster and opening on it
    Returning, // bringing it back
};

// A member's HP and MP when the pull left camp, and the lowest each went until its fight was over. Convert swaps HP and
// MP; whichever it lowers is added back, so the swap counts as neither damage nor MP spent.
struct Sample
{
    int32             hp{};
    int32             mp{};
    int32             lowHP{};
    int32             lowMP{};
    int32             lastHP{}; // as of the last tick
    int32             lastMP{};
    int32             convertHP{}; // what Convert took away during this pull
    int32             convertMP{};
    timer::time_point converted{}; // when Convert's recast started, as last seen
};

// What the last few pulls took out of a member, in percent of max: the deepest HP dip and the MP spent.
struct PullCost
{
    std::vector<float> hp;
    std::vector<float> mp;
};

struct Pull
{
    uint32                pullerId{};
    std::int64_t          lookAtMs{}; // last pull() stage, or when this puller was named (partyLocalMs). 0: never.
    xi::ZoneId            zone{};
    position_t            camp{};
    Stage                 stage{};
    EntityId              mob;
    timer::time_point     stageAt{};
    timer::time_point     deadline{};  // give up on this stage after
    bool                  announced{}; // "Pulling X - incoming!" once it is actually coming. Not the selection line.
    uint32                selectId{};  // mob the "pulling X" line last named
    timer::time_point     selectAt{};  // that line, not repeated inside 30s
    bool                  ordered{};   // set_camp: a player put the camp here. autoCamp does not break it.
    EntityId              gaveUpOn;    // a monster it couldn't get, left alone for a while
    timer::time_point     gaveUpUntil{};
    timer::time_point     heldUntil{}; // called back: no new pull before this
    bool                  force{};     // the leader said "pull anyway": skip the waits and the usual picks
    std::set<std::string> waitSaid;    // why it's waiting, each said once until the next pull
    timer::time_point     leftAt{};    // left camp on this pull
    float                 expected{};  // seconds this pull should take, by distance
    float                 pace{ 1.0f }; // what this party's pulls really take against that, averaged
    EntityId              fightMob;    // the monster the party is on, to see how fast it's going down
    timer::time_point     fightSeenAt{};
    uint8                 fightSeenHPP{};
    std::map<uint32, PullCost> costs;    // by member id
    std::map<uint32, Sample>   sampling; // this pull, from leaving camp until its fight is over
    bool                       sampled{}; // its monster reached the party, so it counts
    timer::time_point          noTargetAt{}; // last "nothing to pull" info line
    std::string                stuckChoice;  // restriction that has found nothing in reach
    timer::time_point          stuckSince{};
    // S415 R19 (PARTY_LOCAL_FIRST).
    bool                                 shortSkipSaid{}; // "skips X: party short" said since the last pull went out
    bool                                 restFull{};      // a heavy pull: the party rests to full before the next
    std::int64_t                         restSinceMs{};   // R20: set when waitingOn first judges the rest (0: not yet)
    bool                                 restPending{};   // R22: a heavy pull judged as the next one left; restFull at the next Waiting
    std::string                          restPendingHurt; // R22: its "who was hurt" text for the rest line
    pullcap::ShortStall                  shortStall;      // R21/R22: the step-up and the lift, pullcap::shortStallStep
    mutable std::vector<pullcap::PresentSample> presentSeen; // R22: present at camp over the last 10 s (pullcap::smoothPresent)
    std::map<uint32, std::int64_t>       deaths;          // members seen dead at camp, ms (partyLocalMs), kWipeWindowMs
    std::set<uint32>                     deadSeen;        // R21: bodies already recorded in deaths (pullcap::noteMember)
    bool                                 wiped{};         // this wipe is marked; cleared once deaths is empty and nobody in the zone is dead
    // S415 R23 (PARTY_LOCAL_FIRST): the ready check before every pull (bot_party_ready.h).
    std::map<uint32, partyready::Arrival> arrivals;      // by member id: back at camp since (watchReady)
    std::int64_t                          campAtMs{};     // the party first gathered at this camp (0: not yet)
    std::int64_t                          readySinceMs{}; // the ready hold's cap clock (0: no hold)
    bool                                  readyKneel{};   // a healer MP / tank HP hold: partyRestAsked kneels the party
    bool                                  readyCapped{};  // the cap ran out: no ready check until the next pull leaves
    std::int64_t                          readyCappedAtMs{}; // R24 audit: a capped pass lasts at most kReadyCapPassMs
    bool                                  linkSkipSaid{}; // "skips X: links" said since the last pull went out
    bool                                  aggroSkipSaid{}; // S415 R49: "skips X: aggressive Y" said since the last pull went out
    bool                                  safeSkipSaid{};  // PULLSAFE: "skips X: pullsafe ..." said since the last pull went out
    bool                                  safeRecheck{};   // WIPES74: the PULL_SAFE link scan judged this pull's target: re-run once at the opening
    bool                                  recheckAll{};    // LINK_SCAN_ALL: only that switch had it scanned
    bool                                  linkDropped{};   // LINK_SCAN_ALL: that re-run dropped the pull: the next look counts as refused
    EntityId                              linkGaveUp;      // LINK_SCAN_ALL: that target, hidden from the looks until gaveUpUntil
    pullsafe::LinkDry                     linkDry;         // LINK_SCAN_ALL: per stay, how long only its refusals were left
    // S415 R24 (PARTY_LOCAL_FIRST).
    partyready::LinkStall                 linkStall;      // the link rule's 4-min stall and lift (reset when the camp moves)
    bool                                  afterCap{};     // this pull left on a capped ready hold: no healer-dry abort
    // S415 R25 (PARTY_LOCAL_FIRST).
    std::set<uint32>                      readyWaived;    // away members the ready cap ran out on (R26: alive, bots only): not
                                                          // waited on again until they stand at camp alive (watchReady)
    std::string                           readyHoldKey;   // S415 R26: the timed hold's reason and member (a change restarts the clock)
    std::set<uint32>                      farFreeSaid;    // WALKS2 A: far members already logged as not waited on
    int                                   compCapSaid{ -1 }; // the composition cap's top last logged (-1: none in force)
    pullcap::CompStall                    compStall;      // S415 R26: the composition cap's 4-min step-up and 4 more to the short cap
    bool                                  healerSkipSaid{}; // "skips X: no healer" said since the last pull went out
    // S415 R32 (PARTY_LOCAL_FIRST): the bound on a released window (pullcap::releaseBoundOver).
    bool                                  boundSkipSaid{};  // "skips X: bounded after the lift" said since the last pull went out
    pullcap::BoundDry                     boundDry;         // only prey above the bound after a lift: the spot is dry (capSpotDry)
    preywin::CapStuck                     capStuck;         // S415 R36c: the capped pass's hard target barred since (cleared when a pull leaves)
    bool                                  boundHere{};      // S415 R33: the bound applies here (pullcap::boundApplies; pull() refreshes it)
    preywin::BelowHold                    belowHold;        // S415 R35b/c: fewer at camp than the stay's tier (preywin::belowHoldStep)
    // S415 R35c: compCapOver for this Waiting look (set at its start, cleared at its end; pullLevels uses it for this zone/camp).
    std::optional<std::optional<int>>     overLook;
    xi::ZoneId                            overZone{};
    position_t                            overCamp{};
    pullcap::TooFew                       tooFew;         // S415 R27: under kTooFewMin present at camp since (watchTooFew)
    // S415 R28 (A1, A6): set by the leader's watchTooFew, read by every too-few look.
    bool                                  leadWithPlayer{}; // the leader bot's withPlayer
    int                                   loadSize{};       // split mode: LoadPartySize() (members on every process)
    std::int64_t                          loadSizeAtMs{-1}; // when it was last read (one query per kLoadSizeMs)
    int                                   tooFewSaid{-1};   // the last too-few answer (present, or -1: may pull)
    std::int64_t                          tooFewAtMs{-1};   // when it was computed (reused for kTooFewReuseMs)
    std::int64_t                          tooFewLookMs{-1}; // the leader's last watchTooFew look
    // S415 R27 item 4 (logging only): the last hold, for the idle-party line (watchIdleParty).
    std::string                           lastWaitKey;    // the last wait key (waitSay, the gather wait "gather:k/N")
    std::int64_t                          lastWaitAtMs{}; // when it was last judged (partyLocalMs)
    std::int64_t                          nothingAtMs{};  // the puller last found nothing to pull
    // S415 R29 (6): made by autoCamp while the leader bot was on a mission trip (a pause on the way, not a camp party).
    bool                                  madeOnTrip{};
    // NO_JUGNER_PARTY_CAMPS was on when this Pull was opened: in Jugner it lasts only while its opener's reason does (a
    // real player, a trip, a farm; jugnerCampEnds). False: opened before the switch, that session finishes.
    bool                                  jugnerRule{};
    // Opened for a head-out arrival that was still short. An established camp stays false,
    // so a healer who leaves later keeps today's hold.
    bool                                  fromArrived{};
    // S415 R37: the camp-stay clock (bot_pull_clock.h). Per stay: resetStay clears it.
    pullclock::Clock                      campClock;
    bool                                  clockMarks{}; // a family mark is active for this party in this zone (set each look)
    pullclock::MoveKind                   clockKind{};  // how this camp moves (set each look)
    int                                   fullSaid{ -1 }; // R37b: the Full window state last logged (0 not Full, 1 open, 2 marked)
    int                                   fullTopSaid{ -1 }; // LINKSAFE: the top that line last said (pullsafe::windowLineDue)
    std::int64_t                          fullSaidMs{};      // LINKSAFE review fix: when that line was last said (60-s re-log limit)
    bool                                  clockOn{};      // R37c: a look has run with party-local on (pullclock::switchOnStep)
    std::int64_t                          clockLeftMs{};  // R37c: a pull left at (ms) and has not landed yet (0: none)
    // S415 R44 (PARTY_LOCAL_FIRST): a real player in the party said "pull anyway" while the composition cap held it: the
    // party is exempt again (capExempt) until this Pull ends. Party-level: resetStay keeps it.
    bool                                  playerWaived{};
    bool                                  capTold{}; // S415 R44: the cap's party chat line was said (once per Pull)
    // HUNTHELP_FIX: this camp is the player's spot. Reach is the leash, already clamped to kPullLimit.
    bool                                  followCamp{};
    float                                 followReach{};
    // CAMP_DANGER (bot_camp_danger.h): mobs this party's pulls sent out (id, ms), the last kDangerPulledMs; a
    // "more than one monster at camp" moment counts each link/add mob once (dangerCounted: id, ms, the last 10 min; cleared
    // when the camp moves, dangerCamp); looked at every 2 s.
    std::vector<std::pair<uint32, std::int64_t>> dangerPulled;
    std::vector<std::pair<uint32, std::int64_t>> dangerCounted;
    position_t                            dangerCamp{};
    std::int64_t                          dangerLookMs{};
    // Fix round item 4: deaths at this camp's zone (char id, ms, within 30 yalms of camp), for the spread wipe's spot rule.
    std::vector<std::tuple<uint32, std::int64_t, bool>> dangerDeaths;
};

// S415 R37: one reset for a camp or spot move (moveCamp and setCamp on a real move, clearCapDry when
// watchCampLevel moves the party). Every per-stay field: the camp-stay clock, the ready check's camp state (settle, cap,
// pass, waived members, kneel; arrivals are per member and kept), every stall / dry / cap-stuck / below-tier state (none steps with party-local on, cleared
// so a switch flipped mid-stay leaves nothing behind) and the once-per-pull skip lines. Party-level state is kept: the
// too-few clock (R27 break-up), deaths / wipe, the rest to full, pull costs and pace, the puller, the restriction.
void resetStay(Pull& pull)
{
    pull.campClock       = {};
    pull.clockLeftMs     = 0; // R37d
    pull.fullSaid        = -1;
    pull.fullTopSaid     = -1; // LINKSAFE
    pull.fullSaidMs      = 0;
    pull.campAtMs        = 0;
    pull.readyCapped     = false;
    pull.readyCappedAtMs = 0;
    pull.readySinceMs    = 0;
    pull.readyHoldKey.clear();
    pull.readyKneel = false;
    pull.readyWaived.clear();
    pull.farFreeSaid.clear();
    pull.shortStall = {};
    pull.compStall  = {};
    pull.linkStall  = {};
    pull.boundDry   = {};
    pull.capStuck   = {};
    pull.belowHold  = {};
    pull.shortSkipSaid  = false;
    pull.linkSkipSaid   = false;
    pull.aggroSkipSaid  = false;
    pull.safeSkipSaid   = false; // PULLSAFE
    pull.linkDropped    = false; // LINK_SCAN_ALL
    pull.linkGaveUp     = {};
    pull.linkDry        = {};
    pull.healerSkipSaid = false;
    pull.boundSkipSaid  = false;
    pull.waitSaid.clear();
}

// S415 R37d: the camp-stay clock's due, never while a pull is out (it left and has not landed or failed,
// or the puller is not Waiting): pullClockState, capSpotDry and capDryGaveUp read this.
auto clockDue(const Pull& pull) -> pullclock::Due
{
    // R37d audit: the stage alone says a pull is out (a reassigned/stopped puller leaves clockLeftMs set but is Waiting).
    return pullclock::dueNow(pull.campClock, pull.stage != Stage::Waiting);
}

// By party leader.
std::map<uint32, Pull> pulls;

// PARTY_GATHER, by party leader: when the clock started, and the last k/N said. done: the gate
// already let a pull through since this heading; later pulls at the camp do not wait.
// Stamped at every heading even with the switch off (read only when on). noteCampHeading prunes.
struct GatherClock
{
    timer::time_point since{};
    GatherSaid        said;
    bool              lateSaid{};
    bool              done{};
    int               size{}; // party size across map processes at the heading (split, switch on); 0 unknown
    timer::time_point look{}; // S415 R48: the leader's first pull look at camp since the heading (the wait runs from it)
};
// A clock this old whose leader holds no pull is dropped at the next heading.
constexpr auto kGatherClockStale = std::chrono::minutes(30);
std::map<uint32, GatherClock> gatherClocks;

// Alive, in the camp zone, within kGatherRange of the camp: membersAtCamp's test (and pullLevels' present, S415 R20).
auto standsAtCamp(const CBattleEntity* PMember, const xi::ZoneId zone, const position_t& camp) -> bool
{
    return PMember != nullptr && !PMember->isDead() && PMember->loc.zone != nullptr && PMember->getZone() == zone &&
           distance(PMember->loc.p, camp) <= kGatherRange;
}

// Members of this party standing in the camp zone within kGatherRange of the camp, alive. The leader counts.
auto membersAtCamp(const CCharEntity* PChar, const xi::ZoneId zone, const position_t& camp) -> int
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 1;
    }
    return static_cast<int>(std::ranges::count_if(PChar->PParty->members, [&](const CBattleEntity* PMember) { return standsAtCamp(PMember, zone, camp); }));
}

// Leaders camping in each zone. Rebuilt when a camp is set, moved, or dropped.
// Lookups read the live Pull, so a puller change does not rebuild this.
bool                                    pullZonesDirty = true;
std::unordered_map<uint16, std::vector<uint32>> pullLeadersByZone;

void notePullZones()
{
    pullZonesDirty = true;
}

void ensurePullZones()
{
    if (!pullZonesDirty)
    {
        return;
    }
    pullLeadersByZone.clear();
    for (const auto& [id, pull] : pulls)
    {
        pullLeadersByZone[static_cast<uint16>(pull.zone)].push_back(id);
    }
    pullZonesDirty = false;
}

// What the party told the puller to go for or leave alone, by monster name as shown ("Siege Bat"). By party leader.
struct Choice
{
    xi::ZoneId               zone{};
    std::vector<std::string> only; // empty for anything
    std::vector<std::string> avoid;
};
std::map<uint32, Choice> choices;

struct ChoiceUndo
{
    bool   pending{};
    uint32 leader{};
    bool   had{};
    Choice saved{};
};
ChoiceUndo gChoiceUndo;
uint32     gFollowPlaced{};

constexpr auto kGiveUpFor   = std::chrono::minutes(2);
constexpr auto kDropChoice  = std::chrono::minutes(2); // a pull restriction with nothing in reach is dropped
constexpr auto kNoTargetLog = std::chrono::minutes(1); // "nothing to pull" info line, per party
constexpr auto kRecallHold  = std::chrono::seconds(20); // called back: back at camp before the next pull

constexpr float kLinkRadius  = 8.0f;  // other monsters this close to a target might link
constexpr int   kWeakestGap  = -3;    // levels below levelOf(), for the usual pick
constexpr int   kFallbackGap = -9;    // and when nothing else is around
constexpr float kPullNear    = 50.0f; // how far from camp the puller looks first
constexpr float kPullLimit   = 100.0f; // and the furthest it goes, when there's nothing closer
constexpr float kCampReached = 3.0f;
constexpr auto  kSpareTime   = std::chrono::seconds(30); // on top of the running time, for a trip's time limit
constexpr float kCampDrift   = 20.0f; // the leader this far from camp pauses pulling
constexpr float kSpotCampNear = 30.0f; // a pull camp farther than this from the spot center is not that spot
constexpr uint8 kTroubleHPP  = 40;
constexpr uint8 kLeaveAtHPP  = 10; // the monster at camp this low: the next can be pulled
constexpr uint8 kTankPullHPP = 75; // the main tank's HP before another comes in on top of one
constexpr float kRunSpeed    = 5.0f; // yalms a second
constexpr float kTankGrab    = 15.0f; // the main tank takes the pulled monster once it's this close
constexpr float kPullerHome  = 8.0f;  // the puller this close to camp is back, and everyone joins in
constexpr float kOpenSeconds = 4.0f;  // opening on a monster and turning for home
constexpr float kSitSeconds  = 3.0f;  // a bot that will rest is down this soon
constexpr float kTrustQuiet  = 15.0f; // trust_controller.cpp: a trust recovers this long after its fight and the last hit on it,
constexpr float kTrustEvery  = 3.0f;  // then 5% of its max HP and MP this often

// When each trust was last seen in a fight, by entity id; the controller keeps its own time private.
std::map<uint32, timer::time_point> trustFought;
constexpr float kRegenEvery  = 3.0f;  // Regen and Refresh tick
constexpr float kWatchFight  = 6.0f;  // seconds of a fight before guessing when it ends
constexpr float kFightSpare  = 3.0f;  // the monster at camp dead this long before the next gets there

constexpr std::size_t kCostPulls   = 8;    // pulls remembered for what a pull takes
constexpr std::size_t kCostLearned = 2;    // pulls seen before going by them instead of the fixed lines
constexpr float       kSafeHPP     = 35.0f; // nobody should come out of a bad pull lower than this
constexpr float       kHealerSpare = 10.0f; // MP percent the healer has left after a bad pull
constexpr float       kLeastSpread = 3.0f; // percent: the least a bad pull is assumed to take over the usual one
constexpr uint8       kRestMPP       = 60; // MP a pull waits on for someone who will not kneel, until costs are learned
constexpr uint8       kHealerPullMPP = 85; // and for the healer, until then
constexpr uint8       kNukerPullMPP  = 30; // a BLM's MP at most: it holds nukes while the tank builds hate and rests mid-fight below this

auto leaderOfParty(const CCharEntity* PChar) -> CBattleEntity*
{
    return PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
}

auto pullFor(const CCharEntity* PChar) -> Pull*
{
    auto* PLeader = leaderOfParty(PChar);
    if (PLeader == nullptr)
    {
        return nullptr;
    }
    const auto it = pulls.find(PLeader->id);
    return it != pulls.end() ? &it->second : nullptr;
}

auto inPartyOf(const CCharEntity* PChar, const CBattleEntity* PEntity) -> bool
{
    return PEntity != nullptr && PChar->PParty != nullptr && std::ranges::contains(withTrusts(PChar), PEntity);
}

// Monsters on the party right now, leaving out the one being pulled.
auto partyMobs(CCharEntity* PChar) -> std::vector<CMobEntity*>
{
    std::vector<CMobEntity*> mobs;
    snapshotHot(PChar->loc.zone, 
        [&](CMobEntity* PMob)
        {
            if (PMob->isAlive() && PMob->PAI->IsEngaged() && inPartyOf(PChar, PMob->GetBattleTarget()) && !beingPulled(PChar, PMob))
            {
                mobs.push_back(PMob);
            }
        });
    return mobs;
}

// Seconds from leaving camp until the monster is at camp, by distance: out to opening range, the opener, and back.
auto tripSeconds(CCharEntity* PChar, const Pull& pull, const CMobEntity* PMob) -> float
{
    const float range = pullRange(PChar);
    const float reach = range > 0.0f ? range : 3.0f;
    return 2.0f * std::max(0.0f, distance(pull.camp, PMob->loc.p) - reach) / kRunSpeed + kOpenSeconds;
}

// The out-of-fight kneel in rest() (wantsRest): at or below REST_MP_PCT, or below the HP line, on the same terms,
// including when nobody else in the party can cure them. Casters sit for that MP without waiting out TP.
auto willRest(const CBattleEntity* PMember) -> bool
{
    return isPoolChar(PMember->id) && wantsRest(PMember);
}

struct Outlook
{
    int32 hp{};
    int32 mp{};
};

// HP and MP a member should have in `seconds`, the first `fighting` of them still in the fight at camp: Regen and Refresh
// throughout, and /heal ticks (as scripts/effects/healing.lua gives them) for anyone resting or about to. The puller runs.
auto outlook(const CBattleEntity* PMember, const bool puller, const float fighting, const float seconds, const timer::time_point tick) -> Outlook
{
    Outlook    ahead{ PMember->health.hp, PMember->health.mp };
    const auto regenTicks = static_cast<int32>(seconds / kRegenEvery);
    ahead.hp += std::max(PMember->getMod(xi::Mod::REGEN) - PMember->getMod(xi::Mod::REGEN_DOWN), 0) * regenTicks;
    ahead.mp += std::max(PMember->getMod(xi::Mod::REFRESH) - PMember->getMod(xi::Mod::REFRESH_DOWN), 0) * regenTicks;

    // When it sat down, in seconds from now, and the ticks it has had.
    std::optional<float> sat;
    int                  ticked   = 0;
    const auto*          PResting = PMember->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::Healing);
    if (PResting != nullptr && fighting <= 0.0f)
    {
        sat    = -std::chrono::duration<float>(tick - PResting->GetStartTime()).count();
        ticked = PResting->GetElapsedTickCount();
    }
    else if (!puller && willRest(PMember))
    {
        sat = fighting + kSitSeconds;
    }

    if (PMember->objtype == TYPE_TRUST)
    {
        // Seconds from now until it's out of the fight; a trust that has been out of one is already recovering.
        float quiet = fighting;
        if (fighting <= 0.0f && !PMember->PAI->IsEngaged())
        {
            const auto it = trustFought.find(PMember->id);
            const auto at = std::max(PMember->LastAttacked, it != trustFought.end() ? it->second : timer::time_point{});
            quiet         = -std::chrono::duration<float>(tick - at).count();
        }
        const float from  = quiet + kTrustQuiet;
        const int   ticks = from < 0.0f ? static_cast<int>(seconds / kTrustEvery) : seconds >= from ? 1 + static_cast<int>((seconds - from) / kTrustEvery) : 0;
        ahead.hp          = std::min(ahead.hp + ticks * PMember->GetMaxHP() / 20, PMember->GetMaxHP());
        ahead.mp          = std::min(ahead.mp + ticks * PMember->GetMaxMP() / 20, PMember->GetMaxMP());
        return ahead;
    }

    const float every  = std::max<float>(1.0f, settings::get<uint8>("map.HEALING_TICK_DELAY"));
    const bool  signet = signetWorks(PMember);
    for (int n = ticked + 1; sat && *sat + n * every <= seconds; ++n)
    {
        if (n < 2)
        {
            continue; // the first tick heals nothing
        }
        ahead.hp += (signet ? 10 + 3 * (PMember->GetMLevel() / 10) + (n - 2) * (1 + PMember->GetMaxHP() / 300) : 10 + (n - 2)) + PMember->getMod(xi::Mod::HPHEAL);
        ahead.mp += 12 + (n - 2) * (1 + PMember->getMod(xi::Mod::CLEAR_MIND)) + PMember->getMod(xi::Mod::MPHEAL);
    }
    ahead.hp = std::min(ahead.hp, PMember->GetMaxHP());
    ahead.mp = std::min(ahead.mp, PMember->GetMaxMP());
    return ahead;
}

// The cheapest Cure the healer has the MP for that heals `missing`: amount and MP cost, { 0, 0 } for none. Amounts as
// heal() in bot_combat.cpp reckons them.
auto cureFor(CBattleEntity* PHealer, const int32 missing, const int32 mp) -> std::pair<int32, int32>
{
    static constexpr std::array<std::pair<xi::Spell, int32>, 4> cures = { { { xi::Spell::Cure, 40 }, { xi::Spell::CureIi, 100 }, { xi::Spell::CureIii, 220 }, { xi::Spell::CureIv, 450 } } };

    for (const auto& [id, amount] : cures)
    {
        const auto* PSpell = spell::GetSpell(id);
        if (PSpell != nullptr && spell::CanUseSpell(PHealer, id) && mp >= PSpell->getMPCost() && amount >= missing)
        {
            return { amount, PSpell->getMPCost() };
        }
    }
    return {};
}

// Seconds until the monster the party is on goes down, from how fast it has been dropping; nothing until that shows.
auto killSeconds(Pull& pull, const CMobEntity* PMob, const timer::time_point tick) -> std::optional<float>
{
    if (pull.fightMob != EntityId(PMob))
    {
        pull.fightMob     = EntityId(PMob);
        pull.fightSeenAt  = tick;
        pull.fightSeenHPP = PMob->GetHPP();
        return std::nullopt;
    }
    const float watched = std::chrono::duration<float>(tick - pull.fightSeenAt).count();
    const int   dropped = pull.fightSeenHPP - PMob->GetHPP();
    if (watched < kWatchFight || dropped < 5)
    {
        return std::nullopt;
    }
    return PMob->GetHPP() * watched / static_cast<float>(dropped);
}

auto percent(const int32 value, const int32 max) -> int32
{
    return max > 0 ? value * 100 / max : 100;
}

// A bad pull's worth from the remembered ones: the mean plus one standard deviation.
auto badPull(const std::vector<float>& taken) -> float
{
    const float mean = std::accumulate(taken.begin(), taken.end(), 0.0f) / static_cast<float>(taken.size());
    float       var  = 0.0f;
    for (const float x : taken)
    {
        var += (x - mean) * (x - mean);
    }
    return mean + std::max(kLeastSpread, std::sqrt(var / static_cast<float>(taken.size())));
}

struct Needs
{
    int32 hp{}; // percent of max, when a pull reaches camp
    int32 mp{};
    bool  learned{};
};

// What a member should have when a pull gets to camp: HP to come through a bad pull above kSafeHPP; MP for a bad pull
// for the healer (plus a reserve) and the tank, for a usual one for anyone else, and for a BLM no more than
// kNukerPullMPP. The fixed lines until it has seen a couple of pulls.
// REST_MP_PCT only decides who kneels (willRest). A member who is kneeling, or who will, is going to full while the
// party is out of a fight, so the pull waits for that. During a fight a magic user's sit ends at REST_FIGHT_STAND_PCT,
// and the wait stops there. Anyone who will not kneel is not held to a line above the MP they already have: they will
// not sit to reach the old 60 or 85, and that wait would never end.
auto needsOf(const Pull& pull, const CBattleEntity* PMember, const bool healer, const bool tank, const float fighting = 0.0f) -> Needs
{
    const bool nuker = PMember->GetMJob() == xi::Job::BLM && !healer && !tank;
    const auto it    = pull.costs.find(PMember->id);
    const bool learned = it != pull.costs.end() && it->second.hp.size() >= kCostLearned;
    int32      mp      = healer ? kHealerPullMPP : nuker ? kNukerPullMPP : kRestMPP;
    if (learned)
    {
        const auto& cost  = it->second;
        const float usual = std::accumulate(cost.mp.begin(), cost.mp.end(), 0.0f) / static_cast<float>(cost.mp.size());
        const float want  = healer ? badPull(cost.mp) + kHealerSpare : tank ? badPull(cost.mp) : nuker ? std::min<float>(usual, kNukerPullMPP) : usual;
        mp                = std::clamp(static_cast<int32>(std::ceil(want)), 0, 100);
    }

    const bool restingNow = PMember->StatusEffectContainer != nullptr && PMember->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    const auto job        = PMember->GetMJob();
    const bool fightSits  = (isCaster(job) || job == xi::Job::RDM) && PMember->PPet == nullptr && PMember->GetMaxMP() > 0;
    const auto have       = static_cast<int32>(PMember->GetMPP());
    if (fighting > 0.0f && restingNow && fightSits)
    {
        // In-fight sit ends at the stand line. Past that they are up, so a wait for full would not arrive.
        mp = std::min(mp, static_cast<int32>(restFightStandPct()));
    }
    else if (restingNow || willRest(PMember))
    {
        // Out of a fight the sit stays down until both bars are full. outlook() counts the ticks; the puller has none, so they finish first.
        mp = 100;
    }
    else if (have < mp)
    {
        mp = have;
    }

    const auto hp = learned ? std::clamp(static_cast<int32>(std::ceil(kSafeHPP + badPull(it->second.hp))), 0, 100) : tank ? kTankPullHPP : kRestHPP;
    return { hp, mp, learned };
}

void remember(std::vector<float>& taken, const float value)
{
    taken.push_back(value);
    if (taken.size() > kCostPulls)
    {
        taken.erase(taken.begin());
    }
}

// What this pull took out of each member, kept with the last few. One whose monster never reached the party doesn't count.
// S415 R22: leaving: called by startSample as the next pull goes out. A heavy verdict then waits for the next Waiting
// (restPending), so the party does not kneel with a monster on its way.
void endSample(CCharEntity* PChar, Pull& pull, const bool leaving = false)
{
    if (pull.sampled)
    {
        auto*                    PHealer = partyHealer(PChar);
        auto*                    PTank   = mainTank(PChar);
        std::vector<std::string> parts;
        std::vector<int>         lowPct; // S415 R19: each member's lowest HP this pull, percent (0 dead)
        std::vector<std::string> hurt;
        for (const auto* PMember : withTrusts(PChar))
        {
            const auto it = pull.sampling.find(PMember->id);
            if (it == pull.sampling.end())
            {
                continue;
            }
            const auto& seen = it->second;
            const int   low  = PMember->isDead() ? 0 : std::clamp(static_cast<int>(percent(seen.lowHP, PMember->GetMaxHP())), 0, 100);
            lowPct.push_back(low);
            if (low < pullcap::kHeavyHPP)
            {
                hurt.push_back(fmt::format("{} {}", memberName(PMember), low == 0 ? std::string("dead") : fmt::format("at {}%", low)));
            }
            const float hp   = 100.0f * static_cast<float>(std::max(0, seen.hp - seen.lowHP)) / static_cast<float>(std::max(1, PMember->GetMaxHP()));
            const float mp   = PMember->GetMaxMP() > 0 ? 100.0f * static_cast<float>(std::max(0, seen.mp - seen.lowMP)) / static_cast<float>(PMember->GetMaxMP()) : 0.0f;
            auto&       cost = pull.costs[PMember->id];
            remember(cost.hp, hp);
            remember(cost.mp, mp);
            const auto need = needsOf(pull, PMember, PMember == PHealer, PMember == PTank);
            parts.push_back(fmt::format("{} -{:.0f}% HP -{:.0f}% MP (next needs {}% HP{})", memberName(PMember), hp, mp, need.hp,
                                        PMember->GetMaxMP() > 0 ? fmt::format(", {}% MP", need.mp) : std::string()));
        }
        ShowInfoFmt("bots: what the pull took: {}", fmt::join(parts, "; "));
        // S415 R19 (PARTY_LOCAL_FIRST): a pull that put someone under 25% (or two down) has the party rest to full.
        if (partyLocalFirstOn() && !pull.restFull && pullcap::heavyPull(lowPct) && leaving)
        {
            pull.restPending     = true;
            pull.restPendingHurt = fmt::format("{}", fmt::join(hurt, ", "));
        }
        else if (partyLocalFirstOn() && !pull.restFull && pullcap::heavyPull(lowPct))
        {
            pull.restFull    = true;
            pull.restSinceMs = 0; // S415 R20: the cap clock starts when waitingOn first judges the rest
            const auto* PLead = leaderOfParty(PChar);
            ShowInfoFmt("bots: {}'s party rests to full before the next pull ({})", PLead != nullptr ? PLead->getName() : PChar->getName(),
                        fmt::join(hurt, ", "));
        }
    }
    pull.sampling.clear();
    pull.sampled = false;
}

// When the member's Convert recast started; nothing while it isn't recasting.
auto convertedAt(const CBattleEntity* PMember) -> timer::time_point
{
    const auto* PConvert = ability::GetAbility(ABILITY_CONVERT);
    const auto* recast   = PConvert != nullptr ? PMember->PRecastContainer->GetRecast(xi::RecastType::Ability, PConvert->getRecastId()) : nullptr;
    return recast != nullptr ? recast->TimeStamp : timer::time_point{};
}

// The party as the pull leaves camp; the one before, if its fight is still going, is counted now.
void startSample(CCharEntity* PChar, Pull& pull)
{
    endSample(PChar, pull, true);
    for (const auto* PMember : withTrusts(PChar))
    {
        const auto hp              = PMember->health.hp;
        const auto mp              = PMember->health.mp;
        pull.sampling[PMember->id] = { .hp = hp, .mp = mp, .lowHP = hp, .lowMP = mp, .lastHP = hp, .lastMP = mp, .converted = convertedAt(PMember) };
    }
}

// S415 R23: a member whose job casts Cure (WHM, RDM, SCH, PLD) and has MP, or the party's healer.
auto castsCure(const CBattleEntity* PMember, const CBattleEntity* PHealer) -> bool
{
    if (PMember == nullptr || PMember->GetMaxMP() <= 0)
    {
        return false;
    }
    const auto job = PMember->GetMJob();
    return PMember == PHealer || job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH || job == xi::Job::PLD;
}

// S415 R23: MP for the cheapest Cure this member can cast; 0 when it has none.
auto cheapestCureCost(CBattleEntity* PHealer) -> int32
{
    int32 best = 0;
    for (const auto id : { xi::Spell::Cure, xi::Spell::CureIi, xi::Spell::CureIii, xi::Spell::CureIv })
    {
        const auto* PSpell = spell::GetSpell(id);
        if (PSpell != nullptr && spell::CanUseSpell(PHealer, id))
        {
            const auto cost = static_cast<int32>(PSpell->getMPCost());
            best            = best == 0 ? cost : std::min(best, cost);
        }
    }
    return best;
}

// S415 R23 (PARTY_LOCAL_FIRST): a healer at camp has run dry (bot_party_ready.h healerDry): the pull on its way out
// comes back, and the ready check holds the next one. Returns that healer.
// S415 R24: only a healer that can rest counts (alive in the camp zone, within kKneelSpread of camp: where it kneels);
// the caller skips this on the first pull after a capped ready hold (Pull::afterCap).
auto healerDryAtCamp(CCharEntity* PChar, const Pull& pull) -> const CBattleEntity*
{
    auto* PHealer = partyHealer(PChar);
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember == PChar || !castsCure(PMember, PHealer))
        {
            continue;
        }
        const bool canRest = standsAtCamp(PMember, pull.zone, pull.camp) && distance(PMember->loc.p, pull.camp) <= partyready::kKneelSpread;
        if (partyready::dryAborts(pull.afterCap, canRest, partyready::healerDry(PMember->GetMPP(), PMember->health.mp, cheapestCureCost(PMember))))
        {
            return PMember;
        }
    }
    return nullptr;
}

auto tooFewAtCamp(const CCharEntity* PChar, Pull& pull, timer::time_point tick) -> int;

// S415 R36b (PARTY_LOCAL_FIRST): the lowest MP% of the party's healers alive in the camp zone (the ready check's
// healers: castsCure, with an MP pool); 100 with none. The capped ready pass's hard-floor test (capPassSoftOnly).
// S415 R36c: healers that can rest only: pool bots. Trusts and real players are left out, and a party with a real
// player gets 100 (exempt, as rangeHolds / R26).
// S415 R37d: lowest (optional): that healer (nullptr with none).
auto lowestHealerMPP(CCharEntity* PChar, const Pull& pull, const CBattleEntity** lowest = nullptr) -> int
{
    if (lowest != nullptr)
    {
        *lowest = nullptr;
    }
    if (PChar->PParty == nullptr || partyHasRealPlayer(PChar->PParty))
    {
        return 100;
    }
    auto* PHealer = partyHealer(PChar);
    int   low     = 100;
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id) || PMember->isDead() || PMember->loc.zone == nullptr ||
            PMember->getZone() != pull.zone || PMember->GetMaxMP() == 0 || !castsCure(PMember, PHealer))
        {
            continue;
        }
        if (static_cast<int>(PMember->GetMPP()) < low)
        {
            low = static_cast<int>(PMember->GetMPP());
            if (lowest != nullptr)
            {
                *lowest = PMember;
            }
        }
    }
    return low;
}

// What the puller waits on before going out: a key (each reason is said once) and the party line, or an empty key when
// it's ready. Judged the way a puller times it: on where the party will be when a monster `trip` seconds out gets to
// camp. The fight at camp will be over, resting and Refresh go on meanwhile, the healer tops up anyone a Cure short,
// and the main tank needs no more than one of its biggest. A fight with no end in sight has a key but no line.
// S415 R36: healerFloor: the ready check's healer MP floor for the pull it would let go (partyready::healerFloorFor).
// S415 R44: compOver (this look's composition cap; set: no healer or only low ones) waits out every monster on the party
// at camp before the next pull leaves: no chain pull (partycomp::chainHolds).
auto waitingOn(CCharEntity* PChar, Pull& pull, const float trip, const timer::time_point tick, const int healerFloor = partyready::kHealerFloorMPP,
               const std::optional<int> compOver = std::nullopt, const SoloCon hardNext = SoloCon::TooWeak) -> std::pair<std::string, std::string>
{
    const auto members = withTrusts(PChar);
    for (const auto* PMember : members)
    {
        if (PMember->objtype == TYPE_TRUST && PMember->PAI->IsEngaged())
        {
            trustFought[PMember->id] = tick;
        }
    }

    const auto mobs = partyMobs(PChar);
    if (mobs.size() > 1)
    {
        return { "fight", "Waiting: the party has more than one monster on it." };
    }
    // S415 R44b: only monsters at camp hold it (a far add on a straggler neither holds nor pauses the camp clock).
    // WIPEFIX (PULL_SAFE): hardNext is the next target's con when the rule applies (TooWeak: it does not); a VT+ target
    // waits out the monsters at camp the same way (pullsafe::hardChainHolds).
    const bool hardChainOn = hardNext >= SoloCon::VeryTough;
    if (!partycomp::chainPullOk(compOver) || hardChainOn)
    {
        const auto near = static_cast<int>(std::ranges::count_if(mobs, [&](const CMobEntity* PMob) { return standsAtCamp(PMob, pull.zone, pull.camp); }));
        if (partycomp::chainHolds(compOver, near) || pullsafe::hardChainHolds(hardChainOn, hardNext, near))
        {
            return { "busy", {} };
        }
    }
    float fighting = 0.0f;
    if (mobs.size() == 1 && mobs.front()->GetHPP() > kLeaveAtHPP)
    {
        const auto left = killSeconds(pull, mobs.front(), tick);
        if (!left || *left + kFightSpare > trip)
        {
            return { "busy", {} };
        }
        fighting = *left;
    }
    auto* PTank   = mainTank(PChar);
    auto* PHealer = partyHealer(PChar);
    if (const auto need = PTank != nullptr ? needsOf(pull, PTank, PTank == PHealer, true).hp : 0; !mobs.empty() && PTank != nullptr && PTank->GetHPP() < need)
    {
        return { fmt::format("tank:{}", PTank->getName()),
                 fmt::format("Waiting on {}'s HP ({}%, needs {}%) before pulling another.", memberName(PTank), PTank->GetHPP(), need) };
    }

    // S415 R27 (PARTY_LOCAL_FIRST): fewer than 3 present at camp (the short cap's count; trusts count): no pull. Nothing
    // releases this (not the short cap's lift, the composition escape or the ready cap); the ready clock starts over
    // once enough are here. After 10 min the leader breaks the party up (watchTooFew).
    if (const int few = tooFewAtCamp(PChar, pull, tick); few >= 0)
    {
        pull.readySinceMs = 0;
        pull.readyHoldKey.clear();
        pull.readyKneel = false;
        return { fmt::format("toofew:{}", few), fmt::format("Not pulling: too few here ({}), need {} at camp.", few, pullcap::kTooFewMin) };
    }

    struct Member
    {
        CBattleEntity* who{};
        Outlook        ahead;
        Needs          need;
    };
    // S415 R23/R24: the ready cap ran out. Every member still held is settled, the new camp counts as settled, and no
    // ready check runs for kReadyCapPassMs (or until the next pull leaves).
    const auto capReady = [&](const std::int64_t now, const std::string& what)
    {
        const auto* PLead = leaderOfParty(PChar);
        ShowInfoFmt("bots: {}'s party stops the ready check (cap) after {} s ({})", PLead != nullptr ? PLead->getName() : PChar->getName(),
                    (now - pull.readySinceMs) / 1000, what);
        pull.readyCapped     = true;
        pull.readyCappedAtMs = now;
        pull.readyKneel      = false;
        pull.readySinceMs    = 0;
        for (auto& [id, arrival] : pull.arrivals)
        {
            if (arrival.away || partyready::settleLeft(arrival, now) > 0)
            {
                partyready::settleNow(arrival, now);
            }
        }
        if (pull.campAtMs == 0 || partyready::campLeft(pull.campAtMs, now) > 0)
        {
            pull.campAtMs = now - partyready::kNewCampSettleMs;
        }
    };

    // S415 R25 (PARTY_LOCAL_FIRST): an away member (another zone) runs the same 5-minute cap clock as the ready check
    // below (Olympe waited 870 s on "Waiting for Gumgar to get here"). At the cap the away members are waived
    // (Pull::readyWaived): not waited on again until they stand at camp alive and unweakened (watchReady).
    // S415 R26: only an away member that is ALIVE and a bot, in a party with no real player (memberHoldCapped). A dead
    // member (a dead healer) and a weakened one (the puller) are waited on as before R25, untimed and never waived; a
    // party with a real player waits on its absent and dead members as before R25. Each timed hold has its own clock
    // (readyHoldStep's key: reason and member).
    const bool readyOn      = partyLocalFirstOn();
    const auto readyNow     = partyLocalMs(tick);
    const bool realInParty  = readyOn && partyHasRealPlayer(PChar->PParty);
    bool       cappedNow    = false;
    // WALKS2 A: who stands at camp, counted once per look and only when a far member is met.
    const bool farOn        = readyOn;
    int        farAtCamp    = -1;
    bool       farHealer    = false;
    // The same bar as farMemberFree, and only for the pull this arrival opened.
    // An established camp (fromArrived false), an ordered camp and a mission pull keep today's hold.
    // The count is party members at the spot (HP at least 70), not farFree's pool-only count, and it is
    // not written into farAtCamp (that sentinel is farFree's).
    const int   partySize   = PChar->PParty != nullptr ? static_cast<int>(PChar->PParty->members.size()) : 1;
    const bool  playerParty = PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty);
    const auto* arrivedRec  = recruitFor(PChar);
    const bool  arrivedState = pull.fromArrived && arrived::postArrival(arrivedRec != nullptr && arrivedRec->atCamp,
                                                                         arrivedRec != nullptr && arrivedRec->farm,
                                                                         arrivedRec != nullptr && arrivedRec->campAvg > 0, pull.ordered, pull.madeOnTrip,
                                                                         playerParty);
    int         arrivedHere = -1;
    bool        arrivedHealer = false;
    const auto  arrivedSkip = [&](const bool otherZone) -> bool
    {
        if (!otherZone || !arrivedState)
        {
            return false;
        }
        if (arrivedHere < 0)
        {
            const auto spot = arrivedSpot(PChar, pull.camp);
            arrivedHere     = spot.count;
            arrivedHealer   = spot.healer;
        }
        return arrived::skipFarHold(true, false, true, partySize, arrivedHere, arrivedHealer);
    };
    const auto farFree      = [&](const partyready::MemberHold kind, const bool capped) -> bool
    {
        if (!farOn || kind != partyready::MemberHold::Away || !capped)
        {
            return false;
        }
        if (farAtCamp < 0)
        {
            farAtCamp = 0;
            for (const auto* POne : members)
            {
                // Fix round: bots at camp only (no trust), and a real healer among them (not a PLD alone).
                if (!partyready::farCounts(standsAtCamp(POne, pull.zone, pull.camp), POne->objtype == TYPE_PC && isPoolChar(POne->id)))
                {
                    continue;
                }
                ++farAtCamp;
                const auto job = POne->GetMJob();
                farHealer      = farHealer || partyready::farHealerCounts(POne == PHealer, job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH,
                                                                          POne->GetMaxMP() > 0);
            }
        }
        return partyready::farMemberFree(true, kind, capped, farAtCamp, farHealer);
    };
    const auto farSay = [&](const CBattleEntity* PFar, const std::string& name, const char* state, const int atCamp)
    {
        if (pull.farFreeSaid.insert(PFar->id).second)
        {
            const auto* PLead = leaderOfParty(PChar);
            ShowInfoFmt("bots: {}'s party does not wait for {} ({}zone {}, {} at camp): it joins on arrival", PLead != nullptr ? PLead->getName() : PChar->getName(),
                        name, state, static_cast<uint16>(PFar->getZone()), atCamp);
        }
    };
    std::vector<Member> party;
    for (auto* PMember : members)
    {
        const auto name = memberName(PMember);
        std::pair<std::string, std::string> hold;
        auto                                kind = partyready::MemberHold::Dead;
        if (PMember->isDead())
        {
            // Fix round: dead in another zone, a bot of a bot party: not waited on (farDeadFree).
            if (farOn && PMember->getZone() != PChar->getZone())
            {
                const bool realDead = PMember->objtype == TYPE_PC && !isPoolChar(PMember->id);
                if (farFree(partyready::MemberHold::Away, partyready::memberHoldCapped(partyready::MemberHold::Away, realInParty, realDead)))
                {
                    farSay(PMember, name, "down, ", farAtCamp);
                    continue;
                }
            }
            // The healer bar, only for this arrival's pull. A null zone is not "another zone",
            // and the count is not written into farAtCamp.
            if (PMember->loc.zone != nullptr && PMember->getZone() != PChar->getZone() && arrivedSkip(true))
            {
                farSay(PMember, name, "down, ", arrivedHere);
                continue;
            }
            hold = { fmt::format("dead:{}", name), fmt::format("Waiting: {} is down.", name) };
        }
        else if (PMember->getZone() != PChar->getZone())
        {
            // A follow camp sits on the player. A leader who is standing in another zone does not stall it.
            // A zoning member (no zone) still counts as away. Switch off is the old getZone() compare only.
            const auto* PLead = leaderOfParty(PChar);
            const bool  zoning = zoningMemberIsAway(huntHelpFixOn(), PMember->loc.zone != nullptr);
            if (!zoning && followLeaderSkipsAway(huntHelpFixOn(), pull.followCamp, PMember->loc.zone != nullptr, PChar->loc.zone != nullptr, PLead == PMember))
            {
                continue;
            }
            hold = { fmt::format("away:{}", name), fmt::format("Waiting for {} to get here.", name) };
            kind = partyready::MemberHold::Away;
        }
        else if (PMember->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Weakness))
        {
            hold = { fmt::format("weak:{}", name), fmt::format("Waiting for {}'s weakness to wear off.", name) };
            kind = partyready::MemberHold::Weak;
        }
        if (!hold.first.empty())
        {
            const bool realMember = PMember->objtype == TYPE_PC && !isPoolChar(PMember->id);
            // Zoning (no zone): the old away hold. Not an arrival skip, and not farFree's count.
            if (PMember->loc.zone != nullptr && arrivedSkip(kind == partyready::MemberHold::Away))
            {
                farSay(PMember, name, "", arrivedHere);
                continue;
            }
            if (!readyOn || !partyready::memberHoldCapped(kind, realInParty, realMember))
            {
                // Untimed: the next timed hold starts its own clock.
                pull.readySinceMs = 0;
                pull.readyHoldKey.clear();
                return hold;
            }
            if (farFree(kind, true))
            {
                farSay(PMember, name, "", farAtCamp);
                continue;
            }
            if (pull.readyWaived.contains(PMember->id))
            {
                continue;
            }
            if (!cappedNow)
            {
                if (!partyready::readyHoldStep(pull.readySinceMs, pull.readyHoldKey, hold.first, readyNow))
                {
                    return hold;
                }
                capReady(readyNow, fmt::format("{}: away", name));
                cappedNow = true;
            }
            pull.readyWaived.insert(PMember->id);
            continue;
        }
        party.push_back({ PMember, outlook(PMember, PMember == PChar, fighting, trip, tick),
                          needsOf(pull, PMember, PMember == PHealer, PMember == PTank, fighting) });
    }

    // S415 R19 (PARTY_LOCAL_FIRST): after a heavy pull everyone here rests to full (partyRestAsked kneels them), at
    // most pullcap::kRestCapMs. A mage with nothing to cast is full on HP, as rest() stands it.
    // S415 R20: the switch turned off mid-rest ends it (partyRestAsked no longer kneels anyone).
    if (pull.restFull && !partyLocalFirstOn())
    {
        pull.restFull    = false;
        pull.restSinceMs = 0;
    }
    // S415 R22: a heavy pull judged as the next pull left (overlapping pulls) rests the party now, back at Waiting.
    if (pull.restPending)
    {
        pull.restPending = false;
        if (partyLocalFirstOn() && !pull.restFull)
        {
            pull.restFull     = true;
            pull.restSinceMs  = 0;
            const auto* PLead = leaderOfParty(PChar);
            ShowInfoFmt("bots: {}'s party rests to full before the next pull ({})", PLead != nullptr ? PLead->getName() : PChar->getName(),
                        pull.restPendingHurt);
        }
        pull.restPendingHurt.clear();
    }
    if (pull.restFull)
    {
        const bool allFull = std::ranges::all_of(party,
                                                 [](const Member& m)
                                                 {
                                                     const auto* PBot      = dynamic_cast<const CCharEntity*>(m.who);
                                                     const bool  spellless = PBot != nullptr && spelllessMelee(PBot);
                                                     return m.who->GetHPP() >= 100 && (spellless || m.who->GetMaxMP() == 0 || m.who->GetMPP() >= 100);
                                                 });
        // S415 R20: the 5-minute cap runs from here, not from the pull's end (time dead or weak is not rest time).
        const auto now   = partyLocalMs(tick);
        pull.restSinceMs = pullcap::restClock(pull.restSinceMs, now);
        const auto since = pull.restSinceMs;
        if (!pullcap::restOver(allFull, since, now))
        {
            return { "rest full", "Resting up to full after that one before pulling again." };
        }
        pull.restFull     = false;
        pull.restSinceMs  = 0;
        const auto* PLead = leaderOfParty(PChar);
        ShowInfoFmt("bots: {}'s party {} after {} s", PLead != nullptr ? PLead->getName() : PChar->getName(),
                    allFull ? "is rested to full" : "stops the party rest (cap)", (now - since) / 1000);
    }

    // S415 R23 (PARTY_LOCAL_FIRST): the ready check before EVERY pull, on the bars as they are now (bot_party_ready.h):
    // healers at kHealerFloorMPP, the main tank at kTankFloorHPP, nobody just back at camp (kSettleMs), a new camp
    // settled (kNewCampSettleMs). An MP/HP hold kneels the party (partyRestAsked). Capped at kReadyCapMs; once capped,
    // no ready check until the next pull leaves.
    // R24 audit: the cap's pass is short: later fights at camp must not leave a dry healer unchecked.
    if (partyready::capPassOver(pull.readyCapped, pull.readyCappedAtMs, partyLocalMs(tick)))
    {
        pull.readyCapped = false;
    }
    if (partyLocalFirstOn() && !pull.readyCapped)
    {
        const auto                           now = partyLocalMs(tick);
        std::vector<partyready::ReadyMember> ready;
        ready.reserve(party.size());
        for (const auto& m : party)
        {
            partyready::ReadyMember r;
            r.name        = memberName(m.who);
            r.healer      = castsCure(m.who, PHealer);
            r.tank        = m.who == PTank;
            r.hpp         = m.who->GetHPP();
            r.mpp         = m.who->GetMPP();
            r.hasMP       = m.who->GetMaxMP() > 0;
            const auto it = pull.arrivals.find(m.who->id);
            r.settle      = it != pull.arrivals.end() ? partyready::settleLeft(it->second, now) : 0;
            // S415 R36: a healer's range to the camp anchor (Thaddeus was out of range when Enoch's party wiped). The
            // puller is judged by the pull itself (it leaves camp on every pull), so it is never held here.
            // S415 R36b: never a real player, nor anyone in a party with a real player (as memberHoldCapped, R26).
            const bool realMember = m.who->objtype == TYPE_PC && !isPoolChar(m.who->id);
            r.atCamp = !partyready::rangeHolds(r.healer, m.who == PChar, realInParty, realMember) || standsAtCamp(m.who, pull.zone, pull.camp);
            ready.push_back(std::move(r));
        }
        const auto verdict = partyready::readyCheck(ready, partyready::campLeft(pull.campAtMs, now), healerFloor);
        if (verdict.hold == partyready::Hold::None)
        {
            pull.readySinceMs = 0;
            pull.readyHoldKey.clear();
            pull.readyKneel   = false;
        }
        else
        {
            // S415 R26: only soft holds are timed, each with its own clock (reason and member: readyHoldStep's key).
            const bool soft = partyready::softHold(verdict.hold);
            const auto key  = fmt::format("{}:{}", static_cast<int>(verdict.hold),
                                          verdict.hold == partyready::Hold::NewCamp ? std::string() : ready[verdict.who].name);
            if (!soft)
            {
                pull.readySinceMs = 0;
                pull.readyHoldKey.clear();
            }
            if (soft && partyready::readyHoldStep(pull.readySinceMs, pull.readyHoldKey, key, now))
            {
                capReady(now, verdict.hold == partyready::Hold::NewCamp ? std::string("new camp") : ready[verdict.who].name);
            }
            else
            {
                pull.readyKneel  = partyready::kneels(verdict.hold);
                const std::string who  = verdict.hold == partyready::Hold::NewCamp ? std::string() : ready[verdict.who].name;
                const auto        secs = (verdict.left + 999) / 1000;
                switch (verdict.hold)
                {
                    case partyready::Hold::Dead:
                        return { fmt::format("dead:{}", who), fmt::format("Waiting: {} is down.", who) };
                    case partyready::Hold::Weak:
                        return { fmt::format("weak:{}", who), fmt::format("Waiting for {}'s weakness to wear off.", who) };
                    case partyready::Hold::NewCamp:
                        return { "ready:camp", fmt::format("New camp: settling in for {}s before the first pull.", secs) };
                    case partyready::Hold::NotAtCamp:
                        return { fmt::format("ready:far:{}", who), fmt::format("Waiting for {} to get back to camp.", who) };
                    case partyready::Hold::Settling:
                        return { fmt::format("ready:settle:{}", who), fmt::format("{} just got to camp; settling {}s before pulling.", who, secs) };
                    case partyready::Hold::HealerMP:
                        return { fmt::format("ready:mp:{}", who), fmt::format("{} at {}% MP before pulling.", who, verdict.value) };
                    case partyready::Hold::TankHP:
                        return { fmt::format("ready:hp:{}", who), fmt::format("{} at {}% HP before pulling.", who, verdict.value) };
                    case partyready::Hold::None:
                        break;
                }
            }
        }
    }

    const auto healer = std::ranges::find(party, PHealer, &Member::who);
    int32      spare  = healer != party.end() ? healer->ahead.mp : 0; // the healer's MP, less the cures it'll cast
    const auto later  = [&](const int32 now, const int32 then)
    { return trip > 0.0f && then != now ? fmt::format("{}% now, {}% when a pull gets here", now, then) : fmt::format("{}%", now); };

    // Anyone short of what a pull needs gets a Cure up to it, if the healer has one.
    for (const auto& [PMember, ahead, need] : party)
    {
        const auto name    = memberName(PMember);
        const auto maxHP   = PMember->GetMaxHP();
        const auto missing = maxHP * need.hp / 100 - ahead.hp;
        bool       fine    = missing <= 0;
        if (PHealer != nullptr && !fine)
        {
            const auto [amount, cost] = cureFor(PHealer, missing, spare);
            fine                      = amount >= missing;
            if (fine)
            {
                spare -= cost;
            }
        }
        if (!fine)
        {
            return { fmt::format("HP:{}", name),
                     fmt::format("Waiting on {}'s HP ({}, needs {}%) before pulling.", name, later(PMember->GetHPP(), percent(ahead.hp, maxHP)), need.hp) };
        }
    }
    for (const auto& [PMember, ahead, need] : party)
    {
        const auto mp = PMember == PHealer ? spare : ahead.mp;
        if (PMember->GetMaxMP() > 0 && percent(mp, PMember->GetMaxMP()) < need.mp)
        {
            return { fmt::format("MP:{}", PMember->getName()), fmt::format("Waiting on {}'s MP ({}, needs {}%) before pulling.", memberName(PMember),
                                                                         later(PMember->GetMPP(), percent(mp, PMember->GetMaxMP())), need.mp) };
        }
    }
    return {};
}

// What this pull took against the estimate, folded into the party's pace.
void paced(Pull& pull, const timer::time_point tick)
{
    if (pull.expected <= 0.0f)
    {
        return;
    }
    const float took = std::chrono::duration<float>(tick - pull.leftAt).count();
    pull.pace        = std::clamp(0.7f * pull.pace + 0.3f * took / pull.expected, 0.6f, 2.5f);
    ShowInfoFmt("bots: the pull took {:.0f}s, {:.0f}s by distance; this party's pace is now {:.2f}", took, pull.expected, pull.pace);
    pull.expected = 0.0f;
}

// More than one monster on the party, or someone going down: come back and help.
auto danger(CCharEntity* PChar) -> bool
{
    return partyMobs(PChar).size() > 1 ||
           std::ranges::any_of(withTrusts(PChar), [](const CBattleEntity* PMember) { return !PMember->isDead() && PMember->GetHPP() < kTroubleHPP; });
}

auto choiceFor(const CCharEntity* PChar) -> const Choice*
{
    const auto* PLeader = leaderOfParty(PChar);
    const auto  it      = PLeader != nullptr ? choices.find(PLeader->id) : choices.end();
    return it != choices.end() && it->second.zone == PChar->getZone() ? &it->second : nullptr;
}

// Off the party's list, or on the list of ones to leave alone.
auto unwanted(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    const auto* choice = choiceFor(PChar);
    if (choice == nullptr)
    {
        return false;
    }
    const auto name = prettyName(PMob->getName());
    return (!choice->only.empty() && !std::ranges::contains(choice->only, name)) || std::ranges::contains(choice->avoid, name);
}

// Named by the party: pulled at any level.
auto asked(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    const auto* choice = choiceFor(PChar);
    return choice != nullptr && std::ranges::contains(choice->only, prettyName(PMob->getName()));
}

// The party's average level, rounded: bot_ai.cpp's averageLevel (what startHeadOut and the camp table ask with).
auto partyAverage(const CCharEntity* PChar) -> int
{
    if (PChar->PParty == nullptr || PChar->PParty->members.empty())
    {
        return static_cast<int>(PChar->GetMLevel());
    }
    int sum = 0;
    int n   = 0;
    for (const auto* PMember : PChar->PParty->members)
    {
        const auto level = memberBandLevel(PMember);
        if (!level.has_value())
        {
            continue;
        }
        sum += *level;
        ++n;
    }
    if (n == 0)
    {
        return static_cast<int>(PChar->GetMLevel());
    }
    return (sum + n / 2) / n;
}

// Highest level in the party. With a real player in it, the lowest instead, so a level 1 player is not offered the bots' prey.
auto levelOf(const CCharEntity* PChar) -> int
{
    int  highest = 0;
    int  lowest  = 255;
    bool player  = false;
    for (const auto* PMember : PChar->PParty->members)
    {
        const auto level = memberBandLevel(PMember);
        if (!level.has_value())
        {
            continue;
        }
        highest = std::max<int>(highest, *level);
        lowest  = std::min<int>(lowest, *level);
        if (PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            player = true;
        }
    }
    if (highest == 0)
    {
        return static_cast<int>(PChar->GetMLevel());
    }
    return player ? lowest : highest;
}

// A set_camp order keeps the old 100 yalm reach around the point the player chose.
// A built spot boxes the pull only while the camp itself is that spot. A capped walk, or the
// walk to the next spot, leaves the camp somewhere else and keeps kPullLimit.
auto spotPullBoxed(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == nullptr)
    {
        return false;
    }
    auto* PLead = PChar->PParty->GetLeader();
    const auto it = pulls.find(PLead->id);
    if (it == pulls.end() || it->second.ordered || PLead->loc.zone == nullptr || it->second.zone != PLead->getZone())
    {
        return false;
    }
    const auto center = tableSpotCenter(PChar);
    if (!center)
    {
        return false;
    }
    return distance(it->second.camp, *center) <= kSpotCampNear;
}

auto spotPullReach(const CCharEntity* PChar) -> float
{
    if (PChar != nullptr)
    {
        if (huntHelpFixOn())
        {
            if (const auto* pull = pullFor(PChar); pull != nullptr && pull->followCamp)
            {
                return pull->followReach;
            }
        }
    }
    if (!spotPullBoxed(PChar))
    {
        return kPullLimit;
    }
    return tableSpotRadius(PChar);
}

// DELKFUTT_TOUGH_26: on that row, a place on another floor than the camp (bandcamps::floorRefused). Elsewhere: never.
auto offCampFloor(const CCharEntity* PChar, const position_t& camp, const position_t& at) -> bool
{
    return bandcamps::floorRefused(bandcamps::Group::DelkfuttTough, camp.y, at.y) && campGuardGroup(PChar) == bandcamps::Group::DelkfuttTough;
}

// DELKFUTT_TOUGH_26: on that row, a live notorious monster whose detection or link range reaches the way between the
// target and the camp (bandcamps::nmRefuses). Its ranges are read whatever it detects by. nullptr: none, or another row.
// QUFIM_NM_GUARD: the same on the Qufim row, for the monsters of bandcamps::qufimDanger.
auto campNmNear(const CCharEntity* PChar, const CMobEntity* PMob, const position_t& camp) -> CMobEntity*
{
    const auto group = PMob != nullptr ? campGuardGroup(PChar) : bandcamps::Group::None;
    if (group == bandcamps::Group::None)
    {
        return nullptr;
    }
    const auto pointOf = [](const position_t& p) { return bandcamps::Point{ p.x, p.y, p.z }; };
    // While the puller runs out nothing else may have walked the zone this tick, so not zoneLiveList alone.
    return findLive(PChar->loc.zone,
                    [&](CMobEntity* POther)
                    {
                        return POther != nullptr && POther != PMob && POther->PAI != nullptr &&
                               bandcamps::pullKeepsClear(group, (POther->m_Type & xi::MobType::Notorious) != xi::MobType::Normal, POther->getName()) &&
                               POther->isAlive() && POther->PAI->IsSpawned() &&
                               bandcamps::nmRefuses(bandcamps::wayAway(pointOf(POther->loc.p), pointOf(PMob->loc.p), pointOf(camp)),
                                                    static_cast<float>(POther->getMobMod(xi::MobMod::SightRange)),
                                                    static_cast<float>(POther->getMobMod(xi::MobMod::SoundRange)),
                                                    std::max(kLinkRadius, static_cast<float>(POther->getMobMod(xi::MobMod::LinkRadius))));
                    });
}

// Why a monster can't be pulled, or nullptr when it can.
auto unpullable(const CCharEntity* PChar, CMobEntity* PMob, const position_t& camp, const int level, const int weakest, const int toughest) -> const char*
{
    const int gap = PMob->GetMLevel() - level;
    if (!PMob->isAlive() || !PMob->PAI->IsSpawned())
    {
        return "not up";
    }
    if (PMob->PAI->IsEngaged() || PMob->m_OwnerID.isSet())
    {
        return "busy or claimed";
    }
    if (leaveForPlayers(PChar, PMob))
    {
        return "beside a player";
    }
    if (PMob->m_Type != xi::MobType::Normal)
    {
        return "special";
    }
    if (unwanted(PChar, PMob))
    {
        return "not asked for";
    }
    if (!pullcap::levelPullable(gap, weakest, toughest, false) && !asked(PChar, PMob)) // asked only when needed (hot path)
    {
        return "wrong level";
    }
    const float reach = spotPullReach(PChar);
    if (distance(camp, PMob->loc.p) > reach)
    {
        return "too far";
    }
    if (offCampFloor(PChar, camp, PMob->loc.p))
    {
        return "on another floor";
    }
    return nullptr;
}

// S415 R26: the composition at this camp: a healer counts only when alive and standing at camp (standsAtCamp), so a
// dead healer or one still on its way does not lift the composition cap. The tank is read from every member.
auto partyCompAt(const CCharEntity* PChar, const xi::ZoneId zone, const position_t& camp) -> partycomp::Comp
{
    std::vector<partycomp::Member> members;
    if (PChar != nullptr)
    {
        for (const auto* PMember : withTrusts(PChar))
        {
            if (PMember != nullptr)
            {
                members.push_back({ static_cast<std::uint8_t>(PMember->GetMJob()), static_cast<int>(PMember->GetMLevel()), standsAtCamp(PMember, zone, camp) });
            }
        }
    }
    return partycomp::compOf(members);
}

// S415 R25 (PARTY_LOCAL_FIRST): the composition cap's levels over the present average (bot_party_comp.h), nullopt when
// none applies: switch off, no party, a party with a real player (the player decides), or an endgame farm party.
// S415 R26: healers counted at this camp only (partyCompAt).
// S415 R35: compCapOver's exemptions (a real player's party, an endgame farm party): the con top only lowers their window.
// S415 R44 (PARTY_LOCAL_FIRST): a real player's party is exempt only when no composition cap applies to the whole party
// (a healer that is not low) or the player said "pull anyway" (Pull::playerWaived): partycomp::realPlayerExempt. Otherwise
// it is capped like a bot-only party (no healer: avg + 0; only low healers: avg + 1, no linking packs). Switch off: exempt.
auto capExempt(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return true;
    }
    const auto* PLead = PChar->PParty->GetLeader();
    if (const auto* rec = recruitByLeader(PLead != nullptr ? PLead->id : PChar->id); rec != nullptr && rec->farm)
    {
        return true;
    }
    if (!partyHasRealPlayer(PChar->PParty))
    {
        return false;
    }
    if (!partyLocalFirstOn())
    {
        return true;
    }
    const auto* pull = pullFor(PChar);
    return partycomp::realPlayerExempt(partyComp(PChar), true, pull != nullptr && pull->playerWaived);
}

auto compCapOver(const CCharEntity* PChar, const xi::ZoneId zone, const position_t& camp) -> std::optional<int>
{
    // S415 R44: capExempt's exemptions (a farm; a real player's party only with a real healer or the player's waiver).
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr || capExempt(PChar))
    {
        return std::nullopt;
    }
    // fullOk: 6+ at camp whose every healer is low (S415 R42: per job) with a melee tank is capped at
    // avg + kLowHealerFullOver (R41; 1 since R42; R38 left it uncapped), so it sizes Mid (no linking packs, linksNone).
    return partycomp::healerCapOver(partyCompAt(PChar, zone, camp), true);
}

// S415 R35: the server's base exp for a level against a mob level (what /check grades: bot_prey_window.h conOf).
auto baseExpOf(const int level, const int mobLevel) -> std::uint32_t
{
    return charutils::GetBaseExp(static_cast<uint8>(std::clamp(level, 1, 99)), static_cast<int16>(std::clamp(mobLevel, 0, 255)));
}

// S415 R35 (PARTY_LOCAL_FIRST): the top of the party's con window at this camp (bot_prey_window.h): the tier from who is
// present and the composition cap's over (nullopt: a real healer or exempt), the con measured from the present average
// (the whole party's when nobody is at camp). Every pull window ends there, every stall release included. nullopt: off.
// S415 R37b: a Full party with a family mark active here (familyMark) is sized as Mid until the mark ends
// (pullclock::tierWith). Party-local off: no con top.
// PULLSAFE: healer (pullSafeHealerAt): the main healer's level; the window is sized from min(level, healer + 2).
auto conTopAt(const int present, const int presentAvg, const int avgAll, const std::optional<int> compOver, const bool familyMark = false,
              const std::optional<int> healer = std::nullopt) -> std::optional<int>
{
    if (!partyLocalFirstOn())
    {
        return std::nullopt;
    }
    const int  level = pullsafe::ceilingLevel(presentAvg > 0 ? presentAvg : avgAll, healer);
    const auto tier  = pullclock::tierWith(present, compOver, familyMark);
    return preywin::conWindow(tier, level, baseExpOf).hi;
}

// PULLSAFE (PULL_SAFE, party-local on): the main healer's level at camp (pullsafe::mainHealerLevel: the highest WHM
// standing at camp, else the highest RDM / SCH), nullopt when the rule does not apply: switch off, no party, an exempt
// party (a real player's with a real healer or "pull anyway", a farm: the con top only lowers their window anyway).
// Review fix: the last main healer per party (pullsafe::healerHeld), held kHealerHoldMs after it leaves the count.
std::unordered_map<uint32, pullsafe::HealerMemo> pullSafeHealers; // by party id

auto pullSafeHealerAt(const CCharEntity* PChar, const xi::ZoneId zone, const position_t& camp, const bool exempt) -> std::optional<int>
{
    if (!pullSafeOn() || !partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr || exempt)
    {
        return std::nullopt;
    }
    std::vector<partycomp::Member> members;
    for (const auto* PMember : withTrusts(PChar))
    {
        if (PMember != nullptr)
        {
            members.push_back({ static_cast<std::uint8_t>(PMember->GetMJob()), static_cast<int>(PMember->GetMLevel()), standsAtCamp(PMember, zone, camp) });
        }
    }
    auto& memo = pullSafeHealers[PChar->PParty->GetPartyID()];
    if (pullSafeHealers.size() > 512)
    {
        // Parties come and go: drop memos older than the hold (never this party's, which is used right below).
        const auto now = partyLocalMs(timer::now());
        std::erase_if(pullSafeHealers, [&](const auto& e) { return &e.second != &memo && now - e.second.atMs > pullsafe::kHealerHoldMs; });
    }
    return pullsafe::healerHeld(memo, pullsafe::mainHealerLevel(members), partyLocalMs(timer::now()));
}

// PULLSAFE: PullLevels::healerSafeFrom: the uncut con top when the healer ceiling lowered it and it is what limits.
auto healerSafeFromOf(const pullcap::PullLevels& out, const std::optional<int> cut, const std::optional<int> uncut) -> int
{
    return cut && uncut && *uncut > *cut && pullcap::maxPullLevel(out) == *cut ? *uncut : 0;
}

// Exp parties pull above themselves: a full party up to very tough, a small one not much past an even match.
auto toughestGap(const CCharEntity* PChar) -> int
{
    const auto size = PChar->PParty != nullptr ? withTrusts(PChar).size() : 1;
    return pullcap::sizeGap(static_cast<int>(size));
}

// S415 R19: the level a pull is measured from and the toughest gap, for pickTarget, pullBlocker and noTargetReason.
// Any party: never above its average + 5 (the camp band; see bot_pull_cap.h). PARTY_LOCAL_FIRST: sized and capped by
// the members present (alive, in the puller's zone).
// S415 R20: present = members and trusts standing at camp (standsAtCamp: alive, camp zone, within the gather range of
// `camp`), not everyone in the zone. notch: the short cap's one level more (Pull::shortStall.notch).
// S415 R22: pull: present is smoothed over its last 10 s (Pull::presentSeen), and a lifted cap (Pull::shortStall) is off.
auto pullLevels(const CCharEntity* PChar, const xi::ZoneId zone, const position_t& camp, const Pull* pull = nullptr) -> pullcap::PullLevels
{
    if (PChar->PParty == nullptr)
    {
        const int own = static_cast<int>(PChar->GetMLevel()); // levelOf reads the party
        return pullcap::pullLevels(own, 1, own, false, 1, own);
    }
    const int  level   = levelOf(PChar);
    const auto members = withTrusts(PChar);
    const int  avgAll  = partyAverage(PChar);
    int        present = 0;
    int        presSum = 0;
    int        presN   = 0;
    std::vector<int> presLevels; // CAMP_DANGER: the fighters' levels (only kept with the switch on)
    const bool fighters = campDangerOn() && !partyHasRealPlayer(PChar->PParty);
    for (const auto* PMember : members)
    {
        if (standsAtCamp(PMember, zone, camp))
        {
            ++present;
            const auto level = memberBandLevel(PMember);
            if (level.has_value())
            {
                presSum += *level;
                ++presN;
                if (fighters)
                {
                    presLevels.push_back(*level);
                }
            }
        }
    }
    int presentAvg = presN > 0 ? (presSum + presN / 2) / presN : 0;
    // CAMP_DANGER: the Full window is sized on the members who take the hits: one member 10+ levels above the next-highest
    // counts as that level + 3 (Grak WAR75 with five lv18-21: avg 20, not 28). A real player's party: unchanged.
    if (fighters && static_cast<int>(presLevels.size()) >= preywin::kFullParty)
    {
        if (const auto fa = campdanger::fighterAvg(presLevels); fa.capped)
        {
            presentAvg       = fa.avg;
            const auto* PLed = PChar->PParty->GetLeader();
            campdanger::census().outliers.insert(PLed != nullptr ? PLed->id : PChar->id);
        }
    }
    if (pull == nullptr)
    {
        const auto over = compCapOver(PChar, zone, camp);
        // S415 R47c: a composition cap with a healer at camp is healerCapOver's low branch (low healer, melee tank): the
        // short cap's lowHealerOnly (4 here: avg + 0).
        const bool lowOnly = over.has_value() && partyCompAt(PChar, zone, camp).healer;
        const bool exempt  = capExempt(PChar);
        // PULLSAFE: the healer ceiling (nullopt with the switch off: the old con top).
        const auto healer = pullSafeHealerAt(PChar, zone, camp, exempt);
        const auto conTop = conTopAt(present, presentAvg, avgAll, over, false, healer);
        auto       out    = pullcap::pullLevels(level, static_cast<int>(members.size()), avgAll, partyLocalFirstOn(), present, presentAvg, false, false,
                                                partycomp::healerCapTop(over, presentAvg, avgAll), false, !over.has_value(), conTop, !exempt, lowOnly);
        if (healer)
        {
            out.healerSafeFrom = healerSafeFromOf(out, conTop, conTopAt(present, presentAvg, avgAll, over));
            out.healerAt       = *healer; // LINKSAFE: the window line's note
        }
        return out;
    }
    const auto seen = pullcap::smoothPresent(pull->presentSeen, partyLocalMs(timer::now()), present, presentAvg);
    present         = seen.present;
    presentAvg      = seen.avg;
    // S415 R26: the composition cap's stall (Pull::compStall) steps it up, never past the short cap's window.
    // S415 R35c: inside a Waiting look, the look's one compCapOver (Pull::overLook).
    const bool cached   = pull->overLook && pull->overZone == zone && distance(pull->overCamp, camp) < 0.01f;
    const auto rawOver  = cached ? *pull->overLook : compCapOver(PChar, zone, camp);
    // S415 R37c: no stall's escape counts with party-local on, even one earned before a live reload.
    const bool v2       = partyLocalFirstOn();
    const bool notch    = !v2 && pull->shortStall.notch;
    const int  compStep = v2 ? 0 : pull->compStall.step;
    const auto compOver = pullcap::compStallOver(rawOver, compStep, present, notch);
    // S415 R32: a released window (the short step-up or lift, the composition escape) is bounded (pullcap::releaseBoundOver).
    // S415 R33: only where the bound applies (Pull::boundHere: a bot-only party on a table-camp stay) and until it gave up.
    // S415 R35b: with the con top (switch on) the bound holds a non-Full party at min(con top, present avg + 2) after any
    // release (pullcap::pullLevels); a give-up no longer ends it (it drops the camp instead). Still only where the bound
    // applies (boundHere): elsewhere nothing would move a party it strands (JOB_FINDINGS, R33), and the con top bounds it.
    const bool lifted   = !v2 && pullcap::shortLifted(pull->shortStall);
    const bool anyRel   = notch || lifted || compStep > 0;
    const bool released = pull->boundHere && (partyLocalFirstOn() || !pull->boundDry.gaveUp) && anyRel;
    // S415 R37b: Full here (6 at camp, a real healer, not exempt) with no family mark active in this zone
    // (Pull::clockMarks, set each look): the whole VT..IT window and the link rule off. A mark sizes it as Mid.
    const bool exempt = capExempt(PChar);
    const bool marks  = v2 && pull->clockMarks;
    // S415 R35: the con window's top ends every window here (the step-up, the lift, the composition escape).
    // S415 R47c: the short cap's lowHealerOnly: a composition cap (the look's raw one, before any R26 step) with a healer at
    // camp is healerCapOver's low branch (only low healers, melee tank). It reads the smoothed present above, like the cap.
    const bool lowOnly = rawOver.has_value() && partyCompAt(PChar, zone, camp).healer;
    // This arrival's pull is sized by who is present, whether or not PARTY_LOCAL_FIRST is on.
    // An established camp (fromArrived false) keeps the old size.
    const auto byPresent = [&]() -> bool
    {
        if (!pull->fromArrived || pull->ordered || pull->madeOnTrip || partyHasRealPlayer(PChar->PParty))
        {
            return false;
        }
        const auto* PLead = PChar->PParty->GetLeader();
        const auto* rec   = recruitByLeader(PLead != nullptr ? PLead->id : PChar->id);
        return rec != nullptr && rec->atCamp && !rec->farm && rec->campAvg > 0;
    }();
    // PULLSAFE: the healer ceiling (nullopt with the switch off: the old con top).
    const auto healer = pullSafeHealerAt(PChar, zone, camp, exempt);
    const auto conTop = conTopAt(present, presentAvg, avgAll, rawOver, marks, healer);
    auto out = pullcap::pullLevels(level, static_cast<int>(members.size()), avgAll, partyLocalFirstOn(), present, presentAvg, notch, lifted,
                                   partycomp::healerCapTop(compOver, presentAvg, avgAll), released, !rawOver.has_value(),
                                   conTop, !exempt, lowOnly, byPresent);
    if (healer)
    {
        out.healerSafeFrom = healerSafeFromOf(out, conTop, conTopAt(present, presentAvg, avgAll, rawOver, marks));
        out.healerAt       = *healer; // LINKSAFE: the window line's note
    }
    // S415 R37c: the link rule is off for 6+ here with a real healer and no mark, exempt and set_camp parties too (their
    // ceiling is untouched). An exempt party's compCapOver is nullopt whatever its healers: read its composition (only then).
    if (v2 && !marks && present >= preywin::kFullParty)
    {
        // S415 R38b: a low healer (lowHealerFull) keeps the link rule ON (since R41 its level cap is avg +
        // kLowHealerFullOver too): an RDM10 does not carry a linked VT+IT pair. Exempt parties: the R37c rule (healerCapOver
        // without fullOk).
        const auto comp       = partyCompAt(PChar, zone, camp);
        const bool realHealer = (exempt || !rawOver.has_value()) && partycomp::linkRealHealer(comp, rawOver, exempt);
        out.linkFree          = pullclock::linkFree(present, realHealer, marks);
    }
    // R38 final audit: no linking pack for a low-healer party of 6+ here, family mark or not.
    if (v2 && present >= preywin::kFullParty && !exempt)
    {
        out.linksNone = partycomp::lowHealerFull(partyCompAt(PChar, zone, camp), exempt);
    }
    return out;
}

// The camp's levels for this pull (or the puller's zone and `camp` with none).
auto pullLevels(const CCharEntity* PChar, const Pull* pull, const position_t& camp) -> pullcap::PullLevels
{
    const auto zone = pull != nullptr ? pull->zone : (PChar->loc.zone != nullptr ? PChar->getZone() : xi::ZoneId{});
    return pullLevels(PChar, zone, camp, pull);
}

// S415 R27 (PARTY_LOCAL_FIRST): too few at camp. Present is the short cap's (pullLevels: standing at camp, alive,
// trusts count, smoothed over 10 s). Returns `present` when the party may not pull, -1 when it may.
// S415 R28: exempt (pullcap::tooFewExempt): switch off, no party, a real player (listed, or the leader's withPlayer: A1),
// split mode with members this process does not list (A1), an endgame farm, and a party with no camp picked yet (A4).
// The answer is computed once and reused for kTooFewReuseMs (A6): watchTooFew, waitingOn and pull() all ask it.
constexpr std::int64_t kTooFewReuseMs = 1'000;
constexpr std::int64_t kLoadSizeMs    = 30'000;

// S415 R33 (PARTY_LOCAL_FIRST): the bound on a released window applies only to a bot-only party on an active table-camp
// stay (CAMP_TABLE on), not a farm row, not a set_camp camp (pullcap::boundApplies). Elsewhere nothing acts on the dry mark.
auto boundHereNow(const CCharEntity* PChar, const Pull& pull) -> bool
{
    pullcap::BoundFacts f;
    f.on = partyLocalFirstOn();
    if (!f.on || PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto* PLead = PChar->PParty->GetLeader();
    const auto* rec   = recruitByLeader(PLead != nullptr ? PLead->id : PChar->id);
    f.farm       = rec != nullptr && rec->farm;
    f.ordered    = pull.ordered;
    f.realPlayer = pull.leadWithPlayer || partyHasRealPlayer(PChar->PParty);
    f.tableStay  = !f.farm && !f.ordered && !f.realPlayer && tableStayActive(PChar);
    return pullcap::boundApplies(f);
}

// S415 R37: how this camp moves when its clock is due (pullclock::moveKindFor).
auto clockKindFor(const CCharEntity* PChar, const Pull& pull) -> pullclock::MoveKind
{
    const bool  realPlayer = pull.leadWithPlayer || (PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty));
    const auto* PLead      = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
    const auto* rec        = recruitByLeader(PLead != nullptr ? PLead->id : PChar->id);
    const bool  farm       = rec != nullptr && rec->farm;
    // S415 R37c: not a camp: a Pull autoCamp made on a mission trip, or a leader on an errand that owns its stop.
    const auto* who     = missionBot(PLead != nullptr ? PLead->id : PChar->id);
    const bool  notCamp = pull.madeOnTrip || (who != nullptr && (who->egSit || who->mission || who->hourglass || who->bag));
    // S415 R44b (PARTY_LOCAL_FIRST): a pool bot leading a party with a real player moves like a bot-only party.
    // R44c: only with the player in THIS party (realPlayerInParty), not through the alliance or leadWithPlayer.
    const bool botLeads = partyLocalFirstOn() && PLead != nullptr && isPoolChar(PLead->id) && realPlayerInParty(PChar->PParty);
    return pullclock::moveKindFor(!farm && tableStayActive(PChar), realPlayer, pull.ordered, farm, notCamp, botLeads);
}

auto tooFewExempt(const CCharEntity* PChar, const Pull& pull) -> bool
{
    pullcap::TooFewFacts f;
    f.on      = partyLocalFirstOn();
    f.partied = PChar != nullptr && PChar->PParty != nullptr;
    if (!f.on || !f.partied)
    {
        return true;
    }
    f.realPlayer   = partyHasRealPlayer(PChar->PParty);
    f.withPlayer   = pull.leadWithPlayer;
    f.remoteUnseen = splitMode() && pull.loadSize > static_cast<int>(PChar->PParty->members.size());
    const auto* PLead = PChar->PParty->GetLeader();
    const auto* rec   = recruitByLeader(PLead != nullptr ? PLead->id : PChar->id);
    f.farm    = rec != nullptr && rec->farm;
    f.hasCamp = rec != nullptr && (rec->campAvg > 0 || rec->atCamp);
    return pullcap::tooFewExempt(f);
}

auto tooFewAtCamp(const CCharEntity* PChar, Pull& pull, const timer::time_point tick) -> int
{
    const auto now = partyLocalMs(tick);
    if (pull.tooFewAtMs >= 0 && now >= pull.tooFewAtMs && now - pull.tooFewAtMs < kTooFewReuseMs)
    {
        return pull.tooFewSaid;
    }
    int few = -1;
    if (!tooFewExempt(PChar, pull))
    {
        const int present = pullLevels(PChar, &pull, pull.camp).present;
        few               = pullcap::tooFewHolds(true, false, present) ? present : -1;
    }
    pull.tooFewSaid = few;
    pull.tooFewAtMs = now;
    return few;
}

// Another party's puller is already on this monster: its Pull still holds that target (outbound or bringing it back).
auto takenByPuller(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    const auto* PLeader = leaderOfParty(PChar);
    const auto  skip    = PLeader != nullptr ? PLeader->id : 0;
    const auto  id      = EntityId(PMob);
    ensurePullZones();
    const auto zone = pullLeadersByZone.find(static_cast<uint16>(PMob->getZone()));
    if (zone == pullLeadersByZone.end())
    {
        return false;
    }
    for (const auto leaderId : zone->second)
    {
        if (leaderId == skip)
        {
            continue;
        }
        const auto other = pulls.find(leaderId);
        if (other == pulls.end() || other->second.stage == Stage::Waiting || other->second.zone != PMob->getZone())
        {
            continue;
        }
        if (other->second.mob == id)
        {
            return true;
        }
    }
    return false;
}

// The nearest suitable monster to camp: within 50 yalms if there is one, else within 100; near the party's level (weaker
// only when there's nothing in the usual range); one standing alone over one that might link. Not one it just gave up on,
// and not one another party's puller is already going for. A table camp looks at its own targets first, same checks.
// S415 R19: a mob the short-party cap kept the puller off (nearest one), for the once-per-pull skip line.
struct ShortSkip
{
    CMobEntity* mob{};
    float       away2{};
    // S415 R23: the nearest mob the linking-pack rule kept it off, with its linkers and the rule that refused it.
    CMobEntity*          linkMob{};
    float                linkAway2{};
    int                  linkers{};
    partyready::LinkRule linkWhy{};
    // S415 R25: the nearest mob only the composition cap (no healer / a low healer) kept it off.
    CMobEntity* healerMob{};
    float       healerAway2{};
    // S415 R32: the nearest mob only the bound on a released window kept it off.
    CMobEntity* boundMob{};
    float       boundAway2{};
    // S415 R36b: the nearest mob only its family's death mark (bot_party_deaths.h) kept it off: in the window otherwise.
    CMobEntity* familyMob{};
    float       familyAway2{};
    bool        familyMarks{}; // the party has a family mark in this zone now (unsafeFamiliesFor not empty)
    bool        outside{};     // S415 R37: some mob in reach was refused for its level (the camp clock's NoPreyInWindow)
    // S415 R49 item 2: the nearest mob refused for an aggressive mob above the top pull level beside it (aggroAdd).
    CMobEntity* aggroMob{};
    CMobEntity* aggroAdd{};
    float       aggroAway2{};
    // PULLSAFE: the nearest mob the PULL_SAFE rules kept it off (an IT link / aggressive neighbour, an off-row IT mob).
    CMobEntity*      safeMob{};
    CMobEntity*      safeAdd{}; // the aggressive neighbour (Refuse::Aggro)
    float            safeAway2{};
    pullsafe::Refuse safeWhy{};
    SoloCon          safeCon{}; // LINKSAFE: the refused target's con (the skip line and the census by con)
    bool             safeLinks{}; // WIPES74: the refused target's family links (the skip line's wording)
    bool             dangerCap{}; // CAMP_DANGER: some would-be best was refused by the pull distance cap (an unsafe skip)
    bool             familyCap{}; // FAMILY_DANGER: some mob in the window was refused as IT of a capped family (an unsafe skip)
    bool             linkAll{};   // LINK_SCAN_ALL: some mob was refused by it alone
};

// PULLSAFE: the hourly census (bot_pull_safe.h), fed by the main look's pickTarget and the pull start.
pullsafe::Census pullSafeCensus;

// S415 R53: linkersBeside's test (bot_ai.cpp, the server's TryLink party scan) asked of the whole pull,
// not of the target's spot at one instant (partyready::pathDist2): a roaming mate of the target's mob party within its
// link radius of the path from the target to the camp counts whatever way it faces now (CanLink's facing test is re-run
// every combat tick as it turns), with line of sight to the nearest point of that path. Same exclusions as
// linkersBeside and CanLink: pets, dead, not roaming, kin that do not link with kin, neutral, hidden worms and antlions,
// NoLink; a superlink mate always counts.
// S415 R52c (agy R53 #4): limit, the count at which the caller's verdict is settled (partyready::linkCountLimit): the
// scan (and its raycasts) stops there. A cheap box test against the path's extent comes before the segment math.
// WIPEFIX: roamMargin (PULL_SAFE's scan only): the link radius is grown by pullsafe::kLinkRoamMargin (pullsafe::scanRadius).
auto linkersOnPath(CMobEntity* PMob, const position_t& camp, const int limit, const bool roamMargin = false) -> int
{
    if (PMob == nullptr || PMob->loc.zone == nullptr || PMob->PParty == nullptr || PMob->PParty->members.size() < 2 ||
        PMob->getMobMod(xi::MobMod::OneWayLinking) != 0)
    {
        return 0;
    }
    const auto  super = static_cast<int16>(PMob->getMobMod(xi::MobMod::Superlink));
    const auto& from  = PMob->loc.p;
    int         count = 0;
    for (auto* member : PMob->PParty->members)
    {
        if (member == nullptr || member == PMob || member->objtype != TYPE_MOB)
        {
            continue;
        }
        auto* other = static_cast<CMobEntity*>(member);
        if (other->PAI == nullptr || !other->isAlive() || other->PMaster != nullptr || !other->PAI->IsRoaming())
        {
            continue;
        }
        if (PMob->m_Family == other->m_Family && !PMob->ShouldForceLink() && PMob->m_Link == 0)
        {
            continue;
        }
        if (super != 0 && other->getMobMod(xi::MobMod::Superlink) == super)
        {
            if (++count >= limit)
            {
                return count;
            }
            continue;
        }
        if (other->m_neutral || other->getMobMod(xi::MobMod::NoLink) > 0 ||
            ((((other->m_roamFlags & xi::RoamFlag::Worm) != xi::RoamFlag::None) || ((other->m_roamFlags & xi::RoamFlag::Ambush) != xi::RoamFlag::None)) &&
             other->IsNameHidden()))
        {
            continue;
        }
        const auto& at     = other->loc.p;
        const float radius = pullsafe::scanRadius(roamMargin, static_cast<float>(other->getMobMod(xi::MobMod::LinkRadius)));
        if (at.x < std::min(from.x, camp.x) - radius || at.x > std::max(from.x, camp.x) + radius || at.z < std::min(from.z, camp.z) - radius ||
            at.z > std::max(from.z, camp.z) + radius)
        {
            continue; // S415 R52c: outside the path's box grown by the link radius
        }
        // S415 R52c (agy R53 #3): the nearest point of the path, once; the height is judged against it, not an end.
        const float t     = partyready::pathT(at.x, at.z, from.x, from.z, camp.x, camp.z);
        position_t  near  = from;
        near.x += t * (camp.x - from.x);
        near.y += t * (camp.y - from.y);
        near.z += t * (camp.z - from.z);
        const float dist2 = (at.x - near.x) * (at.x - near.x) + (at.z - near.z) * (at.z - near.z);
        if (!partyready::linksOnPath(dist2, radius, partyready::pathRise(at.y, t, from.y, camp.y)))
        {
            continue;
        }
        // Line of sight to the path's nearest point (the cached raycast CanLink uses).
        if (other->CanSeeTarget(near) && ++count >= limit)
        {
            return count;
        }
    }
    return count;
}

// LINK_SCAN_ALL: this party takes no linker at any con now. Not a party with a real player, one with members this process
// does not list, a farm or a stop on a trip (no camp clock runs there, so nothing would lift it): tooFewExempt, clockKind.
auto linkScanAll(const CCharEntity* PChar, const Pull& pull) -> bool
{
    if (!linkScanAllOn() || pull.linkDry.lifted || pull.clockKind == pullclock::MoveKind::Stay || tooFewExempt(PChar, pull))
    {
        return false;
    }
    return std::ranges::none_of(PChar->PParty->members,
                                [&](CBattleEntity* PMember)
                                {
                                    auto* PMate = dynamic_cast<CCharEntity*>(PMember);
                                    return PMate != nullptr && PMate->loc.zone != nullptr && PMate->getZone() == pull.zone && sleepsNow(PMate);
                                });
}

// S415 R36b: softOnly: no mob that checks Very Tough or harder against the party (hardPull's con): the capped ready
// pass's pull while a healer is under kHardHealerFloorMPP (partyready::capPassSoftOnly).
auto pickTarget(CCharEntity* PChar, const Pull& pull, const timer::time_point tick, ShortSkip* skipped = nullptr, const bool softOnly = false) -> CMobEntity*
{
    const auto& camp  = pull.camp;
    const auto  lv    = pullLevels(PChar, &pull, camp); // party size and level; fixed for the call, so not rebuilt per candidate
    const int   level = lv.level;
    const float link2    = kLinkRadius * kLinkRadius;
    const int   toughest = lv.toughest;
    // S415 R23. R24: off once the link stall has lifted it at this camp (Pull::linkStall).
    // S415 R37b: the link stall never steps; the rule is off only for a Full party with no family mark here.
    // S415 R37c: an old link lift (earned before a live reload) does not count with party-local on.
    const bool  linkRuleOn = partyLocalFirstOn() && PChar->PParty != nullptr && !lv.linkFree;
    // S415 R36: families that killed this party here twice in 15 min (bot_party_deaths.h). "Pull anyway" ignores it.
    const auto  unsafeFams = pull.force ? std::vector<uint16>{} : unsafeFamiliesFor(PChar, tick);
    // S415 R36b: the con level hardPull measures from (the present average; the whole party's when nobody is at camp).
    const int   conLevel   = lv.presentAvg > 0 ? lv.presentAvg : partyAverage(PChar);
    if (skipped != nullptr)
    {
        skipped->familyMarks = !unsafeFams.empty();
    }
    // PULLSAFE: the rules are judged for a would-be best only, and never for "pull anyway" or an asked-for mob.
    // Review fix: an exempt party (a real player's with a real healer or "pull anyway", a farm) is judged as before.
    const bool safeOn   = pullSafeOn() && partyLocalFirstOn() && PChar->PParty != nullptr && !pull.force && !capExempt(PChar);
    const bool safeRows = safeOn && tableCampActive(PChar);
    const int  safeTop  = pullcap::maxPullLevel(lv);
    std::unordered_map<CMobEntity*, int> safeLinkers; // the scan's answer per target: a refused one comes back in every pass
    std::optional<bool> linkAllSeen; // LINK_SCAN_ALL: asked once per call, for the first linking would-be best at Even Match or below
    // CAMP_DANGER: the pull distance cap (bot_camp_danger.h) for a bot-only party (not exempt, not "pull anyway"). It holds
    // in every pass, so nearer refusals never widen the reach for a linking or aggro-flanked target.
    const bool      dangerCapOn = campDangerOn() && PChar->PParty != nullptr && !pull.force && !partyHasRealPlayer(PChar->PParty) && !capExempt(PChar);
    constexpr float kDangerCap2 = campdanger::kMaxPullYalms * campdanger::kMaxPullYalms;
    // FAMILY_DANGER: a bot party (no real player, not "pull anyway") pulls a capped family at most Very Tough.
    const bool famCapOn = familyDangerOn() && PChar->PParty != nullptr && !pull.force && !partyHasRealPlayer(PChar->PParty) &&
                          !familydanger::book().caps.empty();

    // "Crowded" = another live, spawned mob within kLinkRadius. Asked of up to every candidate in up to 8 passes, so
    // the live list is sorted by x once per call (built on first use) and each ask only looks at the mobs whose x is
    // within kLinkRadius (+1 margin; the exact test is still distanceSquared). Lives only for this call: nothing moves
    // or dies while it runs, so it answers exactly as walking the whole list per candidate did.
    std::vector<std::pair<float, CMobEntity*>> byX;
    bool                                       byXBuilt = false;
    const auto                                 buildByX = [&]()
    {
        if (!byXBuilt)
        {
            byXBuilt = true;
            for (auto* POther : zoneLiveList(PChar->loc.zone))
            {
                if (POther != nullptr && POther->PAI != nullptr && POther->isAlive() && POther->PAI->IsSpawned())
                {
                    byX.emplace_back(POther->loc.p.x, POther);
                }
            }
            std::sort(byX.begin(), byX.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        }
    };
    const auto isCrowded = [&](CMobEntity* PMob) -> bool
    {
        buildByX();
        const float x  = PMob->loc.p.x;
        auto        it = std::lower_bound(byX.begin(), byX.end(), x - kLinkRadius - 1.0f, [](const auto& e, const float v) { return e.first < v; });
        for (; it != byX.end() && it->first <= x + kLinkRadius + 1.0f; ++it)
        {
            if (it->second != PMob && distanceSquared(it->second->loc.p, PMob->loc.p) < link2)
            {
                return true;
            }
        }
        return false;
    };

    // S415 R49 item 2 (PARTY_LOCAL_FIRST): the nearest aggressive mob above the top pull level whose aggro reaches the
    // target (partyready::aggroBesideRefuses: the server's own flags, detection ranges and the Too Weak con to the puller).
    // Asked of a would-be best only, over the live list sorted by x (isCrowded's), within kAggroScan of the target.
    const bool aggroRuleOn = partyLocalFirstOn() && PChar->PParty != nullptr && !pull.force;
    const int  aggroTop    = pullcap::maxPullLevel(lv);
    // R49b: answered once per target in this call (aggroSeen); the cheap tests (level, flat |dx| |dz|, distance) before
    // the mob-mod and CheckMob reads.
    std::unordered_map<CMobEntity*, CMobEntity*> aggroSeen;
    const auto aggroBeside = [&](CMobEntity* PMob) -> CMobEntity*
    {
        if (const auto seen = aggroSeen.find(PMob); seen != aggroSeen.end())
        {
            return seen->second;
        }
        buildByX();
        constexpr float kAggroScan = 50.0f; // wider than any detection range in the data (sight 15, sound 8 by default)
        const float     x          = PMob->loc.p.x;
        const float     z          = PMob->loc.p.z;
        CMobEntity*     PNear      = nullptr;
        float           near       = 0.0f;
        auto it = std::lower_bound(byX.begin(), byX.end(), x - kAggroScan, [](const auto& e, const float v) { return e.first < v; });
        for (; it != byX.end() && it->first <= x + kAggroScan; ++it)
        {
            auto* POther = it->second;
            if (POther == PMob || static_cast<int>(POther->GetMLevel()) <= aggroTop || std::fabs(POther->loc.p.z - z) > kAggroScan)
            {
                continue;
            }
            const float away = distance(POther->loc.p, PMob->loc.p);
            if (away > kAggroScan || (PNear != nullptr && away >= near) || POther->PAI == nullptr || POther->PMaster != nullptr ||
                POther->PAI->IsEngaged() || POther->isDead())
            {
                continue;
            }
            const bool always = POther->getMobMod(xi::MobMod::AlwaysAggro) != 0;
            const auto detects = static_cast<xi::Detects>(POther->getMobMod(xi::MobMod::Detection));
            partyready::AggroFacts facts;
            facts.aggressive  = (always || POther->m_Aggro) && !POther->m_neutral && POther->getMobMod(xi::MobMod::NoAggro) == 0 &&
                               (POther->m_roamFlags & xi::RoamFlag::Follow) == xi::RoamFlag::None &&
                               !(((POther->m_roamFlags & xi::RoamFlag::Worm) != xi::RoamFlag::None) && POther->IsNameHidden());
            if (!facts.aggressive)
            {
                continue;
            }
            facts.alwaysAggro = always;
            facts.level       = static_cast<int>(POther->GetMLevel());
            facts.away        = away;
            facts.sight       = (detects & xi::Detects::Sight) != xi::Detects::None ? static_cast<float>(POther->getMobMod(xi::MobMod::SightRange)) : 0.0f;
            facts.sound       = (detects & xi::Detects::Hearing) != xi::Detects::None ? static_cast<float>(POther->getMobMod(xi::MobMod::SoundRange)) : 0.0f;
            facts.ambush      = (POther->m_Behavior & xi::Behavior::AggroAmbush) != xi::Behavior::None;
            facts.facing      = facts.sight > away && facing(POther->loc.p, PMob->loc.p, 64); // CanDetectTarget's sight cone
            if (away >= partyready::aggroReach(facts))
            {
                continue;
            }
            facts.tooWeak = charutils::CheckMob(PChar->GetMLevel(), POther) == EMobDifficulty::TooWeak;
            if (partyready::aggroBesideRefuses(facts, aggroTop))
            {
                PNear = POther;
                near  = away;
            }
        }
        aggroSeen.emplace(PMob, PNear);
        return PNear;
    };

    // PULLSAFE: the nearest aggressive mob (any level) within kLinkRadius of an IT target that would aggro the puller
    // there (pullsafe::aggroNearRefuses: aggroBeside's flags, a Too Weak one only with AlwaysAggro). Asked of an IT
    // would-be best only, over the same sorted live list.
    const auto aggroNear = [&](CMobEntity* PMob) -> CMobEntity*
    {
        buildByX();
        const float x     = PMob->loc.p.x;
        CMobEntity* PNear = nullptr;
        float       near  = 0.0f;
        auto it = std::lower_bound(byX.begin(), byX.end(), x - kLinkRadius - 1.0f, [](const auto& e, const float v) { return e.first < v; });
        for (; it != byX.end() && it->first <= x + kLinkRadius + 1.0f; ++it)
        {
            auto* POther = it->second;
            if (POther == PMob || std::fabs(POther->loc.p.z - PMob->loc.p.z) > kLinkRadius)
            {
                continue;
            }
            const float away = distance(POther->loc.p, PMob->loc.p);
            if (away >= kLinkRadius || (PNear != nullptr && away >= near) || POther->PAI == nullptr || POther->PMaster != nullptr ||
                POther->PAI->IsEngaged() || POther->isDead())
            {
                continue;
            }
            partyready::AggroFacts facts;
            const bool always = POther->getMobMod(xi::MobMod::AlwaysAggro) != 0;
            facts.aggressive  = (always || POther->m_Aggro) && !POther->m_neutral && POther->getMobMod(xi::MobMod::NoAggro) == 0 &&
                               (POther->m_roamFlags & xi::RoamFlag::Follow) == xi::RoamFlag::None &&
                               !(((POther->m_roamFlags & xi::RoamFlag::Worm) != xi::RoamFlag::None) && POther->IsNameHidden());
            if (!facts.aggressive)
            {
                continue;
            }
            facts.alwaysAggro = always;
            facts.level       = static_cast<int>(POther->GetMLevel());
            facts.away        = away;
            facts.tooWeak     = charutils::CheckMob(PChar->GetMLevel(), POther) == EMobDifficulty::TooWeak;
            if (pullsafe::aggroNearRefuses(facts, kLinkRadius))
            {
                PNear = POther;
                near  = away;
            }
        }
        return PNear;
    };

    const auto search = [&](const bool preferred) -> CMobEntity*
    {
        const bool  boxed = spotPullBoxed(PChar);
        const float box   = boxed ? spotPullReach(PChar) : kPullNear;
        const float far   = boxed ? box : kPullLimit;
        const std::array<std::pair<float, int>, 4> passes{
            std::pair{ box, kWeakestGap },
            std::pair{ box, kFallbackGap },
            std::pair{ far, kWeakestGap },
            std::pair{ far, kFallbackGap },
        };
        const std::size_t passCount = boxed ? 2 : passes.size();
        for (std::size_t pass = 0; pass < passCount; ++pass)
        {
            const auto [radius, weakest] = passes[pass];
            CMobEntity* PBest       = nullptr;
            bool        bestCrowded = true;
            float       bestAway2   = 0.0f;
            const float radius2     = radius * radius;
            snapshotLive(PChar->loc.zone,
                [&](CMobEntity* PMob)
                {
                    const float away2 = distanceSquared(camp, PMob->loc.p);
                    // A lone best is only beaten by a closer lone mob, so a farther one is out before any check.
                    if (away2 > radius2 || (PBest != nullptr && !bestCrowded && away2 >= bestAway2) || (preferred && !campPreferredMob(PChar, PMob)) ||
                        !egAllowsPull(PChar, PMob) || (tick < pull.gaveUpUntil && EntityId(PMob) == pull.gaveUpOn) ||
                        (softOnly && preywin::conOf(conLevel, static_cast<int>(PMob->GetMLevel()), baseExpOf) >= SoloCon::VeryTough))
                    {
                        return;
                    }
                    // S415 R36b: a marked family is skipped, and one that is otherwise in the window is remembered
                    // (ShortSkip::familyMob): it freezes the stall clocks and feeds the dry clock (pull's look).
                    if (!unsafeFams.empty() && std::ranges::contains(unsafeFams, static_cast<uint16>(PMob->m_Family)))
                    {
                        if (skipped != nullptr && (skipped->familyMob == nullptr || away2 < skipped->familyAway2) &&
                            unpullable(PChar, PMob, camp, level, weakest, toughest) == nullptr && !takenByPuller(PChar, PMob))
                        {
                            skipped->familyMob   = PMob;
                            skipped->familyAway2 = away2;
                        }
                        return;
                    }
                    if (const char* why = unpullable(PChar, PMob, camp, level, weakest, toughest); why != nullptr)
                    {
                        if (skipped != nullptr && std::string_view(why) == "wrong level")
                        {
                            skipped->outside = true; // S415 R37: read only when party-local is on
                            // PULLSAFE census: refused only because the healer ceiling lowered the top.
                            if (safeOn && pullsafe::healerCut(static_cast<int>(PMob->GetMLevel()), safeTop, lv.healerSafeFrom))
                            {
                                pullsafe::noteHealerCut(pullSafeCensus, PMob->id);
                            }
                        }
                        // S415 R19: one only the short-party cap refused is remembered for the skip line.
                        // S415 R25: while the composition cap (no healer / a low healer) is the lower one, a mob it refused
                        // is remembered for its own skip line instead and does not feed the short stall: lifting the
                        // short cap would not make it pullable.
                        const int gap = static_cast<int>(PMob->GetMLevel()) - level;
                        if (skipped != nullptr && lv.shortCapped && !lv.healerCapped && gap > toughest && gap <= lv.uncapped && !asked(PChar, PMob) &&
                            (skipped->mob == nullptr || away2 < skipped->away2) && unpullable(PChar, PMob, camp, level, weakest, lv.uncapped) == nullptr &&
                            !takenByPuller(PChar, PMob))
                        {
                            skipped->mob   = PMob;
                            skipped->away2 = away2;
                        }
                        else if (skipped != nullptr && lv.healerCapped && gap > toughest && gap <= std::max(lv.beforeHealer, lv.uncapped) &&
                                 !asked(PChar, PMob) && (skipped->healerMob == nullptr || away2 < skipped->healerAway2) &&
                                 unpullable(PChar, PMob, camp, level, weakest, std::max(lv.beforeHealer, lv.uncapped)) == nullptr &&
                                 !takenByPuller(PChar, PMob))
                        {
                            skipped->healerMob   = PMob;
                            skipped->healerAway2 = away2;
                        }
                        // S415 R32: the bound on a released window (after the short cap and the composition cap let go).
                        else if (skipped != nullptr && lv.boundCapped && !lv.shortCapped && !lv.healerCapped && gap > toughest && gap <= lv.beforeBound &&
                                 !asked(PChar, PMob) && (skipped->boundMob == nullptr || away2 < skipped->boundAway2) &&
                                 unpullable(PChar, PMob, camp, level, weakest, lv.beforeBound) == nullptr && !takenByPuller(PChar, PMob))
                        {
                            skipped->boundMob   = PMob;
                            skipped->boundAway2 = away2;
                        }
                        return;
                    }
                    if (takenByPuller(PChar, PMob))
                    {
                        return;
                    }
                    // DELKFUTT_TOUGH_26: a notorious monster near the way to it (counts as an aggressive neighbour).
                    if (!pull.force)
                    {
                        if (auto* PNm = campNmNear(PChar, PMob, camp); PNm != nullptr)
                        {
                            if (skipped != nullptr && (skipped->aggroMob == nullptr || away2 < skipped->aggroAway2))
                            {
                                skipped->aggroMob   = PMob;
                                skipped->aggroAdd   = PNm;
                                skipped->aggroAway2 = away2;
                            }
                            return;
                        }
                    }
                    // FAMILY_DANGER: an IT mob of a capped family (2 full-party wipes in 2 h, server-wide) is refused, as an
                    // unsafe skip (the camp clock advances). An asked-for mob is not refused.
                    if (famCapOn && familydanger::capped(familydanger::book(), static_cast<uint16>(PMob->m_Family)) && !asked(PChar, PMob) &&
                        familydanger::conRefused(true, preywin::conOf(conLevel, static_cast<int>(PMob->GetMLevel()), baseExpOf)))
                    {
                        familydanger::census().refused.insert(PMob->id);
                        if (skipped != nullptr)
                        {
                            skipped->familyCap = true;
                        }
                        return;
                    }

                    const bool crowded = isCrowded(PMob);
                    if (PBest == nullptr || (bestCrowded && !crowded) || (crowded == bestCrowded && away2 < bestAway2))
                    {
                        // CAMP_DANGER: a linking family, or a target with an aggressive mob in link range, past 45 yalms.
                        if (dangerCapOn && away2 > kDangerCap2 && !asked(PChar, PMob))
                        {
                            const bool links = PMob->m_Link != 0;
                            if (campdanger::pullCapRefuses(true, std::sqrt(away2), links, !links && aggroNear(PMob) != nullptr))
                            {
                                campdanger::census().capRefused.insert(PMob->id);
                                if (skipped != nullptr)
                                {
                                    skipped->dangerCap = true;
                                }
                                return;
                            }
                        }
                        // S415 R23 (PARTY_LOCAL_FIRST): a linking pack (a roaming camp-mate that would link, linkBeside's
                        // test): skipped by a party with fewer than six present. R24: a full party skips only a pack of
                        // more than half of those present or a mob above top - 2. Asked of a would-be best only (it walks
                        // the mob's party). An asked-for mob is not refused.
                        if (linkRuleOn && !asked(PChar, PMob))
                        {
                            const int linkers = linkersOnPath(PMob, camp, partyready::linkCountLimit(lv.linksNone, lv.present));
                            const auto rule    = lv.linksNone && linkers > 0 ? partyready::LinkRule::Short
                                                                         : partyready::linkRule(lv.present, linkers, static_cast<int>(PMob->GetMLevel()), pullcap::maxPullLevel(lv));
                            if (rule != partyready::LinkRule::Ok)
                            {
                                if (skipped != nullptr && (skipped->linkMob == nullptr || away2 < skipped->linkAway2))
                                {
                                    skipped->linkMob   = PMob;
                                    skipped->linkAway2 = away2;
                                    skipped->linkers   = linkers;
                                    skipped->linkWhy   = rule;
                                }
                                return;
                            }
                        }
                        if (aggroRuleOn && !asked(PChar, PMob))
                        {
                            if (auto* PAdd = aggroBeside(PMob); PAdd != nullptr)
                            {
                                if (skipped != nullptr && (skipped->aggroMob == nullptr || away2 < skipped->aggroAway2))
                                {
                                    skipped->aggroMob   = PMob;
                                    skipped->aggroAdd   = PAdd;
                                    skipped->aggroAway2 = away2;
                                }
                                return;
                            }
                        }
                        // PULLSAFE: an IT target (above VT by con to the present average) needs link safety, and at a
                        // table camp it must be a row target. VT and below: unchanged. Scans only for an IT would-be best.
                        if (safeOn && !asked(PChar, PMob))
                        {
                            pullsafe::TargetFacts facts;
                            facts.on  = true;
                            facts.con = preywin::conOf(conLevel, static_cast<int>(PMob->GetMLevel()), baseExpOf);
                            // LINKSAFE: a linking family (server mob data `links: true`) is scanned at every con above
                            // Even Match, not only IT; an unlinked family keeps the IT-only rule.
                            facts.familyLinks = PMob->m_Link != 0;
                            // WIPES74: every target above Even Match gets the aggressive-neighbour check; the link scan
                            // keeps needsScan's scope.
                            const bool aggroScan = pullsafe::needsAggroScan(facts.on, facts.con, facts.familyLinks);
                            if (!aggroScan && facts.familyLinks)
                            {
                                if (!linkAllSeen)
                                {
                                    linkAllSeen = linkScanAll(PChar, pull);
                                }
                                facts.linkAll = *linkAllSeen;
                            }
                            if (aggroScan || facts.linkAll)
                            {
                                facts.tableCamp = safeRows;
                                facts.rowTarget = safeRows && campRowTarget(PChar, PMob);
                                CMobEntity* PAdd = nullptr;
                                if (pullsafe::needsScan(facts.on, facts.con, facts.familyLinks, facts.linkAll) && pullsafe::refuseOf(facts) == pullsafe::Refuse::None)
                                {
                                    // the link rule's scan: one linker refuses. WIPEFIX: grown by the roam margin.
                                    const auto [seen, fresh] = safeLinkers.try_emplace(PMob, 0);
                                    if (fresh)
                                    {
                                        seen->second = linkersOnPath(PMob, camp, 1, true);
                                    }
                                    facts.linkers = seen->second;
                                }
                                if (aggroScan && pullsafe::refuseOf(facts) == pullsafe::Refuse::None)
                                {
                                    PAdd            = aggroNear(PMob);
                                    facts.aggroNear = PAdd != nullptr;
                                }
                                if (const auto why = pullsafe::refuseOf(facts); why != pullsafe::Refuse::None)
                                {
                                    if (skipped != nullptr)
                                    {
                                        if (facts.linkAll)
                                        {
                                            skipped->linkAll = true;
                                            pullSafeCensus.linkAll[static_cast<uint16>(PMob->m_Family)].insert(PMob->id);
                                        }
                                        else
                                        {
                                            pullsafe::noteRefusal(pullSafeCensus, why, PMob->id, facts.con);
                                        }
                                        if (skipped->safeMob == nullptr || away2 < skipped->safeAway2)
                                        {
                                            skipped->safeMob   = PMob;
                                            skipped->safeAdd   = PAdd;
                                            skipped->safeAway2 = away2;
                                            skipped->safeWhy   = why;
                                            skipped->safeCon   = facts.con;
                                            skipped->safeLinks = facts.familyLinks;
                                        }
                                    }
                                    return;
                                }
                            }
                        }
                        PBest       = PMob;
                        bestCrowded = crowded;
                        bestAway2   = away2;
                    }
                });
            if (PBest != nullptr)
            {
                return PBest;
            }
        }
        return nullptr;
    };

    if (tableCampActive(PChar))
    {
        if (auto* PMob = search(true))
        {
            return PMob;
        }
    }
    return search(false);
}

auto loosePullable(const CCharEntity* PChar, CMobEntity* PMob) -> bool
{
    const auto* choice = choiceFor(PChar);
    return PMob->isAlive() && PMob->PAI->IsSpawned() && !PMob->PAI->IsEngaged() && !PMob->m_OwnerID.isSet() && PMob->m_Type == xi::MobType::Normal &&
           PMob->PMaster == nullptr && !unwanted(PChar, PMob) && !leaveForPlayers(PChar, PMob) && egAllowsPull(PChar, PMob) &&
           (choice == nullptr || choice->only.empty() || asked(PChar, PMob));
}

auto nearestAny(CCharEntity* PChar, const Pull& pull) -> CMobEntity*
{
    CMobEntity* PBest = nullptr;
    float       best2 = 0.0f;
    snapshotLive(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            const float away2 = distanceSquared(pull.camp, PMob->loc.p);
            if (PBest != nullptr && away2 >= best2)
            {
                return;
            }
            if (loosePullable(PChar, PMob))
            {
                PBest = PMob;
                best2 = away2;
            }
        });
    return PBest;
}

auto runTime(const float yalms) -> std::chrono::milliseconds
{
    return std::chrono::milliseconds(static_cast<int64>(yalms / kRunSpeed * 1000.0f));
}

auto wordsOf(const std::string& text) -> std::vector<std::string>
{
    std::vector<std::string> words;
    std::string              word;
    for (const char c : text + ' ')
    {
        if (std::isalpha(static_cast<unsigned char>(c)))
        {
            word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        else if (!word.empty())
        {
            words.push_back(word);
            word.clear();
        }
    }
    return words;
}

auto singular(std::string word) -> std::string
{
    if (word.size() > 3 && word.ends_with('s') && !word.ends_with("ss"))
    {
        word.pop_back();
    }
    return word;
}

// Edits apart, a swapped pair counting as one: "seige" is one from "siege".
auto typos(const std::string& a, const std::string& b) -> std::size_t
{
    std::vector<std::vector<std::size_t>> d(a.size() + 1, std::vector<std::size_t>(b.size() + 1));
    for (std::size_t i = 0; i <= a.size(); ++i)
    {
        d[i][0] = i;
    }
    for (std::size_t j = 0; j <= b.size(); ++j)
    {
        d[0][j] = j;
    }
    for (std::size_t i = 1; i <= a.size(); ++i)
    {
        for (std::size_t j = 1; j <= b.size(); ++j)
        {
            d[i][j] = std::min({ d[i - 1][j] + 1, d[i][j - 1] + 1, d[i - 1][j - 1] + (a[i - 1] == b[j - 1] ? 0 : 1) });
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1])
            {
                d[i][j] = std::min(d[i][j], d[i - 2][j - 2] + 1);
            }
        }
    }
    return d[a.size()][b.size()];
}

// The map loads lua from ./scripts (luautils). That directory is the script root. A process whose
// cwd is elsewhere still has the scripts next to the binary, or in a parent of the build directory.
auto openMobFamilies() -> std::ifstream
{
    const std::filesystem::path rel{ "scripts/enum/mob_family.codegen.lua" };
    std::ifstream               in{ std::filesystem::path(".") / rel };
    if (in)
    {
        return in;
    }
    std::error_code ec;
    auto            dir = std::filesystem::read_symlink("/proc/self/exe", ec);
    if (ec)
    {
        return {};
    }
    dir = dir.parent_path();
    for (int hop = 0; hop < 6 && !dir.empty(); ++hop)
    {
        std::ifstream next{ dir / rel };
        if (next)
        {
            return next;
        }
        const auto parent = dir.parent_path();
        if (parent == dir)
        {
            break;
        }
        dir = parent;
    }
    return {};
}

// Full family names from the enum ("bat", "lizard", "sea monk"). Not the pieces of a compound:
// "monk" from Sea Monk would make "can the monk pull" a missing monster. A failed read is not cached:
// the file is tried again after 2 minutes, and only one caller loads it at a time.
auto familyNames() -> const std::set<std::string>&
{
    static std::set<std::string> names;
    static const std::set<std::string> empty;
    static std::mutex                  gate;
    static std::atomic<bool>           loaded{ false };
    static timer::time_point           failedAt{};
    static bool                        warned = false;

    if (loaded.load(std::memory_order_acquire))
    {
        return names;
    }
    const std::lock_guard lock(gate);
    if (loaded.load(std::memory_order_relaxed))
    {
        return names;
    }
    const auto now = timer::now();
    if (failedAt != timer::time_point{} && now < failedAt + std::chrono::minutes(2))
    {
        return empty;
    }
    auto in = openMobFamilies();
    if (!in)
    {
        failedAt = now;
        if (!warned)
        {
            warned = true;
            ShowWarningFmt("bots: couldn't read scripts/enum/mob_family.codegen.lua; family names stay empty until the file can be read");
        }
        return empty;
    }
    std::set<std::string> parsed;
    {
        std::string line;
        while (std::getline(in, line))
        {
            const auto eq = line.find('=');
            if (eq == std::string::npos)
            {
                continue;
            }
            auto end = eq;
            while (end > 0 && std::isspace(static_cast<unsigned char>(line[end - 1])))
            {
                --end;
            }
            auto start = end;
            while (start > 0 && (std::isupper(static_cast<unsigned char>(line[start - 1])) || line[start - 1] == '_'))
            {
                --start;
            }
            if (start == end)
            {
                continue;
            }
            const auto raw = line.substr(start, end - start);
            if (raw == "UNCLASSIFIED")
            {
                continue;
            }
            std::string name;
            std::string word;
            const auto  keep = [&]()
            {
                if (!word.empty())
                {
                    name += (name.empty() ? "" : " ") + singular(word);
                    word.clear();
                }
            };
            for (const char c : raw)
            {
                if (c == '_')
                {
                    keep();
                }
                else
                {
                    word += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
                }
            }
            keep();
            if (!name.empty())
            {
                parsed.insert(std::move(name));
            }
        }
    }
    names = std::move(parsed);
    loaded.store(true, std::memory_order_release);
    if (warned)
    {
        ShowInfoFmt("bots: family names loaded from scripts/enum/mob_family.codegen.lua");
    }
    return names;
}

// A word of the line against a word of a monster's name: plurals and a typo in a longer word allowed.
auto sameWord(const std::string& said, const std::string& name) -> bool
{
    const auto a = singular(said);
    const auto b = singular(name);
    return a == b || (std::min(a.size(), b.size()) >= 4 && typos(a, b) <= 1);
}

// The kinds of monster a line names: "Siege Bats" names Siege Bat alone, a bare "bats" every kind of bat.
auto namedKinds(const std::string& text, const std::map<std::string, std::string>& kinds) -> std::vector<std::string>
{
    // The instruction's own words never name a monster ("only" is one typo from "orly").
    static const std::set<std::string> kInstruction = { "pull", "pulls", "pulling", "only", "just", "dont", "stop", "more", "the", "and", "please", "plz", "pls",
                                                         "hunt", "hunting", "kill", "killing" };
    std::vector<std::string> said;
    std::ranges::copy_if(wordsOf(text), std::back_inserter(said), [](const std::string& word) { return !kInstruction.contains(word); });
    const auto saidWord = [&](const std::string& word) { return std::ranges::any_of(said, [&](const std::string& s) { return sameWord(s, word); }); };

    std::vector<std::string> named;
    std::set<std::string>    covered; // last words of kinds named in full
    for (const auto& kind : kinds | std::views::keys)
    {
        const auto parts = wordsOf(kind);
        if (parts.size() > 1 && std::ranges::all_of(parts, saidWord))
        {
            named.push_back(kind);
            covered.insert(singular(parts.back()));
        }
    }
    for (const auto& kind : kinds | std::views::keys)
    {
        const auto parts = wordsOf(kind);
        if (!parts.empty() && !std::ranges::contains(named, kind) && !covered.contains(singular(parts.back())) && saidWord(parts.back()))
        {
            named.push_back(kind);
        }
    }
    return named;
}

// "A", "A and B", "A, B and C".
auto listed(const std::vector<std::string>& names) -> std::string
{
    std::string out;
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        out += (i == 0 ? "" : i + 1 == names.size() ? " and " : ", ") + names[i];
    }
    return out;
}

void finish(Pull& pull, const timer::time_point tick, const char* why)
{
    // S415 R37c: a pull that never landed (gone, taken, wandered, timed out, called back, the leader left,
    // the healer dry) is not a pull for the clock: its time out counts as NoPreyInWindow.
    if (pull.clockLeftMs != 0)
    {
        if (partyLocalFirstOn() && pull.clockKind != pullclock::MoveKind::Stay)
        {
            pullclock::onPullFailed(pull.campClock, pull.clockLeftMs, partyLocalMs(tick));
        }
        pull.clockLeftMs = 0;
    }
    const auto* PPuller = zoneutils::GetChar(pull.pullerId);
    ShowInfoFmt("bots: pull by {} ended: {}", PPuller != nullptr ? PPuller->getName() : std::to_string(pull.pullerId), why);
    pull.announced = false;
    pull.force     = false;
    pull.stage     = Stage::Waiting;
    pull.mob       = {};
    pull.stageAt   = tick;
}

} // namespace

static_assert(arrived::kSpotDrift == kCampDrift, "an arrived pull uses the drift pull() already pauses on");
static_assert(arrived::kFarAtCamp == partyready::kFarFreeAtCamp, "the arrival bar uses pull-without-far's four");

// The arrival bar's count. Alive (PAI first), in this zone, HP at least partyReady's 70,
// within the gather range (40). A WHM, RDM, SCH, or GEO/WHM with MP is the healer. Trusts are not members.
auto arrivedSpot(const CCharEntity* PChar, const position_t& camp) -> ArrivedSpot
{
    ArrivedSpot out;
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return out;
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember->PAI == nullptr || PMember->isDead() || PMember->loc.zone == nullptr)
        {
            continue;
        }
        if (PMember->getZone() != PChar->getZone() || PMember->GetHPP() < 70)
        {
            continue;
        }
        if (distance(PMember->loc.p, camp) > bots::kGatherRange)
        {
            continue;
        }
        ++out.count;
        const auto job       = PMember->GetMJob();
        const bool whmRdmSch = job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH;
        const bool geoWhm    = job == xi::Job::GEO && PMember->GetSJob() == xi::Job::WHM;
        if (partyready::farHealerCounts(geoWhm, whmRdmSch, PMember->GetMaxMP() > 0))
        {
            out.healer = true;
        }
    }
    return out;
}

// For !bot: the party's camp and puller, and where the pull is at.
auto pullStatus(const CCharEntity* PChar) -> std::string
{
    const auto* pull    = pullFor(PChar);
    const auto* PLeader = leaderOfParty(PChar);
    if (pull == nullptr || PLeader == nullptr)
    {
        return "Camp: none";
    }

    static constexpr std::array<const char*, 3> stages = { "waiting at camp", "heading out", "bringing it back" };
    std::string puller = "nobody pulling";
    if (pull->pullerId != 0)
    {
        const auto* PPuller = zoneutils::GetChar(pull->pullerId);
        const auto* PMob    = pull->mob.resolve<CMobEntity>();
        puller = fmt::format("puller {} {}{}", PPuller ? PPuller->getName() : std::string("?"), stages[static_cast<std::size_t>(pull->stage)],
                             PMob ? fmt::format(" ({} lv{})", prettyName(PMob->getName()), PMob->GetMLevel()) : std::string());
    }
    const bool here   = campSpot(PChar).has_value();
    const auto choice = pullChoiceText(PChar);
    return fmt::format("Camp: {:.0f},{:.0f}, leader {:.0f}y from it{}; {}{}", pull->camp.x, pull->camp.z, distance(PLeader->loc.p, pull->camp),
                       here ? "" : " (paused)", puller, choice.empty() ? "" : "; " + choice);
}

// Naming a puller keeps the camp (only "camp here" moves it), and naming the one already pulling changes nothing.
void moveCamp(CBattleEntity* PLeader, const position_t& pos)
{
    if (PLeader == nullptr)
    {
        return;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.ordered)
    {
        return;
    }
    // S415 R23: a camp that really moved settles again once the party gathers there (kNewCampSettleMs).
    // R24: and a capped ready hold ends (the cap does not carry to the new camp), and the link rule's stall starts over.
    // S415 R37: one reset for every per-stay field (resetStay) in place of the hand-picked list.
    if (partyLocalFirstOn() && partyready::campMoved(it->second.zone != PLeader->getZone(), distance(it->second.camp, pos)))
    {
        resetStay(it->second);
    }
    else if (partyready::campMoved(it->second.zone != PLeader->getZone(), distance(it->second.camp, pos)))
    {
        it->second.campAtMs     = 0;
        it->second.readyCapped  = false;
        it->second.readySinceMs = 0;
        it->second.linkStall    = {};
        it->second.readyWaived.clear(); // S415 R25
        it->second.farFreeSaid.clear();
        it->second.compStall = {};      // S415 R26: the composition cap's stall starts over at the new camp
        it->second.capStuck  = {};      // S415 R36d: with readyCapped
    }
    it->second.camp = pos;
    it->second.zone = PLeader->getZone();
    it->second.shortStall = {}; // S415 R21: a new spot starts the short party's stall over (R22: and ends a lift)
    it->second.boundDry   = {}; // S415 R32: and the bound-dry mark
    notePullZones();
}

void setPuller(CBattleEntity* PLeader, const uint32 pullerId, const bool fromArrived)
{
    if (PLeader == nullptr) // a party between leaders, e.g. right after a leading bot logs out (issue #5)
    {
        return;
    }
    auto it = pulls.find(PLeader->id);
    // Same helper again: the follow camp stays. Naming someone else ("Kost pull") ends it first,
    // so followCamp and followReach are not handed to the new puller.
    if (it != pulls.end() && it->second.followCamp && huntHelpFixOn() && it->second.pullerId == pullerId)
    {
        return;
    }
    if (it != pulls.end() && huntHelpFixOn() && followCampEndsOnNewPuller(it->second.followCamp, it->second.pullerId, pullerId))
    {
        const auto helperId = it->second.pullerId;
        Choice     kept;
        const auto choice = choices.find(PLeader->id);
        const bool had    = choice != choices.end();
        if (had)
        {
            kept = choice->second;
        }
        endFollowCamp(helperId);
        if (had)
        {
            choices[PLeader->id] = std::move(kept);
        }
        it = pulls.find(PLeader->id);
    }
    if (it != pulls.end() && it->second.zone == PLeader->getZone())
    {
        if (it->second.pullerId == pullerId)
        {
            return;
        }
        auto& pull     = it->second;
        pull.pullerId  = pullerId;
        pull.stage     = Stage::Waiting;
        pull.mob       = {};
        pull.announced = false;
        pull.waitSaid.clear();
        pull.lookAtMs  = partyLocalMs(timer::now());
    }
    else
    {
        position_t camp = PLeader->loc.p;
        if (PLeader->objtype == TYPE_PC)
        {
            if (const auto center = tableSpotCenter(static_cast<CCharEntity*>(PLeader)))
            {
                camp = *center;
            }
        }
        auto& created       = pulls[PLeader->id];
        created             = Pull{ .pullerId = pullerId, .zone = PLeader->getZone(), .camp = camp };
        created.lookAtMs    = partyLocalMs(timer::now());
        created.fromArrived = fromArrived;
        created.jugnerRule  = noJugnerPartyCampsOn();
        notePullZones();
    }
    const auto* PPuller = zoneutils::GetChar(pullerId);
    ShowInfoFmt("bots: {} is pulling for {}'s party", PPuller != nullptr ? PPuller->getName() : std::to_string(pullerId), PLeader->getName());
}

void stopPulling(CBattleEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    if (const auto it = pulls.find(PLeader->id); it != pulls.end())
    {
        it->second.pullerId = 0;
        it->second.stage    = Stage::Waiting;
        it->second.restFull = false; // R22 audit: no rest is left on with nobody pulling
        it->second.readyKneel = false; // S415 R23: nor a ready-check kneel
    }
}

void setCamp(CBattleEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    auto& pull   = pulls[PLeader->id];
    if (partyLocalFirstOn() && partyready::campMoved(pull.zone != PLeader->getZone(), distance(pull.camp, PLeader->loc.p)))
    {
        resetStay(pull); // S415 R37
    }
    else if (partyready::campMoved(pull.zone != PLeader->getZone(), distance(pull.camp, PLeader->loc.p)))
    {
        pull.campAtMs     = 0; // S415 R23: a new camp settles again
        pull.readyCapped  = false; // S415 R24: a capped ready hold ends with the camp move
        pull.readySinceMs = 0;
        pull.linkStall    = {}; // S415 R24: the link rule's stall starts over at the new camp
        pull.readyWaived.clear(); // S415 R25
        pull.farFreeSaid.clear();
        pull.compStall = {};      // S415 R26
        pull.capStuck  = {};      // S415 R36d: with readyCapped
    }
    pull.zone    = PLeader->getZone();
    pull.camp    = PLeader->loc.p;
    pull.ordered = true; // a set_camp order. autoCamp leaves this spot alone.
    pull.jugnerRule = noJugnerPartyCampsOn();
    pull.shortStall = {}; // S415 R22: a new spot ends a lifted short cap
    pull.boundDry   = {}; // S415 R32
    notePullZones();
    ShowInfoFmt("bots: {}'s party camps at {:.0f},{:.0f}", PLeader->getName(), pull.camp.x, pull.camp.z);
}

auto placeFollowCamp(CBattleEntity* PLeader, const position_t& pos, const uint32 pullerId, const float reach) -> bool
{
    if (PLeader == nullptr || pullerId == 0)
    {
        return false;
    }
    const auto* who = zoneutils::GetChar(pullerId);
    if (who == nullptr || who->loc.zone == nullptr)
    {
        return false;
    }
    if (PLeader->loc.zone != nullptr)
    {
        setCamp(PLeader);
    }
    auto& pull       = pulls[PLeader->id];
    pull.camp        = pos;
    pull.zone        = who->getZone(); // the player's zone, not a party leader who is somewhere else
    pull.pullerId    = pullerId;
    pull.stage       = Stage::Waiting;
    pull.mob         = {};
    pull.ordered     = true;
    pull.followCamp  = true;
    pull.followReach = reach;
    pull.lookAtMs    = partyLocalMs(timer::now());
    notePullZones();
    ShowInfoFmt("bots: {} camps at the player's spot {:.0f},{:.0f} and pulls", who->getName(), pos.x, pos.z);
    return true;
}

void shiftFollowCamp(CBattleEntity* PLeader, const position_t& pos)
{
    if (PLeader == nullptr)
    {
        return;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || !it->second.followCamp)
    {
        return;
    }
    it->second.camp = pos;
    if (const auto* who = zoneutils::GetChar(it->second.pullerId); who != nullptr && who->loc.zone != nullptr)
    {
        it->second.zone = who->getZone();
    }
}

auto followCampLeashed(const CBattleEntity* PLeader) -> bool
{
    if (PLeader == nullptr)
    {
        return false;
    }
    const auto it = pulls.find(PLeader->id);
    return it != pulls.end() && it->second.followCamp;
}

void releaseFollowLeash(CBattleEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || !it->second.followCamp)
    {
        return;
    }
    it->second.followCamp  = false;
    it->second.followReach = 0.0f;
}

void endFollowCamp(const uint32 charId)
{
    if (charId == 0)
    {
        return;
    }
    std::vector<uint32> leaders;
    for (const auto& [leaderId, pull] : pulls)
    {
        if (pull.followCamp && (leaderId == charId || pull.pullerId == charId))
        {
            leaders.push_back(leaderId);
        }
    }
    for (const auto leaderId : leaders)
    {
        auto* leader = zoneutils::GetChar(leaderId);
        if (leader == nullptr)
        {
            pulls.erase(leaderId);
            choices.erase(leaderId);
            notePullZones();
            continue;
        }
        // The row is the follow camp. Leaving it with the flag cleared still counts as a camp
        // (hasPull, campBlocked) and the next party in the zone does not start clean.
        breakCamp(leader);
    }
}

void commitPullChoice()
{
    gChoiceUndo = {};
}

void rollbackPullChoice()
{
    if (!gChoiceUndo.pending)
    {
        return;
    }
    if (gChoiceUndo.had)
    {
        choices[gChoiceUndo.leader] = std::move(gChoiceUndo.saved);
    }
    else
    {
        choices.erase(gChoiceUndo.leader);
    }
    gChoiceUndo = {};
}

void markFollowCampPlaced(const uint32 leaderId)
{
    gFollowPlaced = leaderId;
}

auto takeFollowCampPlaced() -> uint32
{
    const auto id = gFollowPlaced;
    gFollowPlaced = 0;
    return id;
}

void undoPlacedFollowCamp(const uint32 leaderId)
{
    if (leaderId == 0)
    {
        return;
    }
    if (auto* leader = zoneutils::GetChar(leaderId); leader != nullptr)
    {
        if (followCampLeashed(leader))
        {
            breakCamp(leader);
        }
        return;
    }
    if (const auto it = pulls.find(leaderId); it != pulls.end() && it->second.followCamp)
    {
        pulls.erase(it);
        choices.erase(leaderId);
        notePullZones();
    }
}

auto followHoldSay(CCharEntity* PChar, const position_t& at) -> std::string
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->loc.zone == nullptr)
    {
        return {};
    }
    // A copy: waitingOn stamps clocks and the far-member log. This look must not write the party's pull.
    Pull look;
    auto copied = false;
    if (PChar->PParty != nullptr)
    {
        if (const auto* leader = PChar->PParty->GetLeader(); leader != nullptr)
        {
            if (const auto it = pulls.find(leader->id); it != pulls.end())
            {
                look   = it->second;
                copied = true;
            }
        }
    }
    if (!copied)
    {
        for (const auto* member : withTrusts(PChar))
        {
            if (member != nullptr)
            {
                look.farFreeSaid.insert(member->id);
            }
        }
    }
    look.followCamp = true;
    look.ordered    = true;
    look.zone       = PChar->getZone();
    look.camp       = at;
    const auto held = waitingOn(PChar, look, 0.0f, timer::now());
    if (held.first.empty())
    {
        return {};
    }
    if (!held.second.empty())
    {
        return held.second;
    }
    // A single fight ("busy") has a key and no line. pull() holds; the gate has to say why.
    return "Waiting: the party is in a fight.";
}

auto huntFollowBlock(CCharEntity* PChar, const position_t& at, const float reach, const bool named) -> HuntPullBlock
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr)
    {
        return HuntPullBlock::Range;
    }
    const auto lv    = pullLevels(PChar, PChar->getZone(), at, nullptr);
    const int  level = lv.level;
    const int  tough = lv.toughest;
    bool       inRange = false;
    bool       conOk   = false;
    snapshotMobs(PChar->loc.zone, [&](CMobEntity* PMob)
    {
        if (PMob == nullptr || PMob->PAI == nullptr)
        {
            return;
        }
        if (distance(at, PMob->loc.p) > reach)
        {
            return;
        }
        if (takenByPuller(PChar, PMob))
        {
            return;
        }
        if (named)
        {
            if (!asked(PChar, PMob))
            {
                return;
            }
        }
        else if (unwanted(PChar, PMob))
        {
            return;
        }
        // unpullable's distance is spotPullReach. The leash is `reach`, checked above, so "too far" still counts.
        const auto* why = unpullable(PChar, PMob, at, level, kFallbackGap, tough);
        if (why == nullptr || std::string_view(why) == "too far")
        {
            inRange = true;
            conOk   = true;
            return;
        }
        if (std::string_view(why) == "wrong level")
        {
            inRange = true;
        }
    });
    if (!inRange)
    {
        return HuntPullBlock::Range;
    }
    if (!conOk)
    {
        return HuntPullBlock::Con;
    }
    return HuntPullBlock::None;
}

void breakCamp(CBattleEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    pulls.erase(PLeader->id);
    choices.erase(PLeader->id);
    notePullZones();
}

// The party is standing in some other zone than the one this pull was made for. Left in place, hasPull stays
// true and a town party never looks for a camp to head to.
void dropCampIfLeft(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    auto* PLeader = PChar->PParty->GetLeader();
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.zone == PLeader->getZone())
    {
        return;
    }
    pulls.erase(it);
    choices.erase(PLeader->id);
    notePullZones();
}

auto pullerOf(const CCharEntity* PChar) -> uint32
{
    const auto* pull = pullFor(PChar);
    return pull != nullptr ? pull->pullerId : 0;
}

// S415 R44b: a real player in this party waived the composition cap ("pull anyway", Pull::playerWaived).
auto playerWaivedCap(const CCharEntity* PChar) -> bool
{
    const auto* pull = PChar != nullptr ? pullFor(PChar) : nullptr;
    return pull != nullptr && pull->playerWaived;
}

// S415 R23: the party's puller is out on a pull (heading out or bringing it back).
auto pullerOut(const CCharEntity* PChar) -> bool
{
    const auto* pull = PChar != nullptr ? pullFor(PChar) : nullptr;
    return pull != nullptr && pull->pullerId != 0 && pull->stage != Stage::Waiting;
}

// S415 R24: combatTarget's camp rule holds (partyready::campRuleHolds): the party holds a camp in this bot's zone
// (not a city), the bot has no assist order, and the leader is within the camp drift or is the puller (a leading
// puller out on a pull drifts past kCampDrift, which campSpot reads as no camp).
auto campRuleFor(const CCharEntity* PChar, const bool assistOrder) -> bool
{
    const auto* pull    = PChar != nullptr ? pullFor(PChar) : nullptr;
    const auto* PLeader = PChar != nullptr ? leaderOfParty(PChar) : nullptr;
    const bool  camped  = pull != nullptr && PLeader != nullptr && pull->zone == PChar->getZone() && PChar->loc.zone != nullptr &&
                         (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) == 0;
    const bool leaderNear  = camped && PLeader->getZone() == PChar->getZone() && distance(PLeader->loc.p, pull->camp) <= kCampDrift;
    // R24 audit: only while the leader-puller is really out on a pull; a Waiting leader-puller away from camp is led.
    const bool leaderPulls = camped && pull->pullerId != 0 && pull->pullerId == PLeader->id && pull->stage != Stage::Waiting;
    return partyready::campRuleHolds(camped, leaderNear, leaderPulls, assistOrder);
}

auto pullZoneIs(const CCharEntity* PChar, const xi::ZoneId zone) -> bool
{
    const auto* pull = PChar != nullptr ? pullFor(PChar) : nullptr;
    return pull != nullptr && pull->zone == zone;
}

auto hasPull(const CCharEntity* PChar) -> bool
{
    return pullFor(PChar) != nullptr;
}

auto pullMadeOnTrip(const CCharEntity* PChar) -> bool
{
    const auto* pull = pullFor(PChar);
    return pull != nullptr && pull->madeOnTrip;
}

// S415 R30 (5): the leader bot's trip is over: a Pull it made on the way is now an ordinary camp.
void clearPullTripMark(const uint32 leaderId)
{
    if (const auto it = pulls.find(leaderId); it != pulls.end())
    {
        it->second.madeOnTrip = false;
    }
}

auto pullChoiceText(const CCharEntity* PChar) -> std::string
{
    const auto* choice = choiceFor(PChar);
    if (choice == nullptr)
    {
        return {};
    }
    std::string out;
    if (!choice->only.empty())
    {
        out += fmt::format("Pulling only {}.", listed(choice->only));
    }
    if (!choice->avoid.empty())
    {
        out += fmt::format("{}Not pulling {}.", out.empty() ? "" : " ", listed(choice->avoid));
    }
    return out;
}

// The names on the "only" list, "Rock Lizard, Walking Sapling and Vulture", or empty.
auto pullOnlyList(const CCharEntity* PChar) -> std::string
{
    const auto* choice = choiceFor(PChar);
    if (choice == nullptr || choice->only.empty())
    {
        return {};
    }
    return listed(choice->only);
}

// "pull bats only", "Siege Bats and Borer Beetles ONLY", "don't pull soldiers", "pull anything": what the party's puller goes
// for, read from the line here because the model took "bats only" for "stop pulling". The note for the bot that answers, or
// nothing when the line isn't about what to pull. A pool bot's own line is not a request, same as the other orders.
auto pullChoice(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>
{
    auto* PLeader = PSpeaker != nullptr ? leaderOfParty(PSpeaker) : nullptr;
    if (PLeader == nullptr || PSpeaker->loc.zone == nullptr || isPoolChar(PSpeaker->id))
    {
        return std::nullopt;
    }

    const auto said = lowerCase(text);
    const auto armChoice = [&]()
    {
        if (gChoiceUndo.pending)
        {
            return;
        }
        gChoiceUndo.pending = true;
        gChoiceUndo.leader  = PLeader->id;
        if (const auto it = choices.find(PLeader->id); it != choices.end())
        {
            gChoiceUndo.had   = true;
            gChoiceUndo.saved = it->second;
        }
    };
    if (saysPhrase(said, { "pull anything", "pull everything", "pull whatever", "anything is fine", "anything goes", "any monster", "any mob" }))
    {
        if (!choices.contains(PLeader->id))
        {
            return std::nullopt;
        }
        armChoice();
        choices.erase(PLeader->id);
        return "You were just told to pull anything again, and you will.";
    }

    std::map<std::string, std::string> kinds; // each kind of monster in the zone, lower case to as shown
    snapshotMobs(PSpeaker->loc.zone, 
        [&](CMobEntity* PMob)
        {
            if (PMob->m_Type == xi::MobType::Normal && PMob->PMaster == nullptr)
            {
                kinds.emplace(lowerCase(prettyName(PMob->getName())), prettyName(PMob->getName()));
            }
        });
    std::vector<std::string> named;
    for (const auto& kind : namedKinds(said, kinds))
    {
        named.push_back(kinds.at(kind));
    }
    if (named.empty())
    {
        // "Kost, you pull" names who pulls. It is not a list of monsters.
        if (saysPhrase(said, { "you pull", "you're pulling", "youre pulling", "you're the puller", "youre the puller", "be the puller", "be puller",
                               "start pulling", "pull for us", "pull for me", "somebody pull", "someone pull", "anyone pull", "anybody pull" }))
        {
            return std::nullopt;
        }
        // "pull hate" is provoke. "stop pulling and follow me" and "just cure me" are other orders.
        // "only" and "just" on their own are not a missing monster.
        if (saysPhrase(said, { "hate", "aggro", "stop pulling", "no more pulls", "don't pull", "dont pull", "do not pull", "i'll pull", "ill pull",
                               "i will pull", "let me pull", "follow", "come here", "come to me", "cure", "cures", "heal", "shell", "protect", "raise",
                               "rest", "stay", "wait here", "attack", "provoke", "voke" }))
        {
            return std::nullopt;
        }
        // "hunt lizards" when no lizard is in the zone. "nice pull" and "kill it" have no prey word left.
        static const std::set<std::string> kFiller = {
            "pull", "pulls", "pulling", "hunt", "hunting", "kill", "killing", "only", "just", "dont", "stop", "more", "the", "and", "or", "please", "plz", "pls",
            "a", "an", "some", "of", "to", "for", "me", "you", "your", "youre", "re", "my", "our", "we", "us", "lets", "let", "go", "now", "here", "there", "camp",
            "camps", "mob", "mobs", "monster", "monsters", "it", "that", "this", "them", "one", "add", "something", "anything", "can", "will", "who", "should",
            "all", "these", "those", "on", "in", "at", "up", "out", "back", "from", "with", "is", "are", "be", "nice", "good", "great", "thanks", "thank", "wow",
            "bad", "gg", "np", "ty", "ok", "okay", "hey",
        };
        const auto memberWord = [&](const std::string& word)
        {
            if (PSpeaker->PParty == nullptr)
            {
                return false;
            }
            for (const auto* PMember : PSpeaker->PParty->members)
            {
                if (PMember != nullptr && lowerCase(PMember->getName()) == word)
                {
                    return true;
                }
            }
            return false;
        };
        // "pull slower", "kill everything", "I can pull if you want" have a spare word that is not a monster.
        // Say the monster is missing only when a leftover word is a family name, or a fuzzy hit on a mob in this zone.
        std::vector<std::string> content;
        for (const auto& word : wordsOf(said))
        {
            if (!kFiller.contains(word) && !memberWord(word))
            {
                content.push_back(word);
            }
        }
        const bool prey = saysPhrase(said, { "hunt", "hunting", "kill", "killing", "pull", "pulls", "pulling" });
        std::string phrase;
        for (const auto& word : content)
        {
            phrase += (phrase.empty() ? "" : " ") + singular(word);
        }
        const auto padded = " " + phrase + " ";
        bool       family = false;
        for (const auto& name : familyNames())
        {
            if (padded.find(" " + name + " ") != std::string::npos)
            {
                family = true;
                break;
            }
        }
        // Shorter than 6, one typo matches a different word ("sleep" / "sheep"). Zone names only, and only the long ones.
        const bool fuzzy = !family && std::ranges::any_of(content, [&](const std::string& word)
                                                         {
                                                             if (word.size() < 6)
                                                             {
                                                                 return false;
                                                             }
                                                             for (const auto& kind : kinds | std::views::keys)
                                                             {
                                                                 for (const auto& part : wordsOf(kind))
                                                                 {
                                                                     if (part.size() >= 6 && sameWord(word, part))
                                                                     {
                                                                         return true;
                                                                     }
                                                                 }
                                                             }
                                                             return false;
                                                         });
        if (prey && (family || fuzzy))
        {
            return "You were just told to pull something that isn't in this zone. Say you don't see it; don't claim to be pulling it.";
        }
        return std::nullopt;
    }

    const bool avoid = saysPhrase(said, { "don't pull", "dont pull", "do not pull", "stop pulling", "no more", "avoid", "skip", "leave the", "not the", "except", "but not",
                                          "don't hunt", "dont hunt", "do not hunt", "don't kill", "dont kill", "do not kill" });
    // Pull-list wording only: "only X", "pull X", "pull only X", "hunt X for camp", "we hunt X".
    // "just", "stick to" and "go for" were already list wording. "kill" and a bare "hunt" are not.
    const bool listWords = saysPhrase(said, { "only", "just", "pull", "pulls", "pulling", "stick to", "go for" });
    const bool huntWords = saysPhrase(said, { "hunt", "hunting" });
    const bool huntCamp  = huntWords && (saysPhrase(said, { "for camp" }) || saysPhrase(said, { "we hunt", "we hunting", "we're hunting", "were hunting" }));
    const bool killWords = saysPhrase(said, { "kill", "killing", "attack", "attacking" });
    // "only" / "just" / "stick to" / "go for" still edit the list while a fight is up. "pull the bat" does not, when that bat is already on the party.
    const bool lockedList = avoid || saysPhrase(said, { "only", "just", "stick to", "go for" });
    bool       partyFight = PSpeaker->PAI != nullptr && (PSpeaker->PAI->IsEngaged() || PSpeaker->GetBattleTarget() != nullptr);
    if (!partyFight && PSpeaker->PParty != nullptr)
    {
        partyFight = std::ranges::any_of(PSpeaker->PParty->members, [](const CBattleEntity* PMember)
                                        {
                                            return PMember != nullptr && PMember->PAI != nullptr &&
                                                   (PMember->PAI->IsEngaged() || PMember->GetBattleTarget() != nullptr);
                                        });
    }
    const auto onParty = partyMobs(PSpeaker);
    const bool namedOnParty = std::ranges::any_of(named, [&](const std::string& kind)
                                                 {
                                                     return std::ranges::any_of(onParty, [&](const CMobEntity* PMob)
                                                                                {
                                                                                    return PMob != nullptr && prettyName(PMob->getName()) == kind;
                                                                                });
                                                 });
    // "kill the bat" mid-fight, or naming a mob that is already on the party, is an attack. The brain and the keyword parser take it.
    if (!lockedList && !huntCamp && (namedOnParty || (killWords && partyFight)))
    {
        return std::nullopt;
    }
    // Bare "hunt lizards" at camp still names what to pull. The same line during a fight does not.
    const bool huntList = huntCamp || (huntWords && !partyFight && !namedOnParty);
    if (!avoid && !listWords && !huntList)
    {
        return std::nullopt;
    }

    armChoice();
    auto& choice = choices[PLeader->id];
    if (choice.zone != PSpeaker->getZone())
    {
        choice = Choice{ .zone = PSpeaker->getZone() };
    }
    ShowInfoFmt("bots: {}'s party {} {}", PLeader->getName(), avoid ? "leaves alone" : "pulls only", listed(named));

    if (avoid)
    {
        for (const auto& kind : named)
        {
            if (!std::ranges::contains(choice.avoid, kind))
            {
                choice.avoid.push_back(kind);
            }
            std::erase(choice.only, kind);
        }
        return fmt::format("You were just told not to pull {} from now on, and you won't.", listed(named));
    }
    choice.only = named;
    std::erase_if(choice.avoid, [&](const std::string& kind) { return std::ranges::contains(named, kind); });

    // Pulled at any level, since they were asked for; say so if they're well above the party.
    int lowest = 255;
    int highest = 0;
    snapshotMobs(PSpeaker->loc.zone, 
        [&](CMobEntity* PMob)
        {
            if (std::ranges::contains(named, prettyName(PMob->getName())))
            {
                lowest  = std::min<int>(lowest, PMob->GetMLevel());
                highest = std::max<int>(highest, PMob->GetMLevel());
            }
        });
    const int party = levelOf(PSpeaker);
    const auto tough = highest > party + toughestGap(PSpeaker)
                           ? fmt::format(" They're level {} to {} and the party's highest is {}, so they'll be tough.", lowest, highest, party)
                           : std::string();
    return fmt::format("You were just told to pull only {} from now on, and you will.{}", listed(named), tough);
}

// "come back", "wrong way": the puller drops the monster it's heading for and comes back to camp. Its note, or nothing.
auto recallPuller(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>
{
    auto* pull = PSpeaker != nullptr ? pullFor(PSpeaker) : nullptr;
    if (pull == nullptr || pull->pullerId == 0 || pull->stage == Stage::Waiting)
    {
        return std::nullopt;
    }

    const auto said = lowerCase(text);
    const bool back = saysPhrase(said, { "come back", "get back", "back to camp", "return to camp", "go back", "wrong way", "wrong direction", "where are you going",
                                         "where you going", "stop running" }) ||
                      (said.find("wrong") != std::string::npos && said.find("way") != std::string::npos);
    if (!back)
    {
        return std::nullopt;
    }

    if (pull->stage == Stage::Returning)
    {
        return "You were just called back; you're already bringing the monster to camp.";
    }

    const auto tick = timer::now();
    if (auto* PMob = pull->mob.resolve<CMobEntity>())
    {
        pull->gaveUpOn    = EntityId(PMob);
        pull->gaveUpUntil = tick + kGiveUpFor;
    }
    pull->heldUntil = tick + kRecallHold;
    finish(*pull, tick, "called back");
    return "You were just called back, so you dropped that pull and are coming back to camp.";
}

// Why the puller has nothing to go for right now, for its answer; empty when there is something.
// "pull anyway", "pull now", "don't wait" from the party leader (S415 R44: or a real player in the party): the puller goes now, ready or not, and takes anything the party
// hasn't ruled out if nothing passes the usual picks. Its note, or nothing.
auto pullAnyway(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>
{
    // S415 R44: a real player in the party may say it too, not only the leader (a bot often leads a player's party).
    // R44b: that non-leader path only with PARTY_LOCAL_FIRST, and only on explicit phrases (partycomp::playerPullAnyway:
    // "pull anyway", "just pull", "pull harder", "go ahead and pull"; never a question).
    const bool real   = PSpeaker != nullptr && !isPoolChar(PSpeaker->id);
    const bool leads  = PSpeaker != nullptr && PSpeaker->PParty != nullptr && PSpeaker->PParty->GetLeader() == PSpeaker;
    const bool member = !leads && real && PSpeaker->PParty != nullptr && partyLocalFirstOn();
    auto* pull = leads || member ? pullFor(PSpeaker) : nullptr;
    if (pull == nullptr || pull->pullerId == 0)
    {
        return std::nullopt;
    }

    const auto said = lowerCase(text);
    const bool now  = member ? partycomp::playerPullAnyway(said)
                             : (saysPhrase(said, { "pull", "pulling", "go" }) && saysPhrase(said, { "anyway", "anyways", "regardless", "already", "now" })) ||
                                  saysPhrase(said, { "just pull", "don't wait", "dont wait", "do not wait", "stop waiting" });
    if (!now)
    {
        return std::nullopt;
    }

    pull->force     = true;
    pull->heldUntil = {};
    // S415 R44: the player waives the composition cap for this Pull (capExempt), as before R44.
    if (real && partyLocalFirstOn() && !pull->playerWaived && partyHasRealPlayer(PSpeaker->PParty) && !capExempt(PSpeaker))
    {
        pull->playerWaived = true;
        const auto* PLead  = leaderOfParty(PSpeaker);
        ShowInfoFmt("bots: {}'s party: {} said pull anyway: composition cap off for this camp", PLead != nullptr ? PLead->getName() : PSpeaker->getName(),
                    PSpeaker->getName());
    }
    if (pull->stage != Stage::Waiting)
    {
        return "The leader just told you to pull anyway; you're already on it.";
    }
    return "The leader just told you to pull anyway, so you're going now, ready or not.";
}

// Why nothing can be pulled, as a clause a player can read ("of the 37 Eschan Wasp here, 30 more than 100 yalms from camp"); empty
// when something can.
auto pullBlocker(CCharEntity* PPuller) -> std::string
{
    auto* PLeader = PPuller != nullptr && PPuller->PParty != nullptr ? leaderOfParty(PPuller) : nullptr;
    if (PLeader == nullptr || PPuller->loc.zone == nullptr)
    {
        return {};
    }

    const auto* pull     = pullFor(PPuller);
    const auto  camp     = pull != nullptr ? pull->camp : PLeader->loc.p;
    const auto  lv       = pullLevels(PPuller, pull, camp);
    const int   level    = lv.level;
    const int   toughest = lv.toughest;
    const auto* choice   = choiceFor(PPuller);
    const bool  named    = choice != nullptr && !choice->only.empty();

    int                        total = 0;
    bool                       any   = false;
    std::map<std::string, int> reasons;
    snapshotMobs(PPuller->loc.zone, 
        [&](CMobEntity* PMob)
        {
            const int gap = PMob->GetMLevel() - level;
            if (PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr ||
                (named ? !asked(PPuller, PMob) : unwanted(PPuller, PMob) || gap < kFallbackGap || gap > toughest))
            {
                return;
            }
            ++total;
            const auto* why = unpullable(PPuller, PMob, camp, level, kFallbackGap, toughest);
            any             = any || why == nullptr;
            ++reasons[why != nullptr ? why : "ok"];
        });
    if (any)
    {
        return {};
    }

    const auto what = named ? listed(choice->only) : fmt::format("monsters level {} to {}", std::max(1, level + kFallbackGap), level + toughest);
    if (total == 0)
    {
        return fmt::format("there are no {} in this zone", what);
    }
    std::vector<std::string> parts;
    for (const auto& [why, n] : reasons)
    {
        const float reach = spotPullReach(PPuller);
        parts.push_back(fmt::format("{} {}", n, why == "busy or claimed" ? "claimed or already fighting" : why == "too far" ? fmt::format("more than {:.0f} yalms from camp", reach) : why));
    }
    return fmt::format("of the {} {} here, {}", total, what, fmt::join(parts, ", "));
}

auto pullOutlook(CCharEntity* PPuller) -> std::string
{
    const auto blocker = pullBlocker(PPuller);
    return blocker.empty() ? std::string() : fmt::format("But there's nothing for you to pull right now: {}. Say so plainly; don't say you're pulling.", blocker);
}

// What the party's puller is up to, for its answer to a line about pulling.
auto pullReport(CCharEntity* PPuller) -> std::string
{
    const auto* pull = PPuller != nullptr ? pullFor(PPuller) : nullptr;
    if (pull == nullptr || pull->pullerId != PPuller->id)
    {
        return {};
    }
    const auto* PMob = pull->mob.resolve<CMobEntity>();
    switch (pull->stage)
    {
        case Stage::Outbound:
            return PMob ? fmt::format("You're the party's puller, on your way to a {} (level {}), {:.0f} yalms from camp.", prettyName(PMob->getName()),
                                      PMob->GetMLevel(), distance(PMob->loc.p, pull->camp))
                        : "You're the party's puller, out looking for a monster.";
        case Stage::Returning:
            return PMob ? fmt::format("You're the party's puller, bringing a {} back to camp.", prettyName(PMob->getName()))
                        : "You're the party's puller, on your way back to camp.";
        case Stage::Waiting:
            break;
    }
    const auto outlook = pullOutlook(PPuller);
    return outlook.empty() ? "You're the party's puller, at camp; you go for the next one once the party has its HP and MP back."
                           : "You're the party's puller, at camp. " + outlook;
}

namespace
{

// The pool member pullerRank likes best, among those `ready` accepts. Lower rank wins. A tie keeps the earlier member.
template <typename Ready>
auto bestPuller(CParty* PParty, Ready&& ready) -> CBattleEntity*
{
    if (PParty == nullptr)
    {
        return nullptr;
    }
    CBattleEntity* PPuller = nullptr;
    for (auto* PMember : PParty->members)
    {
        if (PMember == nullptr || !ready(PMember))
        {
            continue;
        }
        if (PPuller == nullptr || pullerRank(PMember->GetMJob(), PMember->GetMLevel()) < pullerRank(PPuller->GetMJob(), PPuller->GetMLevel()))
        {
            PPuller = PMember;
        }
    }
    return PPuller;
}

auto stallMember(const CBattleEntity* PMember, const xi::ZoneId zone) -> campstall::Member
{
    campstall::Member view;
    if (PMember == nullptr)
    {
        return view;
    }
    view.id     = PMember->id;
    view.inZone = PMember->loc.zone != nullptr && PMember->getZone() == zone;
    if (const auto* PChar = dynamic_cast<const CCharEntity*>(PMember); PChar != nullptr)
    {
        view.zoning = charZoning(PChar);
    }
    view.alive = PMember->PAI != nullptr && !PMember->isDead();
    return view;
}

// A party is six. The buffer is the caller's, so a camped leader does not allocate on the tick.
auto fillStallMembers(const CParty* PParty, const xi::ZoneId zone, const std::span<campstall::Member> buf) -> std::span<campstall::Member>
{
    std::size_t n = 0;
    if (PParty == nullptr)
    {
        return buf.first(0);
    }
    for (const auto* PMember : PParty->members)
    {
        if (n >= buf.size())
        {
            break;
        }
        buf[n] = stallMember(PMember, zone);
        ++n;
    }
    return buf.first(n);
}

} // namespace

// The post-arrival, no-pull state. Not an established camp (no Pull yet), not a farm,
// not a head-out still walking, not a mission, not a real player's party.
auto arrivedNoPullOpen(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->PParty == nullptr || PLeader->PParty->GetLeader() != PLeader)
    {
        return false;
    }
    if (partyHasRealPlayer(PLeader->PParty))
    {
        return false;
    }
    const auto* who = missionBot(PLeader->id);
    if (who != nullptr && (who->mission || who->headingOut || who->returnUntil != timer::time_point{} || who->withPlayer))
    {
        return false;
    }
    const auto* rec = recruitFor(PLeader);
    if (rec == nullptr)
    {
        return false;
    }
    return arrived::postArrival(rec->atCamp, rec->farm, rec->campAvg > 0, false, false, false);
}

// NO_JUGNER_PARTY_CAMPS: this leader's party may not have a camp in Jugner Forest, where the leader stands. Real players
// first: a player in the party or its alliance (also one zoning, withPlayer), or one it is helping, may fight there. A
// farm, a mission or another trip keeps the spot it was given. Off: false.
auto jugnerCampRefused(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || PLeader->PParty == nullptr || PLeader->PParty->GetLeader() != PLeader ||
        !nojugner::skipsPartyCamp(noJugnerPartyCampsOn(), static_cast<uint16>(PLeader->getZone())))
    {
        return false;
    }
    const auto* who  = missionBot(PLeader->id);
    const auto* rec  = recruitFor(PLeader);
    const bool  real = partyHasRealPlayer(PLeader->PParty) || (who != nullptr && who->withPlayer) || huntHelpActive(PLeader->id) || followCampLeashed(PLeader);
    const bool  trip = (rec != nullptr && rec->farm) || (who != nullptr && (who->egFarm || who->egSit || who->mission || who->hourglass || who->bag));
    return nojugner::refusesBotCamp(true, nojugner::kJugnerForest, real, trip);
}

// The leader's Pull in Jugner was opened under the switch and nothing excuses it any more (the player left, the trip
// ended). Not in the middle of a fight. A Pull from before the switch is left to finish.
auto jugnerCampEnds(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr)
    {
        return false;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || !it->second.jugnerRule || PLeader->loc.zone == nullptr || it->second.zone != PLeader->getZone() || !jugnerCampRefused(PLeader))
    {
        return false;
    }
    // Only a living member's fight holds it: a dead member does not keep the camp open (partyBusy counts the dead).
    return std::ranges::none_of(PLeader->PParty->members, [](const CBattleEntity* PMember)
                                { return PMember != nullptr && !PMember->isDead() && PMember->PAI != nullptr && PMember->PAI->IsEngaged(); });
}

// A party of two or more bots on their own camps where its leader stands, with its best puller pulling.
// The caller asks once the party is together and fit; true while the party is camped.
auto autoCamp(CCharEntity* PLeader, const bool withPlayer) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return false;
    }
    // SUBHELP_FIX: a subjob-help party farms its item's mobs only. With PLAN_ARBITER_B a fight pause skips the subhelp
    // walker, the helper's tick reached here, and the 75 lifted the band to a wiki row of the farm zone (41.5.76 Grak,
    // Lower Delkfutt's 28-30): a Pull, a VT..IT window and a wipe. No Pull; any held one is broken. true: hold, do not hunt.
    if (subhelpFixOn() && subhelp::campRefused(true, subhelpParty(PLeader), PLeader->PParty != nullptr && partyHasRealPlayer(PLeader->PParty)))
    {
        if (pullFor(PLeader) != nullptr)
        {
            breakCamp(PLeader);
        }
        return true;
    }
    // A bot-only band of 10 or higher camps on its table row or at its gathering spot, not in a starter field or a nation's city.
    // A real player's party, and a camp a set_camp order placed, stay where they were put. The caller passes
    // withPlayer false so a puller can still be named. A farm or an errand keeps the spot it was given.
    bool ownSpot = withPlayer;
    if (!ownSpot && PLeader->PParty != nullptr && partyHasRealPlayer(PLeader->PParty))
    {
        ownSpot = true;
    }
    if (!ownSpot)
    {
        if (const auto* existing = pullFor(PLeader); existing != nullptr && existing->ordered)
        {
            ownSpot = true;
        }
        else if (const auto* rec = recruitFor(PLeader); rec != nullptr && rec->farm)
        {
            ownSpot = true;
        }
        else if (const auto* who = missionBot(PLeader->id); who != nullptr && (who->egFarm || who->egSit || who->mission || who->hourglass || who->bag))
        {
            ownSpot = true;
        }
    }
    if (!ownSpot && !partyAtOwnCamp(PLeader) && partyBandCenter(PLeader) >= 10 && !partyStrangerZone(PLeader, PLeader->getZone()))
    {
        if (pullFor(PLeader) != nullptr)
        {
            breakCamp(PLeader);
        }
        return false;
    }
    if (const auto* existing = pullFor(PLeader); existing != nullptr)
    {
        // A Pull that already exists never reached setPuller again, so a puller who left or died
        // stayed named and pull() never ran. Name another pool member who can look. Same zone only: setPuller in a
        // different zone would rebuild the camp on the leader.
        if (PLeader->PParty != nullptr && existing->zone == PLeader->getZone())
        {
            campstall::Member buf[16];
            const auto        members = fillStallMembers(PLeader->PParty, existing->zone, buf);
            const bool        stale   = campstall::pullerStale(existing->pullerId, members);
            if (campstall::replaceStalePuller(stale, partyHasRealPlayer(PLeader->PParty), existing->ordered))
            {
                const auto zone     = existing->zone;
                auto*      PNamed   = bestPuller(PLeader->PParty, [&](const CBattleEntity* PMember)
                {
                    return isPoolChar(PMember->id) && campstall::memberReady(stallMember(PMember, zone));
                });
                if (PNamed != nullptr)
                {
                    // The old puller will not finish an outbound pull. Close it before the new one is named,
                    // or the mob stays forgotten and the next look can claim a second.
                    if (const auto it = pulls.find(PLeader->id); it != pulls.end() && it->second.stage != Stage::Waiting)
                    {
                        finish(it->second, timer::now(), "puller replaced");
                    }
                    setPuller(PLeader, PNamed->id);
                }
            }
        }
        return campSpot(PLeader).has_value();
    }

    const auto type    = static_cast<uint16>(PLeader->loc.zone->GetTypeMask());
    const bool hunting = (type & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) != 0 &&
                         (type & static_cast<uint16>(xi::ZoneType::City)) == 0;
    if (withPlayer || !hunting || PLeader->PParty == nullptr || PLeader->PParty->members.size() < 2)
    {
        return false;
    }

    // NO_JUGNER_PARTY_CAMPS: no new camp here. The party re-forms and moves on (leaveJugnerCamp). true, not false: the
    // caller treats false as "not camped", and a ready party would hunt here instead.
    if (jugnerCampRefused(PLeader))
    {
        leaveJugnerCamp(PLeader);
        return true;
    }
    // A band row camp opens at its built spot only. true: hold, do not hunt (as a table spot the leader is outside of, below).
    if (!ownSpot && bandCampOffSpot(PLeader))
    {
        return true;
    }

    // The leader is eligible. A bard (or whoever pullerRank likes) who is leading should be the one who runs out.
    auto* PPuller = bestPuller(PLeader->PParty, [](const CBattleEntity* PMember) { return isPoolChar(PMember->id); });
    if (PPuller == nullptr)
    {
        return false;
    }

    // Only this arrival (no Pull yet). The rank winner can be a bot still in another zone.
    // Name someone alive at the spot. Nobody there: leave the party with no Pull. A later, better puller takes
    // over only through the existing rank path (a stale puller), not from here. A table spot the leader is
    // standing outside the drift of is not opened: pull() would hold it as "away" and the drop clock would stop.
    bool fromArrived = false;
    if (arrivedNoPullOpen(PLeader))
    {
        fromArrived = true;
        const auto center = tableSpotCenter(PLeader);
        auto       campAt = center;
        if (!campAt.has_value())
        {
            if (const auto* rec = recruitFor(PLeader); rec != nullptr && rec->atCamp)
            {
                campAt = rec->spot;
            }
        }
        float leaderDist = 0.0f;
        if (center.has_value())
        {
            leaderDist = distance(PLeader->loc.p, *center);
        }
        if (!arrived::spotNearEnough(center.has_value(), leaderDist) || !campAt.has_value())
        {
            // No Pull on a table spot the leader is outside the drift of. true, not false: the caller
            // treats false as "not camped", and a party that is ready then hunts instead of standing
            // for the 20-minute drop.
            return true;
        }
        const auto here = [&](const CBattleEntity* PMember) -> bool
        {
            if (PMember == nullptr || !isPoolChar(PMember->id))
            {
                return false;
            }
            const bool inZone = PMember->loc.zone != nullptr && PMember->getZone() == PLeader->getZone();
            const bool alive  = PMember->PAI != nullptr && !PMember->isDead();
            const bool atSpot = inZone && alive && distance(PMember->loc.p, *campAt) <= bots::kGatherRange;
            return arrived::pullerOk(inZone, alive, atSpot);
        };
        auto*      PHere        = bestPuller(PLeader->PParty, here);
        const bool winnerAtSpot = here(PPuller);
        if (arrived::unnamedPuller(winnerAtSpot, PHere != nullptr) || PHere == nullptr)
        {
            // Nobody alive at the spot. Same as the drift refusal: hold, do not hunt.
            return true;
        }
        PPuller = PHere;
    }

    // S415 R37b: not on a spot the camp clock dropped for this party in the last 30 min (no other spot here:
    // the party holds; said once).
    if (clockDropHeld(PLeader, PLeader->getZone(), PLeader->loc.p, timer::now(), true))
    {
        return false;
    }
    setPuller(PLeader, PPuller->id, fromArrived);
    // S415 R29 (6): a mission leader standing still outdoors (waiting for invitees or an hourglass on the way to a
    // battlefield) gets a Pull here; it is not a camp party, so onMission does not drop the leader's trip for it.
    if (const auto* who = missionBot(PLeader->id); who != nullptr && who->mission)
    {
        if (const auto it = pulls.find(PLeader->id); it != pulls.end())
        {
            it->second.madeOnTrip = true;
        }
    }
    return true;
}

// The party's camp, copied (zone and position). Empty when this party has no Pull, this bot is not in that
// zone, or the zone is a city. The leader may be dead or away from the spot. Callers keep the copy; the Pull may be cleared later.
auto campPlace(const CCharEntity* PChar) -> std::optional<Place>
{
    const auto* pull = pullFor(PChar);
    if (pull == nullptr || PChar->loc.zone == nullptr || pull->zone != PChar->getZone() ||
        (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0)
    {
        return std::nullopt;
    }
    return Place{ pull->zone, pull->camp };
}

// Another leader's camp is this spot. Same zone, within the distance a party holds. The party's own camp is not in the way.
auto campBlocked(const xi::ZoneId zone, const position_t& pos, const uint32 exceptLeader) -> bool
{
    ensurePullZones();
    const auto leaders = pullLeadersByZone.find(static_cast<uint16>(zone));
    if (leaders == pullLeadersByZone.end())
    {
        return false;
    }
    for (const auto id : leaders->second)
    {
        if (id == exceptLeader)
        {
            continue;
        }
        const auto pull = pulls.find(id);
        if (pull == pulls.end() || pull->second.zone != zone)
        {
            continue;
        }
        if (distance(pull->second.camp, pos) < 40.0f)
        {
            return true;
        }
    }
    return false;
}

auto partiesCamping(const xi::ZoneId zone, const uint32 exceptLeader) -> int
{
    ensurePullZones();
    const auto leaders = pullLeadersByZone.find(static_cast<uint16>(zone));
    if (leaders == pullLeadersByZone.end())
    {
        return 0;
    }
    int count = static_cast<int>(leaders->second.size());
    if (const auto self = pulls.find(exceptLeader); self != pulls.end() && self->second.zone == zone)
    {
        --count;
    }
    return count;
}

// Where this bot's party is camped, while the leader is still there; not in towns.
auto campSpot(const CCharEntity* PChar) -> std::optional<position_t>
{
    const auto* pull    = pullFor(PChar);
    const auto* PLeader = leaderOfParty(PChar);
    if (pull == nullptr || PLeader == nullptr || pull->zone != PChar->getZone() || PLeader->getZone() != PChar->getZone() ||
        distance(PLeader->loc.p, pull->camp) > kCampDrift || PChar->loc.zone == nullptr ||
        (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0)
    {
        return std::nullopt;
    }
    return pull->camp;
}

// A monster on the puller, while the puller is fit and still out from camp, is left to the puller: everyone else waits at
// camp, except the main tank, which takes it once it's in reach.
auto beingPulled(const CCharEntity* PChar, const CBattleEntity* PMob) -> bool
{
    const auto* pull = pullFor(PChar);
    if (pull == nullptr || pull->pullerId == 0 || PChar->id == pull->pullerId)
    {
        return false;
    }

    const auto* PVictim = PMob->GetBattleTarget();
    if (PVictim == nullptr || PVictim->id != pull->pullerId || PVictim->GetHPP() < kTroubleHPP || distance(PVictim->loc.p, pull->camp) <= kPullerHome)
    {
        return false;
    }

    return !(mainTank(const_cast<CCharEntity*>(PChar)) == PChar && distance(PChar->loc.p, PMob->loc.p) <= kTankGrab);
}

// Every tick for the puller, whatever it's doing: the lowest HP and MP each member reaches during a pull, and its end once
// the fight it brought is over.
namespace
{

// S415 R20: the wipe mark carried on a bot (see campUnsafeFor).
const std::string kWipeMarkVar  = "bot-wipe-mark";
const std::string kWipeUntilVar = "bot-wipe-until";
const std::string kWipePartyVar = "bot-wipe-party"; // S415 R22: the leader id the mark was set under

// S415 R22: f(member) for the party and each member's trusts (withTrusts' order), with no vector built.
template <typename F>
void forEachWithTrusts(const CCharEntity* PChar, F&& f)
{
    for (auto* PMember : PChar->PParty->members)
    {
        f(PMember);
        if (const auto* POwner = dynamic_cast<const CCharEntity*>(PMember))
        {
            for (auto* PTrust : POwner->PTrusts)
            {
                f(PTrust);
            }
        }
    }
}

// FAMILY_DANGER (bot_family_danger.h): family id -> name from scripts/enum/mob_family.codegen.lua, read once on first
// use (a failed read leaves it empty: names print as "#<id>").
auto familyDangerNames() -> const std::map<uint16, std::string>&
{
    static std::map<uint16, std::string> names;
    static bool                          tried = false;
    if (!tried)
    {
        tried   = true;
        auto in = openMobFamilies();
        std::string line;
        while (in && std::getline(in, line))
        {
            if (const auto row = familydanger::parseFamilyLine(line))
            {
                names.emplace(row->first, row->second);
            }
        }
    }
    return names;
}

auto familyDangerZone(const uint16 zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(zone)); PZone != nullptr)
    {
        return std::string(PZone->getName());
    }
    return fmt::format("zone {}", zone);
}

// The cross-process book: one row per counted full-party wipe (unix seconds). Made on first use with the switch on.
void familyDangerTable()
{
    static bool made = false;
    if (made)
    {
        return;
    }
    made = true;
    BotDbTimer t;
    db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_family_wipes ("
                     "id int(10) unsigned NOT NULL AUTO_INCREMENT, "
                     "at int(10) unsigned NOT NULL, "
                     "family smallint(5) unsigned NOT NULL, "
                     "zone smallint(5) unsigned NOT NULL, "
                     "party int(10) unsigned NOT NULL, "
                     "PRIMARY KEY (id), "
                     "KEY idx_family_wipes_at (at)"
                     ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
}

// The table's rows of the last 8 h (nullopt: the read failed; the book keeps what it has).
auto familyDangerRead(const std::int64_t now) -> std::optional<std::vector<familydanger::Wipe>>
{
    familyDangerTable();
    BotDbTimer t;
    const auto rset = db::preparedStmt("SELECT at, family, zone, party FROM bot_family_wipes WHERE at >= ?",
                                       static_cast<uint32>(std::max<std::int64_t>(0, now - familydanger::kKeepS)));
    if (!rset)
    {
        return std::nullopt;
    }
    std::vector<familydanger::Wipe> rows;
    while (rset->next())
    {
        rows.push_back(familydanger::Wipe{ rset->get<uint16>("family"), rset->get<uint16>("zone"), rset->get<uint32>("party"),
                                           static_cast<std::int64_t>(rset->get<uint32>("at")) });
    }
    return rows;
}

// The capped line is written by the process that noted the capping wipe (ownFamily), once; the lift line by the
// process that wrote its capped line. Other processes apply the cap silently.
void familyDangerChanges(const familydanger::Changes& changes, const uint16 ownFamily)
{
    auto& book = familydanger::book();
    for (const auto& [family, cap] : changes.capped)
    {
        if (family == ownFamily && book.loggedCap.insert(family).second)
        {
            ShowInfoFmt("{}", familydanger::cappedLine(familydanger::familyLabel(familyDangerNames(), family), familyDangerZone(cap.zoneA),
                                                       familyDangerZone(cap.zoneB)));
        }
    }
    for (const auto family : changes.lifted)
    {
        if (book.loggedCap.erase(family) > 0)
        {
            ShowInfoFmt("{}", familydanger::liftedLine(familydanger::familyLabel(familyDangerNames(), family)));
        }
    }
}

// A wipe mark (watchWipe, or notePartyDeath's spread wipe; once per wipe). A bot party (no real player) of 5+ that lost
// all but one (the wipe line's "dead of size", familydanger::countsForFamily) books the wipe under the killer family: the most common
// mob family id of this party's deaths in the zone (bot_party_deaths.h's book, 15 min).
void noteFamilyWipe(const CCharEntity* PChar, const uint16 zone, const int dead, const int size)
{
    if (!familyDangerOn() || PChar == nullptr || PChar->PParty == nullptr || partyHasRealPlayer(PChar->PParty) ||
        !familydanger::countsForFamily(size, dead))
    {
        return;
    }
    const auto*                PLead = leaderOfParty(PChar);
    const uint32               party = PLead != nullptr ? PLead->id : PChar->id;
    std::vector<std::uint16_t> families;
    for (const auto& d : partydeath::book().deaths)
    {
        if (d.party == party && d.zone == zone)
        {
            families.push_back(d.family);
        }
    }
    const auto family = familydanger::killerFamily(families);
    const auto name   = PLead != nullptr ? PLead->getName() : PChar->getName();
    if (family == 0)
    {
        ShowInfoFmt("bots: {}'s party wipe ({} of {}) in {}: killer family unknown, not booked (family danger)", name, dead, size, familyDangerZone(zone));
        return;
    }
    const auto now  = static_cast<std::int64_t>(earth_time::timestamp());
    auto&      book = familydanger::book();
    if (std::ranges::any_of(book.wipes, [&](const familydanger::Wipe& w) { return w.party == party && w.family == family && now - w.atS <= familydanger::kDedupeS; }))
    {
        return; // the second mark of one wipe
    }
    book.wipes.push_back(familydanger::Wipe{ family, zone, party, now });
    familyDangerTable();
    {
        BotDbTimer t;
        db::preparedStmt("INSERT INTO bot_family_wipes (at, family, zone, party) VALUES (?, ?, ?, ?)", static_cast<uint32>(now), family, zone, party);
    }
    {
        BotDbTimer t;
        db::preparedStmt("DELETE FROM bot_family_wipes WHERE at < ?", static_cast<uint32>(std::max<std::int64_t>(0, now - familydanger::kKeepS)));
    }
    const auto counted = familydanger::countedWipes(book.wipes, family);
    const auto recent  = std::ranges::count_if(counted, [&](const familydanger::Wipe& w) { return now - w.atS <= familydanger::kWindowS; });
    ShowInfoFmt("bots: {}'s party wipe ({} of {}) to family {} in {} (family danger: {} wipes of this family in 8 h, {} needed)", name, dead,
                size, familydanger::familyLabel(familyDangerNames(), family), familyDangerZone(zone), recent, familydanger::kWipes);
    familyDangerChanges(familydanger::update(book, now), family);
}

// FAMCAP: the process start (unix seconds), so the first census is due an hour after boot, not an hour after the
// first puller look.
const std::int64_t familyDangerBootS = static_cast<std::int64_t>(std::time(nullptr));

// From each puller's look: the table read (once a minute per process), the cap changes, the caps already in the table
// at the first read, and the hourly census (familydanger::look). Off: the census only notes the switch; nothing is read.
void familyDangerLook()
{
    const auto now = static_cast<std::int64_t>(earth_time::timestamp());
    for (const auto& line : familydanger::look(familydanger::book(), familydanger::census(), familyDangerOn(), now, familyDangerBootS, familyDangerRead,
                                               familyDangerNames()))
    {
        ShowInfoFmt("{}", line);
    }
}

// S415 R20/R21 (moved out of watchWipe in S415 R36, unchanged): mark `zone` unsafe for this party at `level` and below
// for pullcap::kUnsafeMs: the process table row under the leader's id, and the char vars carried by the party's bots
// (a head-out on another map process sees the mark). Returns how many bots carry it.
// S415 R53: forMs, the repeat-wipe guard's longer mark (pullcap::kRepeatGuardMs); kUnsafeMs otherwise.
auto markCampUnsafe(const CCharEntity* PChar, const uint16 zone, const int level, const std::int64_t now, const std::int64_t forMs = pullcap::kUnsafeMs) -> int
{
    const auto* PLead = leaderOfParty(PChar);
    // S415 R21: the mark is this party's (by leader id), not the zone's for every party.
    pullcap::markUnsafe(pullcap::unsafeCamps(), PLead != nullptr ? PLead->id : PChar->id, zone, level, now, forMs);
    // S415 R20: carried on the party's bots too (char vars, kept in the database), so a head-out on another map
    // process (split mode: the dead homepoint to a town another process runs) sees the mark.
    // S415 R53: a bot already carrying a longer mark for this zone (the repeat-wipe guard) keeps it.
    const auto nowUnix   = static_cast<std::int64_t>(earth_time::timestamp());
    const auto untilUnix = nowUnix + forMs / 1000;
    int        carried   = 0;
    for (auto* PMember : PChar->PParty->members)
    {
        auto* PBot = dynamic_cast<CCharEntity*>(PMember);
        if (PBot != nullptr && isPoolChar(PBot->id))
        {
            const auto held = PBot->getCharVar(kWipeMarkVar);
            // S415 R52c (agy R53 #1, review 12): only this party's own longer mark is kept; another leader's would not count
            // for this party (carriedForParty), so it is replaced.
            if (held > 0 && static_cast<uint16>(held >> 8) == zone && (held & 0xFF) >= level && PBot->getCharVar(kWipeUntilVar) > untilUnix &&
                PBot->getCharVar(kWipePartyVar) == static_cast<int32>(PLead != nullptr ? PLead->id : PChar->id))
            {
                ++carried;
                continue;
            }
            PBot->setCharVar(kWipeMarkVar, pullcap::packMark(zone, level), static_cast<uint32>(untilUnix));
            PBot->setCharVar(kWipeUntilVar, static_cast<int32>(untilUnix), static_cast<uint32>(untilUnix));
            PBot->setCharVar(kWipePartyVar, static_cast<int32>(PLead != nullptr ? PLead->id : PChar->id), static_cast<uint32>(untilUnix));
            ++carried;
        }
    }
    return carried;
}

// S415 R53: one wipe mark (watchWipe or notePartyDeath's spread wipe, once per wipe). The second wipe of
// this party in this zone within 60 min marks the zone for this party for 3 h, at its level + 5 and below
// (pullcap::noteRepeatWipe), so neither the head-out nor the wipe return takes it back there.
void guardRepeatWipe(const CCharEntity* PChar, const uint16 zone, const int level, const std::int64_t now)
{
    if (!partyLocalFirstOn())
    {
        return;
    }
    const auto* PLead = leaderOfParty(PChar);
    const int   wipes = pullcap::noteRepeatWipe(pullcap::wipeRows(), PLead != nullptr ? PLead->id : PChar->id, zone, now);
    if (!pullcap::repeatWipe(wipes))
    {
        return;
    }
    const int guardLevel = pullcap::repeatGuardLevel(level);
    const int carried    = markCampUnsafe(PChar, zone, guardLevel, now, pullcap::kRepeatGuardMs);
    ShowInfoFmt("bots: {}'s party wiped {} times in zone {} within {} min: camp unsafe for this party at level {} and below for {} min (wipe guard, "
                "carried by {} of its bots)",
                PLead != nullptr ? PLead->getName() : PChar->getName(), wipes, zone, pullcap::kRepeatWindowMs / 60'000, guardLevel,
                pullcap::kRepeatGuardMs / 60'000, carried);
}

// DEATH_LOG: the tail of a wipe line (deathlog::wipeTail), as things stood before this wipe was booked. pull: the party's
// camp in `zone`, or nullptr. Off: empty.
// windowMs: how far back this wipe's deaths may lie.
auto wipeLogTail(const CCharEntity* PChar, const uint16 zone, const Pull* pull, const std::int64_t windowMs) -> std::string
{
    if (!deathLogOn() || PChar == nullptr)
    {
        return {};
    }
    const auto*                PLead = leaderOfParty(PChar);
    const uint32               party = PLead != nullptr ? PLead->id : PChar->id;
    std::vector<std::uint16_t> families;
    for (const auto& d : partydeath::book().deaths)
    {
        if (d.party == party && d.zone == zone)
        {
            families.push_back(d.family);
        }
    }
    const auto          family = familydanger::killerFamily(families);
    const auto          spot   = pull != nullptr ? campDangerSpot(PChar, pull->zone, pull->camp, true) : 0U;
    std::optional<bool> hot;
    if (campDangerOn() && spot != 0)
    {
        hot = campdanger::isBoundHot(campdanger::book(), spot, partyLocalMs(timer::now())) ||
              (campHotWiderOn() && campdanger::isCell(spot) &&
               campdanger::pointHotUntil(campdanger::book(), campdanger::wideWipes(), zone, { pull->camp.x, pull->camp.y, pull->camp.z }, partyLocalMs(timer::now())));
    }
    std::optional<bool> capped;
    if (familyDangerOn() && family != 0)
    {
        capped = familydanger::capped(familydanger::book(), family);
    }
    const auto now    = partyLocalMs(timer::now());
    auto       sleeps = deathlog::sleepFacts(deathlog::fights(), party, now, windowMs);
    static constexpr std::array<const char*, 23> kJobs{ "",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
                                                        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN" };
    const auto jobText = [](const std::uint8_t job, const int level)
    { return (job < kJobs.size() ? std::string(kJobs[job]) : "job" + std::to_string(job)) + std::to_string(level); };
    for (auto* PMember : PChar->PParty != nullptr ? PChar->PParty->members : std::vector<CBattleEntity*>{})
    {
        auto* PBot = dynamic_cast<CCharEntity*>(PMember);
        if (PBot == nullptr)
        {
            continue;
        }
        const auto job    = static_cast<std::uint8_t>(PBot->GetMJob());
        const int  from   = sleepfix::sleepLevel(job);
        const bool scroll = knowsSleep(PBot);
        if (!scroll && (from == 0 || static_cast<int>(PBot->GetMLevel()) < from))
        {
            continue;
        }
        const auto skill = PBot->GetMJob() == xi::Job::BRD ? xi::SkillType::Singing : xi::SkillType::EnfeeblingMagic;
        const auto sub  = static_cast<std::uint8_t>(PBot->GetSJob());
        auto       text = jobText(job, static_cast<int>(PBot->GetMLevel()));
        if (sub != 0)
        {
            text += "/" + jobText(sub, static_cast<int>(PBot->GetSLevel()));
        }
        sleeps.sleepers.push_back({ PBot->getName(), text, deathlog::mpAt(deathlog::fights(), PBot->id, now, static_cast<int>(PBot->GetMPP())), scroll,
                                    static_cast<int>(PBot->GetSkill(skill)),
                                    static_cast<int>(std::max(battleutils::GetMaxSkill(skill, PBot->GetMJob(), PBot->GetMLevel()),
                                                              battleutils::GetMaxSkill(skill, PBot->GetSJob(), PBot->GetSLevel()))) });
    }
    deathlog::noteWipe(deathlog::census(), sleeps);
    return deathlog::wipeTail(spot != 0 ? campdanger::spotText(spot) : std::string(), hot,
                              family != 0 ? familydanger::familyLabel(familyDangerNames(), family) : std::string(), capped) +
           deathlog::sleepText(sleeps);
}

// CAMP_HOT_WIDER: where this wipe's dead lay: the party's deaths in the zone over windowMs, and the bodies still there (a
// death its own bot has not noted yet, or noted under an earlier leader). Off: empty.
auto wipeGroundOf(const CCharEntity* PChar, const uint16 zone, const position_t& camp, const std::int64_t windowMs) -> std::vector<campdanger::Ground>
{
    if (!campHotWiderOn() || PChar->PParty == nullptr)
    {
        return {};
    }
    const auto*                     PLead = leaderOfParty(PChar);
    const uint32                    party = PLead != nullptr ? PLead->id : PChar->id;
    const auto                      now   = partyLocalMs(timer::now());
    std::vector<campdanger::Ground> dead;
    for (const auto& d : partydeath::book().deaths)
    {
        if (d.party == party && d.zone == zone && d.pos && now - d.at <= windowMs)
        {
            dead.push_back({ (*d.pos)[0], (*d.pos)[1], (*d.pos)[2] });
        }
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->isDead() && PMember->loc.zone != nullptr && static_cast<uint16>(PMember->getZone()) == zone)
        {
            dead.push_back({ PMember->loc.p.x, PMember->loc.p.y, PMember->loc.p.z });
        }
    }
    return campdanger::wipeGround(dead, { camp.x, camp.y, camp.z });
}

// S415 R19 (PARTY_LOCAL_FIRST): deaths at camp in the last 3 minutes; a wipe marks the camp zone unsafe for the
// party's level for 30 minutes (startHeadOut asks campUnsafeFor).
void watchWipe(CCharEntity* PChar, Pull& pull)
{
    if (!partyLocalFirstOn() || PChar->PParty == nullptr)
    {
        return;
    }
    // S415 R22: nothing recorded and nobody in the camp zone dead (the usual tick): no wipe to watch, nothing built.
    if (pull.deaths.empty())
    {
        bool anyDead = false;
        forEachWithTrusts(PChar,
                          [&](const CBattleEntity* PMember)
                          {
                              if (PMember == nullptr || PMember->loc.zone == nullptr || PMember->getZone() != pull.zone)
                              {
                                  return;
                              }
                              if (PMember->isDead())
                              {
                                  anyDead = true;
                              }
                              else if (!pull.deadSeen.empty())
                              {
                                  pull.deadSeen.erase(PMember->id); // noteMember's alive case
                              }
                          });
        if (!anyDead)
        {
            pull.wiped = false; // wipeStep with no deaths and nobody dead
            return;
        }
    }
    const auto       now = partyLocalMs(timer::now());
    std::set<uint32> atCamp;
    int              sum       = 0;
    int              counted   = 0;
    bool             stillDead = false;
    for (const auto* PMember : withTrusts(PChar))
    {
        if (PMember == nullptr || PMember->loc.zone == nullptr || PMember->getZone() != pull.zone)
        {
            continue;
        }
        atCamp.insert(PMember->id);
        const auto level = memberBandLevel(PMember);
        if (level.has_value())
        {
            sum += *level;
            ++counted;
        }
        stillDead = stillDead || PMember->isDead();
        // S415 R21: each body is recorded once, so one still lying there at the 3-min prune is not a new death.
        pullcap::noteMember(pull.deaths, pull.deadSeen, PMember->id, PMember->isDead(), now);
    }
    pullcap::pruneDeaths(pull.deaths, now);
    std::set<uint32> involved = atCamp;
    for (const auto& [id, at] : pull.deaths)
    {
        involved.insert(id);
    }
    const int dead = static_cast<int>(pull.deaths.size());
    // S415 R20: marked and logged once per wipe; `wiped` clears only when no recorded death is left in the window
    // (R21: and nobody in the camp zone is still dead).
    if (!pullcap::wipeStep(pull.wiped, static_cast<int>(involved.size()), dead, stillDead))
    {
        return;
    }
    // S415 R20: the higher of the whole party's average (what startHeadOut asks with) and the camp zone's average.
    const int  campAvg = counted == 0 ? partyAverage(PChar) : (sum + counted / 2) / counted;
    const int  level   = pullcap::wipeMarkLevel(partyAverage(PChar), campAvg);
    const auto zone    = static_cast<uint16>(pull.zone);
    const auto* PLead  = leaderOfParty(PChar);
    const int  carried = markCampUnsafe(PChar, zone, level, now);
    ShowInfoFmt("bots: {}'s party wiped at camp in zone {} ({} of {} dead in 3 min, avg {}, here {}): camp unsafe for this party at level {} and below "
                "for 30 min (this process, and carried by {} of its bots for other processes){}",
                PLead != nullptr ? PLead->getName() : PChar->getName(), zone, dead, involved.size(), partyAverage(PChar), campAvg, level, carried,
                wipeLogTail(PChar, zone, &pull, 5 * 60'000));
    guardRepeatWipe(PChar, zone, level, now); // S415 R53
    noteCampDanger(PChar, pull.zone, pull.camp, true, timer::now(), wipeGroundOf(PChar, zone, pull.camp, 5 * 60'000)); // CAMP_DANGER: a wipe makes the camp spot hot
    noteFamilyWipe(PChar, zone, dead, static_cast<int>(involved.size())); // FAMILY_DANGER: the line's "dead of involved"
}

// S415 R23 (PARTY_LOCAL_FIRST): who is back at camp since when (a death, a homepoint, a zone-in or a new member is
// away until it next stands at camp), and when the party first gathered at this camp. Read by waitingOn's ready check.
void watchReady(CCharEntity* PChar, Pull& pull)
{
    if (!partyLocalFirstOn() || PChar->PParty == nullptr)
    {
        return;
    }
    const auto now     = partyLocalMs(timer::now());
    int        present = 0;
    int        size    = 0;
    bool       newAway = false; // S415 R24: a member died, left the zone, or joined since the last look
    forEachWithTrusts(PChar,
                      [&](const CBattleEntity* PMember)
                      {
                          if (PMember == nullptr)
                          {
                              return;
                          }
                          ++size;
                          const bool gone = PMember->isDead() || PMember->loc.zone == nullptr || PMember->getZone() != pull.zone;
                          const bool at   = standsAtCamp(PMember, pull.zone, pull.camp);
                          present += at ? 1 : 0;
                          const auto [row, joined] = pull.arrivals.try_emplace(PMember->id);
                          newAway |= partyready::noteArrival(row->second, gone, at, now) || joined;
                          // S415 R25: a member the ready cap waived is waited on again once it stands at camp alive and
                          // unweakened (its next death or zone-out is a new hold).
                          if (partyready::waiverEnds(gone, at, PMember->StatusEffectContainer != nullptr &&
                                                                  PMember->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Weakness)))
                          {
                              pull.readyWaived.erase(PMember->id);
                              pull.farFreeSaid.erase(PMember->id);
                          }
                      });
    // S415 R24: a capped ready hold ends when a member newly becomes away, so its return is waited on again.
    if (newAway && pull.readyCapped)
    {
        pull.readyCapped  = false;
        pull.readySinceMs = 0;
    }
    pull.campAtMs = partyready::campGathered(pull.campAtMs, present, size, now);
    if (static_cast<int>(pull.arrivals.size()) > size)
    {
        // Someone left the party: keep only the members (a rejoin is a new arrival).
        std::set<uint32> ids;
        forEachWithTrusts(PChar, [&](const CBattleEntity* PMember) { if (PMember != nullptr) { ids.insert(PMember->id); } });
        std::erase_if(pull.arrivals, [&](const auto& row) { return !ids.contains(row.first); });
        std::erase_if(pull.readyWaived, [&](const uint32 id) { return !ids.contains(id); }); // S415 R25
        std::erase_if(pull.farFreeSaid, [&](const uint32 id) { return !ids.contains(id); });
    }
}

// CAMP_DANGER (bot_camp_danger.h): a "more than one monster at camp" moment (2+ monsters on the party at camp, one of
// them not sent out by this party's pulls: a link or an add) is noted once for the party's camp spot, until it is down to
// one. Looked at every 2 s at most. Off: nothing kept.
void watchCampDanger(CCharEntity* PChar, Pull& pull)
{
    if (!campDangerOn() || PChar->PParty == nullptr || PChar->loc.zone == nullptr || PChar->getZone() != pull.zone)
    {
        pull.dangerPulled.clear();
        pull.dangerCounted.clear();
        return;
    }
    const auto now = partyLocalMs(timer::now());
    if (pull.dangerLookMs != 0 && now - pull.dangerLookMs < 2'000)
    {
        return;
    }
    pull.dangerLookMs = now;
    constexpr std::int64_t kDangerKeepMs = 10LL * 60 * 1000;
    constexpr std::size_t  kDangerKeepN  = 16;
    if (distance(pull.dangerCamp, pull.camp) > 1.0f)
    {
        pull.dangerCamp = pull.camp; // fix round item 1: a new camp starts its count over
        pull.dangerCounted.clear();
    }
    const auto trim = [&](std::vector<std::pair<uint32, std::int64_t>>& ids)
    {
        std::erase_if(ids, [&](const auto& row) { return now - row.second > kDangerKeepMs; });
        if (ids.size() > kDangerKeepN)
        {
            ids.erase(ids.begin(), ids.end() - kDangerKeepN);
        }
    };
    trim(pull.dangerPulled);
    trim(pull.dangerCounted);
    std::vector<uint32> atCamp;
    snapshotHot(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob->isAlive() && PMob->PAI->IsEngaged() && inPartyOf(PChar, PMob->GetBattleTarget()) && standsAtCamp(PMob, pull.zone, pull.camp))
            {
                atCamp.push_back(PMob->id);
            }
        });
    if (atCamp.size() < 2)
    {
        return;
    }
    std::vector<uint32> sent;
    std::vector<uint32> counted;
    for (const auto& [id, at] : pull.dangerPulled)
    {
        sent.push_back(id);
    }
    for (const auto& [id, at] : pull.dangerCounted)
    {
        counted.push_back(id);
    }
    const auto fresh = campdanger::newDangerAtCamp(atCamp, sent, counted);
    if (fresh.empty())
    {
        return;
    }
    for (const auto id : fresh)
    {
        pull.dangerCounted.emplace_back(id, now);
    }
    trim(pull.dangerCounted);
    noteCampDanger(PChar, pull.zone, pull.camp, false, timer::now());
}

} // namespace

void watchPull(CCharEntity* PChar)
{
    auto* pull = pullFor(PChar);
    if (pull != nullptr && pull->pullerId == PChar->id)
    {
        watchWipe(PChar, *pull);
        watchReady(PChar, *pull);
        watchCampDanger(PChar, *pull);
    }
    if (pull == nullptr || pull->pullerId != PChar->id || pull->sampling.empty())
    {
        return;
    }
    for (const auto* PMember : withTrusts(PChar))
    {
        if (const auto it = pull->sampling.find(PMember->id); it != pull->sampling.end())
        {
            auto&      seen = it->second;
            const auto hp   = PMember->health.hp;
            const auto mp   = PMember->health.mp;
            if (const auto at = convertedAt(PMember); at > seen.converted)
            {
                const auto lostHP = std::max(0, seen.lastHP - hp);
                const auto lostMP = std::max(0, seen.lastMP - mp);
                seen.convertHP += lostHP;
                seen.convertMP += lostMP;
                seen.converted = at;
                ShowInfoFmt("bots: {} used Convert during the pull; {} HP and {} MP of the swap left out of what it took", memberName(PMember), lostHP, lostMP);
            }
            seen.lastHP = hp;
            seen.lastMP = mp;
            seen.lowHP  = std::min(seen.lowHP, PMember->isDead() ? 0 : hp + seen.convertHP);
            seen.lowMP  = std::min(seen.lowMP, mp + seen.convertMP);
        }
    }
    if (pull->stage == Stage::Waiting && partyMobs(PChar).empty())
    {
        endSample(PChar, *pull);
    }
}

auto tooFewSinceMs(const CCharEntity* PLeader) -> std::int64_t
{
    const auto* pull = PLeader != nullptr ? pullFor(PLeader) : nullptr;
    return pull != nullptr ? pull->tooFew.since : 0;
}

// S415 R27 (PARTY_LOCAL_FIRST): the leader's too-few clock (pullcap::tooFewStep). Fewer than 3 present at camp holds
// pulls (waitingOn); 10 min of that with no member on the way back (alive in another zone, or zoning) and no mob on the
// party: the leader breaks the party up, so the members go back to solo and recruiting. Recruiting goes on meanwhile.
// S415 R28: once a second (A6; the answer is shared with waitingOn and pull()). The leader stamps its withPlayer and,
// in split mode, the party's full size on the Pull (A1: either exempts). A member walking to camp inside the camp zone
// (a route or a path in hand, not standing at camp) is on the way too (A5). On the way holds the break-up for at most
// 20 min from the clock's start (A3).
void watchTooFew(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->loc.zone == nullptr)
    {
        return;
    }
    auto* pull = pullFor(PChar);
    if (pull == nullptr)
    {
        return;
    }
    const auto now = partyLocalMs(tick);
    if (pull->tooFewLookMs >= 0 && now >= pull->tooFewLookMs && now - pull->tooFewLookMs < kTooFewReuseMs)
    {
        return;
    }
    pull->tooFewLookMs = now;
    if (pull->leadWithPlayer != bot.withPlayer)
    {
        pull->leadWithPlayer = bot.withPlayer;
        pull->tooFewAtMs     = -1; // the exemption changed: no reuse
    }
    if (!partyLocalFirstOn())
    {
        pull->tooFew = {};
        return;
    }
    if (splitMode() && (pull->loadSizeAtMs < 0 || now < pull->loadSizeAtMs || now - pull->loadSizeAtMs >= kLoadSizeMs))
    {
        pull->loadSizeAtMs = now;
        pull->loadSize     = static_cast<int>(PChar->PParty->LoadPartySize());
        pull->tooFewAtMs   = -1;
    }
    const int  few     = tooFewAtCamp(PChar, *pull, tick);
    const bool exempt  = few < 0 && tooFewExempt(PChar, *pull);
    const int  present = few >= 0 ? few : pullcap::kTooFewMin;
    bool       onTheWay = false;
    if (few >= 0)
    {
        for (const auto* PMember : PChar->PParty->members)
        {
            if (PMember == nullptr || PMember->isDead())
            {
                continue;
            }
            if (PMember->loc.zone == nullptr || PMember->getZone() != pull->zone)
            {
                onTheWay = true;
                break;
            }
            // R28 (A5): walking to camp inside the camp zone.
            if (PMember != PChar && !standsAtCamp(PMember, pull->zone, pull->camp) &&
                (routeActive(PMember->id) || (PMember->PAI != nullptr && PMember->PAI->PathFind != nullptr && PMember->PAI->PathFind->IsFollowingPath())))
            {
                onTheWay = true;
                break;
            }
        }
    }
    const auto step = pullcap::tooFewStep(pull->tooFew, true, exempt, present, onTheWay, now);
    if (step != pullcap::TooFewStep::BreakUp || !partyMobs(PChar).empty() || charZoning(PChar))
    {
        return;
    }
    ShowInfoFmt("bots: {}'s party breaks up: too few at camp for {} min ({}{})", PChar->getName(), (now - pull->tooFew.since) / 60'000, present,
                onTheWay ? ", on the way too long" : "");
    partySay(bot, "Not enough of us here to pull. Let's split up and find other groups.");
    breakCamp(PChar); // pull is gone from here on
    bot.invites.clear();
    noteInvitesChanged();
    disbandParty(bot, packets);
    endRecruit(PChar->id, tick);
}

// ---- S415 R27 item 4 (logging only, no switch): idle bot-led parties (bot_idle_party.h) ----
namespace
{
struct IdleRow
{
    uint32       partyId{};
    std::int64_t firstSeenMs{};
    std::int64_t lastPullMs{};
    std::int64_t lastLineMs{};
    std::string  note;     // a head-out note (noteIdleBlocker)
    std::int64_t noteAtMs{};
    idleparty::PhaseClock phase{}; // IDLEPARTY item 4: the coarse phase and since when
};
std::unordered_map<uint32, IdleRow> idleRows; // by leader id
struct IdleHour
{
    std::int64_t                      startMs{};
    std::map<uint32, std::pair<std::string, std::string>> seen; // leader -> (state, reason category), the latest line
    std::map<std::string, std::int64_t> stateMs;  // PARTY_CAMP_WALK_FIX: idle ms per state and per reason
    std::map<std::string, std::int64_t> reasonMs;
};
IdleHour idleHour;
} // namespace

void noteIdlePull(const uint32 leaderId, const timer::time_point tick)
{
    idleRows[leaderId].lastPullMs = partyLocalMs(tick);
}

void noteIdleBlocker(const uint32 leaderId, const std::string& why, const timer::time_point tick)
{
    auto& row    = idleRows[leaderId];
    row.note     = why;
    row.noteAtMs = partyLocalMs(tick);
}

void watchIdleParty(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    const auto now = partyLocalMs(tick);
    // The hourly summary, from whichever leader looks first after the hour is up.
    if (idleHour.startMs == 0)
    {
        idleHour.startMs = now;
    }
    else if (now - idleHour.startMs >= idleparty::kSummaryMs)
    {
        std::map<std::string, int> byState;
        std::map<std::string, int> byReason;
        for (const auto& [id, seen] : idleHour.seen)
        {
            ++byState[seen.first];
            ++byReason[seen.second];
        }
        if (partyCampWalkFixOn())
        {
            ShowInfoFmt("bots: idle parties hour: {} idle 10+ min; minutes by state {}; minutes by reason {}", idleHour.seen.size(),
                        idleparty::countsText(idleparty::wholeMinutes(idleHour.stateMs)), idleparty::countsText(idleparty::wholeMinutes(idleHour.reasonMs)));
        }
        else
        {
            ShowInfoFmt("bots: idle parties hour: {} idle 10+ min; by state {}; by reason {}", idleHour.seen.size(), idleparty::countsText(byState),
                        idleparty::countsText(byReason));
        }
        idleHour.seen.clear();
        idleHour.stateMs.clear();
        idleHour.reasonMs.clear();
        idleHour.startMs = now;
        // Leaders that no longer lead anything are dropped here (once an hour).
        std::erase_if(idleRows, [&](const auto& row) { return now - std::max({ row.second.firstSeenMs, row.second.lastPullMs, row.second.lastLineMs }) > 2 * idleparty::kSummaryMs; });
    }
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->loc.zone == nullptr)
    {
        return;
    }
    auto& row = idleRows[PChar->id];
    if (row.partyId != PChar->PParty->GetPartyID() || row.firstSeenMs == 0)
    {
        row.partyId     = PChar->PParty->GetPartyID();
        row.firstSeenMs = now;
        row.lastLineMs  = 0;
        row.phase       = {};
        return;
    }
    {
        // IDLEPARTY item 4: the coarse phase on every look (cheap lookups only), so a line can say how long this one ran.
        idleparty::Facts pf;
        const auto*      pullNow = pullFor(PChar);
        const auto*      recNow  = recruitByLeader(PChar->id);
        pf.subhelp    = subhelpOnJob(bot.charId);
        pf.hasCamp    = pullNow != nullptr;
        pf.heading    = bot.headingOut || bot.returnUntil != timer::time_point{};
        pf.recruiting = recNow != nullptr && recNow->campAvg == 0 && !recNow->atCamp;
        pf.arrived    = pullNow == nullptr && !pf.heading && recNow != nullptr && recNow->atCamp && recNow->campAvg > 0 && !recNow->farm &&
                     PChar->getZone() == recNow->zone;
        row.phase = idleparty::stepPhase(row.phase, idleparty::phaseOf(pf), std::max(row.firstSeenMs, row.lastPullMs), now,
                                      pf.subhelp ? subhelpJobKey(bot.charId) : 0); // SMALLFIX: a new or ended job restarts the minutes
    }
    if (!idleparty::lineDue(std::max(row.firstSeenMs, row.lastPullMs), row.lastLineMs, now))
    {
        return;
    }
    const auto lineMs = idleparty::censusMs(row.lastLineMs, now); // PARTY_CAMP_WALK_FIX: what this line stands for
    row.lastLineMs    = now;

    idleparty::Facts f;
    const auto* pull = pullFor(PChar);
    const auto* rec  = recruitByLeader(PChar->id);
    f.hasCamp        = pull != nullptr;
    f.heading        = bot.headingOut || bot.returnUntil != timer::time_point{};
    f.recruiting     = rec != nullptr && rec->campAvg == 0 && !rec->atCamp;
    f.arrived        = pull == nullptr && !f.heading && rec != nullptr && rec->atCamp && rec->campAvg > 0 && !rec->farm && PChar->getZone() == rec->zone;
    f.town           = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
    f.subhelp        = subhelpOnJob(bot.charId);
    f.members        = static_cast<int>(PChar->PParty->members.size());
    if (PChar->isDead())
    {
        f.busy = "dead";
    }
    else if (bot.mission)
    {
        f.busy = "mission";
    }
    else if (bot.shop)
    {
        f.busy = "shop";
    }
    else if (bot.hourglass)
    {
        f.busy = "hourglass trip";
    }
    else if (bot.bag)
    {
        f.busy = "bag trip";
    }
    else if (townAfk(bot))
    {
        f.busy = "afk";
    }
    const auto campZone = pull != nullptr ? pull->zone : PChar->getZone();
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember != PChar && !PMember->isDead() && (PMember->loc.zone == nullptr || PMember->getZone() != campZone))
        {
            f.away     = PMember->getName();
            f.awayZone = PMember->loc.zone != nullptr ? static_cast<int>(PMember->getZone()) : 0;
            break;
        }
    }
    int here = 0;
    if (pull != nullptr)
    {
        here        = membersAtCamp(PChar, pull->zone, pull->camp);
        const auto gc = gatherClocks.find(PChar->id);
        f.gathering = (gc != gatherClocks.end() && partyGatherOn() && !gc->second.done) || (partyLocalFirstOn() && pull->campAtMs == 0);
        if (now - pull->lastWaitAtMs <= idleparty::kFreshMs)
        {
            f.waitKey = pull->lastWaitKey;
        }
        f.nothing  = pull->nothingAtMs != 0 && now - pull->nothingAtMs <= idleparty::kFreshMs;
        f.shortCap = pull->shortSkipSaid;
        f.compCap  = pull->healerSkipSaid || pull->compCapSaid >= 0;
        f.linkCap  = pull->linkSkipSaid;
        if (f.nothing || f.waitKey == "nothing")
        {
            f.capTop = pullcap::maxPullLevel(pullLevels(PChar, pull, pull->camp));
        }
        // Label only, not the camp-stall look: "unknown" at camp was "no Waiting look for 90 s".
        campstall::Member buf[16];
        f.noLook = campstall::lookWhy(pull->pullerId, fillStallMembers(PChar->PParty, pull->zone, buf));
    }
    else
    {
        here = static_cast<int>(std::ranges::count_if(PChar->PParty->members, [&](const CBattleEntity* PMember)
                                                      { return PMember != nullptr && PMember->loc.zone != nullptr && PMember->getZone() == PChar->getZone(); }));
    }
    if (!row.note.empty() && now - row.noteAtMs <= idleparty::kNoteMs)
    {
        f.note = row.note;
    }
    f.here = here;
    if (partyCampWalkFixOn() && f.heading && bot.returnCamp)
    {
        f.splitWalk = true;
        f.hopsLeft  = campWalkFootHops(PChar, bot.returnCamp->zone);
    }
    const auto v     = idleparty::classify(f);
    const auto state = idleparty::stateName(v.state, f.town);
    const int  headZone  = bot.returnCamp ? static_cast<int>(bot.returnCamp->zone) : 0;
    const int  standZone = static_cast<int>(PChar->getZone());
    const auto campText  = idleparty::campField(pull != nullptr, pull != nullptr ? static_cast<int>(pull->zone) : 0, f.heading, headZone, standZone);
    // Label only: this state used to print "in the field with no camp - no camp yet".
    std::string shown = state + " - " + v.reason;
    if (v.category == "arrived waiting" || v.category == "subjob help farm")
    {
        shown = v.reason;
    }
    ShowInfoFmt("bots: idle party: {} ({} members, {} {}, camp {}, idle {} min, {} min in state): {}", PChar->getName(), f.members, here,
                pull != nullptr ? "at camp" : "in zone", campText, (now - std::max(row.firstSeenMs, row.lastPullMs)) / 60'000,
                idleparty::phaseMinutes(row.phase, now), shown);
    idleHour.seen[PChar->id] = { state, v.category };
    if (partyCampWalkFixOn())
    {
        idleHour.stateMs[state] += lineMs;
        idleHour.reasonMs[v.category] += lineMs;
    }
}

auto campStallLook(const CCharEntity* PLeader) -> std::optional<CampStallLook>
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return std::nullopt;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.zone != PLeader->getZone())
    {
        return std::nullopt;
    }
    const auto& pull = it->second;
    CampStallLook out;
    out.lookAt  = pull.lookAtMs;
    out.pullOut = pull.stage != Stage::Waiting;
    // A puller who can no longer run pull() will never finish an outbound pull. That is not a pull out.
    if (out.pullOut && PLeader->PParty != nullptr)
    {
        campstall::Member buf[16];
        const auto        members = fillStallMembers(PLeader->PParty, pull.zone, buf);
        if (campstall::pullerStale(pull.pullerId, members))
        {
            out.pullOut = false;
        }
    }
    out.since = pull.lookAtMs;
    if (out.since <= 0)
    {
        out.since = pull.campAtMs;
    }
    return out;
}

void notePullLook(CCharEntity* PLeader, const timer::time_point tick)
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.zone != PLeader->getZone())
    {
        return;
    }
    it->second.lookAtMs = partyLocalMs(tick);
}

// S415 R32 (PARTY_LOCAL_FIRST): the leader's camp is dry after a lift (only prey above the bounded window).
auto capSpotDry(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || !partyLocalFirstOn())
    {
        return false;
    }
    const auto it = pulls.find(PLeader->id);
    // S415 R37: the camp-stay clock's move (a bot-only table stay: MoveKind::Spot).
    return it != pulls.end() && it->second.zone == PLeader->getZone() && it->second.clockKind == pullclock::MoveKind::Spot &&
           clockDue(it->second) != pullclock::Due::None;
}

// S415 R45: see bots.h. The Waiting look's own rule: compCapOver on the Pull's zone and camp (nullopt when capExempt, the
// player's "pull anyway" waiver included).
auto giveUpOfferCapped(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr)
    {
        return false;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end())
    {
        return false;
    }
    return compCapOver(PLeader, it->second.zone, it->second.camp).has_value();
}

// S415 R37: see bots.h.
auto pullClockState(const CCharEntity* PLeader) -> std::optional<PullClockState>
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || !partyLocalFirstOn())
    {
        return std::nullopt;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.zone != PLeader->getZone())
    {
        return std::nullopt;
    }
    const auto& c = it->second.campClock;
    return PullClockState{ static_cast<int>(clockDue(it->second)), static_cast<int>(it->second.clockKind), c.idleMs, pullclock::nameOf(c.last) };
}

// S415 R37b: see bots.h. Per process, by leader id (as DryRows).
namespace
{
pullclock::DroppedSpots droppedSpots;
} // namespace

void noteClockDrop(const CCharEntity* PLeader, const xi::ZoneId zone, const position_t& pos, const timer::time_point tick)
{
    if (PLeader == nullptr || !partyLocalFirstOn())
    {
        return;
    }
    const auto now = partyLocalMs(tick);
    if (droppedSpots.size() > 1024)
    {
        for (auto it = droppedSpots.begin(); it != droppedSpots.end();)
        {
            std::erase_if(it->second, [&](const pullclock::DroppedSpot& d) { return d.until <= now; });
            it = it->second.empty() ? droppedSpots.erase(it) : std::next(it);
        }
    }
    pullclock::noteDropped(droppedSpots, PLeader->id, static_cast<uint16>(zone), pos.x, pos.z, now);
}

auto clockDropHeld(const CCharEntity* PLeader, const xi::ZoneId zone, const position_t& pos, const timer::time_point tick, const bool sayHold) -> bool
{
    if (PLeader == nullptr || !partyLocalFirstOn() || droppedSpots.empty())
    {
        return false;
    }
    const auto held = pullclock::droppedHeld(droppedSpots, PLeader->id, static_cast<uint16>(zone), pos.x, pos.z, partyLocalMs(tick), sayHold);
    if (held.say)
    {
        ShowInfoFmt("bots: {}'s party: no other camp, holding (left {:.0f},{:.0f} in zone {} on the camp clock; out for {} min)", PLeader->getName(), pos.x,
                    pos.z, static_cast<int>(zone), pullclock::kDropHoldMs / 60'000);
    }
    return held.held;
}

// S415 R35: the dry mark held 5 min with no move (boundGiveUpStep): watchCampLevel drops the camp.
auto capDryGaveUp(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || !partyLocalFirstOn())
    {
        return false;
    }
    const auto it = pulls.find(PLeader->id);
    // S415 R37: the move was due kGiveUpAfterMs ago and nothing moved the party (bot-only table stays only).
    return it != pulls.end() && it->second.zone == PLeader->getZone() && it->second.clockKind == pullclock::MoveKind::Spot &&
           clockDue(it->second) == pullclock::Due::GiveUp;
}

// S415 R35: see bots.h. The party as a whole (every member and trust, healers counted wherever they stand): the camp a
// party picks is for the party it is, and the pull-time window (conTopAt) narrows it to who is actually at camp.
auto partyPreyFit(const CCharEntity* PLeader, const int level) -> preywin::Fit
{
    if (!partyLocalFirstOn() || PLeader == nullptr || PLeader->PParty == nullptr)
    {
        return preywin::legacyFit(level);
    }
    std::vector<partycomp::Member> members;
    for (const auto* PMember : withTrusts(PLeader))
    {
        if (PMember != nullptr)
        {
            members.push_back({ static_cast<std::uint8_t>(PMember->GetMJob()), static_cast<int>(PMember->GetMLevel()), true });
        }
    }
    // compCapOver's exemptions: a real player's party, a farm party (no composition cap). S415 R35b: their pull is never
    // raised past the camp band (conRaise false), so their camp window is cut at it too (fitFor's exempt).
    std::optional<int> over;
    const bool         exempt  = capExempt(PLeader);
    const auto         comp    = partycomp::compOf(members);
    if (!exempt)
    {
        // fullOk: a party of 6+ with a real healer picks as Full, as it pulls with 6 at camp; 6+ whose
        // every healer is low (S415 R42: per job) with a melee tank gets avg + kLowHealerFullOver (1) and picks as Mid.
        over = partycomp::healerCapOver(comp, true);
    }
    auto fit = preywin::fitFor(level, static_cast<int>(members.size()), over, baseExpOf, exempt);
    // S415 R38b: with a low healer the link rule stays on at camp (pullLevels' linkFree), so linking packs are not its prey.
    if (partycomp::lowHealerFull(comp, exempt))
    {
        fit.packsOk = false;
    }
    return fit;
}

// QUFIM (CAMP_TABLE_WIKI): see bots.h. Arriving: a member (or trust) in the leader's zone or one foot zone line from it
// (camparrive::arrives on recruitFootHops), or mid-zone. Its size, average and healers size the fit as pullLevels will at camp.
auto arrivingPreyFit(const CCharEntity* PLeader, const int level) -> std::optional<preywin::Fit>
{
    if (!campTableWikiOn() || !partyLocalFirstOn() || PLeader == nullptr || PLeader->PParty == nullptr || PLeader->loc.zone == nullptr ||
        capExempt(PLeader))
    {
        return std::nullopt;
    }
    const auto                     at = PLeader->getZone();
    std::vector<partycomp::Member> members;
    int                            arriving = 0;
    int                            sum      = 0;
    int                            counted  = 0;
    const auto                     all      = withTrusts(PLeader);
    for (const auto* PMember : all)
    {
        if (PMember == nullptr)
        {
            continue;
        }
        // Fix round: a member mid-zone (no zone yet, or Disappear while it crosses a line) counts as arriving.
        bool comes = true;
        if (PMember->loc.zone != nullptr && PMember->status != xi::Status::Disappear)
        {
            const auto* PPc = dynamic_cast<const CCharEntity*>(PMember);
            const auto  y   = PPc != nullptr ? std::optional<float>(ngStandY(PPc)) : std::nullopt;
            comes           = camparrive::arrives(recruitFootHops(at, PMember->getZone(), y));
        }
        members.push_back({ static_cast<std::uint8_t>(PMember->GetMJob()), static_cast<int>(PMember->GetMLevel()), comes });
        if (!comes)
        {
            continue;
        }
        ++arriving;
        if (const auto lv = memberBandLevel(PMember))
        {
            sum += *lv;
            ++counted;
        }
    }
    if (arriving >= static_cast<int>(all.size()) || arriving == 0)
    {
        return std::nullopt; // the whole party arrives (the party's own fit), or nobody is placed yet
    }
    const int  avg  = counted > 0 ? (sum + counted / 2) / counted : level;
    const auto comp = partycomp::compOf(members);
    auto       fit  = preywin::fitFor(avg, arriving, partycomp::healerCapOver(comp, true), baseExpOf, false);
    if (partycomp::lowHealerFull(comp, false))
    {
        fit.packsOk = false;
    }
    return fit;
}

void clearCapDry(const CCharEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    if (const auto it = pulls.find(PLeader->id); it != pulls.end())
    {
        if (partyLocalFirstOn())
        {
            resetStay(it->second); // S415 R37: the spot move is decided: a new stay
            return;
        }
        it->second.boundDry = {};
    }
}

auto partyRestAsked(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr || !partyLocalFirstOn())
    {
        return false;
    }
    const auto* pull = pullFor(PChar);
    // R22 audit: only while someone is still pulling (a stopped puller never reaches waitingOn to end the rest).
    // S415 R23: and while the ready check holds on a healer's MP or the tank's HP.
    return pull != nullptr && (pull->restFull || pull->readyKneel) && pull->pullerId != 0 && pull->zone == PChar->getZone();
}

namespace
{

// DEATH_LOG: the monster this killer linked from, as far as the scene shows it: the server keeps no record of who called.
// One of its link party that fights the dead bot's party (a link goes for its caller's target), calls its kind (TryLink) and is within the killer's link radius now (CanLink). This
// party's pull first, then another party's, then the nearest.
auto linkedFrom(const CCharEntity* PDead, const CMobEntity* PKiller, const uint32 leaderId) -> std::optional<deathlog::LinkFrom>
{
    if (PKiller->PParty == nullptr || PKiller->loc.zone == nullptr || PKiller->PMaster != nullptr || PKiller->getMobMod(xi::MobMod::NoLink) > 0)
    {
        return std::nullopt;
    }
    const auto sentBy = [&](const Pull& pull, const uint32 id)
    {
        return pull.zone == PKiller->getZone() && ((pull.selectId == id && timer::now() - pull.selectAt < std::chrono::minutes(10)) ||
                                                   std::ranges::any_of(pull.dangerPulled, [&](const auto& row) { return row.first == id; }));
    };
    std::optional<deathlog::LinkFrom> best;
    float                             near = 0.0f;
    for (auto* PMember : PKiller->PParty->members)
    {
        auto* PMate = dynamic_cast<CMobEntity*>(PMember);
        if (PMate == nullptr || PMate == PKiller || PMate->PAI == nullptr || !PMate->isAlive() || !PMate->PAI->IsEngaged() || PMate->PMaster != nullptr ||
            PMate->loc.zone != PKiller->loc.zone || (PMate->GetBattleTarget() != PDead && !inPartyOf(PDead, PMate->GetBattleTarget())) || PMate->getMobMod(xi::MobMod::OneWayLinking) != 0 ||
            (PMate->m_Family == PKiller->m_Family && !PMate->ShouldForceLink() && PMate->m_Link == 0))
        {
            continue;
        }
        const auto super = PMate->getMobMod(xi::MobMod::Superlink);
        const auto away  = distance(PMate->loc.p, PKiller->loc.p);
        if (away > static_cast<float>(PKiller->getMobMod(xi::MobMod::LinkRadius)) && (super == 0 || super != PKiller->getMobMod(xi::MobMod::Superlink)))
        {
            continue;
        }
        const auto own = pulls.find(leaderId);
        const auto by  = own != pulls.end() && sentBy(own->second, PMate->id) ? deathlog::PulledBy::Party
                         : std::ranges::any_of(pulls, [&](const auto& row) { return row.first != leaderId && sentBy(row.second, PMate->id); })
                             ? deathlog::PulledBy::Other
                             : deathlog::PulledBy::Nobody;
        if (!best || by < best->by || (by == best->by && away < near))
        {
            best = deathlog::LinkFrom{ PMate->getName(), static_cast<int>(PMate->GetMLevel()), by };
            near = away;
        }
    }
    return best;
}

} // namespace

// DEATH_LOG: see bots.h. One walk over the zone's engaged mobs, at a death only.
auto deathScene(CCharEntity* PChar, const CMobEntity* PKiller) -> DeathScene
{
    DeathScene out;
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return out;
    }
    if (const auto* PLead = leaderOfParty(PChar); PLead != nullptr)
    {
        out.leader = PLead->getName();
        out.party  = PLead->id;
        out.avg    = partyAverage(PChar);
        out.size   = static_cast<int>(PChar->PParty->members.size());
    }
    if (const auto* pull = PChar->PParty != nullptr ? pullFor(PChar) : nullptr; pull != nullptr && pull->zone == PChar->getZone())
    {
        out.campHere  = true;
        out.sentFor   = pull->selectId;
        out.campYalms = distance(PChar->loc.p, pull->camp);
        if (PKiller != nullptr)
        {
            // The last mob sent for, or (CAMP_DANGER keeps these) any the puller sent for in the last 10 min.
            out.pulled = pull->selectId == PKiller->id || std::ranges::any_of(pull->dangerPulled, [&](const auto& row) { return row.first == PKiller->id; });
        }
    }
    if (PKiller != nullptr && out.pulled && !*out.pulled)
    {
        out.link = linkedFrom(PChar, PKiller, out.party);
    }
    bool killerSeen = false;
    snapshotHot(PChar->loc.zone,
                [&](CMobEntity* PMob)
                {
                    if (PMob->isAlive() && PMob->PAI->IsEngaged() && (PMob->GetBattleTarget() == PChar || inPartyOf(PChar, PMob->GetBattleTarget())))
                    {
                        ++out.mobs;
                        killerSeen = killerSeen || PMob == PKiller;
                        out.onIt.push_back({ PMob->id, (PMob->m_roamFlags & xi::RoamFlag::Worm) != xi::RoamFlag::None });
                    }
                });
    // The killer drops its target when the bot dies.
    if (PKiller != nullptr && !killerSeen && PKiller->isAlive())
    {
        ++out.mobs;
        out.onIt.push_back({ PKiller->id, (PKiller->m_roamFlags & xi::RoamFlag::Worm) != xi::RoamFlag::None });
    }
    return out;
}

// S415 R36 (PARTY_LOCAL_FIRST): a partied bot died (think's dead branch, once per death). The death memory is the
// process's (bot_party_deaths.h), not the Pull's, so a Pull dropped when the leader homepoints, a party with no camp,
// and deaths spread over minutes all count. Two deaths in 15 min to one mob family in one zone: the family is unsafe
// there for this party 30 min (pickTarget, huntTarget). The distinct dead over the same 15 min judged with the wipe rule:
// the zone is marked as watchWipe marks it (campUnsafeFor).
void notePartyDeath(const CCharEntity* PChar, const CBattleEntity* PKiller, const timer::time_point tick)
{
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto* PLead  = leaderOfParty(PChar);
    const auto  party  = PLead != nullptr ? PLead->id : PChar->id;
    const auto  zone   = static_cast<uint16>(PChar->getZone());
    const auto* PMob   = dynamic_cast<const CMobEntity*>(PKiller);
    const auto  family = PMob != nullptr ? static_cast<uint16>(PMob->m_Family) : uint16{ 0 };
    const auto  now    = partyLocalMs(tick);
    const int   size   = static_cast<int>(PChar->PParty->members.size());
    const auto  noted  = partydeath::noteDeath(partydeath::book(), party, PChar->id, zone, family, size, now);
    const auto  name   = PLead != nullptr ? PLead->getName() : PChar->getName();
    if (campHotWiderOn())
    {
        partydeath::book().deaths.back().pos = { PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z };
    }
    if (noted.familyMarked)
    {
        ShowInfoFmt("bots: {}'s party lost {} to {} (family {}) in zone {} within 15 min: family unsafe here for this party 30 min", name,
                    noted.familyDeaths, PMob->getName(), family, zone);
    }
    // S415 R36b: one wipe, one mark. watchWipe already marked this one (the leader's Pull here has `wiped`): no second
    // mark or line. Marked here first: `wiped` is set on that Pull so watchWipe's 3-min step does not mark it again.
    // The level as watchWipe sets it (pullcap::wipeMarkLevel: the higher of the party's and the camp zone's average).
    auto* pull = pullFor(PChar);
    const bool watchMarked = pull != nullptr && pull->wiped && static_cast<uint16>(pull->zone) == zone;
    // CAMPDANGER fix round item 4: where each member died (within 30 yalms of camp or not), for the spread wipe's spot rule.
    if (campDangerOn() && pull != nullptr && static_cast<uint16>(pull->zone) == zone)
    {
        std::erase_if(pull->dangerDeaths, [&](const auto& row) { return now - std::get<1>(row) > partydeath::kDeathWindowMs || std::get<0>(row) == PChar->id; });
        const auto& at   = PChar->loc.p;
        const auto& camp = pull->camp;
        const bool  near = campHotWiderOn() ? campdanger::diedNearCamp({ at.x, at.y, at.z }, { camp.x, camp.y, camp.z })
                                            : distance(at, camp) <= campdanger::kSpreadNearYalms;
        pull->dangerDeaths.emplace_back(PChar->id, now, near);
    }
    if (partydeath::spreadWipeMarks(noted, watchMarked))
    {
        int sum     = 0;
        int counted = 0;
        for (const auto* PMember : PChar->PParty->members)
        {
            if (PMember != nullptr && PMember->loc.zone != nullptr && PMember->getZone() == PChar->getZone())
            {
                const auto level = memberBandLevel(PMember);
                if (!level.has_value())
                {
                    continue;
                }
                sum += *level;
                ++counted;
            }
        }
        const int campAvg = counted == 0 ? partyAverage(PChar) : (sum + counted / 2) / counted;
        const int level   = pullcap::wipeMarkLevel(partyAverage(PChar), campAvg);
        const int carried = markCampUnsafe(PChar, zone, level, now);
        if (pull != nullptr && static_cast<uint16>(pull->zone) == zone)
        {
            pull->wiped = true;
        }
        ShowInfoFmt("bots: {}'s party wiped in zone {} over 15 min ({} of {} dead, avg {}, here {}): camp unsafe for this party at level {} and below "
                    "for 30 min (this process, and carried by {} of its bots for other processes){}",
                    name, zone, noted.zoneDead, size, partyAverage(PChar), campAvg, level, carried,
                    wipeLogTail(PChar, zone, pull != nullptr && static_cast<uint16>(pull->zone) == zone ? pull : nullptr, partydeath::kDeathWindowMs));
        guardRepeatWipe(PChar, zone, level, now); // S415 R53
        noteFamilyWipe(PChar, zone, noted.zoneDead, size); // FAMILY_DANGER: the line's "zoneDead of size"
        if (pull != nullptr && static_cast<uint16>(pull->zone) == zone)
        {
            // CAMP_DANGER (a second mark of one wipe counts once). Fix round item 4: the spot's only when at least half the
            // dead died within 30 yalms of camp (CAMP_HOT_WIDER: 50).
            std::vector<bool> near;
            for (const auto& [id, at, close] : pull->dangerDeaths)
            {
                near.push_back(close);
            }
            if (campdanger::spreadWipeAtCamp(near))
            {
                noteCampDanger(PChar, pull->zone, pull->camp, true, tick, wipeGroundOf(PChar, zone, pull->camp, partydeath::kDeathWindowMs));
            }
        }
    }
}

// S415 R36 (PARTY_LOCAL_FIRST): the mob families this party may not pull or hunt in its zone now (usually empty).
// A party with a real player picks its own fights: never held.
auto unsafeFamiliesFor(const CCharEntity* PChar, const timer::time_point tick) -> std::vector<uint16>
{
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr || partydeath::book().marks.empty() ||
        partyHasRealPlayer(PChar->PParty))
    {
        return {};
    }
    const auto* PLead = leaderOfParty(PChar);
    return partydeath::unsafeFamilies(partydeath::book(), PLead != nullptr ? PLead->id : PChar->id, static_cast<uint16>(PChar->getZone()), partyLocalMs(tick));
}

auto campUnsafeFor(const CCharEntity* PLeader, const xi::ZoneId zone, const int level, const timer::time_point tick) -> std::int64_t
{
    if (!partyLocalFirstOn())
    {
        return 0;
    }
    if (PLeader == nullptr)
    {
        return 0;
    }
    // S415 R21: only the asking party's own marks: the process table row under its leader's id, and the marks its
    // own bots carry (the leader, or any pool bot of the party when the lead changed or a real player leads).
    auto       left    = pullcap::unsafeLeft(pullcap::unsafeCamps(), PLeader->id, static_cast<uint16>(zone), level, partyLocalMs(tick));
    const auto nowUnix = static_cast<std::int64_t>(earth_time::timestamp());
    // S415 R22: a carried mark counts only when the leader it was set under leads this party or is still in it, so a
    // former member in a new party does not bring it along.
    std::vector<std::uint32_t> memberIds;
    if (PLeader->PParty != nullptr)
    {
        for (const auto* PMember : PLeader->PParty->members)
        {
            memberIds.push_back(PMember->id);
        }
    }
    const auto carried = [&](const CCharEntity* PBot)
    {
        const auto packed = PBot->getCharVar(kWipeMarkVar);
        if (packed > 0 && pullcap::carriedForParty(static_cast<std::uint32_t>(PBot->getCharVar(kWipePartyVar)), PLeader->id, memberIds))
        {
            left = std::max(left, pullcap::carriedLeft(packed, PBot->getCharVar(kWipeUntilVar), static_cast<uint16>(zone), level, nowUnix));
        }
    };
    carried(PLeader);
    if (PLeader->PParty != nullptr)
    {
        for (auto* PMember : PLeader->PParty->members)
        {
            const auto* PBot = dynamic_cast<const CCharEntity*>(PMember);
            if (PBot != nullptr && PBot != PLeader && isPoolChar(PBot->id))
            {
                carried(PBot);
            }
        }
    }
    return left;
}

// S415 R52c (agy R53 #2, review 6): the camps a wipe mark does not take from a party, for both the wipe return and the
// survivor's camp: a real player's party, a set_camp order, a mission-trip stop or a player-led camp (the leader's Pull
// in `zone`), a farm, and a leader on an errand or an EG sit. True: exempt.
static auto wipeCampExempt(const CCharEntity* PLeader, const xi::ZoneId zone) -> bool
{
    if (PLeader == nullptr)
    {
        return false;
    }
    if (PLeader->PParty != nullptr && partyHasRealPlayer(PLeader->PParty))
    {
        return true;
    }
    if (const auto it = pulls.find(PLeader->id);
        it != pulls.end() && it->second.zone == zone && (it->second.ordered || it->second.madeOnTrip || it->second.leadWithPlayer))
    {
        return true;
    }
    if (const auto* rec = recruitByLeader(PLeader->id); rec != nullptr && rec->farm)
    {
        return true;
    }
    if (const auto* who = missionBot(PLeader->id); who != nullptr && (who->egFarm || who->egSit || who->mission || who->hourglass || who->bag))
    {
        return true;
    }
    return false;
}

// CAMP_HOT_WIDER: this leader's camp is not the bots' to leave (an order, a trip's stop, a farm, a player's).
auto wipeCampKept(const CCharEntity* PLeader) -> bool
{
    return PLeader != nullptr && wipeCampExempt(PLeader, PLeader->getZone());
}

// S415 R53 (PARTY_LOCAL_FIRST): the wipe return (bot_ai.cpp startReturn) asks this before walking a homepointed bot back
// to the camp it died at. Before R53 nothing did: the 30-min mark only kept the head-out's pick off the zone, and
// every wipe return walked the party straight back (41.5.32 Kaffokiffa: West Sarutabaruta [S] 12:47 and 12:57).
// S415 R52c: the same exemptions as the survivor's camp (wipeCampExempt), so the dead walk back to a camp its leader keeps.
auto wipeMarkLeft(const CCharEntity* PChar, const xi::ZoneId zone, const timer::time_point tick) -> std::int64_t
{
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    const auto* PLead = dynamic_cast<const CCharEntity*>(leaderOfParty(PChar));
    const auto* PWho  = PLead != nullptr ? PLead : PChar;
    if (wipeCampExempt(PWho, zone))
    {
        return 0;
    }
    return campUnsafeFor(PWho, zone, partyAverage(PChar), tick);
}

// S415 R53 (PARTY_LOCAL_FIRST): the leader's own camp is in a zone marked unsafe for this party (the survivor of a wipe
// still standing at camp, while its dead walk back to it). Only a bot-only camp the head-out would re-pick.
auto wipeMarkCampLeft(const CCharEntity* PLeader, const timer::time_point tick) -> std::int64_t
{
    if (!partyLocalFirstOn() || PLeader == nullptr || PLeader->PParty == nullptr || PLeader->loc.zone == nullptr ||
        (pullcap::unsafeCamps().empty() && PLeader->getCharVar(kWipeMarkVar) <= 0))
    {
        return 0;
    }
    const auto it = pulls.find(PLeader->id);
    if (it == pulls.end() || it->second.zone != PLeader->getZone() || wipeCampExempt(PLeader, it->second.zone))
    {
        return 0;
    }
    return campUnsafeFor(PLeader, it->second.zone, partyAverage(PLeader), tick);
}

namespace
{

// Why pickTarget found nothing, as one of the info-line reasons. "beside a player" is counted with claimed.
auto noTargetReason(CCharEntity* PChar, const position_t& camp) -> std::string
{
    if (PChar->loc.zone == nullptr)
    {
        return "no mob in range";
    }

    const auto  lv     = pullLevels(PChar, pullFor(PChar), camp);
    const int   level  = lv.level;
    const int   tough  = lv.toughest;
    const auto* choice = choiceFor(PChar);
    const bool  named  = choice != nullptr && !choice->only.empty();

    int inRange = 0;
    int weak    = 0;
    int strong  = 0;
    int claimed = 0;
    int ready   = 0;
    int unsafe  = 0; // S415 R36b: in the window but of a family unsafe for this party (bot_party_deaths.h)
    const auto unsafeFams = unsafeFamiliesFor(PChar, timer::now());
    const float limit  = spotPullReach(PChar);
    const float limit2 = limit * limit;
    snapshotLive(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr || distanceSquared(camp, PMob->loc.p) > limit2 ||
                offCampFloor(PChar, camp, PMob->loc.p) ||
                PMob->PAI == nullptr || !PMob->isAlive() || !PMob->PAI->IsSpawned())
            {
                return;
            }
            ++inRange;
            if (unwanted(PChar, PMob))
            {
                return;
            }
            const int gap = PMob->GetMLevel() - level;
            if (gap < kFallbackGap && !asked(PChar, PMob))
            {
                ++weak;
            }
            else if (gap > tough && !asked(PChar, PMob))
            {
                ++strong;
            }
            else if (PMob->PAI->IsEngaged() || PMob->m_OwnerID.isSet() || leaveForPlayers(PChar, PMob))
            {
                ++claimed;
            }
            else if (!unsafeFams.empty() && std::ranges::contains(unsafeFams, static_cast<uint16>(PMob->m_Family)))
            {
                ++unsafe;
            }
            else
            {
                ++ready;
            }
        });

    // S415 R36b: the usual reason over the rest; marked-family mobs are named first (they are not "ready").
    const auto reason = [&]() -> std::string
    {
        if (inRange == 0)
        {
            return "no mob in range";
        }
        if (named && weak + strong + claimed + ready == 0)
        {
            return fmt::format("restricted to {}", listed(choice->only));
        }
        if (ready == 0 && claimed > 0 && weak == 0 && strong == 0)
        {
            return "claimed";
        }
        if (ready == 0 && weak > 0 && weak >= strong && claimed == 0)
        {
            return "all too weak";
        }
        if (ready == 0 && strong > 0 && claimed == 0)
        {
            return "all too strong";
        }
        if (claimed > 0 && claimed >= weak && claimed >= strong)
        {
            return "claimed";
        }
        if (weak > strong)
        {
            return "all too weak";
        }
        if (strong > 0)
        {
            return "all too strong";
        }
        if (named)
        {
            return fmt::format("restricted to {}", listed(choice->only));
        }
        return "no mob in range";
    }();
    if (unsafe > 0)
    {
        const int others = weak + strong + claimed + ready;
        return fmt::format("{} in a family unsafe for this party{}", unsafe, others > 0 ? fmt::format("; others: {}", reason) : std::string());
    }
    return reason;
}

} // namespace

// S415 R36 (PARTY_LOCAL_FIRST): the next pull checks Very Tough or harder against the party (the con measured as
// conTopAt measures it: the present average, the whole party's when nobody is at camp).
// S415 R36b: lv is the Waiting look's levels (lvLook, built on the look's one compCapOver): no pullLevels here.
auto hardPull(const CCharEntity* PChar, const pullcap::PullLevels& lv, const CMobEntity* PMob) -> bool
{
    if (PChar == nullptr || PMob == nullptr)
    {
        return false;
    }
    const int  level = lv.presentAvg > 0 ? lv.presentAvg : partyAverage(PChar);
    return preywin::conOf(level, static_cast<int>(PMob->GetMLevel()), baseExpOf) >= SoloCon::VeryTough;
}

namespace
{

// The real player this follow camp is walking with. The puller's own position is not the drift anchor.
auto followCampPlayer(const CCharEntity* PChar) -> CBattleEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    for (auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
        {
            return member;
        }
    }
    return nullptr;
}

} // namespace

auto pull(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PLeader, const timer::time_point tick) -> bool
{
    auto* pull = pullFor(PChar);
    // leaderOf() is null when this bot leads. A leader who is the puller still has a camp to pull to.
    CBattleEntity* PCamp = PLeader != nullptr ? PLeader : leaderOfParty(PChar);
    // A follow camp is the player's spot. A party leader in another zone must not abort the pull.
    const bool follow = pull != nullptr && pull->followCamp && huntHelpFixOn();
    if (pull == nullptr || pull->pullerId != PChar->id)
    {
        return false;
    }
    if (follow)
    {
        if (PChar->loc.zone == nullptr)
        {
            return false;
        }
    }
    else if (PCamp == nullptr || PCamp->getZone() != PChar->getZone())
    {
        return false;
    }
    // S415 R33: whether the bound on a released window applies to this party here (read by every pullLevels of this pull).
    pull->boundHere = boundHereNow(PChar, *pull);

    // Why it's holding off, said once each until the next pull.
    const auto waitSay = [&](const std::string& key, const std::string& line)
    {
        pull->lastWaitKey  = key; // S415 R27 item 4
        pull->lastWaitAtMs = partyLocalMs(tick);
        if (!line.empty() && pull->waitSaid.insert(key).second)
        {
            ShowInfoFmt("bots: {} waits: {}", PChar->getName(), line);
            // S415 R47 (log only): which monsters, how far from camp and from each other, so a link (a camp-mate within
            // link range of the fight) can be told from a wanderer next time (41.5.28 Fort Ghelsba add, not decidable).
            if (key == "fight")
            {
                const auto  mobs = partyMobs(PChar);
                std::string list;
                for (const auto* PMob : mobs)
                {
                    float nearest = -1.0f;
                    for (const auto* POther : mobs)
                    {
                        if (POther != PMob && (nearest < 0.0f || distance(PMob->loc.p, POther->loc.p) < nearest))
                        {
                            nearest = distance(PMob->loc.p, POther->loc.p);
                        }
                    }
                    list += fmt::format("{}{} lv{} ({:.0f} from camp, {}, on {})", list.empty() ? "" : "; ", PMob->getName(),
                                        static_cast<int>(PMob->GetMLevel()), distance(PMob->loc.p, pull->camp),
                                        nearest < 0.0f ? std::string("alone") : fmt::format("{:.0f} from the next", nearest),
                                        PMob->GetBattleTarget() != nullptr ? PMob->GetBattleTarget()->getName() : std::string("?"));
                }
                ShowInfoFmt("bots: {}'s party monsters: {}", PChar->getName(), list);
            }
            callout(bot, line, false);
        }
    };

    // The leader away from camp (or a town): no new pulls, and one on its way out is dropped. One already coming back still comes.
    const auto camp = pull->camp;
    const bool town = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
    // A leader who pulls leaves camp on every pull, so only another leader's drift holds pulls.
    // A follow camp measures the player against the camp. The puller is PChar, which would skip the check.
    auto           drifted  = false;
    CBattleEntity* followed = nullptr;
    if (follow)
    {
        followed            = followCampPlayer(PChar);
        const bool present  = followed != nullptr && followed->loc.zone != nullptr;
        const bool sameZone = present && followed->getZone() == PChar->getZone();
        auto       away     = 0.0f;
        if (sameZone)
        {
            away = distance(followed->loc.p, camp);
        }
        drifted = followPlayerAway(present, sameZone, away, kCampDrift);
    }
    else
    {
        drifted = PCamp != PChar && distance(PCamp->loc.p, camp) > kCampDrift;
    }
    if (town || pull->zone != PChar->getZone() || drifted)
    {
        if (pull->stage == Stage::Outbound)
        {
            finish(*pull, tick, "leader left camp");
        }
        if (pull->stage == Stage::Waiting)
        {
            if (!town && pull->zone == PChar->getZone())
            {
                std::string who;
                if (follow)
                {
                    if (followed != nullptr && !followed->getName().empty())
                    {
                        who = followed->getName();
                    }
                    else
                    {
                        who = "the player";
                    }
                }
                else
                {
                    who = PCamp->getName();
                }
                waitSay("away", fmt::format("Holding pulls while {} is away from camp.", who));
            }
            return false;
        }
    }

    auto* PMob = pull->mob.resolve<CMobEntity>();

    // The camp-stall look reads this. Every stage start counts as a look, including a hold that returns just below.
    // The early returns above (leader away, town, wrong zone) are not a stage, so they do not refresh it.
    const auto stampLook = [&]()
    {
        pull->lookAtMs = partyLocalMs(tick);
    };

    switch (pull->stage)
    {
        case Stage::Waiting:
        {
            stampLook();
            if (!pull->force && tick < pull->heldUntil)
            {
                return false;
            }

            // PARTY_GATHER: no pull until enough of the party is at camp, or the clock has run out.
            // Off: nothing is read past the switch, and the pull is 54082621's.
            const CBattleEntity* gatherLead = partyGatherOn() && PChar->PParty != nullptr ? leaderOfParty(PChar) : nullptr;
            const auto           gatherId   = gatherLead != nullptr ? gatherLead->id : PChar->id;
            // A clock exists only from a real heading (noteCampHeading). No clock means this pull was rebuilt
            // mid-camp, or the leader changed: nothing to gather for, so it goes as in 54082621.
            if (partyGatherOn() && PChar->PParty != nullptr && gatherClocks.contains(gatherId))
            {
                const auto* PLead  = gatherLead;
                const auto  leadId = gatherId;
                const bool  exempt = pull->force || partyHasRealPlayer(PChar->PParty);
                auto& clock = gatherClocks.find(leadId)->second;
                if (clock.since == timer::time_point{})
                {
                    clock.since = tick;
                }
                if (clock.look == timer::time_point{})
                {
                    clock.look = tick; // S415 R48 item 4 (b)
                }
                // Split: a member still on another map process is not in members. The heading's count is.
                const int  size   = gatherSize(static_cast<int>(PChar->PParty->members.size()), splitMode() ? clock.size : 0);
                const int  need   = gatherNeed(size);
                const int  here   = membersAtCamp(PChar, pull->zone, camp);
                const auto waited = std::chrono::duration_cast<std::chrono::seconds>(tick - gatherWaitFrom(partyLocalFirstOn(), clock.since, clock.look));
                // Only the first pull after the heading waits: done is set once this lets one through.
                const bool wasDone = clock.done;
                const auto step    = gatherGate(true, clock.done, exempt, size, here, waited);
                if (gatherPassSay(true, wasDone, exempt, step))
                {
                    ShowInfoFmt("bots: {}'s party is gathered at camp ({}/{} after {} s)", PLead != nullptr ? PLead->getName() : PChar->getName(), here, need,
                                waited.count());
                }
                if (step == GatherStep::Wait)
                {
                    pull->lastWaitKey  = fmt::format("gather:{}/{}", here, need); // S415 R27 item 4
                    pull->lastWaitAtMs = partyLocalMs(tick);
                    if (gatherSayDue(clock.said, here, need))
                    {
                        ShowInfoFmt("bots: {} waits for the party ({}/{} at camp)", PLead != nullptr ? PLead->getName() : PChar->getName(), here, need);
                    }
                    return false;
                }
                if (step == GatherStep::Late && !clock.lateSaid)
                {
                    clock.lateSaid = true;
                    ShowInfoFmt("bots: {} stops waiting for the party ({}/{} at camp after {} s)", PLead != nullptr ? PLead->getName() : PChar->getName(), here, need,
                                waited.count());
                }
            }

            // Ready is judged for when this one would get to camp; with nothing to pull, on the party as it is.
            ShortSkip skipped;
            // S415 R35c: one compCapOver per Waiting look: every pullLevels of this look (pickTarget's included) reuses it.
            const auto lookOver = compCapOver(PChar, pull->zone, camp);
            pull->overLook      = lookOver;
            pull->overZone      = pull->zone;
            pull->overCamp      = camp;
            // S415 R37: no stall, dry clock or give-up steps; the look's reason steps the camp-stay clock
            // (clockLook, at every return below) and the Full window reads this look's family mark (pullLevels).
            const bool v2 = partyLocalFirstOn();
            if (pullclock::switchOnStep(pull->clockOn, v2))
            {
                resetStay(*pull); // S415 R37c: party-local came on mid-stay: no earned escape is left behind
            }
            if (v2)
            {
                pull->clockMarks = !unsafeFamiliesFor(PChar, tick).empty();
                const auto kind = clockKindFor(PChar, *pull);
                if (pullclock::leavesStay(pull->clockKind, kind))
                {
                    resetStay(*pull); // S415 R37d: the trip's stop became a camp: a new stay
                }
                pull->clockKind = kind;
                // Known limit (R37d audit): at a contested camp where pulls keep leaving and failing, the once-a-minute move
                // check may land inside Outbound legs and act late. Holding new pulls instead (tried) stalled kneels and
                // stopped the clock short of its give-up, so it is not done.
            }
            // PULLSAFE: the hourly census line, from whichever puller looks first after the hour is up.
            pullsafe::censusSwitch(pullSafeCensus, pullSafeOn(), partyLocalMs(tick)); // review fix: the hour starts at switch-on
            if (pullSafeOn() && pullsafe::censusDue(pullSafeCensus, partyLocalMs(tick)))
            {
                ShowInfoFmt("{}", pullsafe::censusText(pullSafeCensus));
                if (linkScanAllOn())
                {
                    ShowInfoFmt("{}", pullsafe::linkScanText(pullSafeCensus, [](const uint16 family) { return familydanger::familyLabel(familyDangerNames(), family); }));
                }
                pullsafe::censusReset(pullSafeCensus, partyLocalMs(tick));
            }
            // CAMP_DANGER: its own hourly census line, the same way.
            campdanger::censusSwitch(campdanger::census(), campDangerOn(), partyLocalMs(tick));
            if (campDangerOn() && campdanger::censusDue(campdanger::census(), partyLocalMs(tick)))
            {
                ShowInfoFmt("{}", campdanger::censusText(campdanger::census()));
                if (campHotWiderOn())
                {
                    ShowInfoFmt("{}", campdanger::widerText(campdanger::census()));
                    campdanger::pruneWipes(campdanger::wideWipes(), partyLocalMs(tick));
                }
                campdanger::censusReset(campdanger::census(), partyLocalMs(tick));
                campdanger::prune(campdanger::book(), partyLocalMs(tick));
            }
            familyDangerLook(); // FAMILY_DANGER: the shared book's read, cap changes, hourly census (off: nothing)
            PMob = pickTarget(PChar, *pull, tick, &skipped);
            if (linkScanAllOn())
            {
                const auto* PHidden = tick < pull->gaveUpUntil && pull->linkGaveUp == pull->gaveUpOn ? pull->linkGaveUp.resolve<CMobEntity>() : nullptr;
                const bool  hidden  = PHidden != nullptr && PHidden->PAI != nullptr && PHidden->isAlive();
                const bool  refused = pullsafe::linkRefused(pull->linkDropped, PMob != nullptr, skipped.linkAll, hidden);
                pull->linkDropped   = false;
                if (pullsafe::linkDryStep(pull->linkDry, refused, pull->campClock.idleMs))
                {
                    ++pullSafeCensus.linkLifts;
                    if (hidden)
                    {
                        pull->gaveUpUntil = {}; // it may be pulled again now
                    }
                    const auto* PLead = leaderOfParty(PChar);
                    ShowInfoFmt("bots: {}'s party had only linking monsters to pull for {} min and nobody can sleep one: takes them as before at this camp (link scan)",
                                PLead != nullptr ? PLead->getName() : PChar->getName(), pullsafe::kLinkDryMs / 60'000);
                }
            }
            if (skipped.mob != nullptr && !pull->shortSkipSaid)
            {
                // S415 R19 (PARTY_LOCAL_FIRST): once per pull, the nearest mob the short-party cap kept it off.
                pull->shortSkipSaid = true;
                const auto lv       = pullLevels(PChar, pull, camp);
                // S415 R47c: "low healer" when the short cap's lowHealerOnly lowered it (4 here: avg + 0).
                ShowInfoFmt("bots: {} skips {} lv{}: party short{} ({} here, avg {}, pulls up to lv{})", PChar->getName(), skipped.mob->getName(),
                            static_cast<int>(skipped.mob->GetMLevel()), lv.lowHealerShort ? ", low healer" : "", lv.present, lv.presentAvg,
                            pullcap::maxPullLevel(lv));
            }
            if (skipped.linkMob != nullptr && !pull->linkSkipSaid)
            {
                // S415 R23 (PARTY_LOCAL_FIRST): once per pull, the nearest mob the linking-pack rule kept it off.
                pull->linkSkipSaid = true;
                const auto lv      = pullLevels(PChar, pull, camp);
                const int  level   = static_cast<int>(skipped.linkMob->GetMLevel());
                // R24: a full party's two rules (a pack over half of those here, or a mob above top - 2).
                ShowInfoFmt("bots: {} skips {} lv{}: links ({} beside it; {} here{})", PChar->getName(), skipped.linkMob->getName(), level, skipped.linkers,
                            lv.present,
                            skipped.linkWhy == partyready::LinkRule::Short  ? std::string(", party short")
                            : skipped.linkWhy == partyready::LinkRule::Pack ? fmt::format(", pack of {} over half of {}", 1 + skipped.linkers, lv.present)
                                                                            : fmt::format(", pack above lv{}", pullcap::maxPullLevel(lv) - partyready::kPackTopUnder));
            }
            if (skipped.aggroMob != nullptr && skipped.aggroAdd != nullptr && !pull->aggroSkipSaid)
            {
                // S415 R49 item 2 (PARTY_LOCAL_FIRST): once per pull, the nearest mob an aggressive mob above the top kept it off.
                pull->aggroSkipSaid = true;
                const auto lv       = pullLevels(PChar, pull, camp);
                ShowInfoFmt("bots: {} skips {} lv{}: aggressive {} lv{} beside it ({:.0f} yalms; pulls up to lv{})", PChar->getName(),
                            skipped.aggroMob->getName(), static_cast<int>(skipped.aggroMob->GetMLevel()), skipped.aggroAdd->getName(),
                            static_cast<int>(skipped.aggroAdd->GetMLevel()), distance(skipped.aggroAdd->loc.p, skipped.aggroMob->loc.p),
                            pullcap::maxPullLevel(lv));
            }
            if (skipped.safeMob != nullptr && !pull->safeSkipSaid)
            {
                // PULLSAFE: once per pull, the nearest mob the PULL_SAFE rules kept it off.
                pull->safeSkipSaid = true;
                ShowInfoFmt("bots: {} skips {} lv{}: pullsafe, {}{}", PChar->getName(), skipped.safeMob->getName(), static_cast<int>(skipped.safeMob->GetMLevel()),
                            pullsafe::refuseText(skipped.safeWhy, skipped.safeCon, skipped.safeLinks),
                            skipped.safeAdd != nullptr ? fmt::format(" ({} lv{}, {:.0f} yalms)", skipped.safeAdd->getName(), static_cast<int>(skipped.safeAdd->GetMLevel()),
                                                                     distance(skipped.safeAdd->loc.p, skipped.safeMob->loc.p))
                                                       : std::string());
            }
            // S415 R27 (PARTY_LOCAL_FIRST): too few at camp holds every pull (waitingOn). Meanwhile no cap's stall runs:
            // the short cap's step-up and lift, the composition escape and the link lift start over once enough are here.
            const bool tooFewAtCampNow = !pull->force && tooFewAtCamp(PChar, *pull, tick) >= 0;
            // S415 R35b (PARTY_LOCAL_FIRST): fewer stand at camp than the tier the stay was picked for (a member dead, weak or
            // lagging): the present window is narrower than the camp's, and that is not the camp's fault. The stall clocks
            // and the dry clock hold (as for too few), the puller keeps taking what the present window allows, for at most
            // preywin::kBelowTierHoldMs; then the party counts as the party it is.
            // S415 R35c: debounced (30 s below in a row) and budgeted (5 min in total per stay: preywin::belowHoldStep). The hold
            // freezes the clocks but keeps every finished escape (preywin::freezeClocks); too few (R27) still resets them.
            bool belowHold = false;
            {
                const auto stayTier = partyLocalFirstOn() && pull->boundHere ? tableStayTier(PChar) : std::nullopt;
                const int  present  = pull->presentSeen.empty() ? 0 : pull->presentSeen.front().present; // pickTarget's smoothed look
                const bool below    = stayTier && !pull->force && !tooFewAtCampNow &&
                                   preywin::belowTier(preywin::tierOf(present, lookOver), static_cast<preywin::Tier>(stayTier->tier));
                belowHold = preywin::belowHoldStep(pull->belowHold, stayTier ? stayTier->serial : pull->belowHold.stay, below, partyLocalMs(tick));
            }
            const bool tooFewNow = tooFewAtCampNow || belowHold;
            // Marked-family and aggressive-neighbour refusals still enter the stall hold. Party-local on keeps the step at 0.
            const bool familyOnly = partyLocalFirstOn() && !pull->force &&
                                    preywin::familyOnly(PMob != nullptr, skipped.familyMob != nullptr, skipped.familyMarks);
            const bool aggroOnly = partyLocalFirstOn() && !pull->force &&
                                   preywin::aggroOnly(pull->boundHere, PMob != nullptr, skipped.aggroMob != nullptr, pull->boundDry.aggroAtMs,
                                                      partyLocalMs(tick));
            const bool stallsHeld = tooFewNow || familyOnly || aggroOnly;
            // S415 R35b: the levels after this look's escapes: set by the composition block, updated by the short cap's
            // step-up / lift below, reused by the short stall and the dry clock (one pullLevels per look when nothing fires).
            pullcap::PullLevels lvLook;
            // S415 R25 (PARTY_LOCAL_FIRST): the composition cap. Its top is logged when it starts or changes (and once when
            // it ends); the nearest mob it kept the puller off, once per pull. The leader keeps recruiting a healer
            // (formParties, healer first).
            {
                const auto* PLead = leaderOfParty(PChar);
                const auto  lead  = PLead != nullptr ? PLead->getName() : PChar->getName();
                const auto& over  = lookOver;
                // S415 R26: the composition cap's escape (the short cap's, pullcap::compStallStep): its refusals feed a
                // clock; nothing pullable for 4 min: one level more; 4 more: up to the short cap's window. Starts over
                // on a camp move or when the cap changes (a healer arrives at camp).
                if (const int step = stallsHeld || v2 ? 0 : pullcap::compStallStep(pull->compStall, over, PMob != nullptr, skipped.healerMob != nullptr, partyLocalMs(tick));
                    step > 0)
                {
                    const auto stepped = pullLevels(PChar, pull, camp);
                    ShowInfoFmt("bots: {}'s party composition cap: nothing pullable under it for {} min, pulls up to lv{} ({})", lead, step * 4,
                                pullcap::maxPullLevel(stepped), step == 1 ? "one level more"
                                          : (partyLocalFirstOn() && pull->boundHere ? "cap off, bounded at avg+2 under the con top"
                                             : partyLocalFirstOn()                  ? "cap off, up to the con top"
                                             : pull->boundHere && !pull->boundDry.gaveUp ? "cap off, bounded at the released window"
                                                                                         : "cap off"));
                    skipped.healerMob = nullptr;
                    skipped.boundMob  = nullptr; // S415 R33: the widened window may now allow it
                    PMob              = pickTarget(PChar, *pull, tick);
                }
                const auto lv  = pullLevels(PChar, pull, camp);
                lvLook         = lv;
                const int  top = over ? pullcap::maxPullLevel(lv) : -1;
                if (top != pull->compCapSaid)
                {
                    const auto comp = partyCompAt(PChar, pull->zone, camp);
                    if (!over)
                    {
                        ShowInfoFmt("bots: {}'s party composition cap is off ({})", lead,
                                    comp.healer ? fmt::format("healer lv{}", comp.healerTop) : std::string("exempt"));
                    }
                    else if (!comp.healer)
                    {
                        ShowInfoFmt("bots: {}'s party has no healer: recruiting one / pulls capped at lv{} (avg {}, {} here)", lead, top, lv.presentAvg,
                                    lv.present);
                    }
                    else
                    {
                        // S415 R42: the job too (an RDM under 35 is low): "healer is lv20 RDM with a melee tank".
                        ShowInfoFmt("bots: {}'s party healer is lv{} {} with a melee tank: pulls capped at lv{} (avg {}, {} here)", lead, comp.healerTop,
                                    partycomp::healerName(comp.healerJob), top, lv.presentAvg, lv.present);
                    }
                    pull->compCapSaid = top;
                    // S415 R44: a party with a real player hears why, once per Pull (capToldText).
                    if (over && !pull->capTold && PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty))
                    {
                        const auto told = partycomp::capToldText(partyComp(PChar));
                        // S415 R44b: marked told only when the line was queued (callout: not quiet, withPlayer).
                        if (callout(bot, told, false))
                        {
                            pull->capTold = true;
                            ShowInfoFmt("bots: {}'s party (with a player) is told: {}", lead, told);
                        }
                    }
                }
                if (skipped.healerMob != nullptr && !pull->healerSkipSaid)
                {
                    pull->healerSkipSaid = true;
                    ShowInfoFmt("bots: {} skips {} lv{}: {} (pulls up to lv{})", PChar->getName(), skipped.healerMob->getName(),
                                static_cast<int>(skipped.healerMob->GetMLevel()), partyCompAt(PChar, pull->zone, camp).healer ? "low healer, melee tank" : "no healer",
                                pullcap::maxPullLevel(lv));
                }
            }
            // S415 R37b: the Full window, logged when it opens or closes (a family mark, a death, the sixth back).
            if (v2)
            {
                const bool exemptNow = capExempt(PChar);
                const int  full      = pullclock::fullOpen(lvLook.present, lookOver, exemptNow, pull->clockMarks) ? 1
                                       : pullclock::fullFor(lvLook.present, lookOver, exemptNow)                 ? 2
                                                                                                                  : 0;
                // S415 R43: no Full window opens over a low healer any more (since R41 lookOver is avg + kLowHealerFullOver
                // for it, so it is Mid): R38c's "no linking packs (low healer)" wording and R38's once-per-stay line are gone.
                // LINKSAFE (PULL_SAFE): said again when the top moves while Full, with the healer ceiling's note.
                const int fullTop = pullcap::maxPullLevel(lvLook);
                if (pullsafe::windowLineDue(pullSafeOn(), pull->fullSaid, full, pull->fullTopSaid, fullTop, pull->fullSaidMs, partyLocalMs(tick)))
                {
                    const auto* PLead = leaderOfParty(PChar);
                    const auto  note  = pullSafeOn() && lvLook.healerAt > 0 ? pullsafe::sizedNote(lvLook.presentAvg, lvLook.healerAt) : std::string();
                    ShowInfoFmt("bots: {}'s party {} ({} here, avg {}{}): pulls up to lv{}", PLead != nullptr ? PLead->getName() : PChar->getName(),
                                full == 1   ? (pullSafeOn() ? "Full window VT..IT, link rule off below IT except linking families (pullsafe)"
                                                            : "Full window VT..IT, link rule off")
                                : full == 2 ? "Full but a family mark is active here: Mid window"
                                            : "no longer Full here",
                                lvLook.present, lvLook.presentAvg, note, fullTop);
                    pull->fullTopSaid = fullTop;
                    pull->fullSaidMs  = partyLocalMs(tick);
                }
                pull->fullSaid = full;
            }
            // S415 R20 (PARTY_LOCAL_FIRST): the short cap has left nothing pullable but kept the puller off a mob for
            // 2 minutes: one level more (the step-up). R22: with the step-up in force and still nothing pullable for 2
            // minutes more, the short cap is lifted for this party at this spot (the pre-R19 window under the camp
            // band) until more members stand at camp or the camp moves. No spot move: nothing else reads it.
            {
                const auto lv    = lvLook; // S415 R35b: the composition block's look (nothing changed since)
                // S415 R24: a mob the link rule refused feeds the same clocks (a camp of linking packs only).
                // R24 audit: only the cap's own refusals drive the short-cap stall; link-only stalls lift through LinkStall.
                const bool anySkip = skipped.mob != nullptr;
                const auto event   = stallsHeld || v2 ? pullcap::StallEvent::None
                                                   : pullcap::shortStallStep(pull->shortStall, lv.isShort, lv.present, PMob != nullptr, anySkip, partyLocalMs(tick));
                const auto* PLead = leaderOfParty(PChar);
                if (event == pullcap::StallEvent::Notch)
                {
                    const auto notched = pullLevels(PChar, pull, camp);
                    lvLook             = notched;
                    ShowInfoFmt("bots: {}'s party short ({} here, avg {}): nothing pullable under the cap for 2 min, pulls up to lv{} (was lv{})",
                                PLead != nullptr ? PLead->getName() : PChar->getName(), lv.present, lv.presentAvg, pullcap::maxPullLevel(notched),
                                pullcap::maxPullLevel(lv));
                    skipped.boundMob = nullptr; // S415 R33: picked again under the new window
                    PMob             = pickTarget(PChar, *pull, tick);
                }
                else if (event == pullcap::StallEvent::Lift)
                {
                    // S415 R32: the lifted window is bounded (pullcap::releaseBoundOver) where the bound applies (R33).
                    lvLook = pullLevels(PChar, pull, camp);
                    ShowInfoFmt("bots: {} lifts the short-party cap: nothing pullable under it for 4 min ({} here, pulls up to lv{})", PChar->getName(),
                                lv.present, pullcap::maxPullLevel(lvLook));
                    skipped.boundMob = nullptr; // S415 R33
                    PMob             = pickTarget(PChar, *pull, tick);
                }
            }
            // S415 R36c (PARTY_LOCAL_FIRST): the capped pass's soft re-pick, decided in the look (overLook still cached).
            // A capped ready pass never waives the hard floor for a bot healer (capPassSoftOnly): only a Tough-or-easier
            // target. With nothing easier up the hard target is barred: not pullable for the dry clock, which a table camp
            // then runs (the barred target is its skip); kept barred over the off-pass ticks (CapStuck) until a pull leaves.
            // A non-table camp gives the rule up after dryAfterMs + kBoundGiveUpMs (capStuckStep).
            bool capSoftOnly = false; // this look re-picked soft (the pull keeps the healer-dry abort on)
            bool capBarred   = false; // the hard target is not pullable for the dry clock
            bool capNone     = false; // the capped pass found nothing easier: no pull this look
            std::string barredKey; // S415 R37c/d (v2): "ready:mp:<pool-bot healer>" when that healer under the hard floor bars a VT+ target
            // S415 R36d: the pass expires here too (a capNone look returns before waitingOn, which expired it alone).
            if (partyready::capPassOver(pull->readyCapped, pull->readyCappedAtMs, partyLocalMs(tick)))
            {
                pull->readyCapped = false;
            }
            if (partyLocalFirstOn() && !pull->force && PMob != nullptr)
            {
                const bool hardLook  = hardPull(PChar, lvLook, PMob);
                const CBattleEntity* PLowHealer = nullptr;
                const int  lowHealer = lowestHealerMPP(PChar, *pull, &PLowHealer);
                if (partyready::capPassSoftOnly(pull->readyCapped && (v2 || !pull->capStuck.gaveUp), hardLook, lowHealer))
                {
                    capSoftOnly = true;
                    ShortSkip soft;
                    auto*     PSoft = pickTarget(PChar, *pull, tick, linkScanAllOn() ? &soft : nullptr, true);
                    if (PSoft == nullptr && soft.linkAll)
                    {
                        pull->linkDropped = true; // LINK_SCAN_ALL: easier prey was there, and only it refused that
                    }
                    capBarred   = PSoft == nullptr;
                    capNone     = capBarred;
                    if (PSoft != nullptr)
                    {
                        PMob = PSoft;
                    }
                }
                else
                {
                    capBarred = preywin::capHardBarred(pull->capStuck, hardLook, lowHealer < partyready::kHardHealerFloorMPP);
                }
                // S415 R36d: nothing barred feeds a clock while too few are at camp.
                capBarred = capBarred && !tooFewNow;
                // S415 R37c: with party-local on such a look is OnlyUnsafe, not a rest (pullclock::holdReason): a bot healer
                // that never reaches the floor must not pause the clock forever.
                // R37d: only that healer's MP hold (the ready check's "ready:mp:<name>" key) counts, not other rests.
                if (v2 && !tooFewNow && PLowHealer != nullptr && lowHealer < partyready::kHardHealerFloorMPP && (capSoftOnly ? capNone : hardLook) &&
                    !(PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty))) // R37d audit: the hard floor applies (not a real-player party)
                {
                    barredKey = fmt::format("ready:mp:{}", memberName(PLowHealer));
                }
                if (!v2 && preywin::capStuckStep(pull->capStuck, capBarred, pull->boundHere, partyLocalMs(tick))) // S415 R37: no give-up with v2
                {
                    const auto* PLead = leaderOfParty(PChar);
                    ShowInfoFmt("bots: {}'s party: only a Very Tough or harder target with a healer under {}% after the ready cap for {} min and no "
                                "move here: the capped pass may take it (healer-dry abort on)",
                                PLead != nullptr ? PLead->getName() : PChar->getName(), partyready::kHardHealerFloorMPP, preywin::capStuckGiveUpMs() / 60'000);
                }
            }
            // S415 R37: the camp-stay clock, one step per look with the look's reason (bot_pull_clock.h). The
            // move is acted on by watchCampLevel (table stays: capSpotDry / capDryGaveUp) or watchPullClock (non-table
            // camps); a player's camp is only offered the move (said here).
            const auto clockLook = [&](const pullclock::Reason why)
            {
                if (!v2 || pull->clockKind == pullclock::MoveKind::Stay) // R37d: not a camp: the clock does not step
                {
                    return;
                }
                auto& clock = pull->campClock;
                pullclock::step(clock, why, partyLocalMs(tick));
                const auto* PLead   = leaderOfParty(PChar);
                const auto  lead    = PLead != nullptr ? PLead->getName() : PChar->getName();
                const auto due = pullclock::dueOf(clock);
                if (due != pullclock::Due::None && !clock.moveSaid && pull->clockKind != pullclock::MoveKind::Stay) // R37c: not a camp: silent
                {
                    clock.moveSaid = true;
                    const auto kind = pull->clockKind;
                    ShowInfoFmt("bots: {}'s party camp clock: {} min with nothing pulled (last: {}): {}", lead, clock.idleMs / 60'000, pullclock::nameOf(why),
                                kind == pullclock::MoveKind::Spot   ? "moves (next spot, then another camp)"
                                : kind == pullclock::MoveKind::Drop ? "drops the camp (re-pick)"
                                                                    : "offers a move (a player's camp)");
                    if (kind == pullclock::MoveKind::Offer)
                    {
                        callout(bot, partycomp::clockOfferText(lookOver.has_value()), false); // S415 R44b: capped: "pull anyway"
                    }
                }
                if (due == pullclock::Due::GiveUp && !clock.giveUpSaid && pull->clockKind == pullclock::MoveKind::Spot)
                {
                    clock.giveUpSaid = true;
                    // S415 R45: a party with a real player (botLeads on a table stay) is offered the move, never dropped.
                    ShowInfoFmt("bots: {}'s party camp clock: no move {} min after it was due: {}", lead, pullclock::kGiveUpAfterMs / 60'000,
                                pullclock::giveUpLogWhat(partyHasRealPlayer(PChar->PParty)));
                }
            };
            pull->overLook.reset(); // S415 R35c: the look's compCapOver ends with it
            if (capNone)
            {
                // S415 R36c: the capped pass found nothing easier: no pull. Off the pass the ready check runs as usual (its
                // HealerMP hold at the hard floor kneels the party), and a healer back at 70% lets the hard pull go.
                waitSay("ready:hardmp", "Healer's MP is too low for that one, and nothing easier is up.");
                // S415 R37c: the hard target is barred, the clock runs. R37d: too few at camp is a member wait.
                clockLook(tooFewNow ? pullclock::Reason::WaitingMembers : pullclock::Reason::OnlyUnsafe);
                return false;
            }
            if (PMob == nullptr && pull->force)
            {
                PMob = nearestAny(PChar, *pull);
            }

            // A restriction that nothing in reach satisfies is dropped after two minutes, then the usual picks run.
            const auto choiceText = pullChoiceText(PChar);
            if (PMob == nullptr && !choiceText.empty())
            {
                if (pull->stuckChoice != choiceText)
                {
                    pull->stuckChoice = choiceText;
                    pull->stuckSince  = tick;
                }
                else if (tick - pull->stuckSince >= kDropChoice)
                {
                    const auto* PNamed = leaderOfParty(PChar);
                    if (PNamed != nullptr)
                    {
                        choices.erase(PNamed->id);
                    }
                    ShowInfoFmt("bots: {}'s party drops its pull restriction ({}) after 2 minutes with nothing in reach",
                                PNamed != nullptr ? PNamed->getName() : PChar->getName(), choiceText);
                    callout(bot, "Nothing in reach for that, so I'll pull whatever's here.", false);
                    pull->stuckChoice.clear();
                    pull->stuckSince = {};
                    PMob             = pickTarget(PChar, *pull, tick);
                    if (PMob == nullptr && pull->force)
                    {
                        PMob = nearestAny(PChar, *pull);
                    }
                }
            }
            else
            {
                pull->stuckChoice.clear();
                pull->stuckSince = {};
            }

            if (PMob == nullptr)
            {
                pull->nothingAtMs = partyLocalMs(tick); // S415 R27 item 4
            }
            if (PMob == nullptr && tick - pull->noTargetAt >= kNoTargetLog)
            {
                pull->noTargetAt   = tick;
                const auto* PNamed = leaderOfParty(PChar);
                ShowInfoFmt("bots: {}'s party has nothing to pull: {}", PNamed != nullptr ? PNamed->getName() : PChar->getName(), noTargetReason(PChar, camp));
            }

            if (!pull->force)
            {
                const float trip = PMob != nullptr ? tripSeconds(PChar, *pull, PMob) * pull->pace : 0.0f;
                // S415 R36 (PARTY_LOCAL_FIRST): a Very Tough or harder pull asks the healer for kHardHealerFloorMPP.
                // R36b: judged on this look's levels (lvLook), so no second compCapOver per Waiting tick.
                const bool hard        = PMob != nullptr && partyLocalFirstOn() && hardPull(PChar, lvLook, PMob);
                const bool realParty   = PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty);
                // S415 R53: a party held by the composition cap over a low healer (lookOver, a healer at camp)
                // waits for partyready::kLowHealerFloorMPP. Real-player parties keep the 60% floor (R36 final audit).
                const bool lowFloor    = partyLocalFirstOn() && !realParty && lookOver.has_value() && partyCompAt(PChar, pull->zone, camp).healer;
                const int  healerFloor = partyready::healerFloorFor(hard && !realParty, lowFloor); // R36 final audit: real-player parties keep the 60% floor
                // S415 R44: no chain pull under the composition cap (this look's lookOver).
                // WIPEFIX (PULL_SAFE): a VT+ target is not chain pulled (pullsafe::hardChainHolds); judged like pickTarget's
                // rules (not an exempt party, not an asked-for mob). Off: TooWeak, no hold.
                const SoloCon hardNext = hard && pullSafeOn() && !capExempt(PChar) && !asked(PChar, PMob)
                                             ? preywin::conOf(lvLook.presentAvg > 0 ? lvLook.presentAvg : partyAverage(PChar), static_cast<int>(PMob->GetMLevel()), baseExpOf)
                                             : SoloCon::TooWeak;
                if (const auto [key, line] = waitingOn(PChar, *pull, trip, tick, healerFloor, lookOver, hardNext); !key.empty())
                {
                    waitSay(key, line);
                    // S415 R37: a rest or a member wait pauses the clock. R37c: a rest for a barred hard target runs it.
                    clockLook(pullclock::holdReason(key, PMob != nullptr && hard ? std::string_view(barredKey) : std::string_view()));
                    return false;
                }
                // S415 R36c: the soft re-pick is the look's (above). The cap that ran out inside this waitingOn, or a target
                // re-picked after the look (a dropped restriction), is judged at the next look: no hard pull goes now.
                if (partyready::capPassSoftOnly(pull->readyCapped && (v2 || !pull->capStuck.gaveUp), hard, lowestHealerMPP(PChar, *pull)))
                {
                    clockLook(tooFewNow ? pullclock::Reason::WaitingMembers : pullclock::Reason::OnlyUnsafe); // R37c/d: barred, not a rest
                    return false;
                }
            }
            if (PMob == nullptr)
            {
                // S415 R37: why nothing was pulled (pickTarget's refusals): below the stay's tier pauses; marked-family prey
                // or linking packs refused in the window are unsafe; prey only outside the window; else nothing up.
                clockLook(pullclock::reasonOfLook(pullclock::LookFacts{
                    false, belowHold, skipped.familyMob != nullptr || skipped.linkMob != nullptr || skipped.aggroMob != nullptr || skipped.safeMob != nullptr ||
                        skipped.dangerCap || skipped.familyCap,
                    skipped.mob != nullptr || skipped.healerMob != nullptr || skipped.boundMob != nullptr, skipped.outside }));
                if (pull->force)
                {
                    pull->force = false;
                    waitSay("none at all", "There's nothing up to pull at all.");
                }
                else if (const auto blocker = pullBlocker(PChar); !blocker.empty())
                {
                    waitSay("nothing", fmt::format("Not pulling: {}.", blocker));
                }
                return false;
            }

            // Eat before the trip clock and before Outbound. A mob already coming, or a pull that would abort, does not stop to eat.
            const bool live = PMob->PAI != nullptr && PMob->isAlive() && PMob->PAI->IsSpawned();
            const bool coming = live && (PMob->GetBattleTarget() == PChar || (PMob->PAI->IsEngaged() && inPartyOf(PChar, PMob->GetBattleTarget())));
            const bool partyOwns = PChar->PParty != nullptr && PMob->m_OwnerID.isSet() &&
                                   std::ranges::any_of(PChar->PParty->members, [&](const CBattleEntity* PMember) { return PMember->id == PMob->m_OwnerID.UniqueNo; });
            const bool taken    = live && ((PMob->m_OwnerID.isSet() && !partyOwns) || (PMob->PAI->IsEngaged() && !coming));
            const bool trouble  = !pull->force && danger(PChar);
            const bool afterCap = pull->readyCapped && !capSoftOnly && (v2 || !pull->capStuck.gaveUp);
            // healerDryAtCamp reads the flag Outbound is about to store. Put it there for the look, then put the old one back.
            const auto wasAfter = pull->afterCap;
            pull->afterCap      = afterCap;
            const bool dry      = live && !pull->force && !trouble && !afterCap && partyLocalFirstOn() && healerDryAtCamp(PChar, *pull) != nullptr;
            pull->afterCap      = wasAfter;
            const bool wandered = live && !pull->force && (distance(camp, PMob->loc.p) > spotPullReach(PChar) + 10.0f || offCampFloor(PChar, camp, PMob->loc.p));
            if (live && !coming && !taken && !trouble && !dry && !wandered && eatBeforeFight(bot, packets, PChar, true, false, PMob, tick))
            {
                return true;
            }

            // S415 R37c: the clock resets when the pull lands (Outbound -> Returning); a pull that fails steps it (finish).
            pull->clockLeftMs = v2 ? std::max<std::int64_t>(1, partyLocalMs(tick)) : 0;
            pull->mob      = EntityId(PMob);
            if (campDangerOn())
            {
                pull->dangerPulled.emplace_back(PMob->id, partyLocalMs(tick)); // CAMP_DANGER: the puller's own, not a link or add
            }
            pull->stage    = Stage::Outbound;
            pull->stageAt  = tick;
            pull->deadline = tick + runTime(distance(PChar->loc.p, PMob->loc.p)) * 2 + kSpareTime;
            pull->leftAt   = tick;
            pull->expected = tripSeconds(PChar, *pull, PMob);
            startSample(PChar, *pull);
            pull->shortSkipSaid = false;
            pull->linkSkipSaid  = false; // S415 R23
            pull->aggroSkipSaid = false; // S415 R49
            pull->safeSkipSaid  = false; // PULLSAFE
            // WIPES74 (PULL_SAFE): a target pickTarget's link scan judged is scanned again as the puller opens (Outbound).
            // Judged like pickTarget's rules: not "pull anyway", not an exempt party, not an asked-for mob.
            pull->safeRecheck = pullSafeOn() && partyLocalFirstOn() && PChar->PParty != nullptr && !pull->force && !capExempt(PChar) && !asked(PChar, PMob) &&
                                pullsafe::needsScan(true,
                                                    preywin::conOf(lvLook.presentAvg > 0 ? lvLook.presentAvg : partyAverage(PChar), static_cast<int>(PMob->GetMLevel()),
                                                                   baseExpOf),
                                                    PMob->m_Link != 0);
            // LINK_SCAN_ALL: a target only it had scanned is scanned again at the opening too.
            pull->recheckAll = !pull->safeRecheck && PMob->m_Link != 0 && pullSafeOn() && partyLocalFirstOn() && !pull->force && !capExempt(PChar) &&
                               !asked(PChar, PMob) && linkScanAll(PChar, *pull);
            pull->safeRecheck = pull->safeRecheck || pull->recheckAll;
            pull->healerSkipSaid = false; // S415 R25
            pull->boundSkipSaid  = false; // S415 R32
            pull->lastWaitKey.clear();    // S415 R27 item 4
            pull->nothingAtMs = 0;
            if (const auto* PIdleLead = leaderOfParty(PChar); PIdleLead != nullptr)
            {
                noteIdlePull(PIdleLead->id, tick);
            }
            // S415 R24: the healer-dry abort leaves this one alone. R36b: not a soft pass. R36c: nor a hard pull the no-waive
            // rule gave up on (capStuck.gaveUp).
            pull->afterCap      = pull->readyCapped && !capSoftOnly && (v2 || !pull->capStuck.gaveUp);
            pull->capStuck      = {}; // S415 R36c: a pull left
            pull->readyCapped   = false;
            pull->readyKneel    = false;
            pull->readySinceMs  = 0;
            if (pull->force)
            {
                pull->restFull    = false; // "pull anyway" ends a party rest
                pull->restSinceMs = 0;
                pull->restPending = false;
            }
            ShowInfoFmt("bots: {} is going for {} (level {}, {:.0f} yalms from camp, back in ~{:.0f}s{})", PChar->getName(), PMob->getName(), PMob->GetMLevel(),
                        distance(camp, PMob->loc.p), pull->expected * pull->pace, pull->force ? ", told to pull anyway" : "");
            // PULLSAFE census: an IT pull (by con to the present average) the rules judged left camp (review fix: not
            // "pull anyway", an asked-for mob or an exempt party).
            if (pullSafeOn() && partyLocalFirstOn() &&
                pullsafe::countsItPull(true, preywin::conOf(lvLook.presentAvg > 0 ? lvLook.presentAvg : partyAverage(PChar), static_cast<int>(PMob->GetMLevel()), baseExpOf),
                                       pull->force, asked(PChar, PMob), capExempt(PChar)))
            {
                ++pullSafeCensus.itPulls;
            }
            // S415 R15: the party fight counter (bots: party fights: ...). Logging only.
            partylocal::notePull(partylocal::partyFights(), PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0);
            // announced stays the "incoming!" line. This one is only "pulling X": a new mob always,
            // the same mob again only after 30s. The opener does not say a second "Pulling X".
            if (pull->selectId != PMob->id || pull->selectAt == timer::time_point{} || tick - pull->selectAt >= std::chrono::seconds(30))
            {
                pull->selectId = PMob->id;
                pull->selectAt = tick;
                callout(bot, fmt::format("pulling {}", prettyName(PMob->getName())), false);
            }
            [[fallthrough]];
        }
        case Stage::Outbound:
        {
            stampLook();
            // Ours once it's coming for the puller or fighting anyone in the party.
            const bool partyOwns = PMob != nullptr && PMob->m_OwnerID.isSet() &&
                                   std::ranges::any_of(PChar->PParty->members, [&](const CBattleEntity* PMember) { return PMember->id == PMob->m_OwnerID.UniqueNo; });
            const bool ours = PMob != nullptr && (PMob->GetBattleTarget() == PChar || (PMob->PAI->IsEngaged() && inPartyOf(PChar, PMob->GetBattleTarget())));
            if (ours)
            {
                if (pull->clockLeftMs != 0 && pull->clockKind != pullclock::MoveKind::Stay)
                {
                    pullclock::onPulled(pull->campClock, partyLocalMs(tick)); // S415 R37c: it landed: the stay's idle starts over
                    pull->clockLeftMs = 0;
                }
                pull->force   = false;
                pull->sampled = true;
                pull->waitSaid.clear();
                pull->stage    = Stage::Returning;
                pull->stageAt  = tick;
                pull->deadline = tick + runTime(distance(PChar->loc.p, camp)) * 2 + kSpareTime;
                const auto* PHealer = partyHealer(PChar);
                ShowInfoFmt("bots: {} pulled {}{}", PChar->getName(), PMob->getName(),
                            PHealer != nullptr ? fmt::format(" ({} at {}% MP)", PHealer->getName(), PHealer->GetMPP()) : std::string());
                if (!pull->announced)
                {
                    pull->announced = true;
                    callout(bot, fmt::format("Pulling {} - incoming!", prettyName(PMob->getName())), false);
                }
                return true;
            }

            // Gone, taken by someone else, wandered out of reach, too long getting there, or trouble back at camp: back to waiting.
            const bool trouble = !pull->force && danger(PChar);
            // S415 R23 (PARTY_LOCAL_FIRST): a healer at camp out of MP (under 15% or short of a Cure) brings it back too.
            // R24: not on the first pull after a capped ready hold (it would undo the cap; dryAborts).
            const CBattleEntity* PDry = !pull->force && !trouble && !pull->afterCap && partyLocalFirstOn() ? healerDryAtCamp(PChar, *pull) : nullptr;
            const auto* PClear = PMob != nullptr && !pull->force ? campNmNear(PChar, PMob, camp) : nullptr;
            const char* why    = PMob == nullptr || !PMob->isAlive() || !PMob->PAI->IsSpawned()        ? "target gone"
                                 : (PMob->m_OwnerID.isSet() && !partyOwns) || PMob->PAI->IsEngaged() ? "target taken"
                                 : !pull->force && distance(camp, PMob->loc.p) > spotPullReach(PChar) + 10.0f ? "target wandered off"
                                 : !pull->force && offCampFloor(PChar, camp, PMob->loc.p)             ? "target left the camp's floor"
                                 : PClear != nullptr && (PClear->m_Type & xi::MobType::Notorious) != xi::MobType::Normal ? "notorious monster near the way"
                                 : PClear != nullptr                                                  ? "dangerous monster near the way"
                                 : tick > pull->deadline                                              ? "couldn't get to it in time"
                                 : trouble                                                            ? "trouble at camp"
                                 : PDry != nullptr                                                    ? "healer out of MP"
                                                                                                      : nullptr;
            if (why != nullptr)
            {
                if (PMob != nullptr && tick > pull->deadline)
                {
                    pull->gaveUpOn    = EntityId(PMob);
                    pull->gaveUpUntil = tick + kGiveUpFor;
                }
                if (trouble)
                {
                    waitSay("trouble", "Coming back - trouble at camp.");
                }
                else if (PDry != nullptr && why == std::string_view("healer out of MP"))
                {
                    waitSay("dry", fmt::format("Coming back - {} is out of MP ({}%).", memberName(PDry), PDry->GetMPP()));
                }
                finish(*pull, tick, why);
                return false;
            }

            // Leaving the last one at camp to the others.
            if (PChar->PAI->IsEngaged() && PChar->GetBattleTarget() != PMob)
            {
                disengage(bot, packets);
            }

            // Out to opening range, then open with whatever reaches; a melee-only puller walks up and swings.
            const float range = pullRange(PChar);
            const float reach = range > 0.0f ? range : PChar->GetMeleeRange(PMob) * 0.8f;
            if (distance(PChar->loc.p, PMob->loc.p) > reach)
            {
                if (!PChar->PAI->IsEngaged() && canAct(PChar) && distance(PChar->loc.p, PMob->loc.p) > 30.0f && speedUp(bot, packets, tick))
                {
                    return true;
                }
                walkTo(PChar, PMob->loc.p, reach - 1.0f, tick, "a monster");
                return true;
            }

            // WIPES74 (PULL_SAFE): the pick's link scan is a snapshot; on a far pull it is most of a minute old by now. Once,
            // before the first hit: a linking mob on the path now drops the pull and leaves the target alone for a while.
            if (pull->safeRecheck)
            {
                pull->safeRecheck = false;
                const bool on     = pullSafeOn() && partyLocalFirstOn() && !pull->force && (!pull->recheckAll || linkScanAll(PChar, *pull));
                if (const int linkers = on ? linkersOnPath(PMob, camp, 1, true) : 0; pullsafe::recheckDrops(on, true, linkers))
                {
                    ShowInfoFmt("bots: {} drops the pull of {} lv{}: pullsafe, a linking mob on its path at the opening ({:.0f} yalms from camp)",
                                PChar->getName(), PMob->getName(), static_cast<int>(PMob->GetMLevel()), distance(camp, PMob->loc.p));
                    if (pull->recheckAll)
                    {
                        pull->linkDropped = true;
                        pull->linkGaveUp  = EntityId(PMob);
                        pullSafeCensus.linkAll[static_cast<uint16>(PMob->m_Family)].insert(PMob->id);
                    }
                    pull->gaveUpOn    = EntityId(PMob);
                    pull->gaveUpUntil = tick + kGiveUpFor;
                    finish(*pull, tick, "pullsafe: a linking mob on its path at the opening");
                    return false;
                }
            }
            PChar->PAI->PathFind->Clear();
            PChar->PAI->PathFind->LookAt(PMob->loc.p);
            if (range > 0.0f ? openPull(bot, packets, PMob, tick) : (engage(bot, packets, PMob), true))
            {
                // The selection line already named this mob. "incoming!" still uses announced.
                if (!pull->announced && pull->selectId != PMob->id)
                {
                    pull->announced = true;
                    callout(bot, fmt::format("Pulling {}", prettyName(PMob->getName())), false);
                }
            }
            return true;
        }
        case Stage::Returning:
        {
            stampLook();
            // A link gets put to sleep if the puller has a sleep; either way it keeps running and the tank takes them at camp.
            std::vector<CMobEntity*> links;
            snapshotHot(PChar->loc.zone, 
                [&](CMobEntity* POther)
                {
                    if (POther != PMob && POther->isAlive() && POther->GetBattleTarget() == PChar && asleep(POther))
                    {
                        if (deathLogOn())
                        {
                            deathlog::noteAsleep(deathlog::fights(), POther->id, partyLocalMs(tick)); // DEATH_LOG: the link it slept stays behind
                        }
                    }
                    else if (POther != PMob && POther->isAlive() && POther->GetBattleTarget() == PChar)
                    {
                        links.push_back(POther);
                    }
                });
            if (!links.empty() && canAct(PChar) && sleepLink(bot, packets, links.front(), PMob, tick))
            {
                callout(bot, fmt::format("Link! Sleeping {}", prettyName(links.front()->getName())), false);
                return true;
            }

            if (PMob == nullptr || !PMob->isAlive())
            {
                finish(*pull, tick, "it died");
                return false;
            }
            if (PMob->GetBattleTarget() != nullptr && PMob->GetBattleTarget() != PChar)
            {
                paced(*pull, tick);
                finish(*pull, tick, "the tank has it");
                return false;
            }
            // It lost interest on the way: go back and open on it again.
            if (PMob->GetBattleTarget() == nullptr && !PMob->PAI->IsEngaged() && tick <= pull->deadline)
            {
                pull->stage = Stage::Outbound;
                ShowInfoFmt("bots: {} lost {} on the way back; pulling it again", PChar->getName(), PMob->getName());
                return true;
            }
            if (tick > pull->deadline)
            {
                finish(*pull, tick, "took too long getting back");
                return false;
            }

            if (PChar->PAI->IsEngaged())
            {
                disengage(bot, packets);
            }
            if (distance(PChar->loc.p, camp) > kCampReached)
            {
                walkTo(PChar, camp, kCampReached - 1.0f, tick, "camp");
                return true;
            }

            // Home: the party takes it from here.
            paced(*pull, tick);
            finish(*pull, tick, "back at camp");
            return false;
        }
    }
    return false;
}

auto gatherPartySize(const CCharEntity* PChar) -> int
{
    if (!partyGatherOn() || PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    const int local = static_cast<int>(PChar->PParty->members.size());
    if (!splitMode())
    {
        return local;
    }
    // One query per heading, not per pull check.
    return std::max(local, static_cast<int>(PChar->PParty->LoadPartySize()));
}

void noteCampHeading(const uint32 leaderId, const timer::time_point tick, const int partySize)
{
    if (leaderId == 0)
    {
        return;
    }
    // Stamped with the switch off too (only read when on), so turning it on mid-camp sees the real
    // heading. A leader with no pull and a stale clock (party gone, camp broken) is dropped here.
    std::erase_if(gatherClocks, [&](const auto& entry)
                  { return entry.first != leaderId && !pulls.contains(entry.first) && tick - entry.second.since >= kGatherClockStale; });
    gatherClocks[leaderId] = GatherClock{ tick, GatherSaid{}, false, false, partySize };
}

} // namespace bots
