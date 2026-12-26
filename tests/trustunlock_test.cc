// TRUST_UNLOCK: which bots walk the quest as cover, when the monthly login-point ciphers are due, which ciphers
// LSB will not trade, and how the cipher trade attempt is bounded.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/trustunlock_test.cc -o /tmp/trustunlock_test && /tmp/trustunlock_test

#include "bot_trust_walk.h"

#include <iostream>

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

namespace tw = bots::trustwalk;

auto main() -> int
{
    // Cover walks: about 1 in 4, fixed per character.
    check(tw::coverWalk(4000), "charId % 4 == 0 walks the quest as cover");
    check(!tw::coverWalk(4001) && !tw::coverWalk(4002) && !tw::coverWalk(4003), "the other three unlock directly");
    check(tw::coverWalk(8) == tw::coverWalk(8), "the same bot always gets the same answer");
    int covers = 0;
    for (std::uint32_t id = 1000; id < 1400; ++id)
    {
        covers += tw::coverWalk(id) ? 1 : 0;
    }
    check(covers == 100, "400 bots: 100 cover walks");

    // Month keys and the once-per-month gate.
    check(tw::monthKey(2026, 12) == 202612, "December 2026 is 202612");
    check(tw::monthKey(2027, 1) == 202701, "January 2027 is 202701");
    check(tw::cipherMonthDue(0, 202612), "never granted: due");
    check(!tw::cipherMonthDue(202612, 202612), "granted this month: not due again (restart, relog)");
    check(tw::cipherMonthDue(202612, 202701), "a new month across the year boundary: due");
    check(tw::cipherMonthDue(202611, 202612), "a new month: due");
    check(!tw::cipherMonthDue(202701, 202612), "a stamp from a later month (clock went back): not due");
    check(tw::monthKey(2027, 1) > tw::monthKey(2026, 12), "month keys order across the year");

    // Ciphers LSB will not trade, and the item range.
    check(!tw::cipherSkipped(10118), "Cipher: Naja trades");
    check(!tw::cipherSkipped(10120), "Cipher: Lehko trades");
    for (std::uint16_t id = 10188; id <= 10192; ++id)
    {
        check(tw::cipherSkipped(id), "Ark Angel ciphers 10188-10192 are skipped");
    }
    check(!tw::cipherSkipped(10187) && !tw::cipherSkipped(10193), "10187 and 10193 are not Ark Angel");
    check(tw::cipherSkipped(10111) && tw::cipherSkipped(10194), "outside 10112-10193 is not a cipher");
    check(tw::isCipher(10112) && tw::isCipher(10193) && !tw::isCipher(10194), "isCipher is the trust.lua range");

    // This month's list (login_campaign_data.lua): every row is a cipher the trade accepts.
    bool listOk = !tw::kLoginCiphers.empty();
    for (const auto id : tw::kLoginCiphers)
    {
        listOk = listOk && tw::isCipher(id) && !tw::cipherSkipped(id);
    }
    check(listOk, "the month's cipher list holds only tradable ciphers");

    // subId: the bottom 12 bits are the spell.
    check(tw::cipherSpell(922) == 922, "Lehko's subId 922 teaches spell 922");
    check(tw::cipherSpell(static_cast<std::uint16_t>(1000 + 4096)) == 1000, "flag bits are not part of the spell");

    // Trade attempt bounds.
    check(tw::cipherTrade(0, false, 0) == tw::CipherStep::Go, "fresh attempt goes");
    check(tw::cipherTrade(2, false, 0) == tw::CipherStep::Go, "two failures still go");
    check(tw::cipherTrade(3, false, 0) == tw::CipherStep::Drop, "three failures drop for 24 h");
    check(tw::cipherTrade(0, true, 0) == tw::CipherStep::Drop, "the npc missing drops at once");
    check(tw::cipherTrade(0, false, tw::kCipherWalkMin) == tw::CipherStep::Drop, "a walk past its clock drops");
    check(tw::cipherTrade(0, false, tw::kCipherWalkMin - 1) == tw::CipherStep::Go, "inside the clock goes");
    check(tw::kCipherDropSec == 24 * 60 * 60, "a dropped cipher waits 24 hours");

    // Idle: no party, no mission, no errand, no activity, no trust walk.
    check(tw::cipherIdle(false, false, false, false), "a free bot is idle");
    check(!tw::cipherIdle(true, false, false, false), "a party is not idle");
    check(!tw::cipherIdle(false, true, false, false), "a mission or errand is not idle");
    check(!tw::cipherIdle(false, false, true, false), "an activity walk is not idle");
    check(!tw::cipherIdle(false, false, false, true), "a trust walk is not idle");

    // City with a cipher npc: the registrars' cities only.
    check(tw::cipherCity(230) == 0 && tw::cipherCity(233) == 0, "San d'Oria city zones trade at Gondebaud");
    check(tw::cipherCity(234) == 1 && tw::cipherCity(237) == 1, "Bastok city zones trade at Clarion Star");
    check(tw::cipherCity(238) == 2 && tw::cipherCity(242) == 2, "Windurst city zones trade at Wetata");
    check(tw::cipherCity(100) == 0xFF && tw::cipherCity(243) == 0xFF, "a field or Jeuno has no cipher npc");

    // Permit for a bot that knows its starter spell (review fix 1): old QUEST_TRUSTS walks ended at Excenmille 893 /
    // Kupipi 435 with the quest still Accepted, the card held and no permit.
    check(tw::permitQuestDue(false, true, tw::kQuestAccepted, false), "accepted, spell known, no walk running: complete it");
    check(!tw::permitQuestDue(false, true, tw::kQuestAccepted, true), "accepted with a cover walk running: the walk finishes it");
    check(tw::permitQuestDue(false, true, tw::kQuestAvailable, false), "available, spell from a grant: complete it");
    check(!tw::permitQuestDue(false, false, tw::kQuestAccepted, false), "spell not known: nothing");
    check(!tw::permitQuestDue(true, true, tw::kQuestAccepted, false), "permit held: nothing");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
