// Standalone corpus for CampClaims. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/camp_claims_test.cc -o /tmp/camp_claims_test && /tmp/camp_claims_test

#include "bot_camp_claims.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name;
        if (!detail.empty())
        {
            std::cout << "  " << detail;
        }
        std::cout << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name;
    if (!detail.empty())
    {
        std::cout << "  " << detail;
    }
    std::cout << "\n";
}

using Owner = bots::CampClaims::Owner;

auto party(const std::uint32_t key) -> Owner
{
    return Owner::party(key);
}

auto solo(const std::uint32_t id) -> Owner
{
    return Owner::solo(id);
}

void addBuilt(bots::CampClaims& claims, const std::uint32_t id, const std::uint16_t zone)
{
    claims.upsert(id, zone, false);
}

void addMark(bots::CampClaims& claims, const std::uint32_t id, const std::uint16_t zone)
{
    claims.upsert(id, zone, true);
}

// Spots the claims touch, plus the ones the scenario built, so an empty spot is still checked.
auto occupancy(const bots::CampClaims& claims) -> std::map<std::uint32_t, std::pair<int, int>>
{
    std::map<std::uint32_t, std::pair<int, int>> count;
    for (const auto& owner : claims.owners())
    {
        const auto stood = claims.standing(owner);
        const auto pend  = claims.next(owner);
        const auto note  = [&](const std::uint32_t spot)
        {
            if (spot == 0)
            {
                return;
            }
            auto& cell = count[spot];
            if (owner.kind == Owner::Kind::Party)
            {
                ++cell.first;
            }
            else
            {
                ++cell.second;
            }
        };
        note(stood);
        if (pend != stood)
        {
            note(pend);
        }
    }
    return count;
}

auto invariantsHold(const bots::CampClaims& claims) -> std::string
{
    for (const auto& owner : claims.owners())
    {
        const auto stood = claims.standing(owner);
        const auto pend  = claims.next(owner);
        if (stood != 0 && !claims.resolvable(stood))
        {
            return "confirmed claim on a dead spot";
        }
        if (pend != 0 && !claims.resolvable(pend))
        {
            return "pending claim on a dead spot";
        }
        if (stood != 0 && !claims.arrived(owner))
        {
            return "confirmed claim without an arrival";
        }
        if (stood == 0 && claims.arrived(owner))
        {
            return "arrival flag with no confirmed spot";
        }
        const auto target = claims.walkTarget(owner);
        if (target != 0 && !claims.resolvable(target))
        {
            return "walk target is a dead spot";
        }
        if (pend != 0)
        {
            if (target != pend)
            {
                return "walk target is not the pending spot";
            }
        }
        else if (stood != 0)
        {
            if (target != stood)
            {
                return "walk target is not the confirmed spot";
            }
        }
        else if (target != 0)
        {
            return "walk target set with no claim";
        }
    }
    for (const auto& [spot, count] : occupancy(claims))
    {
        const int parties = count.first;
        const int solos   = count.second;
        if (parties > bots::CampClaims::kPartyCap)
        {
            return "more than one party on a spot";
        }
        if (solos > bots::CampClaims::kSoloCap)
        {
            return "more than four solos on a spot";
        }
        if (parties > 0 && solos > 0)
        {
            return "a party and a solo share a spot";
        }
        (void)spot;
    }
    return {};
}

void expectInvariants(const bots::CampClaims& claims, const char* name)
{
    const auto why = invariantsHold(claims);
    check(why.empty(), name, why.empty() ? "invariants" : why);
}

void scenarioArrivalFull()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    const auto held = party(1);
    const auto late = party(2);
    check(claims.commit(held, 1), "arrival-full", "pending claim counts, so the spot is taken for the walk");
    check(!claims.arrive(late, 1), "arrival-full", "a second party is not confirmed onto a full spot");
    check(!claims.holds(late), "arrival-full", "the refused party holds nothing");
    check(claims.crowd(1) == 1, "arrival-full", "one party occupies the spot");
    check(claims.free(1, held) && !claims.free(1, late), "arrival-full", "only the holder sees the spot as free");
    check(claims.arrive(held, 1), "arrival-full", "the holder arriving confirms the spot they already took");
    check(claims.standing(held) == 1 && claims.next(held) == 0 && claims.arrived(held), "arrival-full", "confirmed, pending cleared");
    check(!claims.commit(late, 1) && !claims.arrive(solo(9), 1), "arrival-full", "still full after confirm");
    expectInvariants(claims, "arrival-full");
}

void scenarioCappedWalk()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1), "capped walk", "standing on the first spot");
    check(claims.dryMove(owner, 2), "capped walk", "the next spot is pending and the first stays");
    check(claims.standing(owner) == 1 && claims.next(owner) == 2, "capped walk", "both claims held");
    check(claims.crowd(1) == 1 && claims.crowd(2) == 1, "capped walk", "pending counts toward the cap");
    check(!claims.commit(party(2), 2), "capped walk", "another party cannot take the pending spot");
    claims.walkCut(owner);
    check(claims.standing(owner) == 1 && claims.next(owner) == 0, "capped walk", "the cut drops the pending next and keeps the stand");
    check(claims.crowd(2) == 0 && claims.free(2, party(2)), "capped walk", "the next spot is free again");
    check(claims.walkTarget(owner) == 1, "capped walk", "the walk target is the spot underfoot");
    // A first walk's pending claim is the spot the party committed to. The cap does not emit
    // walkCut (there is no next beside it). Emitting walkCut does release that pending claim.
    const auto first = party(3);
    check(claims.commit(first, 2), "capped walk", "a first walk takes the spot pending");
    check(claims.next(first) == 2 && claims.standing(first) == 0, "capped walk", "not confirmed until arrival");
    claims.walkCut(first);
    check(!claims.holds(first) && claims.free(2, party(4)), "capped walk", "walkCut releases a pending claim");
    expectInvariants(claims, "capped walk");
}

