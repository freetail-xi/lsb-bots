// wantsParty, asksToJoinPlain, and asksToJoin (the make-room flag passed in).
// No server: the setting read stays in bot_party_swap.cpp and calls asksToJoinWith.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/join_words_test.cc -o /tmp/join_words_test && /tmp/join_words_test

#include "bot_join_words.h"

#include <iostream>
#include <iterator>
#include <string_view>

struct Case
{
    const char* line;
    bool        plain;    // wantsParty and asksToJoinPlain
    bool        makeRoom; // asksToJoin while PARTY_MAKE_ROOM is on
};

// "need a WHM" and "room for one more" are recruiting shouts. wantsParty stays false
// when PARTY_MAKE_ROOM is on; asksToJoin is the one that turns them on.
const Case kCorpus[] = {
    { "need a WHM", false, true },
    { "need a whm", false, true },
    { "need whm", false, true },
    { "room for one more", false, true },
    { "got room for a healer", false, true },
    { "invite", true, true },
    { "inv", true, true },
    { "party?", true, true },
    { "lfp", true, true },
    { "lfg", true, true },
    { "can I join", true, true },
    { "need a cure", false, false },
    { "need a war", false, false },
    { "need a WAR", false, true },
    { "broom for sale", false, false },
    { "the party is full", true, true },
    { "hello", false, false },
};

int main()
{
    int failed = 0;
    for (const auto& row : kCorpus)
    {
        const auto plain    = bots::wantsParty(row.line);
        const auto same     = bots::asksToJoinPlain(row.line);
        const auto roomOn   = bots::asksToJoinWith(row.line, true);
        const auto roomOff  = bots::asksToJoinWith(row.line, false);
        if (plain != row.plain || same != row.plain || roomOn != row.makeRoom || roomOff != row.plain)
        {
            std::cerr << "FAIL " << row.line << " wantsParty " << plain << " plain " << same << " make-room " << roomOn << " off " << roomOff << "\n";
            ++failed;
        }
    }
    // The two shouts the review named, with the switch on, are still not wantsParty.
    for (const char* line : { "need a WHM", "room for one more" })
    {
        if (bots::wantsParty(line) || !bots::asksToJoinWith(line, true))
        {
            std::cerr << "FAIL shout " << line << "\n";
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
