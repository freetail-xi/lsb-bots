// Standalone corpus for parseKillOrder. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -I. tests/kill_orders_test.cc -o /tmp/kill_orders_test && /tmp/kill_orders_test

#include "bot_kill_order.h"

#include <iostream>
#include <string>
#include <vector>

struct Case
{
    const char* line;
    bool        attack;
    bool        needsName;
    bool        party; // false: Krok is not a party bot
};

// Party bot Krok, unless party is false. "only Krok" is needsName. Chat is attack false.
const Case kCorpus[] = {
    { "Krok got the kill", false, false, true },
    { "Krok stole my kill", false, false, true },
    { "killing it!", false, false, true },
    { "just killing time", false, false, true },
    { "Krok is killing it", false, false, true },
    { "nice kill", false, false, true },
    { "kill time", false, false, true },
    { "let's kill it", true, false, true },
    { "kill", true, false, true },
    { "kill!", true, false, true },
    { "Krok, kill", true, true, true },
    { "Krok kill that", true, true, true },
    { "Krok kill that", false, false, false },
    { "start killing", true, false, true },
    { "keep killing bats", true, false, true },
    { "good, kill the next one", true, false, true },
    { "nice. kill the bat", true, false, true },
    { "kill the bat", true, false, true },
    { "please kill them", true, false, true },
    { "Krok don’t kill it", false, false, true },
    { "don't kill the add", false, false, true },
    { "we're killing it", false, false, true },
    { "that was a fast kill", false, false, true },
    { "Krok, kill that", true, true, true },
    { "Krok, nice kill", false, false, true },
    { "can you kill that", true, false, true },
    { "could you kill it", true, false, true },
    { "plz kill it", true, false, true },
    { "hey kill the bat", true, false, true },
    { "someone kill that", true, false, true },
    { "you got the kill", false, false, true },
    { "can't kill that", false, false, true },
    { "will kill later", false, false, true },
    { "kill it later", false, false, true },
    { "attack the crab later", false, false, true },
    { "Krok!! kill that", true, true, true },
    { "Krok... kill it", true, true, true },
    { "hey Krok, kill that", true, true, true },
    { "ok Krok, kill that", true, true, true },
    { "would kill for a beer", false, false, true },
    { "could kill that solo", false, false, true },
    { "you attack too slow", false, false, true },
    { "will attack when ready", false, false, true },
    { "would you attack the crab", true, false, true },
    { "you kill that one", true, false, true },
    { "attack it this time", true, false, true },
    { "i could kill for some food", false, false, true },
    { "we should kill it", false, false, true },
    { "lets go kill crabs", true, false, true },
    // The vocative is used up by the next sentence that has words. "nice" is that sentence.
    { "Krok, nice. kill", true, false, true },
    // A negated kill/attack sentence keeps a later "get it" from being an order. "get it" and
    // "engage" on their own still are. "attacking" is the same verb form as "killing".
    { "don't attack, I'll get it", false, false, true },
    { "no killing, let me get it", false, false, true },
    { "no killing, get it", false, false, true },
    { "no killing, engage", false, false, true },
    { "never attack, engage", false, false, true },
    { "no killing, kill the bat", true, false, true },
    { "get it", true, false, true },
    { "engage", true, false, true },
    { "start attacking", true, false, true },
    { "keep attacking", true, false, true },
    { "go attacking", true, false, true },
    { "start attacking it", false, false, true },
};

auto expectText(const Case& row) -> const char*
{
    if (!row.attack)
    {
        return "chat";
    }
    return row.needsName ? "attack only Krok" : "attack";
}

auto gotText(const bots::KillOrder& got) -> std::string
{
    if (!got.attack)
    {
        return "chat";
    }
    if (got.needsName)
    {
        return "attack only " + got.name;
    }
    return "attack";
}

int main()
{
    int failed = 0;
    int passed = 0;
    for (const auto& row : kCorpus)
    {
        std::vector<std::string> names;
        if (row.party)
        {
            names.emplace_back("Krok");
        }
        const auto got = bots::parseKillOrder(row.line, names);
        const bool nameOk = !row.needsName ? got.name.empty() : got.name == "Krok";
        const bool ok     = got.attack == row.attack && got.needsName == row.needsName && nameOk;
        if (ok)
        {
            ++passed;
            std::cout << "PASS  " << expectText(row) << "  |  " << row.line << "\n";
        }
        else
        {
            ++failed;
            std::cout << "FAIL  expected " << expectText(row) << "  got " << gotText(got) << "  |  " << row.line << "\n";
        }
    }
    std::cout << passed << " passed, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
