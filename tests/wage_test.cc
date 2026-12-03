// GIL_WAGE decisions. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/wage_test.cc -o /tmp/wage_test && /tmp/wage_test
//
// One case per FIX_GIL1R2 item. Each one is a decision 45624fb got wrong.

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
    //    forever used to skip the ordinary full-bag sell. The fingerprint backoff is part of
    //    can-start, so that rescan is not itself a reason to skip.
    {
        const auto fresh = bots::wageSellGate(true, true, true, false, false, false);
        const auto stuck = bots::wageSellGate(true, true, true, false, true, true);
        auto       scan  = readyBaseline();
        scan.fingerprintBackoff = true;
        const bool ok = fresh == bots::WageSellGate::Skip && stuck == bots::WageSellGate::FallThrough && !bots::wageCanStartNow(scan);
        check(ok, "3 one window", "elapsed ready answer falls through; fingerprint is not ready");
    }

    // 4. A walker already in another zone does not pause because the camp is pulling.
    {
        bots::WagePauseFacts facts;
        facts.outsideCamp = true;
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

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
