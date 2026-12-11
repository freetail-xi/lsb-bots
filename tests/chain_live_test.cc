// progressSeen and chainLive. camp_reach_test.cc calls progressMade and the chain book.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/chain_live_test.cc -o /tmp/chain_live_test && /tmp/chain_live_test

#include "bot_camp_reach.h"

#include <cstdint>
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
    using namespace bots::campreach;

    {
        Progress progress;
        check(!progressSeen(progress, 0) && !progressSeen(progress, 103), "nothing seen yet");
        progress.zones.push_back(103);
        progress.zones.push_back(102);
        check(progressSeen(progress, 103) && progressSeen(progress, 102) && !progressSeen(progress, 104), "a recorded zone is seen, another is not");
        check(!progressSeen(progress, 0), "zone 0 is unseen until it is recorded");
        progress.zones.push_back(0);
        check(progressSeen(progress, 0), "zone 0 is seen once it was recorded");
    }

    // Live until the later of atMs + 5 min and keepToMs. The last millisecond of the 5 min still counts.
    {
        ChainCamp row;
        row.atMs = 1000;
        check(chainLive(row, 1000), "the tick it was noted is live");
        check(chainLive(row, 1000 + kChainMs), "5 min is still live");
        check(!chainLive(row, 1000 + kChainMs + 1), "5 min and 1 ms, with no hold, is dead");
        row.keepToMs = 1000 + kChainMs + kChainAfterHoldMs;
        check(chainLive(row, 1000 + kChainMs + 1), "a landing hold keeps it past the 5 min");
        check(chainLive(row, row.keepToMs), "the hold's last millisecond is live");
        check(!chainLive(row, row.keepToMs + 1), "past the hold is dead");
        row.keepToMs = 0;
        row.atMs     = 0;
        check(chainLive(row, 0), "a row noted at 0 is live at 0");
        check(!chainLive(row, kChainMs + 1), "the same row is dead once 5 min have passed");
        row.atMs = 5000;
        check(chainLive(row, 1000), "a clock behind the note is still inside the 5 min");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
