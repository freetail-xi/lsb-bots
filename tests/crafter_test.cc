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

    if (failedN != 0)
    {
        std::cerr << failedN << " failed\n";
        return 1;
    }
    std::cout << "ok\n";
    return 0;
}
