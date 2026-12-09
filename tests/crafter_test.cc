// Request text -> item phrase, which craft answers, and the queue of 3.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/crafter_test.cc -o /tmp/grok-crafters-t && /tmp/grok-crafters-t

#include "bot_crafter.h"

#include <array>
#include <iostream>
#include <string>
#include <vector>

namespace
{

auto failed(int& n, const std::string& why) -> void
{
    std::cerr << "FAIL " << why << "\n";
    ++n;
}

} // namespace

int main()
{
    int failedN = 0;

    const auto phrase = [](const char* raw) { return bots::crafter::craftAskPhrase(bots::crafter::foldCraft(raw)); };

    if (phrase("can anyone craft a Bronze Sword") != "bronze sword")
    {
        failed(failedN, "bronze sword phrase");
    }
    if (phrase("need a smith to make bronze swords") != "bronze swords")
    {
        failed(failedN, "plural phrase");
    }
    if (phrase("cook me a sushi") != "sushi")
    {
        failed(failedN, "sushi phrase");
    }
    if (phrase("can you make me an elixir please") != "elixir")
    {
        failed(failedN, "elixir phrase");
    }
    if (phrase("need a bronze sword crafted") != "bronze sword")
    {
        failed(failedN, "crafted participle");
    }
    if (!phrase("hello there").empty() || !phrase("need a cure").empty() || !phrase("need a smith").empty())
    {
        failed(failedN, "not a craft ask");
    }

    const std::vector<std::string> names = { "bronze sword", "sushi", "elixir", "boots" };
    if (bots::crafter::matchCraftName(phrase("can anyone craft a Bronze Sword"), names) != 0)
    {
        failed(failedN, "match bronze sword");
    }
    if (bots::crafter::matchCraftName("bronze swords", names) != 0)
    {
        failed(failedN, "plural stem");
    }
    if (bots::crafter::matchCraftName("the elixir", names) != -1)
    {
        failed(failedN, "article is not stripped by the matcher");
    }
    if (bots::crafter::matchCraftName(phrase("craft the elixir"), names) != 2)
    {
        failed(failedN, "article stripped by the phrase");
    }
    if (bots::crafter::matchCraftName("bronze sword +1", names) != 0)
    {
        failed(failedN, "hq suffix");
    }
    if (bots::crafter::matchCraftName("boots", names) != 3)
    {
        failed(failedN, "exact plural name stays");
    }
    if (bots::crafter::matchCraftName("lightsaber", names) != -1)
    {
        failed(failedN, "unknown item");
    }

    std::array<uint8_t, 8> smith{};
    smith[1] = 6;
    std::array<uint8_t, 8> smithHard{};
    smithHard[1] = 40;
    std::array<uint8_t, 8> cook{};
    cook[7] = 10;
    if (bots::crafter::craftOwner(smith.data()) != 1 || bots::crafter::craftOwner(cook.data()) != 7)
    {
        failed(failedN, "craft owner");
    }

    const std::vector<std::array<uint8_t, 8>> swordOrSushi = { smith, cook };
    if (bots::crafter::pickRecipe(bots::crafter::foldCraft("can anyone craft a bronze sword"), { smith }) != 0)
    {
        failed(failedN, "only smith");
    }
    if (bots::crafter::pickRecipe(bots::crafter::foldCraft("need a smith to make bronze swords"), swordOrSushi) != 0)
    {
        failed(failedN, "named smith");
    }
    if (bots::crafter::pickRecipe(bots::crafter::foldCraft("cook me a sushi"), swordOrSushi) != 1)
    {
        failed(failedN, "named cook");
    }
    // The shout names a smith, but only cooking can make it: the cook still answers.
    if (bots::crafter::pickRecipe(bots::crafter::foldCraft("need a smith to make sushi"), { cook }) != 0)
    {
        failed(failedN, "recipe craft wins");
    }
    if (bots::crafter::pickRecipe(bots::crafter::foldCraft("craft a bronze sword"), { smithHard, smith }) != 1)
    {
        failed(failedN, "easier recipe");
    }
    if (bots::crafter::namedCraft(bots::crafter::foldCraft("need a goldsmith to make a ring")) != 2)
    {
        failed(failedN, "goldsmith before smith");
    }

    if (bots::crafter::offerQueue(false, 0).act != bots::crafter::QueueAct::Take || bots::crafter::offerQueue(false, 0).place != 1)
    {
        failed(failedN, "idle takes");
    }
    if (bots::crafter::offerQueue(true, 0).act != bots::crafter::QueueAct::Queue || bots::crafter::offerQueue(true, 0).place != 2)
    {
        failed(failedN, "first waiter is 2");
    }
    if (bots::crafter::offerQueue(true, 2).place != 4)
    {
        failed(failedN, "third waiter is 4");
    }
    if (bots::crafter::offerQueue(true, 3).act != bots::crafter::QueueAct::Full)
    {
        failed(failedN, "fourth is full");
    }

    if (std::string(bots::crafter::craftArticle("elixir")) != "an" || std::string(bots::crafter::craftArticle("Bronze Sword")) != "a")
    {
        failed(failedN, "article");
    }

    // Grok merge fix round (Claude #3, agy #1, agy #8).
    const auto fold = [](const char* raw) { return bots::crafter::foldCraft(raw); };
    if (!phrase("can make bronze swords").empty() || !phrase("Can make Bronze Swords, send tell").empty() ||
        !phrase("selling bronze swords, can make more").empty() || !phrase("i can make sushi").empty())
    {
        failed(failedN, "advertising is not a request");
    }
    if (bots::crafter::craftIntent(fold("anyone want to make a static?")) || bots::crafter::craftIntent(fold("LFG, anyone making a party for Valkurm?")) ||
        bots::crafter::craftIntent(fold("Can anyone help kill an NM? I made it to camp")))
    {
        failed(failedN, "a bare make is not craft intent");
    }
    if (!bots::crafter::craftIntent(fold("can anyone craft a widget")) || !bots::crafter::craftIntent(fold("need a smith to make a widget")) ||
        !bots::crafter::craftIntent(fold("cook me a widget")) || !bots::crafter::craftIntent(fold("any goldsmith around?")))
    {
        failed(failedN, "craft words are craft intent");
    }
    if (phrase("Can anyone craft a Bronze Sword for me?") != "bronze sword" || phrase("can anyone craft a bronze sword for me please") != "bronze sword" ||
        phrase("could someone make sushi for us") != "sushi")
    {
        failed(failedN, "for me / for us trimmed");
    }

    // agy #11: a makeable row wins over a lower one with a subcraft.
    {
        std::vector<std::array<uint8_t, 8>> rows = { { 0, 20, 0, 0, 0, 0, 0, 0 }, { 0, 30, 0, 0, 0, 0, 0, 0 } };
        rows[0][6] = 5; // Smithing 20 with Alchemy 5
        if (bots::crafter::pickRecipe("need a widget", rows, { false, true }) != 1)
        {
            failed(failedN, "makeable row preferred");
        }
        if (bots::crafter::pickRecipe("need a widget", rows, { false, false }) != 0)
        {
            failed(failedN, "none makeable: lowest row as before");
        }
        if (bots::crafter::pickRecipe("need a widget", rows, { true, true }) != 0)
        {
            failed(failedN, "both makeable: lowest row");
        }
    }

    // agy #4: the offered quantity spread across stacks.
    {
        using V = std::vector<uint32_t>;
        if (bots::crafter::splitTrade(12, V{ 12 }) != V{ 12 } || bots::crafter::splitTrade(24, V{ 3, 12, 12 }) != V{ 3, 12, 9 } ||
            bots::crafter::splitTrade(1, V{ 5, 5 }) != V{ 1 } || bots::crafter::splitTrade(36, V{ 12, 12 }) != V{ 12, 12 } ||
            bots::crafter::splitTrade(0, V{ 4 }) != V{ 1 } || !bots::crafter::splitTrade(3, V{}).empty())
        {
            failed(failedN, "split trade");
        }
        V nine(9, 1);
        if (bots::crafter::splitTrade(9, nine).size() != 8)
        {
            failed(failedN, "eight trade rows at most");
        }
    }

    if (failedN != 0)
    {
        std::cerr << failedN << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
