// GIL_WAGE decisions. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/wage_test.cc -o /tmp/wage_test && /tmp/wage_test
//
// One case per FIX_GIL1R2 item, then one per FIX_GIL1R3 item. Each R2 case is a decision
// 45624fb got wrong. Each R3 case is a decision 962c5da got wrong.

#include "bot_wage.h"

#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

// A sell that would start: switch on, an unpaid price, a pile, a vendor, the share met.
auto readyBaseline() -> bots::WageCanStart
{
    bots::WageCanStart facts;
    facts.wageOn     = true;
    facts.shopping   = true;
    facts.hasChar    = true;
    facts.priced     = true;
    facts.sellable   = true;
    facts.worthNear  = true;
    facts.vendor     = true;
    facts.worthCross = true;
    return facts;
}

int main()
{
    // 1. A bot-led party that has gained a real player ends the wage trip. The between-pulls
    //    walk is false in that party, so the trip used to sit until the 90 minute cap.
    {
        bots::WageEndFacts facts;
        facts.wage       = true;
        facts.inParty    = true;
        facts.realPlayer = true;
        const bool end   = bots::wageEndRealParty(facts);
        facts.partyTown  = true;
        const bool town  = bots::wageEndRealParty(facts);
        facts.partyTown  = false;
        facts.coreLeave  = true;
        const bool core  = bots::wageEndRealParty(facts);
        check(end && !town && !core, "1 end real party", "bot leader ends; a town buy and the first spell stay");
    }

    // 2. Someone is already out, so this member cannot start. The purge used to hold anyway.
    //    A sage in the party cannot start either: the between-pulls walk never runs, and the
    //    cached price would otherwise hold the bag after the minute cache expires.
    {
        auto taken = readyBaseline();
        taken.inParty        = true;
        taken.partyWageTaken = true;
        auto sage            = readyBaseline();
        sage.inParty         = true;
        sage.helpRole        = true;
        bots::WageHoldFacts hold;
        hold.wageOn     = true;
        hold.shopping   = true;
        hold.nearlyFull = true;
        hold.canStart   = bots::wageCanStartNow(taken);
        const bool ok   = !bots::wageCanStartNow(taken) && !bots::wageCanStartNow(sage) && !bots::wageHoldsPurge(hold);
        check(ok, "2 can start", "party wage taken, and a sage, do not hold the purge");
    }

    // 3. A ready answer that did not start a trip inside one window falls through. Reusing it
    //    forever used to skip the ordinary full-bag sell. shopSellIfNeeded returns before the
    //    gate while a failed wage sell's own hold is still running, so this 30 s fall-through
    //    does not start the ordinary sell. The fingerprint is a can-start fact, which
    //    shopWageIfNeeded does call (r3.4).
    {
        bots::WageGateFacts fresh;
        fresh.ready = true;
        bots::WageGateFacts stuck;
        stuck.ready     = true;
        stuck.attempted = true;
        stuck.elapsed   = true;
        const bool ok = bots::wageSellGate(fresh) == bots::WageSellGate::Skip && bots::wageSellGate(stuck) == bots::WageSellGate::FallThrough;
        check(ok, "3 one window", "elapsed ready answer falls through");
    }

    // 4. A walker already on its trip, in another zone, does not pause because the camp is pulling.
    {
        bots::WagePauseFacts facts;
        facts.outsideCamp = true;
        facts.onWageTrip  = true;
        facts.partyBusy   = true;
        const bool away   = bots::wageWalkPaused(facts);
        facts.outsideCamp = false;
        const bool camp   = bots::wageWalkPaused(facts);
        check(!away && camp, "4 outside camp", "camp fight pauses at camp and not on the road");
    }

    // 5. 60 gil of junk, a 1000 gil scroll, 980 already above the floor, vendor in another zone.
    //    The gap is 20. A quarter of 20 is covered. A quarter of 1000 is not.
    {
        const bool covers = bots::wageSaleCovers(60, 1000, 980, true);
        const bool full   = bots::wageSaleWorth(60, 1000, true);
        check(covers && !full, "5 shortfall", "60 gil covers a 20 gil gap and not the 1000 gil price");
    }

    // 6. A direct release after a sale names the reason and whether the buy landed.
    //    The sells line used to drop both.
    {
        bots::ShopLogFacts facts;
        facts.wageOn       = true;
        facts.sold         = true;
        facts.soldItems    = true;
        facts.spent        = true;
        facts.buyAttempted = true;
        facts.source       = bots::ShopLogSource::Release;
        facts.reason       = "stuck";
        const auto choice  = bots::shopLogChoice(facts);
        check(choice.sells && choice.word == "stuck, bought", "6 bought and reason", choice.word);
    }

    // 7. With the wage off, an early stop is "stops shopping: <why>" and a finished sell is
    //    "stops shopping: sold" plus the old sells line. A caller reason does not change that
    //    release line. The new sells line stays behind the switch.
    {
        bots::ShopLogFacts early;
        early.sold      = true;
        early.soldItems = true;
        early.source    = bots::ShopLogSource::NoteStop;
        early.reason    = "died";
        const auto earlyChoice = bots::shopLogChoice(early);

        bots::ShopLogFacts done;
        done.sold      = true;
        done.soldItems = true;
        done.source    = bots::ShopLogSource::Release;
        done.reason    = "died";
        const auto doneChoice = bots::shopLogChoice(done);

        const bool ok = !earlyChoice.sells && earlyChoice.word == "died" && !earlyChoice.oldSells && !doneChoice.sells &&
                        doneChoice.word == "sold" && doneChoice.oldSells;
        check(ok, "7 wage off", "early stop keeps its reason; a finish still says sold");
    }

    // 8. withPlayer and no party. The wage walk does not run, so the zone hold must drop.
    //    It used to stay up because the wage term won once the real-party check saw no party.
    {
        bots::WageZoneFacts facts;
        facts.wage       = true;
        facts.withPlayer = true;
        check(!bots::wageZoneHold(facts), "8 with player", "no party, wage trip, bazaar hold drops");
    }

    // r3.1. The attempt resets when the bag has room or nothing is owed. A fall-through lasts one
    //       window, then a ready sell opens a new one. 962c5da left FallThrough stuck, so hours
    //       later the ordinary sell ran on the first tick.
    {
        const bool room  = bots::wageAttemptReset(true, true);
        const bool owed  = bots::wageAttemptReset(false, false);
        const bool keep  = !bots::wageAttemptReset(true, false);
        bots::WageGateFacts expired;
        expired.ready       = true;
        expired.attempted   = true;
        expired.elapsed     = true;
        expired.fallExpired = true;
        bots::WageGateFacts through;
        through.ready     = true;
        through.attempted = true;
        through.elapsed   = true;
        const bool gate = bots::wageSellGate(expired) == bots::WageSellGate::Skip && bots::wageSellGate(through) == bots::WageSellGate::FallThrough;
        check(room && owed && keep && gate, "r3.1 attempt resets", "bag room and nothing owed clear; fall-through expires");
    }

    // r3.2. withPlayer and a help role end the trip. Heading out and the return do not.
    {
        bots::WageEndFacts with;
        with.wage       = true;
        with.withPlayer = true;
        bots::WageEndFacts help;
        help.wage     = true;
        help.helpRole = true;
        bots::WageEndFacts out;
        out.wage       = true;
        out.headingOut = true;
        bots::WageEndFacts back;
        back.wage      = true;
        back.returning = true;
        const bool ok = bots::wageEndRealParty(with) && std::string(bots::wageEndReason(with)) == "with a player" && bots::wageEndRealParty(help) &&
                        std::string(bots::wageEndReason(help)) == "helping" && !bots::wageEndRealParty(out) && bots::wageEndReason(out) == nullptr &&
                        !bots::wageEndRealParty(back);
        check(ok, "r3.2 end stuck trip", "with a player and a help role end; a head-out stays");
    }

    // r3.3. Outside the camp zone, partyBusy pauses a start. It does not pause a walker already going.
    {
        bots::WagePauseFacts facts;
        facts.outsideCamp = true;
        facts.partyBusy   = true;
        facts.onWageTrip  = false;
        const bool start  = bots::wageWalkPaused(facts);
        facts.onWageTrip  = true;
        const bool walk   = bots::wageWalkPaused(facts);
        check(start && !walk, "r3.3 start stays paused", "a trailer does not start mid camp fight");
    }

    // r3.4. The start and the hold call wageCanStartNow. A bad status blocks both. Bronze already
    //       owned, a fight, and the stagger block the start. The hold clears those and asks again,
    //       so a stale bronze id does not drop the pile. withPlayer blocks even with no party.
    //       The fingerprint blocks the start shopWageIfNeeded runs.
    {
        auto bronze = readyBaseline();
        bronze.bronzeInBag = true;
        auto status = readyBaseline();
        status.badStatus = true;
        auto fight = readyBaseline();
        fight.engaged = true;
        fight.stagger = true;
        auto player = readyBaseline();
        player.withPlayer = true;
        auto scan = readyBaseline();
        scan.fingerprintBackoff = true;
        const bool blocked = !bots::wageCanStartNow(bronze) && !bots::wageCanStartNow(status) && !bots::wageCanStartNow(bots::wageHoldFacts(status)) &&
                             !bots::wageCanStartNow(fight) && !bots::wageCanStartNow(player) && !bots::wageCanStartNow(scan);
        // The hold keeps the pile through a fight and through a stale bronze id. A bad status does not.
        const bool held = bots::wageCanStartNow(bots::wageHoldFacts(fight)) && bots::wageCanStartNow(bots::wageHoldFacts(bronze));
        check(blocked && held, "r3.4 same can-start", "a bad status does not hold; a fight and a stale bronze id do");
    }

    // r3.5. 0 HP and no AI is dead. 962c5da required PAI, so the trip never logged "died".
    {
        bots::WageDeadFacts dead;
        dead.hasChar = true;
        dead.hp      = 0;
        bots::WageDeadFacts gone;
        gone.hasChar    = true;
        gone.disappear  = true;
        bots::WageDeadFacts alive;
        alive.hasChar = true;
        alive.hp      = 100;
        bots::WageDeadFacts state;
        state.hasChar = true;
        state.hp      = 100;
        state.hasPai  = true;
        state.paiDead = true;
        const bool ok = bots::wageCharDead(dead) && bots::wageCharDead(gone) && !bots::wageCharDead(alive) && bots::wageCharDead(state);
        check(ok, "r3.5 dead without ai", "0 hp with no AI still ends the trip");
    }

    // r3.7. Inside the reuse window, and inside the fall-through window, the gate does not ask
    //       whether a sell is ready. The hold does not hash the bag.
    {
        bots::WageGateFacts reuse;
        reuse.reuse = true;
        reuse.ready = true;
        bots::WageGateFacts through;
        through.attempted = true;
        through.elapsed   = true;
        through.ready     = true;
        bots::WageGateFacts fresh;
        fresh.ready = true;
        bots::WageScanFacts scan;
        scan.backoff  = true;
        scan.haveRoom = true;
        const bool skipScan = !bots::wageScansFingerprint(scan);
        scan.useFingerprint = true;
        const bool ok = !bots::wageGateNeedsReady(reuse) && bots::wageSellGate(reuse) == bots::WageSellGate::Skip && !bots::wageGateNeedsReady(through) &&
                        bots::wageGateNeedsReady(fresh) && skipScan && bots::wageScansFingerprint(scan);
        check(ok, "r3.7 skip the scan", "reuse and fall-through do not ask; the hold does not hash");
    }

    // A GIL_WAGE sell that earned nothing waits. A sale that paid, a fund already met, and a buy do not.
    {
        bots::WageSellFail walked;
        walked.wage    = true;
        walked.selling = true;
        walked.started = true;
        bots::WageSellFail never;
        never.wage    = true;
        never.selling = true;
        bots::WageSellFail paid = walked;
        paid.earned              = 1;
        bots::WageSellFail met   = walked;
        met.fundMet              = true;
        bots::WageSellFail buy   = walked;
        buy.selling              = false;
        bots::WageSellFail plain;
        plain.selling = true;
        plain.started = true;
        const bool ok = bots::wageFailedSellWaitMin(walked) == 5 && bots::wageFailedSellWaitMin(never) == 1 && bots::wageFailedSellWaitMin(paid) == 0 &&
                        bots::wageFailedSellWaitMin(met) == 0 && bots::wageFailedSellWaitMin(buy) == 0 && bots::wageFailedSellWaitMin(plain) == 0;
        check(ok, "failed wage sell waits", "a dry wage sell waits 5 if it walked, 1 if it never started");
    }

    // A dry wage sell arms a 5 minute hold on its own clock. 30 s later the wage gate would
    // fall through to an ordinary sell. The hold is still running, so that sell does not start.
    // A purchase is not held.
    {
        bots::WageSellFail fail;
        fail.wage    = true;
        fail.selling = true;
        fail.started = true;
        bots::WageHoldEventFacts facts;
        facts.fail = fail;
        const auto held = bots::applyWageHoldEvent({}, bots::WageHoldEvent::DryRelease, facts);
        bots::WageGateFacts gate;
        gate.ready     = true;
        gate.attempted = true;
        gate.elapsed   = true;
        const bool fall    = bots::wageSellGate(gate) == bots::WageSellGate::FallThrough;
        const bool still   = held.holdMin * 60 > 30;
        const bool blocked = bots::wageHoldBlocksSell(still, false);
        const bool buy     = !bots::wageHoldBlocksSell(still, true);
        const bool clocks  = held.holdMin == 5 && held.sellAfterMin == 0 && !held.scanSet;
        check(fall && still && blocked && buy && clocks, "dry wage sell stays held", "30 s fall-through does not start the ordinary sell; a buy is not held");
    }

    // A fund sell that ends dry during a 30 minute "not worth it" wait must not freeze that wait.
    // The scan stamp stays, so a worth scan can still clear it. A not-worth scan and that worth
    // scan leave the wage hold alone.
    {
        bots::WageHoldClocks clocks;
        clocks.sellAfterMin = 30;
        clocks.scanSet      = true;
        bots::WageSellFail fail;
        fail.wage    = true;
        fail.selling = true;
        fail.started = true;
        bots::WageHoldEventFacts facts;
        facts.fail       = fail;
        facts.proposeMin = 30;
        const auto released = bots::applyWageHoldEvent(clocks, bots::WageHoldEvent::DryRelease, facts);
        const auto notWorth = bots::applyWageHoldEvent(released, bots::WageHoldEvent::NotWorth, facts);
        const auto worth    = bots::applyWageHoldEvent(released, bots::WageHoldEvent::Worth, facts);
        const bool kept = released.holdMin == 5 && released.sellAfterMin == 30 && released.scanSet && notWorth.holdMin == 5 && notWorth.sellAfterMin == 30 &&
                          notWorth.scanSet && worth.holdMin == 5 && worth.sellAfterMin == 0 && !worth.scanSet;
        check(kept, "fund sell does not freeze the wait", "the 30 minute stamp survives; a worth scan still clears it");
    }

    // abandonStuck proposes 3 minutes. That does not cut a 5 minute hold or a 30 minute wait.
    // A clock that is already past moves forward, and only then does the scan stamp clear.
    {
        bots::WageHoldEventFacts facts;
        facts.proposeMin = 3;
        bots::WageHoldClocks longWait;
        longWait.holdMin      = 5;
        longWait.sellAfterMin = 30;
        longWait.scanSet      = true;
        const auto stayed = bots::applyWageHoldEvent(longWait, bots::WageHoldEvent::Abandon, facts);
        bots::WageHoldClocks five;
        five.holdMin      = 5;
        five.sellAfterMin = 5;
        five.scanSet      = true;
        const auto fiveStays = bots::applyWageHoldEvent(five, bots::WageHoldEvent::Abandon, facts);
        bots::WageHoldClocks unset;
        unset.holdMin = 5;
        const auto moved = bots::applyWageHoldEvent(unset, bots::WageHoldEvent::Abandon, facts);
        const bool ok = stayed.holdMin == 5 && stayed.sellAfterMin == 30 && stayed.scanSet && fiveStays.holdMin == 5 && fiveStays.sellAfterMin == 5 &&
                        fiveStays.scanSet && moved.holdMin == 5 && moved.sellAfterMin == 3 && !moved.scanSet;
        check(ok, "abandon does not shorten the hold", "3 minutes does not cut a 5 minute hold or a 30 minute wait");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
