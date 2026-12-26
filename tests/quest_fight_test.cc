// QUEST_FIGHT_FIX: the park rule, the battlefield trust entry gate and the trust-aware NM need.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/quest_fight_test.cc -o /tmp/quest_fight_test && /tmp/quest_fight_test

#include "bot_quest_fight.h"

#include <iostream>
#include <string>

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

namespace qf = bots::questfight;

auto main() -> int
{
    // Evidence: Warchief Vatgit lv16, WAR10 + Kupipi (healer), Naja, Lehko.
    check(qf::callRefused(10, 1, 3, true, 16), "windurst 6: lv10 with 3 trusts and a healer still refused (15 < 16)");
    check(!qf::callRefused(11, 1, 3, true, 16), "lv11 with 3 trusts and a healer may fight");
    check(qf::trustNeed(16, 1, 3, true) == 11, "need with 3 trusts + healer: 11");
    check(qf::trustNeed(16, 1, 0, false) == 18, "need solo: intended + 2");
    check(qf::trustNeed(16, 1, 1, false) == 13, "need with 1 trust: lowest within 3");

    // Park rule: 3 give-ups with no change park, a change resets the count.
    {
        qf::Book book;
        const qf::Shape shape{ 10, 1, 3 };
        check(qf::noteGiveUp(book, 7, 2, 6, shape, 11) == 0, "1st give-up: no park");
        check(qf::noteGiveUp(book, 7, 2, 6, shape, 11) == 0, "2nd give-up: no park");
        check(qf::noteGiveUp(book, 7, 2, 6, shape, 11) == 11, "3rd give-up, no change: parks until lv 11");
        check(book.count.parked == 1, "census counts the park");
        check(qf::parkCheck(book, 7, 2, 6, 10, false) == qf::Park::Holds, "parked: lv10 alone holds");
        check(qf::parkCheck(book, 7, 2, 5, 10, false) == qf::Park::None, "another mission is not held");
        check(qf::parkCheck(book, 8, 2, 6, 10, false) == qf::Park::None, "another bot is not held");
        check(qf::parkCheck(book, 7, 2, 6, 10, true) == qf::Park::Unpark, "a party with another PC unparks");
        check(qf::parkCheck(book, 7, 2, 6, 10, false) == qf::Park::None, "unpark erased the row");
    }
    {
        qf::Book book;
        qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 11);
        qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 11);
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 2 }, 13) == 0, "trusts changed: count restarts");
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 2 }, 13) == 0, "2nd with the new shape");
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 2 }, 13) == 13, "3rd with the new shape parks");
        check(qf::parkCheck(book, 7, 2, 6, 12, false) == qf::Park::Holds, "lv12 < 13 still holds");
        check(qf::parkCheck(book, 7, 2, 6, 13, false) == qf::Park::Unpark, "levelled to the need: unparks");
    }
    {
        qf::Book book;
        qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 11);
        qf::noteGiveUp(book, 7, 0, 2, qf::Shape{ 10, 1, 3 }, 11);
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 11) == 0, "another mission in between restarts the count");
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 11, 1, 3 }, 11) == 0, "a level up restarts the count");
    }
    {
        qf::Book book;
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 0) == 0, "need 0 ok");
        qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 0);
        check(qf::noteGiveUp(book, 7, 2, 6, qf::Shape{ 10, 1, 3 }, 0) == 11, "no need known: until level + 1");
        qf::forget(book, 7);
        check(qf::parkCheck(book, 7, 2, 6, 10, false) == qf::Park::None, "logout forgets the park");
    }
    {
        qf::Book book;
        for (std::uint32_t id = 1; id <= qf::kBotCap + 20; ++id)
        {
            qf::noteGiveUp(book, id, 2, 6, qf::Shape{ 10, 1, 3 }, 11);
        }
        check(book.bots.size() <= qf::kBotCap, "book stays bounded");
    }

    // Battlefield entry (Save the Children, floor 15). .86: all 5 winners lv 19-26 in a party with 0 trusts; all 18
    // losers lv 10-13 with 1 or 3 trusts, bot parties among them (Rirri, Fezali lv 10). Trusts are not a parameter.
    check(qf::battlefieldEntryNeed(15, false, 0) == 15, "solo (any trusts): the floor");
    check(qf::battlefieldEntryNeed(15, false, 2) == 12, "bot-only party: floor - 3");
    check(qf::battlefieldEntryNeed(15, true, 1) == 0, "a real player in the party: no floor (as before)");
    check(qf::battlefieldEntryNeed(15, true, 0) == 0, "a real player counts even when it is the only other");
    check(qf::battlefieldEntryNeed(0, false, 0) == 0, "no floor known: none");
    check(10 < qf::battlefieldEntryNeed(15, false, 3), "lv10 bot party (Rirri, Fezali): refused");
    check(13 < qf::battlefieldEntryNeed(15, false, 0), "lv13 solo with 3 trusts: refused");
    check(!(12 < qf::battlefieldEntryNeed(15, false, 1)), "lv12 bot party: enters");
    check(qf::battlefieldSkipText("Ivann", "sandoria", 2, "Save the Children", 13, 3, 15, false) ==
              "bots: Ivann skips sandoria 2 battlefield: Save the Children lv 13 with 3 trusts (needs lv 15 or a party)",
          "solo skip line names one level");
    check(qf::battlefieldSkipText("Rirri", "sandoria", 2, "Save the Children", 10, 0, 12, true) ==
              "bots: Rirri skips sandoria 2 battlefield: Save the Children lv 10 with 0 trusts (needs lv 12 or a real player in the party)",
          "bot-party skip line names one level");

    // Census line.
    {
        qf::Census c;
        c.started = 4;
        c.won     = 1;
        c.lost    = 1;
        c.gaveUp  = 2;
        c.skipped = 3;
        c.parked  = 1;
        check(qf::censusText(c) == "quest fights hour: started 4 won 1 lost 1 gave up 2 skipped 3 parked 1", "census text");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
