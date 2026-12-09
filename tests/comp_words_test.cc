// Healer jobs, tank order, and the word tests behind healAsk. party_comp_test.cc calls healAsk and the cap.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/comp_words_test.cc -o /tmp/comp_words_test && /tmp/comp_words_test

#include "bot_party_comp.h"

#include <iostream>
#include <string>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

} // namespace

int main()
{
    using namespace bots::partycomp;

    // Cure: WHM 1, RDM 3, PLD 5, SCH 5. Anything else never.
    check(cureLevel(kWHM) == 1 && cureLevel(kRDM) == 3 && cureLevel(kPLD) == 5 && cureLevel(kSCH) == 5, "cure levels");
    check(cureLevel(kWAR) == 0 && cureLevel(0) == 0 && cureLevel(255) == 0, "a non-healer, job 0 and job 255 do not cure");
    check(!castsCureAt(kWHM, 0) && castsCureAt(kWHM, 1), "WHM cures from 1");
    check(!castsCureAt(kRDM, 2) && castsCureAt(kRDM, 3), "RDM cures from 3");
    check(!castsCureAt(kPLD, 4) && castsCureAt(kPLD, 5) && castsCureAt(kSCH, 5), "PLD and SCH cure from 5");
    check(!castsCureAt(kWAR, 75) && !castsCureAt(kNIN, 75), "WAR and NIN never cure");

    check(std::string(healerName(kWHM)) == "WHM" && std::string(healerName(kRDM)) == "RDM", "healer names");
    check(std::string(healerName(kPLD)) == "PLD" && std::string(healerName(kSCH)) == "SCH", "PLD and SCH names");
    check(std::string(healerName(kWAR)) == "?" && std::string(healerName(0)) == "?", "anything else is ?");

    // mainTank's order: PLD, then NIN or RUN, then WAR. 0 is not a tank.
    check(tankRank(kPLD) == 3 && tankRank(kNIN) == 2 && tankRank(kRUN) == 2 && tankRank(kWAR) == 1, "tank ranks");
    check(tankRank(kWHM) == 0 && tankRank(0) == 0 && tankRank(255) == 0, "a healer, job 0 and job 255 are not tanks");

    // Whole words. The caller has already lowered the line.
    check(saysWord("need a whm", "whm") && saysWord("whm", "whm") && saysWord("whm,", "whm"), "whm as a word, and beside a comma");
    check(!saysWord("whms", "whm") && !saysWord("mywhm", "whm") && !saysWord("WHM", "whm"), "not inside a word, and not before it is lowered");
    check(saysWord("why are we", "why") && !saysWord("whyte", "why"), "why is not whyte");
    check(!saysWord("", "whm") && !saysWord("whm", "white mage"), "a missing word is not a hit");

    // A question or a request: a named bot, a question mark, or one of the ask forms. A statement is not one.
    check(asksOrRequests("", true), "naming a bot is a request on its own");
    check(asksOrRequests("?", false) && asksOrRequests("why are we here", false), "a question mark or why");
    check(asksOrRequests("we need a healer", false) && asksOrRequests("anyone", false) && asksOrRequests("no whm", false), "need, anyone, no whm");
    check(!asksOrRequests("healer is here", false) && !asksOrRequests("whyte mage", false) && !asksOrRequests("", false), "a statement, whyte, and silence are not asks");
    check(asksOrRequests("can someone cure", false) && asksOrRequests("who's healing", false), "can someone, and who's healing");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
