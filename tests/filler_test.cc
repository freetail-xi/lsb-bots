// Which rows are flagged, when a party may request, which filler is chosen, release, real-player precedence.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/filler_test.cc -o /tmp/grok-filler-t && /tmp/grok-filler-t

#include "bot_filler.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

namespace
{

auto failed(int& n, const std::string& why) -> void
{
    std::cerr << "FAIL " << why << "\n";
    ++n;
}

auto card(const std::uint32_t id, const char* name, const std::uint8_t main, const std::uint8_t sub, const bool allowed) -> bots::filler::Card
{
    bots::filler::Card row;
    row.id         = id;
    row.name       = name;
    row.main       = main;
    row.sub        = sub;
    row.subAllowed = allowed;
    return row;
}

} // namespace

int main()
{
    using bots::filler::Card;
    using bots::filler::Choice;
    using bots::filler::HealerSeen;
    using bots::filler::Leave;
    using bots::filler::Need;
    int failedN = 0;

    if (bots::filler::onlineWant(0) != 1 || bots::filler::onlineWant(4) != 4 || bots::filler::onlineWant(99) != 8)
    {
        failed(failedN, "online clamp");
    }

    const auto whm  = card(1, "Ann", bots::filler::kWHM, 0, false);
    const auto war  = card(2, "Bea", 1, 0, false);
    auto       sub  = card(3, "Cara", 1, bots::filler::kWHM, true);
    auto       bare = card(4, "Dee", 1, bots::filler::kWHM, false);
    auto       rdm  = card(5, "Eve", 1, bots::filler::kRDM, true);
    auto       sch  = card(6, "Fay", 1, bots::filler::kSCH, true);
    auto       pld  = card(7, "Gia", 1, bots::partycomp::kPLD, true);
    auto       sage = whm;
    sage.sage       = true;
    sage.id         = 8;
    sage.name       = "Hana";
    auto crafter    = whm;
    crafter.crafter = true;
    crafter.id      = 9;
    crafter.name    = "Ivy";
    auto key        = whm;
    key.key         = true;
    key.id          = 10;
    key.name        = "Jen";
    auto cohort     = whm;
    cohort.cohort   = 2;
    cohort.id       = 11;
    cohort.name     = "Kay";

    if (!bots::filler::cardEligible(whm) || bots::filler::cardEligible(war) || !bots::filler::cardEligible(sub) || bots::filler::cardEligible(bare))
    {
        failed(failedN, "whm main and allowed whm sub");
    }
    if (!bots::filler::cardEligible(rdm) || !bots::filler::cardEligible(sch) || bots::filler::cardEligible(pld))
    {
        failed(failedN, "rdm and sch sub, not pld");
    }
    if (bots::filler::cardEligible(sage) || bots::filler::cardEligible(crafter) || bots::filler::cardEligible(key) || bots::filler::cardEligible(cohort))
    {
        failed(failedN, "sage crafter key cohort");
    }

    std::vector<Card> rows = { whm, war, sub, bare, rdm, sch, pld };
    auto              flagged = bots::filler::flagCards(rows, 2);
    if (flagged.stamp.size() != 2 || flagged.stamp[0] != 1 || flagged.stamp[1] != 3 || flagged.kept != 0 || !flagged.release.empty())
    {
        failed(failedN, "first two by name");
    }

    rows[0].flagged = true;
    rows[2].flagged = true;
    rows[4].flagged = true;
    flagged = bots::filler::flagCards(rows, 2);
    if (flagged.kept != 2 || !flagged.stamp.empty() || flagged.release.size() != 1 || flagged.release[0] != 5)
    {
        failed(failedN, "keep two flagged, release the third");
    }

    rows[0].sage    = true;
    rows[0].flagged = true;
    flagged = bots::filler::flagCards(rows, 4);
    bool releasedSage = false;
    for (const auto id : flagged.release)
    {
        if (id == 1)
        {
            releasedSage = true;
        }
    }
    if (!releasedSage)
    {
        failed(failedN, "sage flag released");
    }

    if (bots::filler::fillerNeed(true, true) != Need::LowHealer || bots::filler::fillerNeed(false, true) != Need::Short || bots::filler::fillerNeed(false, false) != Need::None)
    {
        failed(failedN, "need");
    }
    if (std::string(bots::filler::roleName(Need::LowHealer)) != "healer")
    {
        failed(failedN, "role name");
    }

    if (!bots::filler::mayRequest(Need::LowHealer, false, true, true, true) || !bots::filler::mayRequest(Need::Short, false, true, true, true))
    {
        failed(failedN, "may request");
    }
    if (bots::filler::mayRequest(Need::None, false, true, true, true) || bots::filler::mayRequest(Need::LowHealer, true, true, true, true) ||
        bots::filler::mayRequest(Need::LowHealer, false, false, true, true) || bots::filler::mayRequest(Need::LowHealer, false, true, false, true) ||
        bots::filler::mayRequest(Need::Short, false, true, true, false))
    {
        failed(failedN, "request refused");
    }

    if (!bots::filler::seatForFiller(5, false, false) || bots::filler::seatForFiller(6, false, false) || bots::filler::seatForFiller(3, true, false) ||
        bots::filler::seatForFiller(3, false, true) || !bots::filler::seatForFiller(0, false, false))
    {
        failed(failedN, "seat");
    }
    if (!bots::filler::syncLevelOk(10) || bots::filler::syncLevelOk(9))
    {
        failed(failedN, "sync level");
    }

    const std::vector<Choice> choices = {
        Choice{ 1, "Cara", true, false, false },
        Choice{ 2, "Ann", true, false, false },
        Choice{ 3, "Bea", true, true, true },
        Choice{ 4, "Dee", false, false, true },
        Choice{ 5, "Eve", true, false, true },
    };
    const auto picked = bots::filler::pickFiller(choices);
    if (!picked || *picked != 5)
    {
        failed(failedN, "pick in zone, skip real invite and busy");
    }
    const std::vector<Choice> away = {
        Choice{ 1, "Cara", true, false, false },
        Choice{ 2, "Ann", true, false, false },
    };
    const auto named = bots::filler::pickFiller(away);
    if (!named || *named != 2)
    {
        failed(failedN, "pick lowest name");
    }
    if (bots::filler::pickFiller({ Choice{ 3, "Bea", true, true, false } }))
    {
        failed(failedN, "real invite blocks the only filler");
    }

    const std::vector<HealerSeen> lowOnly = {
        HealerSeen{ true, bots::filler::kWHM, 40 },
        HealerSeen{ false, bots::filler::kWHM, 10 },
        HealerSeen{ false, bots::filler::kRDM, 20 },
    };
    const std::vector<HealerSeen> strong = {
        HealerSeen{ true, bots::filler::kWHM, 15 },
        HealerSeen{ false, bots::filler::kWHM, 20 },
    };
    if (bots::filler::gainedRealHealer(lowOnly) || !bots::filler::gainedRealHealer(strong))
    {
        failed(failedN, "real healer ignores the filler and a low whm");
    }

    if (bots::filler::leaveOf(true, true, true, true) != Leave::RealInvite || bots::filler::leaveOf(false, true, true, true) != Leave::PartyEnded ||
        bots::filler::leaveOf(false, false, true, true) != Leave::RealHealer || bots::filler::leaveOf(false, false, false, true) != Leave::TwoHours ||
        bots::filler::leaveOf(false, false, false, false) != Leave::Stay)
    {
        failed(failedN, "leave order");
    }
    if (std::string(bots::filler::leaveText(Leave::RealHealer)) != "a real healer" || std::string(bots::filler::leaveText(Leave::TwoHours)) != "2 hours" ||
        std::string(bots::filler::leaveText(Leave::PartyEnded)) != "party ended" || std::string(bots::filler::leaveText(Leave::RealInvite)) != "a real player's invite")
    {
        failed(failedN, "leave text");
    }

    if (bots::filler::avgArriveMin(0, 0) != 0.0 || bots::filler::avgArriveMin(180, 2) != 1.5)
    {
        failed(failedN, "arrive average");
    }

    using bots::filler::CallBook;
    using bots::filler::CallEvent;
    const CallBook call{ 40, 7, true };
    const auto followed = bots::filler::moveCall(call, CallEvent::LeaderChanged, 8, true, true);
    if (!followed.open || followed.partyId != 40 || followed.leaderId != 8 || followed.clearSync || followed.freeFiller)
    {
        failed(failedN, "leader change follows the party");
    }
    const auto logoutStays = bots::filler::moveCall(call, CallEvent::LeaderLogout, 9, true, true);
    if (!logoutStays.open || logoutStays.partyId != 40 || logoutStays.leaderId != 9 || logoutStays.clearSync || logoutStays.freeFiller)
    {
        failed(failedN, "leader logout follows a bot party");
    }
    const auto logoutEnds = bots::filler::moveCall(call, CallEvent::LeaderLogout, 0, false, false);
    if (logoutEnds.open || !logoutEnds.clearSync || !logoutEnds.freeFiller)
    {
        failed(failedN, "leader logout ends a dead party and clears sync");
    }
    if (!bots::filler::callMatches(followed.partyId, 40) || bots::filler::callMatches(followed.partyId, 41))
    {
        failed(failedN, "call stays on the party id");
    }
    const CallEvent exits[] = { CallEvent::PartyEnded, CallEvent::FillerLogout, CallEvent::FillerLeft, CallEvent::RealHealer,
                                CallEvent::TwoHours, CallEvent::ProcessLeft, CallEvent::DidNotReach, CallEvent::CouldNotSync, CallEvent::RealJoined };
    for (const auto event : exits)
    {
        const auto step = bots::filler::moveCall(call, event, 8, true, true);
        if (step.open || !step.clearSync || !step.freeFiller)
        {
            failed(failedN, "exit clears this call's sync and frees the filler");
            break;
        }
    }
    const CallBook unsyncedCall{ 40, 7, false };
    const auto quietEnd = bots::filler::moveCall(unsyncedCall, CallEvent::PartyEnded, 0, false, false);
    if (quietEnd.clearSync || quietEnd.open || !quietEnd.freeFiller)
    {
        failed(failedN, "an exit clears only a sync this call set");
    }

    const std::vector<bots::filler::LevelMember> lowParty = {
        { false, false, 20 },
        { false, false, 21 },
        { false, false, 19 },
        { true, false, 75 },
    };
    const auto ignored = bots::filler::bandSpan(lowParty);
    if (ignored.counted != 3 || ignored.lo != 19 || ignored.hi != 21 || ignored.avg != 20 || bots::filler::bandLeaver(lowParty, 3))
    {
        failed(failedN, "unsynced filler is outside the band");
    }
    const std::vector<bots::filler::LevelMember> syncedParty = {
        { false, false, 20 },
        { false, false, 21 },
        { false, false, 19 },
        { true, true, 20 },
    };
    const auto counted = bots::filler::bandSpan(syncedParty);
    if (counted.counted != 4 || counted.avg != 20 || bots::filler::bandLeaver(syncedParty, 3))
    {
        failed(failedN, "synced filler counts at its synced level");
    }

    if (!bots::filler::missBlocksRequest(Need::LowHealer, true) || !bots::filler::missBlocksRequest(Need::Short, true) ||
        bots::filler::missBlocksRequest(Need::LowHealer, false) || bots::filler::missBlocksRequest(Need::Short, false))
    {
        failed(failedN, "one miss blocks both paths");
    }
    if (!bots::filler::shortDisbandHeld(true) || bots::filler::shortDisbandHeld(false) || !bots::filler::blocksOtherRecruit(true) ||
        bots::filler::blocksOtherRecruit(false))
    {
        failed(failedN, "on the way holds the disband and the seat");
    }
    if (!bots::filler::recallQuiet(0) || !bots::filler::recallQuiet(29) || bots::filler::recallQuiet(30))
    {
        failed(failedN, "30 minute no-recall");
    }

    const bots::filler::ReadyFacts ready{ true, true, true, true, false, true, true };
    auto notReady = ready;
    notReady.setupDone = false;
    auto zoning = ready;
    zoning.zoning = true;
    auto wrongJob = ready;
    wrongJob.whm = false;
    if (!bots::filler::fillerSendable(ready) || bots::filler::fillerSendable(notReady) || bots::filler::fillerSendable(zoning) ||
        bots::filler::fillerSendable(wrongJob))
    {
        failed(failedN, "only a ready filler is sent");
    }

    bots::filler::RequestFacts ask;
    ask.need = Need::LowHealer;
    ask.seatOk = true;
    ask.syncOk = true;
    ask.needsHealer = true;
    if (!bots::filler::mayRequestParty(ask))
    {
        failed(failedN, "all-bot party may request");
    }
    auto realMember = ask;
    realMember.realMember = true;
    auto invited = ask;
    invited.realInvited = true;
    auto realLead = ask;
    realLead.realLeader = true;
    auto cohortAsk = ask;
    cohortAsk.cohort = true;
    if (bots::filler::mayRequestParty(realMember) || bots::filler::mayRequestParty(invited) || bots::filler::mayRequestParty(realLead) ||
        bots::filler::mayRequestParty(cohortAsk))
    {
        failed(failedN, "real players and cohorts do not request");
    }
    if (!bots::filler::refuseBusyInvite(true, true) || bots::filler::refuseBusyInvite(true, false) || bots::filler::refuseBusyInvite(false, true))
    {
        failed(failedN, "refuse a real invite only while synced on a call");
    }
    const bots::filler::WarpPlace open;
    bots::filler::WarpPlace dead;
    dead.dead = true;
    bots::filler::WarpPlace sky;
    sky.sky = true;
    if (!bots::filler::fillerWarpOk(open) || bots::filler::fillerWarpOk(dead) || bots::filler::fillerWarpOk(sky))
    {
        failed(failedN, "warp skips a dead filler and a closed zone");
    }

    using bots::filler::GiveUp;
    using bots::filler::Travel;
    using bots::filler::TravelFacts;
    auto facts = TravelFacts{};
    facts.inParty = true;
    facts.canWarp = true;
    const auto firstWarp = bots::filler::travelOf(facts);
    if (firstWarp.step != Travel::Warp || firstWarp.why != GiveUp::None)
    {
        failed(failedN, "first zone gap warps");
    }
    facts.warps = 1;
    const auto secondWarp = bots::filler::travelOf(facts);
    if (secondWarp.step != Travel::Warp)
    {
        failed(failedN, "second zone gap warps");
    }
    facts.warps = 2;
    const auto third = bots::filler::travelOf(facts);
    if (third.step != Travel::GiveUp || third.why != GiveUp::WrongZone || !bots::filler::failedTwice(facts.warps) || bots::filler::failedTwice(1))
    {
        failed(failedN, "a third warp is a give-up for the quiet");
    }
    facts.leaderUnknown = true;
    if (bots::filler::travelOf(facts).step != Travel::Hold)
    {
        failed(failedN, "a leader who is zoning is not a missed warp");
    }
    facts.leaderUnknown = false;
    facts.stalled       = true;
    facts.leaderUnknown = true;
    const auto stalledZone = bots::filler::travelOf(facts);
    if (stalledZone.step != Travel::GiveUp || stalledZone.why != GiveUp::WrongZone)
    {
        failed(failedN, "ten minutes with no known zone still gives up");
    }
    facts.leaderUnknown = false;
    facts.stalled       = false;
    facts.warps = 1;
    facts.sameZone = true;
    facts.syncOn = true;
    const auto joined = bots::filler::travelOf(facts);
    if (joined.step != Travel::Joined)
    {
        failed(failedN, "synced in the leader's zone has joined");
    }
    facts.healing = true;
    facts.sameZone = false;
    facts.syncOn = false;
    facts.warps = 2;
    const auto stay = bots::filler::travelOf(facts);
    if (stay.step != Travel::Joined)
    {
        failed(failedN, "a filler already healing is not warped again");
    }
    facts = TravelFacts{};
    facts.inParty = true;
    facts.sameZone = true;
    facts.settleDone = true;
    const auto unsynced = bots::filler::travelOf(facts);
    if (unsynced.step != Travel::GiveUp || unsynced.why != GiveUp::LevelSync)
    {
        failed(failedN, "level sync that does not land gives up");
    }
    facts.settleDone = false;
    facts.zoning = true;
    if (bots::filler::travelOf(facts).step != Travel::Hold)
    {
        failed(failedN, "zoning is not a give-up");
    }
    facts = TravelFacts{};
    facts.partyGone = true;
    facts.acceptMissed = true;
    const auto gone = bots::filler::travelOf(facts);
    if (gone.step != Travel::GiveUp || gone.why != GiveUp::Disbanded)
    {
        failed(failedN, "party gone by arrival");
    }
    facts.partyGone = false;
    facts.partyFull = true;
    const auto full = bots::filler::travelOf(facts);
    if (full.step != Travel::GiveUp || full.why != GiveUp::PartyFull)
    {
        failed(failedN, "party full by arrival");
    }
    facts.partyFull = false;
    const auto missed = bots::filler::travelOf(facts);
    if (missed.step != Travel::GiveUp || missed.why != GiveUp::NotAccepted || std::string(bots::filler::giveUpText(GiveUp::NotAccepted)) != "invite not accepted" ||
        std::string(bots::filler::giveUpText(GiveUp::InviteNeverSent)) != "invite never sent" || std::string(bots::filler::giveUpText(GiveUp::InviteRefused)) != "invite refused" ||
        std::string(bots::filler::giveUpText(GiveUp::LevelSync)) != "level sync failed" || std::string(bots::filler::giveUpText(GiveUp::WrongZone)) != "wrong leader zone")
    {
        failed(failedN, "invite not accepted, and the give-up texts");
    }
    facts = TravelFacts{};
    facts.leaderClosed = true;
    facts.inParty = true;
    facts.canWarp = true;
    if (bots::filler::travelOf(facts).step != Travel::Hold)
    {
        failed(failedN, "a closed leader zone waits");
    }
    facts.stalled = true;
    const auto closed = bots::filler::travelOf(facts);
    if (closed.step != Travel::GiveUp || closed.why != GiveUp::WrongZone)
    {
        failed(failedN, "a closed leader zone gives up when the window ends");
    }
    facts = TravelFacts{};
    facts.warps = 1;
    facts.zoning = true;
    const auto gap = bots::filler::travelOf(facts);
    if (gap.step != Travel::Hold)
    {
        failed(failedN, "a zone-in party gap is not a missed invite");
    }
    facts.zoning = false;
    const auto dropped = bots::filler::travelOf(facts);
    if (dropped.step != Travel::GiveUp || dropped.why != GiveUp::LeftParty || std::string(bots::filler::giveUpText(GiveUp::LeftParty)) != "left the party")
    {
        failed(failedN, "out of the party after a warp is left the party");
    }
    facts = TravelFacts{};
    facts.inParty = true;
    facts.canWarp = false;
    if (bots::filler::travelOf(facts).step != Travel::Hold)
    {
        failed(failedN, "no warp while the move is blocked");
    }

    const std::vector<bots::filler::Snap> hour = {
        { true, true, true },
        { true, true, false },
        { false, true, false },
        { true, false, false },
    };
    const auto tally = bots::filler::tallySnaps(hour);
    if (tally.busy != 2 || tally.posted != 2)
    {
        failed(failedN, "busy has said the line, posted is still on the way");
    }
    std::array<int, bots::filler::kGiveUpReasons> reasons{};
    reasons[static_cast<std::size_t>(GiveUp::LevelSync)] = 4;
    reasons[static_cast<std::size_t>(GiveUp::WrongZone)] = 2;
    if (bots::filler::topGiveUp(reasons) != GiveUp::LevelSync)
    {
        failed(failedN, "top give-up reason");
    }
    bots::filler::CensusNums nums;
    nums.online = 4;
    nums.busy = tally.busy;
    nums.posted = tally.posted;
    nums.requests = 4;
    nums.refused = 10;
    nums.warps = 18;
    nums.joins = 1;
    nums.gaveUp = 6;
    nums.top = bots::filler::giveUpText(GiveUp::LevelSync);
    const auto line = bots::filler::censusLine(nums);
    if (line != "fillers: online 4, busy 2, posted 2, requests 4, refused 10, warps 18, joins 1, gave up 6 (level sync failed), avg arrive n/a")
    {
        failed(failedN, "census line");
    }
    nums.gaveUp = 0;
    nums.top = "";
    nums.haveArrive = true;
    nums.arriveMin = 1.5;
    if (bots::filler::censusLine(nums) != "fillers: online 4, busy 2, posted 2, requests 4, refused 10, warps 18, joins 1, gave up 0, avg arrive 1.5 min")
    {
        failed(failedN, "census line with an arrival and no give-up");
    }

    if (bots::filler::diaryReachedLevel(75, 75, 1, 1) || bots::filler::diaryReachedLevel(75, 37, 8, 12) || bots::filler::diaryReachedLevel(75, 0, 3, 0))
    {
        failed(failedN, "a warp, a level sync, or a job change is not a level-up");
    }
    if (!bots::filler::diaryReachedLevel(16, 15, 1, 1))
    {
        failed(failedN, "a real job level rise is a level-up");
    }

    using bots::filler::SyncBlock;
    using bots::filler::SyncFacts;
    using bots::filler::SyncFail;
    using bots::filler::SyncStep;
    SyncFacts sync;
    sync.enabled = true;
    sync.leaderPresent = true;
    sync.fillerInZone = true;
    sync.designeeLevel = 15;
    const auto apply = bots::filler::syncOf(sync);
    if (apply.step != SyncStep::Apply)
    {
        failed(failedN, "a filler in the leader's zone is synced");
    }
    sync.partySynced = true;
    sync.block = SyncBlock::LevelSync;
    const auto again = bots::filler::syncOf(sync);
    if (again.step != SyncStep::Resync)
    {
        failed(failedN, "a party already synced re-syncs to include the filler");
    }
    sync.fillerHasEffect = true;
    if (bots::filler::syncOf(sync).step != SyncStep::Done)
    {
        failed(failedN, "an effect already on the filler is done");
    }
    sync.fillerHasEffect = false;
    sync.partySynced = false;
    sync.block = SyncBlock::None;
    sync.designeeLevel = 0;
    const auto nobody = bots::filler::syncOf(sync);
    if (nobody.step != SyncStep::GiveUp || nobody.why != SyncFail::NoDesignee)
    {
        failed(failedN, "no designee at level 10 gives up");
    }
    sync.designeeLevel = 9;
    const auto low = bots::filler::syncOf(sync);
    if (low.step != SyncStep::GiveUp || low.why != SyncFail::BelowMin)
    {
        failed(failedN, "a designee under 10 gives up");
    }
    sync.designeeLevel = 15;
    sync.block = SyncBlock::LevelRestriction;
    const auto capped = bots::filler::syncOf(sync);
    if (capped.step != SyncStep::GiveUp || capped.why != SyncFail::Blocking || std::string(bots::filler::syncFailText(capped.why, capped.block)) != "level restriction")
    {
        failed(failedN, "level restriction blocks sync");
    }
    sync.block = SyncBlock::Battlefield;
    if (bots::filler::syncOf(sync).why != SyncFail::Blocking || std::string(bots::filler::syncBlockText(SyncBlock::Battlefield)) != "battlefield")
    {
        failed(failedN, "a battlefield blocks sync");
    }
    sync.block = SyncBlock::None;
    sync.wearOff = true;
    if (bots::filler::syncOf(sync).step != SyncStep::Hold)
    {
        failed(failedN, "a wear-off waits");
    }
    sync.wearOff = false;
    sync.fillerDisappear = true;
    if (bots::filler::syncOf(sync).step != SyncStep::Hold)
    {
        failed(failedN, "a filler still zoning is not given up");
    }
    sync.fillerDisappear = false;
    sync.designeeOtherArea = true;
    sync.designeeLevel = 0;
    const auto otherArea = bots::filler::syncOf(sync);
    if (otherArea.step != SyncStep::GiveUp || otherArea.why != SyncFail::OtherArea)
    {
        failed(failedN, "a designee in another area gives up");
    }
    sync.designeeOtherArea = false;
    sync.enabled = false;
    sync.designeeLevel = 15;
    if (bots::filler::syncOf(sync).why != SyncFail::Disabled)
    {
        failed(failedN, "level sync off gives up");
    }

    // FILLER_HEAL_FIX. A level rise under Level Sync keeps the old MP number; the first landing and a rise fill up.
    if (!bots::filler::mpTopUp(0, 23, 90, 150))
    {
        failed(failedN, "first sync landing below max fills");
    }
    if (bots::filler::mpTopUp(0, 23, 150, 150))
    {
        failed(failedN, "first landing already full: nothing to do");
    }
    if (!bots::filler::mpTopUp(12, 22, 61, 140))
    {
        failed(failedN, "sync level rose 12 -> 22 with the lv12 pool: fill");
    }
    if (bots::filler::mpTopUp(22, 22, 40, 140))
    {
        failed(failedN, "same level: MP spent in a fight is not refilled");
    }
    if (bots::filler::mpTopUp(22, 15, 40, 90))
    {
        failed(failedN, "level drop: the server clamp is enough");
    }
    if (bots::filler::mpTopUp(0, 0, 0, 0) || bots::filler::mpTopUp(10, 20, 0, 0))
    {
        failed(failedN, "no level or no pool: nothing");
    }
    if (bots::filler::cureSkipText(true, true) != std::string("MP reserve") || bots::filler::cureSkipText(true, false) != std::string("no MP") ||
        bots::filler::cureSkipText(false, true) != std::string("no MP"))
    {
        failed(failedN, "skip text: reserve only with the fix on");
    }
    bots::filler::HealNums heal;
    if (bots::filler::healLine(heal) != "filler heal: filler MP at camp n/a, no-MP skips filler 0 / other 0, MP-reserve skips filler 0 / other 0, top-ups 0")
    {
        failed(failedN, "heal line empty hour: " + bots::filler::healLine(heal));
    }
    heal.mpSum       = 150;
    heal.mpSamples   = 2;
    heal.noMp[0]     = 3;
    heal.noMp[1]     = 41;
    heal.reserve[0]  = 5;
    heal.reserve[1]  = 60;
    heal.topUps      = 4;
    if (bots::filler::healLine(heal) != "filler heal: filler MP at camp avg 75% (2 looks), no-MP skips filler 3 / other 41, MP-reserve skips filler 5 / other 60, top-ups 4")
    {
        failed(failedN, "heal line: " + bots::filler::healLine(heal));
    }

    // FILLERMP. The logged filler MP at camp: .80 h2 avg 64%, .80 h1 79% hold the party buffs; .78 h1 91% buffs.
    // Dunus at sync 22: 215 MP. Protect + Shell on six (9 + 18 MP each) is 162 MP, 75% of that pool.
    if (bots::filler::buffMpOk(64) || bots::filler::buffMpOk(79) || !bots::filler::buffMpOk(91) || !bots::filler::buffMpOk(80))
    {
        failed(failedN, "filler buffs wait for 80% MP");
    }
    if (6 * (9 + 18) * 100 / 215 != 75)
    {
        failed(failedN, "a party's Protect and Shell is 75% of a lv22 filler's pool");
    }

    if (failedN != 0)
    {
        std::cerr << failedN << " failed\n";
        return EXIT_FAILURE;
    }
    std::cout << "ok\n";
    return EXIT_SUCCESS;
}