void scenarioMarkRemovedWhileWalking()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addMark(claims, 7, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 7), "mark removed while walking", "pending on the mark, standing on the built spot");
    claims.markRemoved(7);
    check(claims.standing(owner) == 1 && claims.next(owner) == 0, "mark removed while walking", "the pending mark goes, the stand stays");
    check(!claims.resolvable(7) && claims.walkTarget(owner) == 1, "mark removed while walking", "the walk target is not the removed mark");
    check(!claims.arrive(party(2), 7) && !claims.commit(party(2), 7), "mark removed while walking", "nobody can take the removed mark");

    const auto toward = party(3);
    check(claims.commit(toward, 7) == false, "mark removed while walking", "a walk onto the removed mark is refused");
    addMark(claims, 8, 100);
    check(claims.commit(toward, 8), "mark removed while walking", "a fresh mark can be the pending walk");
    claims.markRemoved(8);
    check(!claims.holds(toward), "mark removed while walking", "removing the mark they were walking to drops the claim");
    check(!claims.arrive(toward, 8), "mark removed while walking", "arrival does not put the removed mark back");
    expectInvariants(claims, "mark removed while walking");
}

void scenarioMarkRemovedUnderParty()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addMark(claims, 7, 104);
    const auto owner = party(1);
    check(claims.arrive(owner, 7), "mark removed under a standing party", "the party is confirmed on the mark");
    check(claims.dryMove(owner, 7) && claims.standing(owner) == 7 && claims.next(owner) == 0, "mark removed under a standing party", "dry-moving onto the stand clears a next");
    addBuilt(claims, 3, 104);
    check(claims.dryMove(owner, 3), "mark removed under a standing party", "a live next is pending beside the mark");
    claims.markRemoved(7);
    check(!claims.holds(owner), "mark removed under a standing party", "the stood mark takes the pending next with it");
    check(claims.resolvable(3) && claims.crowd(3) == 0, "mark removed under a standing party", "the next spot is still there and free");
    check(claims.commit(owner, 3), "mark removed under a standing party", "the party can commit the live next after the mark is gone");
    check(claims.walkTarget(owner) == 3, "mark removed under a standing party", "the walk target is the live next");
    expectInvariants(claims, "mark removed under a standing party");
}

void scenarioHandoffMidWalk()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addBuilt(claims, 3, 100);
    const auto from = party(1);
    const auto same = party(1);
    const auto to   = party(2);
    const auto busy = party(3);
    check(claims.arrive(from, 1) && claims.dryMove(from, 2), "handoff mid-walk", "confirmed stand and a pending next");
    const int before = claims.crowd(1) + claims.crowd(2);
    claims.leaderHandoff(from, same);
    check(claims.standing(from) == 1 && claims.next(from) == 2, "handoff mid-walk", "the same key keeps the one claim");
    check(claims.owners().size() == 1, "handoff mid-walk", "same key does not duplicate the owner");
    claims.leaderHandoff(from, to);
    check(!claims.holds(from), "handoff mid-walk", "the old key no longer holds the claims");
    check(claims.standing(to) == 1 && claims.next(to) == 2 && claims.arrived(to), "handoff mid-walk", "the new key has the stand and the next");
    check(claims.crowd(1) + claims.crowd(2) == before, "handoff mid-walk", "crowd is unchanged");
    check(claims.owners().size() == 1, "handoff mid-walk", "the claims exist once");
    check(claims.arrive(busy, 3), "handoff mid-walk", "another party is already on a spot");
    claims.leaderHandoff(to, busy);
    check(claims.standing(to) == 1 && claims.next(to) == 2, "handoff mid-walk", "a busy key is refused, so the walk is not lost");
    check(claims.standing(busy) == 3 && claims.next(busy) == 0, "handoff mid-walk", "the busy key keeps its own claim");
    expectInvariants(claims, "handoff mid-walk");
}

void scenarioWipeLiveNext()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 2), "wipe with a live next", "stand and a live next");
    claims.wipe(owner);
    check(!claims.holds(owner) && !claims.gone(owner), "wipe with a live next", "both claims are gone");
    check(claims.resolvable(2) && claims.crowd(1) == 0 && claims.crowd(2) == 0, "wipe with a live next", "the next spot is still live and empty");
    check(claims.walkTarget(owner) == 0, "wipe with a live next", "no walk target");
    check(claims.commit(party(2), 2), "wipe with a live next", "someone else can take the spot");
    expectInvariants(claims, "wipe with a live next");
}

void scenarioFeatureOffSolos()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addMark(claims, 7, 100);
    addMark(claims, 8, 100);
    const auto markSolo  = solo(10);
    const auto builtSolo = solo(11);
    const auto onBuilt   = party(1);
    const auto onMark    = party(2);
    check(claims.arrive(markSolo, 7), "CAMP_SPOTS off with solos holding marks", "a solo is confirmed on a mark");
    check(claims.arrive(builtSolo, 1), "CAMP_SPOTS off with solos holding marks", "a solo is confirmed on a built spot");
    check(claims.arrive(onBuilt, 2) && claims.dryMove(onBuilt, 8), "CAMP_SPOTS off with solos holding marks", "a party stands on a built spot with a mark pending");
    check(claims.arrive(onMark, 8) == false, "CAMP_SPOTS off with solos holding marks", "the pending mark is already taken");
    // The module moves a party off a dead mark and onto its live next before the switch drops claims.
    check(claims.commit(onMark, 2) == false, "CAMP_SPOTS off with solos holding marks", "the built spot still has its party");
    check(claims.arrive(onMark, 8) == false && claims.commit(party(4), 7) == false, "CAMP_SPOTS off with solos holding marks", "marks with a claim stay full");
    addMark(claims, 9, 100);
    const auto onlyMark = party(4);
    check(claims.arrive(onlyMark, 9), "CAMP_SPOTS off with solos holding marks", "a party stands on a mark and nowhere else");
    claims.setFeature(false);
    check(!claims.holds(onlyMark), "CAMP_SPOTS off with solos holding marks", "that party's mark claim is gone");
    check(!claims.holds(markSolo), "CAMP_SPOTS off with solos holding marks", "the solo's mark claim is gone");
    check(claims.standing(builtSolo) == 1, "CAMP_SPOTS off with solos holding marks", "the solo's built claim stays");
    check(claims.standing(onBuilt) == 2 && claims.next(onBuilt) == 0, "CAMP_SPOTS off with solos holding marks", "the pending mark is dropped, the built stand stays");
    check(claims.crowd(7) == 0 && claims.crowd(8) == 0, "CAMP_SPOTS off with solos holding marks", "no phantom mark claims");
    check(!claims.resolvable(7) && claims.resolvable(1), "CAMP_SPOTS off with solos holding marks", "marks do not resolve, built spots do");
    claims.setFeature(true);
    check(!claims.holds(markSolo) && claims.crowd(7) == 0, "CAMP_SPOTS off with solos holding marks", "turning the switch back on does not restore the solo");
    check(claims.arrive(markSolo, 7), "CAMP_SPOTS off with solos holding marks", "the mark can be claimed again for real");
    expectInvariants(claims, "CAMP_SPOTS off with solos holding marks");
}

