// CAMPSAFE (CAMP_HOT_BINDING): section 5 of bot_camp_danger.h, checked against the 41.5.92 Carpenters' Landing wipes.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camphot_test.cc -o /tmp/camphot_test && /tmp/camphot_test

#include "bot_camp_danger.h"

#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::campdanger;
constexpr std::int64_t  kMin  = 60'000;
constexpr std::int64_t  kHour = 60 * kMin;
constexpr std::uint32_t kSpot = 132579; // Carpenters' Landing spot 4

constexpr auto at(const int h, const int m) -> std::int64_t
{
    return 1000 * kHour + h * kHour + m * kMin;
}

void wipeMemory()
{
    // Brok 12:23, Krug 13:02, Roroliko 17:00, all on spot 4.
    Book book;
    check(noteWipe(book, kSpot, 2, at(12, 23)), "Brok: the first wipe is new");
    check(!noteWipe(book, kSpot, 2, at(12, 23) + 30'000), "the spread mark of the same wipe is not");
    check(isWipeHot(book, kSpot, at(12, 56)), "12:56, Krug arrives: hot");
    check(!isWipeHot(book, kSpot, at(13, 24)), "one wipe alone: cool after 60 min");
    check(noteWipe(book, kSpot, 2, at(13, 2)), "Krug: the second wipe");
    check(isWipeHot(book, kSpot, at(16, 52)), "16:52, Roroliko: still hot (6 h after the second)");
    check(!isWipeHot(book, kSpot, at(19, 3)), "cool 6 h after the second");
    Book far;
    noteWipe(far, kSpot, 2, at(1, 0));
    noteWipe(far, kSpot, 2, at(9, 1));
    check(!isWipeHot(far, kSpot, at(10, 2)), "wipes over 8 h apart: 60 min each");
    // Rows come back from the table in any order.
    Book back;
    noteWipe(back, kSpot, 2, at(13, 2));
    noteWipe(back, kSpot, 2, at(12, 23));
    check(isWipeHot(back, kSpot, at(16, 52)), "read back newest first: the same answer");
    prune(back, at(16, 0));
    check(isWipeHot(back, kSpot, at(16, 52)), "the hourly prune keeps a wipe that still counts");
    prune(back, at(13, 2) + kWipeLogMs + kMin);
    check(back.empty(), "and drops it after 14 h");
    check(!noteWipe(back, 0, 2, at(1, 0)) && back.empty(), "no spot: nothing kept");
    // Off: note() alone never fills the long log.
    Book off;
    note(off, kSpot, 2, true, at(12, 23));
    check(off[kSpot].wipeLog.empty() && !isWipeHot(off, kSpot, at(12, 24)), "switch off: no long memory");
}

void bound()
{
    const auto now = at(13, 0);
    Book       book;
    noteWipe(book, 4, 2, at(12, 23));       // wiped a party
    note(book, 3, 2, false, at(12, 40));    // two links
    note(book, 3, 2, false, at(12, 50));
    const auto idOf  = [](const std::uint32_t s) { return s; };
    const auto first = [](const std::vector<std::uint32_t>& s) -> std::uint32_t { return s.empty() ? 0 : s.front(); };
    const auto found = [](const std::uint32_t s) { return s != 0; };
    const auto pick  = [&](const std::vector<std::uint32_t>& row, const HotFall fall) { return pickBound(row, fall, book, now, 0U, idOf, first, found); };
    check(pick({ 4, 3, 1 }, HotFall::CoolOnly) == 1, "a cool spot wins");
    check(pick({ 4, 3 }, HotFall::CoolOnly) == 0, "every spot hot: the row is passed over");
    check(pick({ 4, 3 }, HotFall::NotWiped) == 3, "a dry move may take the link-hot spot");
    check(pick({ 4 }, HotFall::NotWiped) == 0, "a dry move never takes the spot that wiped a party (Krug)");
    check(pick({ 4, 3 }, HotFall::Any) == 3, "last resort: the spot that wiped nobody first");
    check(pick({ 4 }, HotFall::Any) == 4, "last resort: even the wiped spot, so a party always has a camp");
    // The cool spots are dry: the filters inside the pick still count.
    const auto dry1 = [&](const std::vector<std::uint32_t>& s) -> std::uint32_t
    {
        for (const auto v : s)
        {
            if (v != 1)
            {
                return v;
            }
        }
        return 0;
    };
    check(pickBound(std::vector<std::uint32_t>{ 1, 4 }, HotFall::NotWiped, book, now, 0U, idOf, dry1, found) == 0, "cool one dry, other wiped: none");

}

// The table pick over rows as pickTableCamp runs it: a row is one spot, free or taken.
struct Row
{
    int           name{};
    std::uint32_t spot{};
    bool          free{};
};

auto campOf(const std::vector<Row>& rows, const HeatAsk ask, const Book& book, const std::int64_t now) -> std::optional<int>
{
    return heatRuns(ask,
                    [&](const HotFall fall, const bool skipFull) -> std::optional<int>
                    {
                        for (const auto& r : rows)
                        {
                            if (!heatRefuses(book, r.spot, now, fall) && (r.free || !skipFull))
                            {
                                return r.name;
                            }
                        }
                        return std::nullopt;
                    });
}

void order()
{
    const auto now = at(13, 0);
    Book       book;
    note(book, 3, 2, false, at(12, 40)); // hot from two links
    note(book, 3, 2, false, at(12, 50));
    noteWipe(book, 4, 2, at(12, 23)); // wiped a party
    const Row coolFull{ 1, 1, false };
    const Row coolFree{ 2, 2, true };
    const Row linkFree{ 3, 3, true };
    const Row wipedFree{ 4, 4, true };
    const auto out = HeatAsk::HeadOut;
    check(campOf({ wipedFree, linkFree, coolFull, coolFree }, out, book, now) == 2, "free and cool first");
    check(campOf({ wipedFree, coolFull, linkFree }, out, book, now) == 3, "H1: a free link-hot camp before a full cool one");
    check(campOf({ wipedFree, coolFull }, out, book, now) == 1, "H1: a full camp before a free one that wiped a party");
    check(campOf({ wipedFree }, out, book, now) == 4, "nothing else at all: the wiped one, never no camp");
    check(campOf({ wipedFree, linkFree }, HeatAsk::Chain, book, now) == 3, "a chained walk keeps a link-hot camp");
    check(!campOf({ wipedFree }, HeatAsk::Chain, book, now), "a chained walk drops a wiped one and picks anew");
    check(!campOf({ wipedFree, linkFree, coolFull }, HeatAsk::Leave, book, now), "leaving a wiped spot: not for a crowd or a link-hot camp");
    check(campOf({ coolFull, coolFree }, HeatAsk::Leave, book, now) == 2, "leaving a wiped spot: a free, cool camp");

    // H2: only a wipe sends a party out of the zone, and not in its first 10 minutes there.
    check(isBoundHot(book, 3, now) && !leavesZone(book, 3, now, 60 * kMin), "links alone: stays in the zone");
    check(leavesZone(book, 4, now, 10 * kMin), "a wiped spot: leaves");
    check(!leavesZone(book, 4, now, 9 * kMin), "just arrived: not yet");
}

void cells()
{
    // Bordok's camp in Inner Horutoto Ruins (252,-47); Isadora's in Gusgen Mines (5,-43).
    const auto id = cellId(192, 252.0f, 0.0f, -47.0f);
    check(isCell(id) && !isCell(kSpot) && !isCell(0x80000001U), "a cell id is not a spot id or a GM mark");
    check(spotText(id) == "cell 240,0,-40" && spotText(kSpot) == "spot 132579", "cell and spot text");
    check(cellId(192, 250.0f, 1.0f, -45.0f) == id && cellId(196, 252.0f, 0.0f, -47.0f) != id, "same cell nearby, another zone not");
    Book       book;
    const auto now = at(10, 40);
    noteWipe(book, cellId(196, 5.0f, -40.0f, -43.0f), 196, at(10, 35));
    check(cellHot(book, 196, 0.0f, -40.0f, -50.0f, now), "a camp 9 yalms away: hot");
    check(!cellHot(book, 196, 5.0f, -60.0f, -43.0f, now), "the floor below: not");
    check(!cellHot(book, 196, 9.0f, -20.0f, 145.0f, now), "Guenievre's camp across the mine: not");
    check(cellHot(book, 196, 24.0f, -40.0f, -43.0f, now) && !cellHot(book, 196, 30.0f, -40.0f, -43.0f, now), "just over the cell's edge: hot; further: not");
    check(!cellHot(book, 195, 5.0f, -40.0f, -43.0f, now) && !cellHot(book, 197, 5.0f, -40.0f, -43.0f, now), "other zones: not");
    check(!cellHot(book, 196, 5.0f, -40.0f, -43.0f, at(11, 36)), "cool after 60 min");
    Book links;
    note(links, id, 192, false, at(10, 30));
    const auto n = note(links, id, 192, false, at(10, 35));
    check(cellHot(links, 192, 252.0f, 0.0f, -47.0f, now) && !cellHot(links, 192, 252.0f, 0.0f, -47.0f, now, HotFall::NotWiped),
          "a link-hot cell is refused only by the cool pass");
    check(hotText("Inner_Horutoto_Ruins", id, n) == "bots: camp spot Inner_Horutoto_Ruins cell 240,0,-40 hot (2 links/adds, 0 wipes in 30 min)", "hot line of a cell");
}

void neighbour()
{
    check(dangerousNeighbour(true, 38, 28, 30.0f), "10 over, 30 yalms: logged");
    check(!dangerousNeighbour(true, 37, 28, 5.0f) && !dangerousNeighbour(false, 80, 28, 5.0f) && !dangerousNeighbour(true, 80, 28, 31.0f),
          "9 over, not aggressive, or 31 yalms: not");
}

} // namespace

auto main() -> int
{
    wipeMemory();
    bound();
    order();
    cells();
    neighbour();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
