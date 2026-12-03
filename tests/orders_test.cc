// Parse-level gate for "help me ..." requests. parse() lives in bot_orders.cpp and needs
// the server, so this checks the predicate that gate uses. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/orders_test.cc -o /tmp/orders_test && /tmp/orders_test

#include "bot_order_help.h"

#include <iostream>
#include <iterator>

struct Case
{
    const char* line;
    bool        request; // true: not the "help me" attack
};

const Case kCorpus[] = {
    { "help me kill it guys", false },
    { "help me kill it quick", false },
    { "help me kill these", false },
    { "help me kill it! we do the quest after", false },
    { "help me kill the bats for the quest", true },
    { "help me", false },
    { "help me!", false },
    { "help me please", false },
    { "help me pull", false },
    { "help me out", false },
    { "help me don't kill it", false },
    { "kill the bat", false },
    { "help me with the quest", true },
    { "help me with the X quest", true },
    { "can you help me with the quest", true },
    { "help with the nm", true },
    { "help me camp", true },
    { "help me camp south gustaberg", true },
    { "help camp here", true },
    { "help me farm", true },
    { "help me farm bees", true },
    { "help farm", true },
    { "help me get to the guild", true },
    { "help me get it", false },
    { "help me find the nm", true },
    { "help me find the guild", true },
    { "help find the zone", true },
    { "help me do the quest", true },
    { "help me kill the bats", true },
    { "help kill it", true },
    { "need help", true },
    { "lfh", true },
    { "looking for help with leeches", true },
    { "someone help me", false },
    { "can anybody help me", false },
    { "someone help me with the quest", true },
    { "anyone help on the leech", true },
    // Review: current-mob pleas stay attacks. A named hunt or quest does not.
    { "help me kill it", false },
    { "help me with this mob", false },
    { "help me i need help", false },
    { "help me, help on this one", false },
    { "lfh2", false },
    { "help me do'", false },
    { "help me don't", false },
    { "help me do'nt", false },
    { "help!", false },
    { "help me with the Ruby quest", true },
    { "help me get to Jeuno", true },
    // Ten more: case, fillers, a quest word, a digit glued on the front, a named "help on".
    { "help me kill this one", false },
    { "help me with it", false },
    { "help me with this mob please", false },
    { "HELP ME KILL IT", false },
    { "help me, i need help now", false },
    { "someone help me kill it", false },
    { "help me with this quest", true },
    { "help me with the nm", true },
    { "help on the leech", true },
    { "2lfh", false },
};

int main()
{
    int failed = 0;
    for (const auto& row : kCorpus)
    {
        const auto got = bots::orderHelpRequest(row.line);
        if (got != row.request)
        {
            std::cerr << "FAIL " << row.line << " expected " << (row.request ? "request" : "not a request") << "\n";
            ++failed;
        }
    }
    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "ok " << std::size(kCorpus) << "\n";
    return 0;
}