void scenarioTwoPartiesSameNext()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addBuilt(claims, 3, 100);
    const auto first  = party(1);
    const auto second = party(2);
    check(claims.arrive(first, 1) && claims.arrive(second, 2), "two parties picking the same next spot", "each stands on its own spot");
    check(claims.dryMove(first, 3), "two parties picking the same next spot", "the first party takes the next spot pending");
    check(!claims.dryMove(second, 3), "two parties picking the same next spot", "the second party is refused");
    check(claims.standing(second) == 2 && claims.next(second) == 0, "two parties picking the same next spot", "the refused party still stands where it was");
    check(claims.crowd(3) == 1 && claims.next(first) == 3, "two parties picking the same next spot", "one pending claim");
    check(!claims.commit(party(3), 3) && !claims.arrive(solo(1), 3), "two parties picking the same next spot", "a solo and a third party are refused too");
    expectInvariants(claims, "two parties picking the same next spot");
}

void scenarioCapsAndSweep()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 115);
    addBuilt(claims, 2, 115);
    for (std::uint32_t i = 1; i <= 4; ++i)
    {
        check(claims.arrive(solo(i), 1), "capacity", "solo " + std::to_string(i) + " of 4");
    }
    check(!claims.arrive(solo(5), 1), "capacity", "a fifth solo is refused");
    check(!claims.commit(party(1), 1), "capacity", "a party cannot join solos");
    check(claims.crowd(1) == 4, "capacity", "four solos");
    claims.wipe(solo(4));
    check(claims.arrive(solo(5), 1), "capacity", "a free solo slot can be taken");
    for (std::uint32_t i = 1; i <= 3; ++i)
    {
        claims.wipe(solo(i));
    }
    claims.wipe(solo(5));
    check(claims.commit(party(1), 2), "capacity", "an empty spot takes a party");
    check(!claims.arrive(solo(1), 2), "capacity", "a solo cannot join a party");
    check(claims.zoneOf(1) == 115 && !claims.isGm(1), "capacity", "built spot keeps its zone");

    check(claims.arrive(party(1), 2) && claims.dryMove(party(1), 1), "ownerGone", "a stand and a live next");
    claims.ownerGone(party(1));
    check(claims.gone(party(1)) && claims.standing(party(1)) == 2 && claims.next(party(1)) == 1, "ownerGone", "the claims stay until the sweep");
    check(!claims.free(2, party(2)) && !claims.free(1, party(2)), "ownerGone", "a lookup still counts the gone owner");
    claims.sweep();
    check(!claims.holds(party(1)) && !claims.gone(party(1)), "ownerGone", "the next sweep releases everything");
    check(claims.free(1, party(2)) && claims.free(2, party(2)), "ownerGone", "both spots are free");
    expectInvariants(claims, "ownerGone");
}

void scenarioOffAndOn()
{
    bots::CampClaims claims;
    claims.setFeature(false);
    addBuilt(claims, 4, 126);
    claims.setOffFlag(4, true);
    check(claims.resolvable(4), "mark off", "CAMP_SPOTS off ignores the built off list");
    check(claims.commit(party(1), 4), "mark off", "the built spot can be claimed while the switch is off");
    claims.markOff(4);
    check(!claims.holds(party(1)), "mark off", "the off command drops the claim even though the spot still resolves");
    check(claims.resolvable(4) && claims.commit(party(1), 4), "mark off", "it can be claimed again while the switch stays off");
    claims.setFeature(true);
    check(!claims.holds(party(1)) && !claims.resolvable(4), "mark off", "switching CAMP_SPOTS on drops the claim on an off built spot");
    claims.markOn(4);
    check(claims.resolvable(4) && !claims.holds(party(1)), "mark on", "on does not restore the claim");
    check(claims.arrive(party(1), 4), "mark on", "a new arrival can take it");

    addMark(claims, 9, 126);
    check(claims.arrive(solo(3), 9), "mark off", "a solo holds a mark");
    claims.markOff(9);
    check(!claims.holds(solo(3)) && !claims.resolvable(9), "mark off", "an off mark does not resolve and holds no claim");
    claims.markOn(9);
    check(claims.resolvable(9) && claims.crowd(9) == 0, "mark on", "the mark is empty after it is switched back on");
    expectInvariants(claims, "mark off");
}

void scenarioRetargetBeforeDrop()
{
    // What noteDeadCampMarks does: the stood mark is about to die, so the claim moves
    // onto the live next before unresolved claims are released.
    bots::CampClaims claims;
    claims.setFeature(true);
    addMark(claims, 7, 100);
    addBuilt(claims, 1, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 7) && claims.dryMove(owner, 1), "retarget before drop", "standing on a mark, next is built");
    check(claims.commit(owner, 1), "retarget before drop", "the claim moves onto the live next");
    claims.setFeature(false);
    check(claims.next(owner) == 1 && claims.standing(owner) == 0, "retarget before drop", "the built next survives CAMP_SPOTS off");
    check(claims.crowd(7) == 0 && !claims.resolvable(7), "retarget before drop", "the mark claim is not left behind");
    expectInvariants(claims, "retarget before drop");
}

