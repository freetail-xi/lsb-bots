// S415 R5: the far zone-line slice, the planner's own-time window and the rotated bot order. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/path_share_test.cc -o /tmp/path_share_test && /tmp/path_share_test

#include "bot_path_share.h"

#include <cstdint>
#include <iostream>
#include <set>
#include <string>
#include <vector>

using namespace bots::pathshare;

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = "")
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

void farSliceCaps()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 2, .staleMs = 3000, .starveMs = 5000 });
    // Tick 1 at 0 ms: bot 1 asks first and runs; bot 2 is next in line but the tick's one search is used.
    check(slice.ask(1, 1, 0, false, true) == FarAsk::Run, "first ask runs");
    check(slice.ask(2, 1, 0, false, true) == FarAsk::Full, "second ask in the same tick: tick slice used");
    // Tick 2 at 400 ms: bot 2 is the head now and runs.
    check(slice.ask(2, 2, 400, false, true) == FarAsk::Run, "head runs on the next tick");
    // Tick 3 at 800 ms: two searches in the last second, bot 3 waits for the second slice.
    check(slice.ask(3, 3, 800, false, true) == FarAsk::Full, "per-second slice used");
    // Tick 4 at 1000 ms: the 0 ms grant left the window.
    check(slice.ask(3, 4, 1000, false, true) == FarAsk::Run, "a grant leaves the second after 1000 ms");
    const auto minute = slice.takeMinute();
    check(minute.run == 3 && minute.deferred == 2, "minute counts", std::to_string(minute.run) + " run, " + std::to_string(minute.deferred) + " deferred");
    const auto again = slice.takeMinute();
    check(again.run == 0 && again.deferred == 0, "minute resets");
}

void farSliceRoundRobin()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 100, .staleMs = 3000, .starveMs = 5000 });
    // Bots 1, 2, 3 ask in that order every tick, in a module order that puts bot 3 first: still served 1, 2, 3.
    std::vector<std::uint32_t> served;
    // Queue them in the order they first asked.
    slice.ask(1, 1, 0, false, true);
    served.push_back(1);
    for (std::uint64_t tick = 2; tick < 8; ++tick)
    {
        const auto ms = static_cast<std::int64_t>(tick) * 400;
        for (const std::uint32_t bot : { 3u, 2u, 1u })
        {
            if (slice.ask(bot, tick, ms, false, true) == FarAsk::Run)
            {
                served.push_back(bot);
            }
        }
    }
    // 1 first (alone), then 3 and 2 queued in their ask order on tick 2 (3 before 2), then 1 again (re-queued), ...
    const std::vector<std::uint32_t> want{ 1, 3, 2, 1, 3, 2, 1 };
    std::string got;
    for (const auto bot : served)
    {
        got += std::to_string(bot) + " ";
    }
    check(served == want, "round robin, one per tick, nobody served twice before the others", got);
}

void farSliceQueueAndStale()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 100, .staleMs = 3000, .starveMs = 5000 });
    check(slice.ask(7, 1, 0, false, true) == FarAsk::Run, "bot 7 runs");
    check(slice.ask(8, 1, 0, false, true) == FarAsk::Full, "bot 8 queued (tick used)");
    check(slice.ask(9, 1, 0, false, true) == FarAsk::Queued, "bot 9 behind bot 8");
    // Bot 8's walk ended: it never asks again. Bot 9 waits until bot 8 is stale (3 s), then runs.
    check(slice.ask(9, 2, 400, false, true) == FarAsk::Queued, "bot 9 still behind a fresh bot 8");
    check(slice.ask(9, 9, 3000, false, true) == FarAsk::Run, "a stale head is dropped");
    check(slice.waiting() == 0, "queue empty after the stale drop and the grant");
    // leave() takes a bot out of line.
    slice.ask(10, 10, 3400, false, true);
    slice.ask(11, 10, 3400, false, true);
    slice.leave(11, 3400);
    check(slice.waiting() == 0, "leave removes the bot");
}

void farSliceContinuing()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 100, .staleMs = 3000, .starveMs = 5000 });
    slice.ask(1, 1, 0, false, true); // runs (bot 1's forward search)
    slice.ask(2, 1, 0, false, true); // queued
    slice.ask(3, 1, 0, false, true); // queued
    // Bot 1's plan needs its reverse search: it goes to the front, so the pending plan does not go stale.
    check(slice.ask(1, 2, 400, true, true) == FarAsk::Run, "a plan that already paid a search goes first");
    check(slice.ask(2, 3, 800, false, true) == FarAsk::Run, "then the queue in order");
}

void farSliceBudget()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 100, .staleMs = 3000, .starveMs = 5000 });
    // The shared budget is spent: the far search is the lowest priority and waits.
    check(slice.ask(1, 1, 0, false, false) == FarAsk::Budget, "spent shared budget: wait");
    check(slice.ask(1, 2, 400, false, false) == FarAsk::Budget, "still waiting");
    check(slice.ask(1, 3, 800, false, true) == FarAsk::Run, "budget room: runs");
    // A head that never sees room runs after starveMs at the head, still inside the caps.
    slice.ask(2, 4, 1000, false, false);
    check(slice.ask(2, 5, 4000, false, false) == FarAsk::Budget, "under starveMs at the head: wait");
    check(slice.ask(2, 6, 6000, false, false) == FarAsk::Run, "starved head runs past a spent budget");
}

void planWindow()
{
    PlanWindow window;
    const std::int64_t limit = 2000000; // 2 ms
    check(window.room(1, 8, limit), "new tick has room");
    window.plans   = 8;
    check(!window.room(1, 8, limit), "8 plans: no room");
    check(window.room(2, 8, limit), "next tick resets");
    window.spentNs = 1500000;
    check(window.room(2, 8, limit), "1.5 ms of planner time: room");
    check(!window.over(400000, limit), "slice at 0.4 ms: not over");
    check(window.over(500000, limit), "slice at 0.5 ms: over (1.5 + 0.5 = 2 ms)");
    window.spentNs = 2000000;
    check(!window.room(2, 8, limit), "2 ms of planner time: no room");
    // Other bots' thinks between plans are not counted: only spentNs is, so a tick with 20 ms of other work still plans.
    check(window.room(3, 8, limit), "another tick: room again");
}

void rotated()
{
    check(rotatedStart(0, 5) == 0, "no bots");
    check(rotatedStart(10, 0) == 0 && rotatedStart(10, 1) == 1 && rotatedStart(10, 12) == 2, "small list moves one per tick");
    // 700 bots: stride 700 / 64 + 1 = 11. Every bot is within 11 of some start within one cycle of 64 ticks.
    const std::size_t count = 700;
    std::set<std::size_t> starts;
    for (std::uint64_t turn = 0; turn < 64; ++turn)
    {
        starts.insert(rotatedStart(count, turn));
    }
    bool covered = true;
    for (std::size_t bot = 0; bot < count; ++bot)
    {
        bool near = false;
        for (const auto start : starts)
        {
            if ((bot + count - start) % count < 11)
            {
                near = true;
                break;
            }
        }
        covered = covered && near;
    }
    check(covered, "every one of 700 bots is in the first 11 of the order once in 64 ticks", std::to_string(starts.size()) + " starts");
    bool inRange = true;
    for (std::uint64_t turn = 0; turn < 2000; ++turn)
    {
        inRange = inRange && rotatedStart(count, turn) < count;
    }
    check(inRange, "start always inside the list");
}

int main()
{
    farSliceCaps();
    farSliceRoundRobin();
    farSliceQueueAndStale();
    farSliceContinuing();
    farSliceBudget();
    planWindow();
    rotated();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
