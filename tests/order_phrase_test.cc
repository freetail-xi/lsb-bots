// The phrase and mob-word helpers behind orderHelpRequest. orders_test.cc calls the request itself.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/order_phrase_test.cc -o /tmp/order_phrase_test && /tmp/order_phrase_test

#include "bot_order_help.h"

#include <iostream>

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
    using namespace bots;

    check(orderHelpWordChar('a') && orderHelpWordChar('7') && orderHelpWordChar('\''), "letters, digits and an apostrophe are word characters");
    check(!orderHelpWordChar(' ') && !orderHelpWordChar('!') && !orderHelpWordChar(0), "a space, a bang and NUL are not");

    // "help me do" is not the start of "help me don't", and "lfh" is not the middle of a word.
    check(!orderHelpPhrase("help me don't", "help me do"), "help me do is not help me don't");
    check(orderHelpPhrase("help me do it", "help me do"), "help me do as its own phrase");
    check(!orderHelpPhrase("xlfhx", "lfh") && orderHelpPhrase("lfh", "lfh") && orderHelpPhrase("say lfh now", "lfh"), "lfh is a whole word");
    check(!orderHelpPhrase("", "lfh") && !orderHelpPhrase("lfh", ""), "a missing phrase, and an empty phrase, is not a hit");

    check(orderHelpMobWord("it") && orderHelpMobWord("mobs") && orderHelpMobWord("plz") && orderHelpMobWord("thanks"), "the current mob, a plural, and a filler");
    check(!orderHelpMobWord("ruby") && !orderHelpMobWord("bats") && !orderHelpMobWord("") && !orderHelpMobWord("IT"), "a hunt name, a plural mob, empty, and capitals are not");

    // Every whole-phrase hit has to be the mob already being fought. A sentence end cuts the tail.
    check(orderHelpOnlyMob("help me kill it", "help me kill"), "help me kill it is the fight");
    check(orderHelpOnlyMob("help me kill", "help me kill"), "nothing after the phrase is the fight");
    check(orderHelpOnlyMob("help me kill it! we need the ruby quest after", "help me kill"), "a sentence end keeps the fight");
    check(!orderHelpOnlyMob("help me kill the bats", "help me kill"), "the bats is a hunt");
    check(!orderHelpOnlyMob("help me kill it's", "help me kill"), "an apostrophe glues the next letters on, so it is not the word it");
    check(!orderHelpOnlyMob("no such phrase", "help me kill"), "the phrase has to be there");
    check(!orderHelpOnlyMob("xhelp me kill it", "help me kill"), "the phrase inside a longer word does not count");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