void scenarioCommitRefusedNoWalk()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addBuilt(claims, 3, 100);
    const auto leaving = party(1);
    const auto sitting = party(2);
    check(claims.arrive(leaving, 1), "commit refused", "party P is confirmed on A");
    check(claims.commit(sitting, 2), "commit refused", "party Q has since claimed X");
    // The machine refuses and does not touch P's hold. The caller must not walk and must not release A.
    check(!claims.commit(leaving, 2), "commit refused", "commit of the taken pin is refused");
    check(claims.standing(leaving) == 1 && claims.next(leaving) == 0, "commit refused", "the refused commit leaves the old hold");
    const auto walked = bots::commitTableClaim(claims, leaving, 2, true);
    check(walked == bots::TableCommit::Refused, "commit refused", "a refused commit publishes no walk");
    check(claims.standing(leaving) == 1 && claims.holds(leaving), "commit refused", "a refused pin does not wipe the spot they were leaving");
    check(claims.crowd(1) == 1, "commit refused", "A stays claimed");
    check(claims.next(sitting) == 2 && claims.crowd(2) == 1, "commit refused", "Q still holds X");

    // The game-side open check failed (the preview had passed). The hold still stays.
    const auto closed = bots::commitTableClaim(claims, leaving, 3, false);
    check(closed == bots::TableCommit::Refused && claims.standing(leaving) == 1, "commit refused", "a take the game refused does not wipe");

    // A free pin still walks, pending, and does not keep the previous spot.
    const auto taken = bots::commitTableClaim(claims, leaving, 3, true);
    check(taken == bots::TableCommit::Claimed && claims.next(leaving) == 3 && claims.standing(leaving) == 0, "commit refused", "a free pin is the walk");
    check(claims.crowd(1) == 0, "commit refused", "leaving A drops that claim");

    // No spot: the move is a place or a cluster, so the old hold is released.
    check(claims.arrive(leaving, 1), "commit refused", "P stands on A again");
    const auto bare = bots::commitTableClaim(claims, leaving, 0, false);
    check(bare == bots::TableCommit::Bare && !claims.holds(leaving), "commit refused", "a pin with no spot releases the old hold");

    // The old bug state: hold stood on A, the stay names X, and a pending next was added on arrival.
    // The walk re-claims X. X is taken, so the mismatched hold goes and no walk is published.
    check(claims.arrive(leaving, 1) && claims.dryMove(leaving, 3), "commit refused", "stood on A with a pending next");
    const auto stay = bots::keepStoodRepair(claims, leaving, 2, true);
    check(stay == bots::StoodKeep::Cleared && !claims.holds(leaving), "commit refused", "keepStood drops a hold that is not the stay");
    check(claims.crowd(1) == 0 && claims.next(sitting) == 2, "commit refused", "A is free and Q still holds X");

    // The stay's spot is free and is not the confirmed one. The re-claim lands, and it is the walk.
    check(claims.arrive(leaving, 1) && !claims.dryMove(leaving, 2), "commit refused", "X is still Q's, so the next is not X");
    claims.wipe(sitting);
    check(claims.dryMove(leaving, 3), "commit refused", "a free next is pending beside A");
    check(bots::standingAfterCut(claims, leaving) == 1, "commit refused", "the cut still sees the confirmed spot");
    const auto moved = bots::keepStoodRepair(claims, leaving, 3, true);
    check(moved == bots::StoodKeep::Reclaimed && claims.standing(leaving) == 3 && claims.next(leaving) == 0, "commit refused", "keepStood re-claims the stay spot");
    check(claims.crowd(1) == 0, "commit refused", "the old stand is not kept");

    // The game-side open check failed. The mismatched hold is wiped and nothing is walked.
    check(claims.arrive(leaving, 1), "commit refused", "P stands on A");
    const auto blocked = bots::keepStoodRepair(claims, leaving, 3, false);
    check(blocked == bots::StoodKeep::Cleared && !claims.holds(leaving), "commit refused", "a reclaim the game refused clears the hold");
    expectInvariants(claims, "commit refused");
}

void scenarioDeadNextLiveStood()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addBuilt(claims, 3, 100);
    addBuilt(claims, 4, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 2), "dead next live stood", "confirmed on A, walking to B");
    claims.markRemoved(2);
    claims.walkCut(owner);
    check(claims.standing(owner) == 1 && claims.next(owner) == 0, "dead next live stood", "the dead next is gone and the stand stays");
    // claimNextSpot is dryMove, not commit: commit would drop the live stand.
    check(claims.dryMove(owner, 3), "dead next live stood", "the replacement is claimed before the walk");
    check(claims.standing(owner) == 1 && claims.next(owner) == 3, "dead next live stood", "A stays confirmed and C is pending");
    check(claims.walkTarget(owner) == 3, "dead next live stood", "the walk target is the claimed next");

    claims.walkCut(owner);
    check(claims.arrive(party(2), 4), "dead next live stood", "another party takes the only other spot");
    check(!claims.dryMove(owner, 4), "dead next live stood", "a refused claimNext does not take the spot");
    check(claims.standing(owner) == 1 && claims.next(owner) == 0, "dead next live stood", "the refused next is not pending and the stand stays");
    check(claims.standing(party(2)) == 4, "dead next live stood", "the other party keeps its spot");
    expectInvariants(claims, "dead next live stood");
}

void scenarioFeatureFlipSameTick()
{
    bots::CampClaims claims;
    addBuilt(claims, 1, 100);
    addMark(claims, 7, 100);
    check(!claims.feature(), "feature flip", "the flag starts off, which is the CAMP_SPOTS default");
    check(!claims.resolvable(7), "feature flip", "a GM mark does not resolve while the flag is off");
    check(claims.resolvable(1), "feature flip", "a built spot still resolves");
    std::uint32_t walk = 0;
    if (claims.commit(party(1), 7))
    {
        walk = 7;
    }
    check(walk == 0 && !claims.holds(party(1)), "feature flip", "a claim before the flip publishes no walk");
    // The claim hook only decides. The reload flips the flag, and this same tick can claim.
    check(bots::claimFeatureSync(claims, true) == bots::FeatureSync::Now, "feature flip", "off to on is a decision, not a flip");
    check(!claims.feature() && !claims.resolvable(7), "feature flip", "the decision leaves the flag off until the reload");
    claims.setFeature(true);
    check(claims.resolvable(7), "feature flip", "the mark resolves once the reload has flipped the flag");
    if (claims.commit(party(1), 7))
    {
        walk = 7;
    }
    check(walk == 7 && claims.next(party(1)) == 7 && claims.standing(party(1)) == 0, "feature flip", "the same tick can claim the mark");
    claims.setFeature(false);
    check(!claims.resolvable(7) && !claims.holds(party(1)), "feature flip", "turning the flag off drops the mark claim");
    walk = 0;
    if (claims.commit(party(1), 7))
    {
        walk = 7;
    }
    check(walk == 0, "feature flip", "the mark is refused again on that same tick");
    check(claims.commit(party(1), 1) && claims.next(party(1)) == 1, "feature flip", "a built spot is still claimed while the flag is off");
    expectInvariants(claims, "feature flip");
}

