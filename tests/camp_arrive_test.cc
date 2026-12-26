// QUFIM: the party table pick against the window the party will have at camp, and the dry row ban (bot_camp_arrive.h).
// Numbers from 41.5.79 (JOB_EVIDENCE_qufim.txt): Rhuuna avg 23, 4 of 6 arriving, capped at lv24 for two hours at Qufim
// 23-24 (targets 28-30); Yummayammo avg 22, 5 of 6, Qufim 22-22 (targets 26-29), cap lv24.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_arrive_test.cc -o /tmp/camp_arrive_test && /tmp/camp_arrive_test
// -DQUFIM_LEGACY runs the pick checks with the old rule (the whole party's fit only): the red check.

#include "bot_camp_arrive.h"
#include "tests/base_exp_table.h"

#include <iostream>
#include <optional>
#include <vector>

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

using namespace bots;

auto fit(const int level, const int present) -> preywin::Fit
{
    // A real healer (Effie WHM22 arrived with Rhuuna): compOver nullopt.
    return preywin::fitFor(level, present, std::nullopt, testexp::baseExp);
}

// The pick's decision for a row: the whole party's fit admits it (rankScore), then the arriving fit (the new rule).
auto pickKeeps(const preywin::RowPrey& prey, const int level, const int size, const int arriving) -> bool
{
    if (!preywin::preyFits(prey, fit(level, size)))
    {
        return false;
    }
#ifdef QUFIM_LEGACY
    (void)arriving;
    return true;
#else
    const auto there = arriving < size ? std::optional<preywin::Fit>(fit(level, arriving)) : std::nullopt;
    return camparrive::arrivingKeeps(prey, there);
#endif
}

} // namespace

