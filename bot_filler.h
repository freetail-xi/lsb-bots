#pragma once

// FILLER_BOTS. A small reserve that fills a missing party role. Version 1 is the healer only: a card
// that is WHM main, or whose subjob is a healer the card already allows (WHM, RDM, SCH). The runtime
// makes that row a WHM at the server level cap and Level Syncs it down to the party.
//
// A later role plugs in beside this one. Add a Need value (tank, support) and a card predicate (tank:
// PLD, NIN or RUN main, or that subjob when the card allows it; support: BRD, GEO, COR the same way).
// pickFiller, the seat rule, leaveOf and the hour census already take a role label. The runtime would
// grant that job the way healer setup grants WHM, then Level Sync the same way. healerLowAt and the
// recruiting bands stay where they are.
//
// No server types: tests/filler_test.cc compiles this header alone.

#include "bot_party_comp.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace bots::filler
{

inline constexpr std::uint8_t kWHM = 3;
inline constexpr std::uint8_t kRDM = 5;
inline constexpr std::uint8_t kSCH = 20;

inline constexpr int kSyncMinLevel = 10; // CParty::SetSyncTarget refuses a designee under 10
inline constexpr int kPartySeats   = 6;
inline constexpr int kOnlineMin    = 1;
inline constexpr int kOnlineMax    = 8;

// WHM, RDM, SCH. PLD cures and is the tank, so it is not a healer subjob here.
inline auto healerSubjob(const std::uint8_t job) -> bool
{
    return job == kWHM || job == kRDM || job == kSCH;
}

inline auto onlineWant(const std::uint32_t setting) -> std::uint32_t
{
    if (setting < static_cast<std::uint32_t>(kOnlineMin))
    {
        return static_cast<std::uint32_t>(kOnlineMin);
    }
    if (setting > static_cast<std::uint32_t>(kOnlineMax))
    {
        return static_cast<std::uint32_t>(kOnlineMax);
    }
    return setting;
}

struct Card
{
    std::uint32_t id{};
    std::string   name;
    std::uint8_t  main{};
    std::uint8_t  sub{};
    bool          subAllowed{}; // the card already has this subjob
    bool          sage{};
    bool          crafter{};
    bool          key{};
    std::uint8_t  cohort{};
    bool          flagged{};
};

inline auto cardEligible(const Card& card) -> bool
{
    if (card.id == 0 || card.sage || card.crafter || card.key || card.cohort != 0)
    {
        return false;
    }
    if (card.main == kWHM)
    {
        return true;
    }
    return card.subAllowed && healerSubjob(card.sub);
}

struct Flagged
{
    std::vector<std::uint32_t> stamp;
    std::vector<std::uint32_t> release;
    std::size_t                kept{};
};

// Keep eligible rows already flagged, lowest name first, up to want. Fill the rest from eligible
// unflagged rows, lowest name first. Release a flag that is no longer eligible, and any flagged
// row past want.
inline auto flagCards(const std::vector<Card>& cards, const std::size_t want) -> Flagged
{
    Flagged                    out;
    std::vector<const Card*>   keep;
    std::vector<const Card*>   open;
    for (const auto& card : cards)
    {
        if (card.flagged && !cardEligible(card))
        {
            out.release.push_back(card.id);
            continue;
        }
        if (!cardEligible(card))
        {
            continue;
        }
        if (card.flagged)
        {
            keep.push_back(&card);
        }
        else
        {
            open.push_back(&card);
        }
    }
    const auto byName = [](const Card* a, const Card* b) { return a->name < b->name; };
    std::ranges::sort(keep, byName);
    std::ranges::sort(open, byName);
    if (keep.size() > want)
    {
        for (std::size_t i = want; i < keep.size(); ++i)
        {
            out.release.push_back(keep[i]->id);
        }
        keep.resize(want);
    }
    out.kept = keep.size();
    for (const auto* card : open)
    {
        if (keep.size() + out.stamp.size() >= want)
        {
            break;
        }
        out.stamp.push_back(card->id);
    }
    return out;
}

enum class Need : std::uint8_t
{
    None,
    LowHealer,
    Short,
};

inline auto fillerNeed(const bool lowHealer, const bool disbandingShort) -> Need
{
    if (lowHealer)
    {
        return Need::LowHealer;
    }
    if (disbandingShort)
    {
        return Need::Short;
    }
    return Need::None;
}

inline auto roleName(const Need) -> const char*
{
    return "healer";
}

// A seat a real player is waiting on is not a filler's. heldForReal is the make-room hold.
// realWaiting is an invite already out to a real player.
inline auto seatForFiller(const int members, const bool heldForReal, const bool realWaiting) -> bool
{
    if (heldForReal || realWaiting)
    {
        return false;
    }
    const int count = members < 1 ? 1 : members;
    return count < kPartySeats;
}

inline auto syncLevelOk(const int highestHere) -> bool
{
    return highestHere >= kSyncMinLevel;
}

// needsHealer: no non-filler member is a healer who is not low. already: this party has a filler.
inline auto mayRequest(const Need need, const bool already, const bool seatOk, const bool syncOk, const bool needsHealer) -> bool
{
    if (need == Need::None || already || !seatOk || !syncOk || !needsHealer)
    {
        return false;
    }
    return true;
}

struct Choice
{
    std::uint32_t id{};
    std::string   name;
    bool          free{};
    bool          realInvite{}; // a real player has already invited this filler
    bool          inZone{};
};

// A free filler with no real-player invite. One already in the leader's zone, then the lowest name.
inline auto pickFiller(const std::vector<Choice>& choices) -> std::optional<std::uint32_t>
{
    const Choice* best = nullptr;
    for (const auto& choice : choices)
    {
        if (!choice.free || choice.realInvite)
        {
            continue;
        }
        if (best == nullptr || (choice.inZone && !best->inZone) || (choice.inZone == best->inZone && choice.name < best->name))
        {
            best = &choice;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return best->id;
}

struct HealerSeen
{
    bool          filler{};
    std::uint8_t  job{};
    int           level{};
};

// A non-filler member who casts Cure and is not low. The filler itself does not count.
inline auto gainedRealHealer(const std::vector<HealerSeen>& members) -> bool
{
    for (const auto& member : members)
    {
        if (member.filler)
        {
            continue;
        }
        if (partycomp::castsCureAt(member.job, member.level) && !partycomp::healerLowAt(member.job, member.level))
        {
            return true;
        }
    }
    return false;
}

enum class Leave : std::uint8_t
{
    Stay,
    RealInvite,
    PartyEnded,
    RealHealer,
    TwoHours,
    RealParty, // a real player joined, was invited, or took the lead
    LeftMap,   // the party left the map process that holds the call
    TookLead,  // this filler was made leader and nobody else could take it
};

// A real player's invite wins over every other reason.
inline auto leaveOf(const bool realInvite, const bool partyEnded, const bool realHealer, const bool twoHours) -> Leave
{
    if (realInvite)
    {
        return Leave::RealInvite;
    }
    if (partyEnded)
    {
        return Leave::PartyEnded;
    }
    if (realHealer)
    {
        return Leave::RealHealer;
    }
    if (twoHours)
    {
        return Leave::TwoHours;
    }
    return Leave::Stay;
}

inline auto leaveText(const Leave why) -> const char*
{
    switch (why)
    {
        case Leave::RealInvite: return "a real player's invite";
        case Leave::PartyEnded: return "party ended";
        case Leave::RealHealer: return "a real healer";
        case Leave::TwoHours: return "2 hours";
        case Leave::RealParty: return "a real player";
        case Leave::LeftMap: return "left the map";
        case Leave::TookLead: return "became the leader";
        case Leave::Stay: return "";
    }
    return "";
}

// The call is the party's. A leader change or a leader logout follows the party when a bot still leads it.
// Every other exit closes the call, clears only the sync this call set, and frees the filler.
enum class CallEvent : std::uint8_t
{
    LeaderChanged,
    LeaderLogout,
    PartyEnded,
    FillerLogout,
    FillerLeft,
    RealHealer,
    TwoHours,
    ProcessLeft,
    DidNotReach,
    CouldNotSync,
    RealJoined,
};

struct CallBook
{
    std::uint32_t partyId{};
    std::uint32_t leaderId{};
    bool          syncedByUs{};
};

struct CallMove
{
    bool          open{};
    std::uint32_t partyId{};
    std::uint32_t leaderId{};
    bool          clearSync{};
    bool          freeFiller{};
};

inline auto moveCall(const CallBook& call, const CallEvent event, const std::uint32_t newLeader, const bool partyRemains, const bool newLeaderBot) -> CallMove
{
    const auto ended = CallMove{ false, call.partyId, call.leaderId, call.syncedByUs, true };
    switch (event)
    {
        case CallEvent::LeaderChanged:
        case CallEvent::LeaderLogout:
            if (partyRemains && newLeaderBot && newLeader != 0)
            {
                return CallMove{ true, call.partyId, newLeader, false, false };
            }
            return ended;
        case CallEvent::PartyEnded:
        case CallEvent::FillerLogout:
        case CallEvent::FillerLeft:
        case CallEvent::RealHealer:
        case CallEvent::TwoHours:
        case CallEvent::ProcessLeft:
        case CallEvent::DidNotReach:
        case CallEvent::CouldNotSync:
        case CallEvent::RealJoined:
            return ended;
    }
    return ended;
}

// A later party with a new id is not this call. Nothing is remembered on the old leader.
inline auto callMatches(const std::uint32_t callParty, const std::uint32_t partyId) -> bool
{
    return callParty != 0 && callParty == partyId;
}

struct LevelMember
{
    bool filler{};
    bool synced{};
    int  level{};
};

// An unsynced filler is not in the average, the band, or the out-of-band leave. A synced one counts at its level.
inline auto bandLevel(const LevelMember& member) -> std::optional<int>
{
    if (member.filler && !member.synced)
    {
        return std::nullopt;
    }
    return member.level;
}

struct BandSpan
{
    int lo{};
    int hi{};
    int avg{};
    int counted{};
};

inline auto bandSpan(const std::vector<LevelMember>& members) -> BandSpan
{
    BandSpan span;
    span.lo = 255;
    int sum = 0;
    for (const auto& member : members)
    {
        const auto level = bandLevel(member);
        if (!level)
        {
            continue;
        }
        span.lo = std::min(span.lo, *level);
        span.hi = std::max(span.hi, *level);
        sum += *level;
        ++span.counted;
    }
    if (span.counted == 0)
    {
        span.lo = 0;
        span.hi = 0;
        return span;
    }
    span.avg = sum / span.counted;
    return span;
}

// The member the out-of-band rule removes, when the counted span is wider than twice the spread.
// An unsynced filler is neither measured nor chosen.
inline auto bandLeaver(const std::vector<LevelMember>& members, const int spread) -> std::optional<std::size_t>
{
    const auto span = bandSpan(members);
    if (span.counted < 2 || span.hi - span.lo <= spread * 2)
    {
        return std::nullopt;
    }
    const bool kickHigh = span.hi - span.avg >= span.avg - span.lo;
    int        extreme  = span.lo;
    if (kickHigh)
    {
        extreme = span.hi;
    }
    std::optional<std::size_t> pick;
    for (std::size_t i = 0; i < members.size(); ++i)
    {
        const auto level = bandLevel(members[i]);
        if (!level || *level != extreme)
        {
            continue;
        }
        if (!pick)
        {
            pick = i;
        }
    }
    return pick;
}

// One refused call, on the low-healer path and the short path. After it, the party recruits or disbands as today.
inline auto missBlocksRequest(const Need need, const bool missedOnce) -> bool
{
    if (need == Need::None)
    {
        return true;
    }
    return missedOnce;
}

// While the filler is still on the way, the short disband waits. Once they have arrived, the 20-minute timer runs.
inline auto shortDisbandHeld(const bool fillerOnTheWay) -> bool
{
    return fillerOnTheWay;
}

// The pass that sent the filler, or that is still waiting for them, does not also fill that seat.
inline auto blocksOtherRecruit(const bool fillerOnTheWay) -> bool
{
    return fillerOnTheWay;
}

inline constexpr std::int64_t kRecallQuietMin = 30;

// After a 2-hour leave, that party does not call again until this many minutes have passed.
inline auto recallQuiet(const std::int64_t minutesSinceTwoHours) -> bool
{
    return minutesSinceTwoHours < kRecallQuietMin;
}

struct ReadyFacts
{
    bool setupDone{};
    bool alive{};
    bool loggedIn{};
    bool jeunoProcess{};
    bool zoning{};
    bool whm{};
    bool atCap{};
};

inline auto fillerSendable(const ReadyFacts& facts) -> bool
{
    return facts.setupDone && facts.alive && facts.loggedIn && facts.jeunoProcess && !facts.zoning && facts.whm && facts.atCap;
}

struct RequestFacts
{
    Need need{};
    bool already{};
    bool seatOk{};
    bool syncOk{};
    bool needsHealer{};
    bool realMember{};
    bool realInvited{};
    bool realLeader{};
    bool cohort{};
};

// Version 1 fills an all-bot party only. A real member, a real invite, a real leader, or a cohort party does not ask.
inline auto mayRequestParty(const RequestFacts& facts) -> bool
{
    if (facts.realMember || facts.realInvited || facts.realLeader || facts.cohort)
    {
        return false;
    }
    return mayRequest(facts.need, facts.already, facts.seatOk, facts.syncOk, facts.needsHealer);
}

// A real player's invite to a busy filler is refused only while that filler is synced on an active call.
inline auto refuseBusyInvite(const bool onCall, const bool synced) -> bool
{
    return onCall && synced;
}

struct WarpPlace
{
    bool dead{};
    bool mogHouse{};
    bool battlefield{};
    bool loaded{ true };
    bool instanced{};
    bool sky{};
    bool sea{};
    bool dynamis{};
    bool afterEra{};
};

inline auto fillerWarpOk(const WarpPlace& place) -> bool
{
    if (place.dead || place.mogHouse || place.battlefield || !place.loaded || place.instanced || place.sky || place.sea || place.dynamis || place.afterEra)
    {
        return false;
    }
    return true;
}

inline auto avgArriveMin(const std::int64_t arriveSec, const int arrivals) -> double
{
    if (arrivals <= 0)
    {
        return 0.0;
    }
    return static_cast<double>(arriveSec) / static_cast<double>(arrivals) / 60.0;
}

// One post is warped at most twice. A third difference of zone is a give-up, not another warp.
inline constexpr int kWarpCap = 2;

// Why a posted filler is sent home instead of warped again. None is not a reason.
enum class GiveUp : std::uint8_t
{
    None = 0,
    InviteNeverSent,
    InviteRefused,
    NotAccepted,
    LeftParty, // in the party, warped, then out of it: not the invite that never landed
    PartyFull,
    Disbanded,
    WrongZone,
    LevelSync,
};

inline constexpr std::size_t kGiveUpReasons = 9;

inline auto giveUpText(const GiveUp why) -> const char*
{
    switch (why)
    {
        case GiveUp::InviteNeverSent: return "invite never sent";
        case GiveUp::InviteRefused: return "invite refused";
        case GiveUp::NotAccepted: return "invite not accepted";
        case GiveUp::LeftParty: return "left the party";
        case GiveUp::PartyFull: return "party full";
        case GiveUp::Disbanded: return "party disbanded";
        case GiveUp::WrongZone: return "wrong leader zone";
        case GiveUp::LevelSync: return "level sync failed";
        case GiveUp::None: return "";
    }
    return "";
}

// Two warps that did not end in a join. That party is left alone for the recall quiet, not forever.
inline auto failedTwice(const int warps) -> bool
{
    return warps >= kWarpCap;
}

enum class Travel : std::uint8_t
{
    Hold,
    Warp,
    GiveUp,
    Joined,
};

// What fillerMaintain can see without deciding. zoning holds every give-up: a zone change is not a miss.
struct TravelFacts
{
    bool inParty{};
    bool sameZone{};
    bool zoning{};
    bool leaderClosed{};  // the leader's zone is one a filler is not warped into
    bool leaderUnknown{}; // zoning, or off the zone list: the zone is not known this tick
    bool partyGone{};    // the party this post joined is gone
    bool partyFull{};
    bool syncOn{};
    bool healing{}; // the fills line was already said: do not warp this post again
    bool canWarp{};
    bool settleDone{};  // in the leader's zone long enough for Level Sync to land
    bool stalled{};     // the arrival window is over
    bool acceptMissed{}; // invite was pending, then gone, and the filler never joined
    int  warps{};
};

struct TravelChoice
{
    Travel step{ Travel::Hold };
    GiveUp why{ GiveUp::None };
};

// Reach the party, or give up. A healing filler is never warped again for this post.
inline auto travelOf(const TravelFacts& facts) -> TravelChoice
{
    if (facts.healing && facts.inParty)
    {
        return TravelChoice{ Travel::Joined, GiveUp::None };
    }
    if (facts.zoning)
    {
        return TravelChoice{ Travel::Hold, GiveUp::None };
    }
    if (facts.syncOn && facts.inParty && facts.sameZone)
    {
        return TravelChoice{ Travel::Joined, GiveUp::None };
    }
    if (!facts.inParty && facts.partyGone)
    {
        return TravelChoice{ Travel::GiveUp, GiveUp::Disbanded };
    }
    // A leader who is zoning has no zone yet. That is not "wrong zone", and it is not a third warp.
    if (facts.leaderUnknown && !facts.stalled)
    {
        return TravelChoice{ Travel::Hold, GiveUp::None };
    }
    // A Mog House or a battlefield is a wait. The arrival window is the time limit, not a permanent miss.
    if (facts.leaderClosed && !facts.stalled)
    {
        return TravelChoice{ Travel::Hold, GiveUp::None };
    }
    if (!facts.inParty && facts.partyFull)
    {
        return TravelChoice{ Travel::GiveUp, GiveUp::PartyFull };
    }
    // Warped means the invite was accepted. Out of the party after that is a drop, not a missed invite.
    if (!facts.inParty && facts.warps > 0)
    {
        return TravelChoice{ Travel::GiveUp, GiveUp::LeftParty };
    }
    if (!facts.inParty && facts.acceptMissed)
    {
        return TravelChoice{ Travel::GiveUp, GiveUp::NotAccepted };
    }
    if (facts.stalled)
    {
        if (facts.leaderClosed || facts.leaderUnknown)
        {
            return TravelChoice{ Travel::GiveUp, GiveUp::WrongZone };
        }
        if (!facts.inParty)
        {
            return TravelChoice{ Travel::GiveUp, GiveUp::NotAccepted };
        }
        if (!facts.sameZone)
        {
            return TravelChoice{ Travel::GiveUp, GiveUp::WrongZone };
        }
        return TravelChoice{ Travel::GiveUp, GiveUp::LevelSync };
    }
    if (facts.inParty && facts.sameZone && facts.settleDone && !facts.syncOn && !facts.leaderClosed)
    {
        return TravelChoice{ Travel::GiveUp, GiveUp::LevelSync };
    }
    if (facts.inParty && !facts.sameZone)
    {
        if (facts.warps >= kWarpCap)
        {
            return TravelChoice{ Travel::GiveUp, GiveUp::WrongZone };
        }
        if (!facts.canWarp)
        {
            return TravelChoice{ Travel::Hold, GiveUp::None };
        }
        return TravelChoice{ Travel::Warp, GiveUp::None };
    }
    return TravelChoice{ Travel::Hold, GiveUp::None };
}

// The hour's most common give-up. Index 0 is None and is never the reason. A tie keeps the earlier one.
inline auto topGiveUp(const std::array<int, kGiveUpReasons>& counts) -> GiveUp
{
    int  best = 0;
    auto why  = GiveUp::None;
    for (std::size_t i = 1; i < counts.size(); ++i)
    {
        if (counts[i] > best)
        {
            best = counts[i];
            why  = static_cast<GiveUp>(i);
        }
    }
    return why;
}

// One filler this hour. busy has said the fills line and is still in the party, or is in a party with no post.
// posted is on a post and has not said the line yet, including one who already accepted and is still on the way.
struct Snap
{
    bool inParty{};
    bool onPost{};
    bool announced{};
};

struct SnapTally
{
    int busy{};
    int posted{};
};

inline auto tallySnaps(const std::vector<Snap>& rows) -> SnapTally
{
    SnapTally out;
    for (const auto& row : rows)
    {
        if (row.onPost && !row.announced)
        {
            ++out.posted;
            continue;
        }
        if (row.announced && row.inParty)
        {
            ++out.busy;
            continue;
        }
        if (row.inParty && !row.onPost)
        {
            ++out.busy;
        }
    }
    return out;
}

struct CensusNums
{
    int         online{};
    int         busy{};
    int         posted{};
    int         requests{};
    int         refused{};
    int         warps{};
    int         joins{};
    int         gaveUp{};
    const char* top{}; // empty when gaveUp is 0
    bool        haveArrive{};
    double      arriveMin{};
};

inline auto tenths(const double value) -> std::string
{
    const auto scaled = static_cast<int>(value * 10.0 + 0.5);
    return std::to_string(scaled / 10) + "." + std::to_string(scaled % 10);
}

// The text after "bots: ". busy has said the fills line and is still in the party. posted has not.
inline auto censusLine(const CensusNums& nums) -> std::string
{
    auto line = "fillers: online " + std::to_string(nums.online) + ", busy " + std::to_string(nums.busy) + ", posted " + std::to_string(nums.posted) +
                ", requests " + std::to_string(nums.requests) + ", refused " + std::to_string(nums.refused) + ", warps " + std::to_string(nums.warps) +
                ", joins " + std::to_string(nums.joins) + ", gave up " + std::to_string(nums.gaveUp);
    if (nums.gaveUp > 0 && nums.top != nullptr && nums.top[0] != '\0')
    {
        line += " (";
        line += nums.top;
        line += ")";
    }
    if (nums.haveArrive)
    {
        line += ", avg arrive ";
        line += tenths(nums.arriveMin);
        line += " min";
    }
    else
    {
        line += ", avg arrive n/a";
    }
    return line;
}

// True only when this job's stored level rose. GetMLevel is not an input: Level Sync and a zone change
// move it, and neither is a level-up. preparedJob 0 is the first read. A different job id is not a level-up.
inline auto diaryReachedLevel(const std::uint8_t jobLevel, const std::uint8_t preparedJob, const std::uint8_t job, const std::uint8_t preparedJobId) -> bool
{
    if (preparedJob == 0 || job == 0 || job != preparedJobId)
    {
        return false;
    }
    return jobLevel > preparedJob;
}

// What SetSyncTarget will do with this party. The server refuses a designee under 10, a designee outside
// the leader's zone, and any member holding level restriction, level sync, subjob restriction,
// confrontation, or battlefield. A party that already has a target does not add the effect to someone
// who was in another zone when it was set, and it will not set the target again while those effects remain.
enum class SyncBlock : std::uint8_t
{
    None = 0,
    LevelRestriction,
    LevelSync,
    SjRestriction,
    Confrontation,
    Battlefield,
};

enum class SyncStep : std::uint8_t
{
    Hold,
    Apply,
    Resync,
    Done,
    GiveUp,
};

enum class SyncFail : std::uint8_t
{
    None = 0,
    Disabled,
    NoDesignee,
    BelowMin,
    OtherArea,
    Blocking,
};

struct SyncFacts
{
    bool      enabled{ true };
    bool      leaderPresent{};
    bool      fillerInZone{};
    bool      fillerZoning{};
    bool      fillerDisappear{};
    bool      fillerHasEffect{};
    bool      partySynced{};
    int       designeeLevel{};
    bool      designeeOtherArea{};
    SyncBlock block{ SyncBlock::None };
    bool      wearOff{};
};

struct SyncChoice
{
    SyncStep  step{ SyncStep::Hold };
    SyncFail  why{ SyncFail::None };
    SyncBlock block{ SyncBlock::None };
};

inline auto syncBlockText(const SyncBlock block) -> const char*
{
    switch (block)
    {
        case SyncBlock::LevelRestriction: return "level restriction";
        case SyncBlock::LevelSync: return "level sync";
        case SyncBlock::SjRestriction: return "subjob restriction";
        case SyncBlock::Confrontation: return "confrontation";
        case SyncBlock::Battlefield: return "battlefield";
        case SyncBlock::None: return "";
    }
    return "";
}

inline auto syncFailText(const SyncFail why, const SyncBlock block) -> const char*
{
    switch (why)
    {
        case SyncFail::Disabled: return "level sync is off";
        case SyncFail::NoDesignee: return "no one at level 10 in the leader's zone";
        case SyncFail::BelowMin: return "designee below level 10";
        case SyncFail::OtherArea: return "designee in another area";
        case SyncFail::Blocking: return syncBlockText(block);
        case SyncFail::None: return "";
    }
    return "";
}

inline auto syncOf(const SyncFacts& facts) -> SyncChoice
{
    if (!facts.enabled)
    {
        return SyncChoice{ SyncStep::GiveUp, SyncFail::Disabled, SyncBlock::None };
    }
    if (!facts.leaderPresent || facts.fillerZoning || facts.fillerDisappear || !facts.fillerInZone)
    {
        return SyncChoice{ SyncStep::Hold, SyncFail::None, SyncBlock::None };
    }
    if (facts.fillerHasEffect)
    {
        return SyncChoice{ SyncStep::Done, SyncFail::None, SyncBlock::None };
    }
    const bool hard = facts.block == SyncBlock::LevelRestriction || facts.block == SyncBlock::SjRestriction || facts.block == SyncBlock::Confrontation ||
                      facts.block == SyncBlock::Battlefield;
    if (hard)
    {
        return SyncChoice{ SyncStep::GiveUp, SyncFail::Blocking, facts.block };
    }
    if (facts.wearOff)
    {
        return SyncChoice{ SyncStep::Hold, SyncFail::None, SyncBlock::None };
    }
    if (facts.designeeOtherArea)
    {
        return SyncChoice{ SyncStep::GiveUp, SyncFail::OtherArea, SyncBlock::None };
    }
    if (facts.designeeLevel < kSyncMinLevel)
    {
        if (facts.designeeLevel > 0)
        {
            return SyncChoice{ SyncStep::GiveUp, SyncFail::BelowMin, SyncBlock::None };
        }
        return SyncChoice{ SyncStep::GiveUp, SyncFail::NoDesignee, SyncBlock::None };
    }
    if (facts.partySynced)
    {
        return SyncChoice{ SyncStep::Resync, SyncFail::None, facts.block };
    }
    return SyncChoice{ SyncStep::Apply, SyncFail::None, facts.block };
}

// FILLER_HEAL_FIX. Level Sync caps the max MP and clamps the MP left to it, so a drop from the cap is full.
// A rise (a re-sync to a higher designee, or CParty::RefreshSync when the designee levels) keeps the old MP
// number in a bigger pool and never refills it; a bot that levels up is refilled. lastLevel 0: first landing.
inline auto mpTopUp(const int lastLevel, const int level, const int mp, const int maxMp) -> bool
{
    if (level <= 0 || maxMp <= 0 || mp >= maxMp)
    {
        return false;
    }
    return lastLevel == 0 || level > lastLevel;
}

// FILLER_HEAL_FIX (FILLERMP). Setup teaches a filler every WHM spell to 75 (learnSpells), so synced to 22-28 it keeps
// Protect, Shell and Regen up on the party (support), which a NATURAL_MAGIC WHM of that level has not bought (no enhancing
// skill row at all on the test server). That MP goes before the cures. A filler buffs only with this much MP left.
inline constexpr int kBuffMPP = 80;

inline auto buffMpOk(const int mpp) -> bool
{
    return mpp >= kBuffMPP;
}

// "skips Cure (...)" when no cure goes. reserveHeld: some cure is paid for and only the in-fight reserve holds it.
inline auto cureSkipText(const bool fixOn, const bool reserveHeld) -> const char*
{
    return fixOn && reserveHeld ? "MP reserve" : "no MP";
}

// The hour's heal counts. Index 0 is fillers, 1 everyone else. Skips are the logged lines.
struct HealNums
{
    std::int64_t mpSum{};
    int          mpSamples{};
    int          noMp[2]{};
    int          reserve[2]{};
    int          topUps{};
};

// The text after "bots: ".
inline auto healLine(const HealNums& nums) -> std::string
{
    std::string line = "filler heal: filler MP at camp ";
    if (nums.mpSamples > 0)
    {
        line += "avg " + std::to_string(nums.mpSum / nums.mpSamples) + "% (" + std::to_string(nums.mpSamples) + " looks)";
    }
    else
    {
        line += "n/a";
    }
    line += ", no-MP skips filler " + std::to_string(nums.noMp[0]) + " / other " + std::to_string(nums.noMp[1]) + ", MP-reserve skips filler " +
            std::to_string(nums.reserve[0]) + " / other " + std::to_string(nums.reserve[1]) + ", top-ups " + std::to_string(nums.topUps);
    return line;
}

} // namespace bots::filler