// Item 1. A party hold refuses every solo spot. 7911d67 re-picked the other free spot.
void scenarioSoloPartyHold()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    check(claims.arrive(party(1), 1), "solo party hold", "the party holds a camp");
    check(claims.free(2, solo(9)), "solo party hold", "the other spot is free to a solo");
    check(bots::soloRefuseAfter(true) == bots::SoloAfterRefuse::Loose, "solo party hold", "a party hold does not re-pick");
    check(bots::soloRefuseAfter(false) == bots::SoloAfterRefuse::Repick, "solo party hold", "a full spot still tries another");
    std::uint32_t picked = 0;
    if (bots::soloRefuseAfter(claims.holds(party(1))) == bots::SoloAfterRefuse::Repick)
    {
        picked = 2;
        claims.arrive(solo(9), 2);
    }
    check(picked == 0 && !claims.holds(solo(9)), "solo party hold", "the solo does not walk to the other spot");
    expectInvariants(claims, "solo party hold");
}

// Item 2. A refused remote pin walks to the zone-line landing, not an empty local cluster.
void scenarioRemotePinRefused()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1), "remote pin", "the party still holds the old camp");
    const auto plan = bots::headOutPlan(true, false, true, false, true);
    check(plan.move == bots::HeadOutMove::RemoteLand && plan.commit && plan.announce, "remote pin", "the landing is the walk");
    const auto side = bots::headOutApply(plan.move, plan.announce, true, true, false, 0);
    check(side.breakPull && side.commit && side.say && !side.abandon, "remote pin", "the party leaves, and the stay is not erased");
    check(bots::commitTableClaim(claims, owner, 0, false) == bots::TableCommit::Bare && !claims.holds(owner), "remote pin", "the old hold is released because the walk is real");
    check(!bots::remoteLandOpen(true, true), "remote pin", "a blocked landing is not a walk");
    check(bots::remoteLandOpen(true, false), "remote pin", "an open landing is a walk");
    check(!bots::remoteLandOpen(false, false), "remote pin", "no approach is not a walk");
    const auto blocked = bots::headOutPlan(true, false, true, false, bots::remoteLandOpen(true, true));
    check(blocked.move == bots::HeadOutMove::Keep && !blocked.commit, "remote pin", "a blocked landing keeps the camp");
    const auto nowhere = bots::headOutPlan(true, false, true, false, false);
    check(nowhere.move == bots::HeadOutMove::Keep && !nowhere.commit, "remote pin", "no landing keeps the camp");
    const auto local = bots::headOutPlan(true, false, false, true, false);
    check(local.move == bots::HeadOutMove::Cluster, "remote pin", "a loaded zone still uses its cluster");
}

// Item 3. No fallback: do not announce, do not release, do not drop the stay.
void scenarioHeadOutKept()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1), "head-out kept", "the party holds the camp it is standing on");
    const auto plan = bots::headOutPlan(true, false, false, false, false);
    check(plan.move == bots::HeadOutMove::Keep && !plan.announce && !plan.commit, "head-out kept", "a refused pin with no place is not a move");
    const auto after = bots::headOutApply(plan.move, plan.announce, true, true, false, 0);
    check(!after.breakPull && !after.say && !after.commit && after.abandon && after.clearDepart, "head-out kept", "a pull stays, and its departure trigger is cleared");
    const auto town = bots::headOutApply(plan.move, plan.announce, true, false, false, 0);
    check(town.abandon && !town.breakPull && !town.say && !town.clearDepart, "head-out kept", "a town party keeps the let's go request");
    check(bots::departAfterRefuse(false, false, 0) == bots::DepartRefuse::Keep, "head-out kept", "the first town refusal stays");
    check(bots::departAfterRefuse(false, false, 1) == bots::DepartRefuse::Keep, "head-out kept", "the second town refusal stays");
    check(bots::departAfterRefuse(false, false, 2) == bots::DepartRefuse::Clear, "head-out kept", "the third town refusal expires the request");
    const auto camped = bots::headOutApply(plan.move, plan.announce, true, false, true, 0);
    check(camped.abandon && camped.clearDepart, "head-out kept", "a camp already held clears the request");
    check(bots::departAfterRefuse(true, false, 0) == bots::DepartRefuse::Clear, "head-out kept", "a camp clears on the first refusal");
    check(bots::departAfterRefuse(false, true, 0) == bots::DepartRefuse::Clear, "head-out kept", "a pull clears on the first refusal");
    check(bots::departHeldClears(true, false, 1), "head-out kept", "a camp acquired after a refusal clears the old request");
    check(bots::departHeldClears(false, true, 1), "head-out kept", "a pull acquired after a refusal clears the old request");
    check(!bots::departHeldClears(true, true, 0), "head-out kept", "a fresh request at a camp is not a stale town departure");
    check(!bots::departHeldClears(false, false, 2), "head-out kept", "still in town, the count does not clear before the attempt");
    check(claims.standing(owner) == 1, "head-out kept", "the old claim and the stay stay");
    check(bots::headOutDropsPin(plan.move), "head-out kept", "the refused pin is dropped so another row can be picked");
    const auto spot = bots::headOutPlan(true, true, false, false, false);
    check(!bots::headOutDropsPin(spot.move), "head-out kept", "a real move keeps its pin");
    check(spot.move == bots::HeadOutMove::Spot && spot.commit, "head-out kept", "a free pin still commits");
    const auto moving = bots::headOutApply(spot.move, spot.announce, true, true, false, 0);
    check(moving.breakPull && moving.say && moving.commit && !moving.abandon, "head-out kept", "a real move breaks the pull only after it is chosen");
    const auto place = bots::headOutPlan(false, false, true, false, false);
    check(place.move == bots::HeadOutMove::Place && place.commit, "head-out kept", "a pin with no spot still walks");
    const auto fallback = bots::headOutApply(place.move, place.announce, true, true, false, 0);
    check(fallback.say && fallback.breakPull && !fallback.abandon, "head-out kept", "the non-table fallback still says the party has outgrown the camp");
}

