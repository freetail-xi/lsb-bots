// S415 R48 item 4: (a) a head-out that ran out with progress chains to the SAME camp (campreach::ChainBook / pickChained);
// (b) the first pull's gather wait runs from the leader's first look at camp, not from the heading (gatherWaitFrom).
// Not part of the xi_map build.
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_chain_gather_test.cc -o /tmp/cc && /tmp/cc

#include "bot_camp_reach.h"
#include "bot_party_gather.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const std::string& what)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS " << what << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL " << what << "\n";
}

constexpr std::int64_t kMin = 60 * 1000;

// The camps a pick may choose from, with what the normal pick's tests say about each now.
struct Camp
{
    std::uint16_t zone;
    std::uint16_t row;
    bool          passes{ true }; // safe, its walk not failed, not dry, in band / prey window
    int           parties{};      // other parties there (the normal pick's rank)
};

// The normal pick's shape (pickTableCamp's rank: fewest parties first). `only`: the chained head-out's ask.
auto pick(const std::vector<Camp>& camps, const std::optional<std::uint16_t> only) -> std::optional<Camp>
{
    std::optional<Camp> best;
    for (const auto& c : camps)
    {
        if ((only && c.zone != *only) || !c.passes)
        {
            continue;
        }
        if (!best || c.parties < best->parties)
        {
            best = c;
        }
    }
    return best;
}

// startHeadOut with PARTY_LOCAL_FIRST: pickChained(same = the only-this-camp ask, fresh = the normal pick).
auto headOut(bots::campreach::ChainBook& book, const std::uint32_t leader, const std::int64_t now, const std::vector<Camp>& camps, int* freshCalls = nullptr)
    -> std::optional<Camp>
{
    std::optional<Camp> got;
    bots::campreach::pickChained(
        book, leader, now,
        [&](const bots::campreach::ChainCamp& c)
        {
            got = pick(camps, c.zone);
            return got.has_value();
        },
        [&]()
        {
            if (freshCalls != nullptr)
            {
                ++*freshCalls;
            }
            got = pick(camps, std::nullopt);
        });
    return got;
}

} // namespace

int main()
{
    using namespace bots::campreach;
    constexpr std::uint16_t outpost = 140, fort = 141, krt = 190;

    // 41.5.29 Kokoliru: head-out to Ghelsba Outpost ran out in West Ronfaure with progress (hops 3 -> 1). Meanwhile Ghelsba
    // Outpost filled up (42 head-outs there), so the normal pick ranks Fort Ghelsba / KRT first.
    const std::vector<Camp> now = { { outpost, kNoRow, true, 5 }, { fort, kNoRow, true, 0 }, { krt, kNoRow, true, 1 } };
    {
        ChainBook book;
        check(headOut(book, 1, 0, now)->zone == fort, "repro: without a chain the re-pick mid-route goes to Fort Ghelsba (a new far walk)");
        book.note(1, outpost, kNoRow, 10 * kMin);
        int fresh = 0;
        const auto got = headOut(book, 1, 10 * kMin + 1000, now, &fresh);
        check(got && got->zone == outpost && fresh == 0, "4a: the ran-out-with-progress head-out chains to the SAME camp (no re-pick)");
        check(headOut(book, 1, 10 * kMin + 2000, now)->zone == fort, "4a: the chain is one-shot (the next run-out notes it again)");
    }
    {
        // The same table row is kept when it had one: another row of the same zone is not asked.
        ChainBook book;
        const std::vector<Camp> rows = { { outpost, 7, true, 0 }, { outpost, 9, true, 0 } };
        book.note(2, outpost, 9, 0);
        const auto c = book.take(2, 1000);
        check(c && c->zone == outpost && c->row == 9, "4a: the chain keeps the table row");
    }
    for (const char* why : { "unsafe after a wipe", "dry", "out of band" })
    {
        ChainBook book;
        auto      changed = now;
        changed[0].passes = false;
        book.note(3, outpost, kNoRow, 0);
        int        fresh = 0;
        const auto got   = headOut(book, 3, 1000, changed, &fresh);
        check(got && got->zone == fort && fresh == 1, std::string("4a: the chained camp became ") + why + ": re-picks (the normal pick)");
        check(!book.take(3, 2000), std::string("4a: ") + why + ": the chain is gone after the re-pick");
    }
    {
        ChainBook book;
        book.note(4, outpost, kNoRow, 0);
        int fresh = 0;
        check(headOut(book, 4, kChainMs + 1, now, &fresh)->zone == fort && fresh == 1, "4a: a chain older than 5 min is not used (the party did something else)");
        check(headOut(book, 5, 0, now)->zone == fort, "4a: another leader's pick is not chained");
    }

    // ---- (b) the gather wait ----
    {
        using namespace bots;
        using namespace std::chrono;
        using TP          = steady_clock::time_point;
        const TP heading  = TP{} + hours(1);
        const TP firstLook = heading + minutes(50); // the 41.5.29 Valkurm -> Ghelsba Outpost walk
        const TP tick      = firstLook + seconds(10);
        const auto waited  = [&](const bool on) { return duration_cast<seconds>(tick - gatherWaitFrom(on, heading, firstLook)); };
        // 6 in the party, the leader and 1 member at camp, 4 still on the road.
        check(gatherStep(true, false, 6, 2, waited(false)) == GatherStep::Late,
              "4b repro: from the heading, a 50-min walk reaches camp Late: pulls at once, 'stops waiting', never 'is gathered'");
        check(gatherStep(true, false, 6, 2, waited(true)) == GatherStep::Wait, "4b: from the first look at camp it waits for the stragglers");
        check(gatherStep(true, false, 6, 3, waited(true)) == GatherStep::Pull, "4b: 3 at camp -> 'is gathered at camp'");
        const TP late = firstLook + minutes(4);
        check(gatherStep(true, false, 6, 2, duration_cast<seconds>(late - gatherWaitFrom(true, heading, firstLook))) == GatherStep::Late,
              "4b: the 4-min bound still holds, now from the first look");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
