// Request text -> item phrase, which craft answers, the queue, and whether a trade matches a recipe.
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

    // Paid path: five may wait, and one request per player.
    if (bots::crafter::offerQueue(true, 4, bots::crafter::kQueuePaid).act != bots::crafter::QueueAct::Queue ||
        bots::crafter::offerQueue(true, 4, bots::crafter::kQueuePaid).place != 6)
    {
        failed(failedN, "fifth waiter is 6");
    }
    if (bots::crafter::offerQueue(true, 5, bots::crafter::kQueuePaid).act != bots::crafter::QueueAct::Full)
    {
        failed(failedN, "sixth is full on the paid queue");
    }
    if (bots::crafter::offerQueue(true, 3).act != bots::crafter::QueueAct::Full)
    {
        failed(failedN, "free queue cap stays 3");
    }
    if (!bots::crafter::playerHasRequest(7, 7, {}) || !bots::crafter::playerHasRequest(7, 0, { 3, 7 }) ||
        bots::crafter::playerHasRequest(7, 8, { 1, 2 }) || bots::crafter::playerHasRequest(0, 0, { 0 }))
    {
        failed(failedN, "one request per player");
    }

    // A trade matches only when the stacks sum to the recipe. Short and surplus are named.
    {
        using P = bots::crafter::TradePiece;
        const std::vector<P> recipe = { { 10, 1 }, { 10, 1 }, { 11, 1 } }; // two of 10, one crystal 11
        const auto           exact  = bots::crafter::checkTrade({ { 10, 1 }, { 11, 1 }, { 10, 1 } }, recipe);
        if (!exact.match || !exact.missing.empty() || !exact.extra.empty())
        {
            failed(failedN, "exact trade matches");
        }
        const auto shortOne = bots::crafter::checkTrade({ { 10, 1 } }, recipe);
        if (shortOne.match || shortOne.missing.size() != 2 || shortOne.missing[0].id != 10 || shortOne.missing[0].qty != 1 ||
            shortOne.missing[1].id != 11 || shortOne.missing[1].qty != 1)
        {
            failed(failedN, "missing qty and crystal");
        }
        const auto over = bots::crafter::checkTrade({ { 10, 3 }, { 11, 1 }, { 12, 1 }, { 65535, 50 } }, recipe);
        if (over.match || !over.missing.empty() || over.extra.size() != 3 || over.extra[0].id != 10 || over.extra[0].qty != 1 ||
            over.extra[1].id != 12 || over.extra[2].id != 65535 || over.extra[2].qty != 50)
        {
            failed(failedN, "extra of the recipe, an unknown item, and gil");
        }
        const auto empty = bots::crafter::checkTrade({}, recipe);
        if (empty.match || empty.missing.size() != 2)
        {
            failed(failedN, "empty trade is all missing");
        }
        if (bots::crafter::checkTrade({ { 0, 5 }, { 10, 0 } }, { { 0, 1 } }).match != true)
        {
            failed(failedN, "zero rows are ignored");
        }
        const auto both = bots::crafter::checkTrade({ { 10, 1 }, { 12, 2 } }, recipe);
        if (both.match || both.missing.size() != 2 || both.missing[0].id != 10 || both.missing[1].id != 11 || both.extra.size() != 1 ||
            both.extra[0].id != 12 || both.extra[0].qty != 2)
        {
            failed(failedN, "missing and extra together");
        }
        // A recipe that fits in eight slots is exact or it is declined. A short trade is not a payment.
        if (bots::crafter::offerPays({ { 10, 1 } }, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 2 }, { 11, 1 } }, recipe) != bots::crafter::PayAct::Exact ||
            bots::crafter::offerPays({}, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 3 }, { 11, 1 } }, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 2 }, { 11, 1 }, { 65535, 1 } }, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 1 }, { 99, 1 } }, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 0 }, { 0, 4 } }, recipe) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({ { 10, 1 } }, {}) != bots::crafter::PayAct::Bad ||
            bots::crafter::offerPays({}, {}) != bots::crafter::PayAct::Bad)
        {
            failed(failedN, "exact, empty, over, gil, extra, zero rows, empty owed");
        }
        std::vector<P> nine;
        for (uint16_t id = 1; id <= 9; ++id)
        {
            nine.push_back(P{ id, 1 });
        }
        const std::vector<P> eight(nine.begin(), nine.begin() + 8);
        const std::vector<P> last{ nine.back() };
        if (bots::crafter::tradeSlotCount(nine) != 9 || bots::crafter::offerPays(eight, nine) != bots::crafter::PayAct::Part ||
            bots::crafter::offerPays(last, last) != bots::crafter::PayAct::Exact ||
            bots::crafter::offerPays(eight, last) != bots::crafter::PayAct::Bad)
        {
            failed(failedN, "nine stacks pay in two windows");
        }
    }

    if (bots::crafter::offerQueue(false, 4, bots::crafter::kQueuePaid).act != bots::crafter::QueueAct::Take ||
        bots::crafter::offerQueue(false, 4, bots::crafter::kQueuePaid).place != 1 ||
        bots::crafter::offerQueue(true, 0, bots::crafter::kQueuePaid).act != bots::crafter::QueueAct::Queue ||
        bots::crafter::offerQueue(true, 0, bots::crafter::kQueuePaid).place != 2 ||
        bots::crafter::offerQueue(true, 0, 0).act != bots::crafter::QueueAct::Full ||
        bots::crafter::offerQueue(true, 1, -1).act != bots::crafter::QueueAct::Full)
    {
        failed(failedN, "queue idle, first waiter, and a cap of zero");
    }

    {
        using R = bots::crafter::OwedRow;
        std::vector<R> book;
        bots::crafter::oweAdd(book, 7, 10, 2);
        bots::crafter::oweAdd(book, 7, 10, 1);
        bots::crafter::oweAdd(book, 8, 10, 4);
        bots::crafter::oweAdd(book, 7, 11, 1);
        bots::crafter::oweAdd(book, 0, 10, 5);
        bots::crafter::oweAdd(book, 7, 0, 5);
        if (book.size() != 3 || bots::crafter::owedItemQty(book, 10) != 7 || bots::crafter::owedFor(book, 7).size() != 2)
        {
            failed(failedN, "owed stacks merge per player");
        }
        bots::crafter::oweSub(book, 7, 10, 1);
        bots::crafter::oweSub(book, 8, 10, 4);
        bots::crafter::oweSub(book, 7, 11, 9);
        const auto left = bots::crafter::owedFor(book, 7);
        // Bag holds one crystal and two players are booked for one each: neither offer may take it.
        // Bag holds the kit plus both booked crystals: each player can be offered their own one.
        if (bots::crafter::owedOfferQty(1, 2, 1) != 0 || bots::crafter::owedOfferQty(14, 2, 1) != 1 ||
            bots::crafter::owedOfferQty(0, 1, 1) != 0 || bots::crafter::owedOfferQty(3, 2, 2) != 2)
        {
            failed(failedN, "owed offer leaves the other player's stacks");
        }
        if (bots::crafter::owedItemQty(book, 10) != 2 || !bots::crafter::owedFor(book, 8).empty() || left.size() != 1 || left[0].item != 10 ||
            left[0].qty != 2)
        {
            failed(failedN, "owed stacks shrink and drop at zero");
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