// Item 4. A refused confirm retries or clears. It does not finish a pending hold, and it does not re-stand the old spot.
void scenarioArrivalConfirmRefused()
{
    bots::CampClaims first;
    first.setFeature(true);
    addBuilt(first, 1, 100);
    const auto owner = party(1);
    check(first.commit(owner, 1), "arrival confirm", "first walk is pending");
    const auto retried = bots::arrivalRefuseClaim(first, owner, 1, 1, true, false);
    check(retried == bots::ArrivalRefuse::Retry && first.next(owner) == 1, "arrival confirm", "the first walk retries with the pending claim");

    bots::CampClaims walking;
    walking.setFeature(true);
    addBuilt(walking, 1, 100);
    addBuilt(walking, 2, 100);
    check(walking.arrive(owner, 1) && walking.dryMove(owner, 2), "arrival confirm", "standing on A, pending B");
    const auto again = bots::arrivalRefuseClaim(walking, owner, 2, 1, true, false);
    check(again == bots::ArrivalRefuse::Retry && walking.next(owner) == 2 && walking.standing(owner) == 1, "arrival confirm", "a held next is not re-stood on the old spot");

    // The cap expires on the tick they arrive, and the hold is still B. The old rule cleared it.
    const auto capped = bots::arrivalRefuseClaim(walking, owner, 2, 1, true, true);
    check(capped == bots::ArrivalRefuse::Retry && walking.next(owner) == 2 && walking.standing(owner) == 1, "arrival confirm", "a capped arrival that still holds the spot retries");

    bots::CampClaims taken;
    taken.setFeature(true);
    addBuilt(taken, 1, 100);
    addBuilt(taken, 2, 100);
    check(taken.arrive(owner, 1) && taken.arrive(party(2), 2), "arrival confirm", "B belongs to someone else");
    const auto cleared = bots::arrivalRefuseClaim(taken, owner, 2, 1, true, false);
    check(cleared == bots::ArrivalRefuse::Clear && !taken.holds(owner), "arrival confirm", "a next the party does not hold is cleared");
    check(taken.standing(party(2)) == 2, "arrival confirm", "the other party keeps B");

    // The camp key is 0. want matching some other owner's hold is not this party's claim.
    bots::CampClaims other;
    other.setFeature(true);
    addBuilt(other, 1, 100);
    check(other.commit(party(4), 1), "arrival confirm", "some other key holds the spot");
    const auto noKey = bots::arrivalRefuseClaim(other, party(0), 1, 0, true, true);
    check(noKey == bots::ArrivalRefuse::Clear && other.next(party(4)) == 1, "arrival confirm", "a missing camp key does not wipe a hold it does not own");
    expectInvariants(taken, "arrival confirm");
}

// A confirm that keeps being refused. Inside the cap it retries. The tick the cap expires
// retries once. The next tick clears, so the caller can end the head-out.
void scenarioArrivalRefuseBounded()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 2), "arrival bound", "standing on A, pending B, and the confirm keeps failing");
    bool stayed = true;
    for (int i = 0; i < 5; ++i)
    {
        const auto again = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, false);
        stayed           = stayed && again == bots::ArrivalRefuse::Retry && claims.next(owner) == 2 && claims.standing(owner) == 1;
    }
    check(stayed, "arrival bound", "a refusal inside the cap retries and the hold stays");
    const auto grace = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, true);
    check(grace == bots::ArrivalRefuse::Retry && claims.next(owner) == 2 && claims.standing(owner) == 1, "arrival bound", "the tick the cap expires still retries");
    const auto cleared = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, true);
    check(cleared == bots::ArrivalRefuse::Clear && !claims.holds(owner), "arrival bound", "the next tick clears");
    const auto stuck = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, true);
    check(stuck == bots::ArrivalRefuse::Clear && !claims.holds(owner), "arrival bound", "later ticks stay cleared");
    expectInvariants(claims, "arrival bound");
}

// Grace belongs to one return window. The same pending, a handoff, and an explicit clear drop it.
void scenarioArrivalGraceDropped()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    const auto owner = party(1);
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 2), "arrival grace", "standing on A, pending B");
    const auto grace = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, true);
    check(grace == bots::ArrivalRefuse::Retry && claims.arrivalGrace(owner), "arrival grace", "the capped tick notes grace");
    check(claims.dryMove(owner, 2) && !claims.arrivalGrace(owner), "arrival grace", "the same pending drops grace");

    const auto again = bots::arrivalRefuseClaim(claims, owner, 2, 1, true, true);
    check(again == bots::ArrivalRefuse::Retry && claims.arrivalGrace(owner), "arrival grace", "grace can be noted again");
    claims.leaderHandoff(owner, party(2));
    check(!claims.holds(owner) && claims.standing(party(2)) == 1 && claims.next(party(2)) == 2 && !claims.arrivalGrace(party(2)), "arrival grace",
          "a handoff does not carry grace");

    claims.leaderHandoff(party(2), owner);
    claims.noteArrivalGrace(owner);
    check(claims.arrivalGrace(owner), "arrival grace", "grace noted on the owner");
    claims.clearArrivalGrace(owner);
    check(!claims.arrivalGrace(owner) && claims.holds(owner) && claims.next(owner) == 2, "arrival grace",
          "a reset return or a new outing clears grace and keeps the claim");
    expectInvariants(claims, "arrival grace");
}