int main()
{
    // kWikiCamps rows 6 (Qufim 22-22) and 7 (Qufim 23-24).
    const auto qufim22 = camparrive::wikiRowPrey(6);
    const auto qufim23 = camparrive::wikiRowPrey(7);
    check(qufim22.families.size() == 2 && qufim23.families.size() == 6, "wikiRowPrey: Qufim rows 6 and 7 from kWikiTargetLevels");

    // The evidence's numbers: 4 at camp, avg 23 -> pulls up to lv24 (short cap avg + 1), targets 28-30 out of reach.
    const auto rhuuna = fit(23, 4);
    check(rhuuna.live.hi == 24, "Rhuuna: 4 here at avg 23 pull up to lv24");
    check(preywin::preyFits(qufim23, fit(23, 6)), "Rhuuna: the whole party (6) admits Qufim 23-24 (why it was picked)");
    check(!preywin::preyFits(qufim23, rhuuna), "Rhuuna: 4 here have no target in Qufim 23-24");
    check(fit(22, 5).live.hi == 24, "Yummayammo: 5 here at avg 22 pull up to lv24");

    // The pick (red with -DQUFIM_LEGACY).
    check(!pickKeeps(qufim23, 23, 6, 4), "pick: Rhuuna (avg 23, 4 of 6 arriving) skips Qufim 23-24");
    check(!pickKeeps(qufim22, 22, 6, 5), "pick: Yummayammo (avg 22, 5 of 6 arriving) skips Qufim 22-22");
    check(pickKeeps(qufim22, 22, 6, 6), "pick: a full party at avg 22 keeps Qufim 22-22");
    check(pickKeeps(qufim23, 23, 6, 6), "pick: a full party at avg 23 keeps Qufim 23-24");
    // A short party still keeps a row with prey in its short window: Valkurm 17-20 (row 4, 22-26) at avg 21 with 4.
    check(pickKeeps(camparrive::wikiRowPrey(4), 21, 6, 4), "pick: 4 arriving at avg 21 keep Valkurm 17-20 (prey 22-25 in reach)");

    // Arrival by zone lines.
    check(camparrive::arrives(0) && camparrive::arrives(1) && !camparrive::arrives(2) && !camparrive::arrives(-1),
          "arrives: same zone or one line; two lines or no road: not");

    // Placeholder spawns (data/zones/*/mobs.yaml `at: [1.000, 1.000, 1.000]`) and the origin are no camp place.
    check(camparrive::placeholderSpawn(1.0f, 1.0f) && camparrive::placeholderSpawn(0.0f, 0.0f) && !camparrive::placeholderSpawn(116.9f, -11.8f) &&
              !camparrive::placeholderSpawn(1.0f, -40.0f),
          "placeholder: 1,1 and 0,0 out; real points kept");

    // Fix round item 1: the fallback pass is checked too; nothing fits the arriving members -> today's pick.
    {
        struct Row
        {
            preywin::RowPrey prey;
            int              id;
        };
        // Rhuuna: Qufim 23-24 (wiki) and an old-table row whose prey is 27-30 (no target for 4 here at 23).
        preywin::RowPrey highOld;
        highOld.families.push_back(preywin::Family{ "Old", 27, 30, false, 4 });
        const std::vector<Row> rows{ { qufim23, 7 }, { highOld, 100 } };
        const auto pickOver = [&](const std::vector<Row>& list, const int arrivingN)
        {
            return camparrive::arrivingFirst(
                [&](const bool arrive) -> std::optional<int>
                {
                    for (const auto& r : list)
                    {
                        if (!preywin::preyFits(r.prey, fit(23, 6)))
                        {
                            continue;
                        }
                        if (arrive && !camparrive::arrivingKeeps(r.prey, arrivingN < 6 ? std::optional<preywin::Fit>(fit(23, arrivingN)) : std::nullopt))
                        {
                            continue;
                        }
                        return r.id;
                    }
                    return std::nullopt;
                });
        };
        preywin::RowPrey lowOld;
        lowOld.families.push_back(preywin::Family{ "Low", 22, 24, false, 4 });
        const std::vector<Row> withLow{ { qufim23, 7 }, { highOld, 100 }, { lowOld, 101 } };
        check(pickOver(withLow, 4) == std::optional<int>(101), "fallback: 4 of 6 arriving skip the wiki row and the high old row, take the low old row");
        check(pickOver(rows, 4) == std::optional<int>(7), "fallback: nothing fits the 4 arriving -> today's pick (the first row)");
        check(pickOver(rows, 6) == std::optional<int>(7), "fallback: 6 arriving -> today's pick");
    }

    // Dry row ban: 3 distinct dry spots in 2 h ban once; older ones fall out of the window.
    camparrive::DryBook book;
    const std::int64_t  min = 60'000;
    auto a = camparrive::noteDrySpot(book, 7, 133, 10, 0);
    auto b = camparrive::noteDrySpot(book, 7, 133, 4, 13 * min);
    auto c = camparrive::noteDrySpot(book, 7, 133, 3, 26 * min);
    check(!a.banned && !b.banned && c.banned && c.count == 3, "ban: Rhuuna's third dry spot (spots 10, 4, 3) bans the row");
    check(book.empty(), "ban: the banned row's history is cleared (one ban line)");
    camparrive::noteDrySpot(book, 7, 133, 10, 0);
    camparrive::noteDrySpot(book, 7, 133, 10, 5 * min);
    const auto same = camparrive::noteDrySpot(book, 7, 133, 10, 10 * min);
    check(!same.banned && same.count == 1, "ban: the same spot dry 3 times counts once");
    book.clear();
    camparrive::noteDrySpot(book, 7, 133, 1, 0);
    camparrive::noteDrySpot(book, 7, 133, 2, 60 * min);
    const auto late = camparrive::noteDrySpot(book, 7, 133, 3, 121 * min);
    check(!late.banned && late.count == 2, "ban: a dry spot older than 2 h does not count");
    const auto other = camparrive::noteDrySpot(book, 8, 133, 1, 121 * min);
    check(!other.banned && other.count == 1, "ban: per party leader");
    // Lead change: leader 7's spots move to 9; the next distinct spot under 9 bans.
    camparrive::takeDryBook(book, 7, 9);
    check(!book.contains(7) && book.contains(9), "lead change: the dry spots move to the new leader");
    const auto moved = camparrive::noteDrySpot(book, 9, 133, 4, 122 * min);
    check(moved.banned && moved.count == 3, "lead change: the new leader's next dry spot bans the row");
    for (std::uint32_t lead = 100; lead < 100 + camparrive::kBookMax + 10; ++lead)
    {
        camparrive::noteDrySpot(book, lead, 1, 1, 0);
    }
    camparrive::noteDrySpot(book, 1, 1, 1, 10 * 60 * min);
    check(book.size() <= 3, "ban: the book is pruned past kBookMax");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