// Item 6. A refused next tries another live spot when a leader is online, and halts when nobody leads.
void scenarioDeadMarkNextRefused()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 1, 100);
    addBuilt(claims, 2, 100);
    addBuilt(claims, 3, 100);
    const auto owner = party(1);
    check(claims.commit(party(2), 2), "dead mark next", "B is taken");
    check(!claims.commit(owner, 2), "dead mark next", "the stood-next commit is refused");

    // Nobody is walking. The old chain committed the free replacement and cleared the dry clock.
    const auto released = bots::noteDeadMarkNext(true, false, false, true, false, false);
    check(released.act == bots::DeadMarkAct::Release && !released.resetDry && released.leaveDryDue && !released.aim, "dead mark next",
          "nobody is walking, so the replacement is not kept and the dry clock stays due");
    check(!claims.holds(owner), "dead mark next", "the refused party did not take the replacement");

    const auto aimed = bots::noteDeadMarkNext(true, false, false, true, true, false);
    check(aimed.act == bots::DeadMarkAct::Aim && aimed.resetDry && aimed.aim && !aimed.leaveDryDue, "dead mark next",
          "an existing walk claims the replacement and resets the dry clock");
    check(claims.commit(owner, 3) && claims.next(owner) == 3, "dead mark next", "the aimed replacement is the walk");
    check(claims.next(party(2)) == 2, "dead mark next", "the other party keeps B");

    const auto outing = bots::noteDeadMarkNext(true, false, false, true, false, true);
    check(outing.act == bots::DeadMarkAct::Aim && outing.aim, "dead mark next", "an outing is re-aimed");

    const auto halted = bots::noteDeadMarkNext(false, false, false, true, true, false);
    check(halted.act == bots::DeadMarkAct::Halt && !halted.aim && !halted.resetDry, "dead mark next", "no leader does not leave the unclaimed walk running");
    const auto none = bots::noteDeadMarkNext(true, false, false, false, true, false);
    check(none.act == bots::DeadMarkAct::Halt, "dead mark next", "a failed second claim halts");
    check(bots::deadMarkAfterTry(false) == bots::DeadMarkStep::Halt, "dead mark next", "a failed claim is not a walk");

    const auto keptNext = bots::noteDeadMarkNext(true, false, true, false, false, false);
    check(keptNext.act == bots::DeadMarkAct::Kept && !keptNext.resetDry, "dead mark next", "the current next was claimed and the dry clock stays");

    const auto heldAway = bots::noteDeadMarkNext(false, true, false, true, false, false);
    check(heldAway.act == bots::DeadMarkAct::Held, "dead mark next", "a held next stays when the leader is away");
    check(bots::noteDeadMarkNext(true, true, false, true, true, false).act == bots::DeadMarkAct::Held, "dead mark next", "a held next is not claimed again");

    // The aimed next is still pending. Release cuts it. A clock that is already running is still due.
    const auto cut = bots::releaseDeadNext(claims, owner, true);
    check(cut.spotNext == 0 && cut.clearNext && cut.dryDue, "dead mark next", "release cuts the next and leaves the dry clock due");
    check(claims.next(owner) == 0, "dead mark next", "the pending next is gone");
    check(claims.arrive(owner, 1) && claims.dryMove(owner, 3), "dead mark next", "standing on A, pending the replacement");
    const auto stood = bots::releaseDeadNext(claims, owner, false);
    check(stood.spotNext == 0 && stood.clearNext && stood.dryDue && claims.standing(owner) == 1 && claims.next(owner) == 0, "dead mark next",
          "the stand stays, and a clock that has not started is due too");
    expectInvariants(claims, "dead mark next");
}

// Item 7 and 8. On to off is not applied inside a claim. Off to on is.
void scenarioFeatureSyncDirection()
{
    bots::CampClaims on;
    on.setFeature(true);
    addMark(on, 7, 100);
    check(on.arrive(party(1), 7), "feature sync", "the party holds the mark");
    check(bots::claimFeatureSync(on, false) == bots::FeatureSync::Defer, "feature sync", "on to off waits for the sweep");
    check(on.standing(party(1)) == 7 && on.feature(), "feature sync", "the claim-time hook did not drop the mark");
    on.setFeature(false);
    check(!on.holds(party(1)) && !on.resolvable(7), "feature sync", "the sweep still drops it");

    bots::CampClaims off;
    addMark(off, 7, 100);
    check(!off.resolvable(7), "feature sync", "the mark does not resolve while the flag is off");
    check(bots::claimFeatureSync(off, true) == bots::FeatureSync::Now, "feature sync", "off to on asks for a sync");
    check(!off.feature() && !off.resolvable(7), "feature sync", "the decision does not flip the flag");
    off.setFeature(true);
    check(off.feature() && off.resolvable(7) && off.commit(party(1), 7), "feature sync", "after the reload the same tick can claim the mark");
    check(bots::claimFeatureSync(off, true) == bots::FeatureSync::None, "feature sync", "a matching flag does nothing");

    // A stale off flag still resolves while CAMP_SPOTS is off. Flipping before the reload
    // drops the claim. The decision leaves it, and the reload then the flip keeps it.
    bots::CampClaims early;
    early.setFeature(false);
    addBuilt(early, 1, 100);
    early.setOffFlag(1, true);
    check(early.commit(party(1), 1), "feature sync", "a stale off flag can be claimed while the switch is off");
    early.setFeature(true);
    check(!early.holds(party(1)), "feature sync", "flipping before the reload drops the claim");

    bots::CampClaims stale;
    stale.setFeature(false);
    addBuilt(stale, 1, 100);
    stale.setOffFlag(1, true);
    check(stale.commit(party(2), 1), "feature sync", "the party holds the spot across the decision");
    check(bots::claimFeatureSync(stale, true) == bots::FeatureSync::Now && !stale.feature() && stale.holds(party(2)), "feature sync",
          "the decision did not flip the flag or drop the claim");
    stale.setOffFlag(1, false);
    stale.setFeature(true);
    check(stale.holds(party(2)) && stale.resolvable(1), "feature sync", "reload then flip keeps the claim");
    expectInvariants(off, "feature sync");
    expectInvariants(stale, "feature sync");
}

// Item 9. A refused spot with no cluster leaves the prey route, the claim, and the camp row alone.
void scenarioSoloStartKept()
{
    bots::CampClaims claims;
    claims.setFeature(true);
    addBuilt(claims, 5, 100);
    addBuilt(claims, 8, 100);
    const auto who = solo(1);
    check(claims.arrive(who, 5), "solo start", "the bot already holds a spot");
    const auto kept = bots::soloStartClaim(claims, who, true, false, false, false);
    check(kept == bots::SoloStart::Keep && claims.standing(who) == 5, "solo start", "no spot and no cluster leaves the claim");
    const auto loose = bots::soloStartClaim(claims, who, true, false, false, true);
    check(loose == bots::SoloStart::Loose && !claims.holds(who), "solo start", "a cluster releases the old spot");
    check(claims.arrive(who, 5), "solo start", "the bot holds the spot again");
    const auto spot = bots::soloStartClaim(claims, who, true, true, true, false);
    check(spot == bots::SoloStart::Spot && claims.standing(who) == 5, "solo start", "a landed spot keeps the claim the take stored");
    // The preview passed and the take was refused. A cluster is Loose. No cluster is Keep, and the claim stays.
    const auto refusedLoose = bots::soloStartClaim(claims, who, true, true, false, true);
    check(refusedLoose == bots::SoloStart::Loose && !claims.holds(who), "solo start", "a refused take with a live cluster walks the cluster");
    check(claims.arrive(who, 5), "solo start", "the bot holds the spot after the loose release");
    const auto refusedKeep = bots::soloStartClaim(claims, who, true, true, false, false);
    check(refusedKeep == bots::SoloStart::Keep && claims.standing(who) == 5, "solo start", "a refused take with no cluster changes nothing");
    const auto place = bots::soloStartClaim(claims, who, false, false, false, false);
    check(place == bots::SoloStart::Place && !claims.holds(who), "solo start", "a camp with no spot releases the old claim");
}

void randomWalk()
{
    constexpr int kSteps = 4000;
    bots::CampClaims claims;
    claims.setFeature(true);
    const std::uint32_t built[] = { 1, 2, 3, 4, 5, 6 };
    const std::uint32_t marks[] = { 11, 12 };
    for (const auto id : built)
    {
        addBuilt(claims, id, 100);
    }
    for (const auto id : marks)
    {
        addMark(claims, id, 100);
    }
    const std::uint32_t spots[] = { 1, 2, 3, 4, 5, 6, 11, 12 };
    std::mt19937        rng(20260303);
    std::uniform_int_distribution<int> kind(0, 14);
    std::uniform_int_distribution<int> spotPick(0, 7);
    std::uniform_int_distribution<std::uint32_t> partyPick(1, 4);
    std::uniform_int_distribution<std::uint32_t> soloPick(1, 8);

    std::string broken;
    for (int step = 0; step < kSteps && broken.empty(); ++step)
    {
        const auto spot = spots[spotPick(rng)];
        const auto who  = (kind(rng) % 2) == 0 ? party(partyPick(rng)) : solo(soloPick(rng));
        switch (kind(rng))
        {
        case 0:
            claims.commit(who, spot);
            break;
        case 1:
            claims.arrive(who, spot);
            break;
        case 2:
            claims.dryMove(who, spot);
            break;
        case 3:
        {
            const auto pend = claims.next(who);
            claims.walkCut(who);
            if (claims.next(who) != 0)
            {
                broken = "walkCut left a pending claim";
            }
            (void)pend;
            break;
        }
        case 4:
            claims.wipe(who);
            if (claims.holds(who))
            {
                broken = "wipe left a claim";
            }
            break;
        case 5:
        {
            const auto stood = claims.standing(who);
            const auto pend  = claims.next(who);
            claims.ownerGone(who);
            if ((stood != 0 || pend != 0) && !claims.gone(who))
            {
                broken = "ownerGone dropped the claim before the sweep";
            }
            if (claims.standing(who) != stood || claims.next(who) != pend)
            {
                broken = "ownerGone changed the claim";
            }
            break;
        }
        case 6:
            claims.sweep();
            for (const auto& owner : claims.owners())
            {
                if (claims.gone(owner))
                {
                    broken = "sweep left a gone owner";
                }
            }
            break;
        case 7:
        {
            const auto from = party(partyPick(rng));
            const auto to   = party(partyPick(rng));
            const auto stood = claims.standing(from);
            const auto pend  = claims.next(from);
            const auto toStood = claims.standing(to);
            const auto toPend  = claims.next(to);
            const bool toHeld  = claims.holds(to);
            claims.leaderHandoff(from, to);
            if (from == to)
            {
                if (claims.standing(from) != stood || claims.next(from) != pend)
                {
                    broken = "same-key handoff changed the claim";
                }
            }
            else if (stood == 0 && pend == 0)
            {
                if (claims.standing(to) != toStood || claims.next(to) != toPend)
                {
                    broken = "handoff from an empty key changed the destination";
                }
            }
            else if (toHeld && !(to == from))
            {
                if (claims.standing(from) != stood || claims.next(from) != pend || claims.standing(to) != toStood || claims.next(to) != toPend)
                {
                    broken = "handoff onto a busy key lost or duplicated a claim";
                }
            }
            else
            {
                if (claims.holds(from) || claims.standing(to) != stood || claims.next(to) != pend)
                {
                    broken = "handoff lost or duplicated the moved claim";
                }
                if (claims.crowd(stood == 0 ? pend : stood) < 1)
                {
                    broken = "handoff dropped the crowd";
                }
            }
            break;
        }
        case 8:
            claims.markOff(spot);
            break;
        case 9:
            claims.markOn(spot);
            break;
        case 10:
            if (spot == 11 || spot == 12)
            {
                claims.markRemoved(spot);
            }
            break;
        case 11:
            claims.setFeature(false);
            break;
        case 12:
            claims.setFeature(true);
            break;
        case 13:
            claims.reconcile();
            break;
        default:
            claims.wipe(who);
            break;
        }
        if (broken.empty())
        {
            broken = invariantsHold(claims);
        }
    }
    check(broken.empty(), "random", broken.empty() ? "4000 steps, seed 20260303" : broken);
}

} // namespace

int main()
{
    scenarioArrivalFull();
    scenarioCappedWalk();
    scenarioMarkRemovedWhileWalking();
    scenarioMarkRemovedUnderParty();
    scenarioHandoffMidWalk();
    scenarioWipeLiveNext();
    scenarioFeatureOffSolos();
    scenarioTwoPartiesSameNext();
    scenarioCapsAndSweep();
    scenarioOffAndOn();
    scenarioRetargetBeforeDrop();
    scenarioCommitRefusedNoWalk();
    scenarioDeadNextLiveStood();
    scenarioFeatureFlipSameTick();
    scenarioSoloPartyHold();
    scenarioRemotePinRefused();
    scenarioHeadOutKept();
    scenarioArrivalConfirmRefused();
    scenarioArrivalRefuseBounded();
    scenarioArrivalGraceDropped();
    scenarioDeadMarkNextRefused();
    scenarioFeatureSyncDirection();
    scenarioSoloStartKept();
    randomWalk();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
