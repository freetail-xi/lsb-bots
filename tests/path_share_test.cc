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
    // Bot 8's walk ended: it never asks again. S415 R6: stale is never under starveMs + 1 s (6 s here, the 3 s floor
    // is raised), so bot 9 waits until bot 8 is 6 s old, then runs.
    check(slice.staleAfter() == 6000, "stale time is above the starve wait", std::to_string(slice.staleAfter()));
    check(slice.ask(9, 2, 400, false, true) == FarAsk::Queued, "bot 9 still behind a fresh bot 8");
    check(slice.ask(9, 9, 3000, false, true) == FarAsk::Queued, "bot 8 at 3 s is not stale any more (R6)");
    check(slice.ask(9, 16, 6000, false, true) == FarAsk::Run, "a stale head is dropped");
    check(slice.waiting() == 0, "queue empty after the stale drop and the grant");
    // leave() takes a bot out of line.
    slice.ask(10, 17, 6400, false, true);
    slice.ask(11, 17, 6400, false, true);
    slice.leave(11, 6400);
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

// S415 R6 (2): AWAY_THINK_EVERY=8, so a bot asks every 3.2 s; the shared budget is always spent and another bot asks
// every tick. The head must not be dropped as stale while it waits out the starve rule: it runs, then the other bot.
void farSliceSlowHeadOnBudget()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 2, .staleMs = 3000, .starveMs = 5000 });
    slice.setThinkMs(8 * 400);
    check(slice.staleAfter() == 8 * 400 * 2 + 1000, "stale time is above two think intervals", std::to_string(slice.staleAfter()));
    std::int64_t slowRan  = -1;
    std::int64_t quickRan = -1;
    for (std::uint64_t tick = 0; tick < 100; ++tick)
    {
        const auto ms = static_cast<std::int64_t>(tick) * 400;
        if (tick % 8 == 0 && slowRan < 0 && slice.ask(1, tick, ms, false, false) == FarAsk::Run)
        {
            slowRan = ms;
        }
        if (quickRan < 0 && slice.ask(2, tick, ms, false, false) == FarAsk::Run)
        {
            quickRan = ms;
        }
    }
    check(slowRan >= 5000 && slowRan <= 6400, "slow head on a spent budget runs after the starve wait", std::to_string(slowRan) + " ms");
    check(quickRan > slowRan, "the next bot runs after it", std::to_string(quickRan) + " ms");
    // Without the R6 rule the 3 s floor would drop it: check a head waiting on Budget that stops asking still goes
    // (stale counted from head since + starveMs), so a dead head can not hold the queue forever either.
    FarSlice dead(FarCaps{ .perTick = 1, .perSecond = 2, .staleMs = 3000, .starveMs = 5000 });
    check(dead.ask(5, 1, 0, false, false) == FarAsk::Budget, "dead head: waits on budget");
    check(dead.ask(6, 2, 4000, false, false) == FarAsk::Queued, "behind it");
    check(dead.ask(6, 3, 10900, false, false) == FarAsk::Queued, "still protected inside starve + stale");
    check(dead.ask(6, 4, 11000, false, false) == FarAsk::Budget && dead.waiting() == 1, "dropped at starve + stale, next head waits its own starve");
}

// S415 R6 (1): a plan needing forward, reverse and join completes under a spent budget, with bot_route.cpp's pend
// rule (age from the last grant, never while held in the queue, limit max(10 s, stale)), while 3 other bots wait.
void farSliceThreeSearchPlan()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 2, .staleMs = 3000, .starveMs = 5000 });
    const std::int64_t replanMs = std::max<std::int64_t>(10000, slice.staleAfter());
    int                paid     = 0; // searches the plan has (forward, reverse, join)
    int                runs     = 0; // all far searches the bot ran
    bool               pend     = false;
    std::int64_t       since    = 0;
    std::int64_t       doneAt   = -1;
    std::vector<int>   othersRan(3, 0);
    for (std::uint64_t tick = 1; tick < 400 && doneAt < 0; ++tick)
    {
        const auto ms = static_cast<std::int64_t>(tick) * 400;
        // Other far walkers ask first in the order on every tick.
        for (std::uint32_t other = 10; other < 13; ++other)
        {
            if (slice.ask(other, tick, ms, false, false) == FarAsk::Run)
            {
                ++othersRan[other - 10];
            }
        }
        if (pend && farPendExpired(slice.holds(1), since, ms, replanMs))
        {
            pend = false;
            paid = 0;
        }
        if (!pend)
        {
            pend  = true;
            since = ms;
        }
        if (slice.ask(1, tick, ms, paid > 0, false) == FarAsk::Run)
        {
            ++runs;
            ++paid;
            since = ms;
            if (paid == 3)
            {
                doneAt = ms;
            }
        }
    }
    check(doneAt > 0 && runs == 3, "3-search plan completes under a spent budget, nothing paid twice",
          std::to_string(doneAt) + " ms, " + std::to_string(runs) + " runs");
    bool othersServed = true;
    for (const int n : othersRan)
    {
        othersServed = othersServed && n <= 1;
    }
    check(othersServed, "others wait their turns (at most one each before the plan finishes)");
    check(farPendExpired(false, 0, 10000, 10000) && !farPendExpired(true, 0, 60000, 10000), "pend age: held never expires");
}

// S415 R6 (4): leave frees the head at once; the next bot runs on the same tick if the slice has room.
void farSliceLeaveHead()
{
    FarSlice slice(FarCaps{ .perTick = 1, .perSecond = 100, .staleMs = 3000, .starveMs = 5000 });
    check(slice.ask(1, 1, 0, false, true) == FarAsk::Run, "bot 1 forward");
    check(slice.ask(2, 1, 0, false, true) == FarAsk::Full, "bot 2 queued");
    check(slice.ask(1, 2, 400, true, false) == FarAsk::Budget, "bot 1 reverse pushed to the front, waits on budget");
    check(slice.ask(2, 2, 400, false, true) == FarAsk::Queued, "bot 2 behind bot 1");
    check(slice.holds(1), "bot 1 holds an ask");
    slice.leave(1, 400); // bot 1's walk ended
    check(!slice.holds(1), "bot 1 left");
    check(slice.ask(2, 2, 400, false, true) == FarAsk::Run, "bot 2 runs at once");
    slice.leave(99, 400); // not queued: no effect
    check(slice.waiting() == 0, "queue empty");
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

// S415 R7: a plan in progress keeps its slot (not one of the 8 new plans); only the planner's time bounds it.
void planWindowKeep()
{
    PlanWindow window;
    const std::int64_t limit = 2000000;
    check(window.room(1, 8, limit, false), "new plan: room");
    window.plans = 8;
    check(!window.room(1, 8, limit, false), "8 new plans this tick: no 9th start");
    check(window.room(1, 8, limit, true), "a plan in progress still runs past 8 starts");
    window.spentNs = 2000000;
    check(!window.room(1, 8, limit, true), "...but not past the 2 ms");
    check(window.room(2, 8, limit, true) && window.plans == 0 && window.spentNs == 0, "next tick resets both");
}

// S415 R7: the planner FIFO order: oldest wait first, ties by bot id, every waiter once.
void planFifo()
{
    const auto order = planFirstOrder({ { 5, 3000, 50 }, { 2, 1000, 20 }, { 9, 1000, 10 }, { 4, 2000, 40 } });
    check(order == std::vector<std::size_t>{ 9, 2, 4, 5 }, "oldest first, ties by id");
    check(planFirstOrder({}).empty(), "no waiters");
}

// S415 R7: a tick model. 40 bots each want a 13-slice zone search, think in a fixed rotating order, 8 new plans per
// tick, a slice costs 0.1 ms of a 2 ms window. Old rule (R5/R6): every slice takes one of the 8 plans and the rotated
// order decides who asks first. New rule (R7): waiters think first, oldest first, and a plan in progress does not use
// one of the 8. Under the new rule the first plan finishes in about 13 ticks and they finish in arrival order.
void planFifoModel()
{
    struct Bot
    {
        int           left{ 13 };
        int           slices{};
        std::int64_t  since{};
        std::int64_t  doneTick{ -1 };
    };
    const auto run = [](const bool r7, std::int64_t& firstDone, int& doneBy60, bool& inOrder)
    {
        std::vector<Bot> bots(40);
        for (std::size_t i = 0; i < bots.size(); ++i)
        {
            bots[i].since = static_cast<std::int64_t>(i); // bot i asked at tick i/... (arrival order = index)
        }
        PlanWindow window;
        for (std::uint64_t tick = 1; tick <= 200; ++tick)
        {
            std::vector<std::size_t> order;
            if (r7)
            {
                std::vector<PlanWaiter> waiters;
                for (std::size_t i = 0; i < bots.size(); ++i)
                {
                    if (bots[i].left > 0)
                    {
                        waiters.push_back(PlanWaiter{ i, bots[i].since, static_cast<std::uint32_t>(i) });
                    }
                }
                order = planFirstOrder(waiters);
            }
            else
            {
                const auto start = rotatedStart(bots.size(), tick);
                for (std::size_t k = 0; k < bots.size(); ++k)
                {
                    order.push_back((start + k) % bots.size());
                }
            }
            for (const auto i : order)
            {
                auto& bot = bots[i];
                if (bot.left <= 0)
                {
                    continue;
                }
                const bool continuing = r7 && bot.slices > 0;
                if (!window.room(tick, 8, 2000000, continuing))
                {
                    continue;
                }
                if (!continuing)
                {
                    ++window.plans;
                }
                window.spentNs += 100000;
                ++bot.slices;
                if (--bot.left == 0)
                {
                    bot.doneTick = static_cast<std::int64_t>(tick);
                }
            }
        }
        firstDone = -1;
        doneBy60  = 0;
        inOrder   = true;
        std::int64_t last = 0;
        for (const auto& bot : bots)
        {
            if (bot.doneTick > 0 && (firstDone < 0 || bot.doneTick < firstDone))
            {
                firstDone = bot.doneTick;
            }
            doneBy60 += bot.doneTick > 0 && bot.doneTick <= 60 ? 1 : 0;
            inOrder = inOrder && bot.doneTick >= last;
            last    = bot.doneTick;
        }
    };
    std::int64_t oldFirst = 0;
    std::int64_t newFirst = 0;
    int          oldBy60  = 0;
    int          newBy60  = 0;
    bool         oldOrder = false;
    bool         newOrder = false;
    run(false, oldFirst, oldBy60, oldOrder);
    run(true, newFirst, newBy60, newOrder);
    check(newFirst <= 13, "R7: the oldest plan finishes in 13 ticks", std::to_string(newFirst));
    check(newOrder, "R7: plans finish in arrival order");
    check(newBy60 > oldBy60, "R7 finishes more plans in 60 ticks than the R5/R6 rule",
          std::to_string(newBy60) + " vs " + std::to_string(oldBy60) + " (old first done at tick " + std::to_string(oldFirst) + ")");
}

// S415 R8: the planner's guaranteed share. The first minSlices slices of a tick do not ask the shared budget; after
// them a slice needs budget room or is the one real-player follow. MOVE_PLAN_MS and the new-plan cap bound all of them.
void planGrantShare()
{
    PlanWindow window;
    PlanAsk    spent{ .maxPlans = 8, .limitNs = 2000000, .minSlices = 4, .continuing = true, .budgetRoom = false, .required = false };
    int        reserved = 0;
    for (int i = 0; i < 10; ++i)
    {
        if (window.grant(1, spent) == PlanGrant::Reserved)
        {
            ++reserved;
        }
    }
    check(reserved == 4 && window.slices == 4, "spent budget: exactly 4 reserved slices per tick", std::to_string(reserved));
    check(window.grant(1, spent) == PlanGrant::Budget, "5th slice on a spent budget: Budget (deferred)");
    PlanAsk follow = spent;
    follow.required = true;
    check(window.grant(1, follow) == PlanGrant::Required, "one real-player follow past the spent budget");
    check(window.grant(1, follow) == PlanGrant::Budget, "...only one per tick");
    PlanAsk room = spent;
    room.budgetRoom = true;
    check(window.grant(1, room) == PlanGrant::Shared, "budget room: shared slices after the reserved ones");
    // The planner's own ceiling still binds reserved slices.
    window.spentNs = 2000000;
    check(window.grant(1, room) == PlanGrant::No, "MOVE_PLAN_MS used: no slice, reserved or not");
    // Next tick: the share is back.
    check(window.grant(2, spent) == PlanGrant::Reserved && window.slices == 1 && !window.requiredUsed, "new tick resets the share");
    // New plans still count against MOVE_PLANS_PER_TICK, reserved or not.
    PlanWindow fresh;
    PlanAsk    start{ .maxPlans = 2, .limitNs = 2000000, .minSlices = 4, .continuing = false, .budgetRoom = false, .required = false };
    check(fresh.grant(1, start) == PlanGrant::Reserved && fresh.grant(1, start) == PlanGrant::Reserved, "two new plans");
    check(fresh.grant(1, start) == PlanGrant::No, "third new plan over MOVE_PLANS_PER_TICK 2");
    PlanAsk cont = start;
    cont.continuing = true;
    check(fresh.grant(1, cont) == PlanGrant::Reserved, "a plan in progress still takes a reserved slice");
    // peek does not take the slot.
    PlanWindow peek;
    check(peek.grant(1, spent, true) == PlanGrant::Reserved && peek.slices == 0, "peek answers without taking");
    // minSlices 0 is the R7 rule.
    PlanWindow old;
    PlanAsk    none = spent;
    none.minSlices  = 0;
    check(old.grant(1, none) == PlanGrant::Budget, "MOVE_PLAN_MIN_SLICES 0: a spent budget refuses (R7 rule)");
}

// S415 R8: live-data model. 784 bots, PATH_BUDGET_MS 4 spent by the player-zone bots before any planner ask every tick.
// R7: only the one real-player follow got a slice (~1 per tick). R8: at least minSlices per tick.
void planGrantModel()
{
    const auto run = [](const int minSlices) -> int
    {
        PlanWindow window;
        int        slices = 0;
        for (std::uint64_t tick = 1; tick <= 150; ++tick)
        {
            // 30 asks per tick (waiters that think this tick), one of them a real-player follow.
            for (int ask = 0; ask < 30; ++ask)
            {
                PlanAsk one{ .maxPlans = 8, .limitNs = 2000000, .minSlices = minSlices, .continuing = ask % 3 != 0, .budgetRoom = false, .required = ask == 0 };
                const auto grant = window.grant(tick, one);
                if (grant == PlanGrant::Reserved || grant == PlanGrant::Shared || grant == PlanGrant::Required)
                {
                    ++slices;
                    window.spentNs += 100000; // 0.1 ms per slice
                }
            }
        }
        return slices;
    };
    const int r7 = run(0);
    const int r8 = run(4);
    check(r7 == 150, "R7 rule on a spent budget: 1 slice per tick (150 / minute)", std::to_string(r7));
    check(r8 >= 150 * 4, "R8: at least 4 slices per tick", std::to_string(r8));
}

// S415 R8: the ghost waiter. Only a pending search or the memberPlan gate waits, and only while it keeps asking.
void planWaiterRule()
{
    check(planWaiterLive(true, true, false, 400, 10000), "pending search that asked 0.4 s ago: waiter");
    check(planWaiterLive(true, false, true, 400, 10000), "gate refusal that asked 0.4 s ago: waiter");
    check(!planWaiterLive(true, false, false, 400, 10000), "empty hop list without a search (voyage deck, hold): not a waiter");
    check(!planWaiterLive(true, true, false, 10001, 10000), "a search that stopped asking (fight pause): not live");
    check(!planWaiterLive(false, true, false, 0, 10000), "not stamped: not a waiter");
}

void sliceStats()
{
    SliceStats stats;
    stats.add(50000, 48, 0);
    stats.add(150000, 12, 2);
    check(stats.count == 2 && stats.avgNs() == 100000 && stats.maxNs == 150000 && stats.nodes == 60 && stats.files == 2, "slice stats add");
    const auto held = stats.take();
    check(held.count == 2 && stats.count == 0 && stats.maxNs == 0 && stats.avgNs() == 0, "take resets");

    // S415 R9: per-node phase split.
    SliceStats phases;
    phases.add(200000, 20, 0);
    phases.addPhase(SlicePhase::Pick, 20000);
    phases.addPhase(SlicePhase::Lines, 100000);
    phases.addPhase(SlicePhase::Lines, 60000);
    phases.addPhase(SlicePhase::Warps, -5); // a clock step back is ignored
    check(phases.phaseUsPerNode(SlicePhase::Pick) == 1.0 && phases.phaseUsPerNode(SlicePhase::Lines) == 8.0 &&
              phases.phaseUsPerNode(SlicePhase::Warps) == 0.0 && phases.usPerNode() == 10.0,
          "phase us per node");
    (void)phases.take();
    check(phases.phaseNs[static_cast<std::size_t>(SlicePhase::Lines)] == 0 && phases.usPerNode() == 0.0, "take resets phases");
}

// S415 R9: the reserve stops at PATH_BUDGET_MS + MOVE_PLAN_MS of shared path time (reserveRoom false), and then only
// budget room or the one real-player follow can get a slice. With room it is the R8 rule.
void planReserveCeiling()
{
    PlanWindow window;
    PlanAsk    ask;
    ask.minSlices   = 2;
    ask.budgetRoom  = false;
    ask.reserveRoom = true;
    check(window.grant(1, ask) == PlanGrant::Reserved, "reserve under the ceiling");
    ask.reserveRoom = false;
    check(window.grant(1, ask) == PlanGrant::Budget, "reserve past budget + plan ms refuses");
    ask.required = true;
    check(window.grant(1, ask) == PlanGrant::Required, "real-player follow still passes once");
    check(window.grant(1, ask) == PlanGrant::Budget, "only once");
    ask.required    = false;
    ask.reserveRoom = true;
    check(window.grant(1, ask) == PlanGrant::Budget, "min slices 2 used (the follow counts as a slice)");
    check(window.grant(3, ask) == PlanGrant::Reserved, "a new tick under the ceiling reserves again");
    ask.reserveRoom = false;
    ask.budgetRoom  = true;
    check(window.grant(2, ask) == PlanGrant::Shared, "no reserve, budget room: shared");
}


// S415 R10: the adaptive slice. Extra searches above one a tick run only with extraRoom, up to maxTick a tick and
// perSecond a second; the window lets the bots behind the head run when they ask (a bot asks only on its think).
void farSliceAdaptive()
{
    FarSlice slice(kFarCapsR10);
    slice.setWindow(farWindow(kFarCapsR10.maxTick, 4 * 400));
    check(slice.caps().window == 48, "window: 2 x 6 a tick x 4 think ticks", std::to_string(slice.caps().window));
    check(farWindow(6, 8 * 400) == 64 && farWindow(6, 400) == 12 && farWindow(0, 0) == 2, "window clamps");
    // Tick 1: 8 bots ask once each (as their thinks fall), with room: 6 run (the tick ceiling), 2 wait.
    int ran = 0;
    for (std::uint32_t bot = 1; bot <= 8; ++bot)
    {
        ran += slice.ask(bot, 1, 0, false, true, true) == FarAsk::Run ? 1 : 0;
    }
    check(ran == 6, "with room: 6 searches in one tick", std::to_string(ran));
    // Without room only the base share runs.
    FarSlice noRoom(kFarCapsR10);
    noRoom.setWindow(24);
    int base = 0;
    for (std::uint32_t bot = 1; bot <= 8; ++bot)
    {
        base += noRoom.ask(bot, 1, 0, false, true, false) == FarAsk::Run ? 1 : 0;
    }
    check(base == 1, "no room: one search a tick (the R5 base share)", std::to_string(base));
    // Per second: 15 at most, whatever the ticks.
    FarSlice second(kFarCapsR10);
    second.setWindow(64);
    int inSecond = 0;
    for (std::uint64_t tick = 1; tick <= 3; ++tick)
    {
        for (std::uint32_t bot = 1; bot <= 30; ++bot)
        {
            inSecond += second.ask(bot + static_cast<std::uint32_t>(tick) * 100, tick, static_cast<std::int64_t>(tick) * 300, false, true, true) == FarAsk::Run ? 1 : 0;
        }
    }
    check(inSecond == 15, "15 a second at most", std::to_string(inSecond));
    const auto minute = second.takeMinute();
    check(minute.run == 15 && minute.extra == 12, "minute: run and extra (above one a tick)", std::to_string(minute.run) + " run, " + std::to_string(minute.extra) + " extra");
    // A spent shared budget: extra searches never run, only the head after the starve wait (R5 rule).
    FarSlice spent(kFarCapsR10);
    spent.setWindow(24);
    check(spent.ask(1, 1, 0, false, false, true) == FarAsk::Budget, "spent budget: the head waits");
    check(spent.ask(2, 1, 0, false, false, true) == FarAsk::Queued, "spent budget: the window waits behind the head");
    check(spent.ask(1, 20, 6000, false, false, true) == FarAsk::Run, "starved head runs");
    check(spent.ask(2, 20, 6000, false, false, true) == FarAsk::Full, "no extra search on the starve rule");
}

// S415 R10: the live shape. 150 walkers each ask only on their think (every 4 ticks, staggered by id), each needs
// one search. R5..R9 (head only, 1 a tick, 2 a second): the head is asking on only 1 tick in 4. R10 with room serves
// them all within the minute, in queue order.
void farSliceThinkModel()
{
    const auto run = [](FarSlice slice, const bool room) -> std::pair<int, int>
    {
        std::vector<bool> served(150, false);
        int               done   = 0;
        int               doneAt = -1;
        for (std::uint64_t tick = 1; tick <= 150 && done < 150; ++tick)
        {
            const auto ms = static_cast<std::int64_t>(tick) * 400;
            for (std::uint32_t bot = 0; bot < 150; ++bot)
            {
                if (served[bot] || (bot % 4) != (tick % 4))
                {
                    continue;
                }
                if (slice.ask(bot + 1, tick, ms, false, true, room) == FarAsk::Run)
                {
                    served[bot] = true;
                    ++done;
                    doneAt = static_cast<int>(tick);
                }
            }
        }
        return { done, doneAt };
    };
    FarSlice old(FarCaps{ .perTick = 1, .perSecond = 2, .staleMs = 3000, .starveMs = 5000 });
    old.setThinkMs(4 * 400);
    FarSlice adaptive(kFarCapsR10);
    adaptive.setThinkMs(4 * 400);
    adaptive.setWindow(farWindow(kFarCapsR10.maxTick, 4 * 400));
    const auto [oldDone, oldAt] = run(old, true);
    const auto [newDone, newAt] = run(adaptive, true);
    check(oldDone < 60, "R5..R9 rule: under 60 of 150 served in a minute", std::to_string(oldDone) + " by tick " + std::to_string(oldAt));
    check(newDone == 150 && newAt <= 50, "R10: all 150 served within 50 ticks (20 s) with room", std::to_string(newDone) + " by tick " + std::to_string(newAt));
    // S415 R11: the head-wait bound keeps that throughput.
    FarSlice r11(kFarCapsR11);
    r11.setThinkMs(4 * 400);
    r11.setWindow(farWindow(kFarCapsR11.maxTick, 4 * 400));
    const auto [r11Done, r11At] = run(r11, true);
    check(r11Done == 150 && r11At <= 50, "R11: all 150 served within 50 ticks (20 s) with room", std::to_string(r11Done) + " by tick " + std::to_string(r11At));
}

void farExtraRoomRule()
{
    check(farExtraRoom(true, 1000000, 500000, 4000000, 4000000), "budget on: spent + far under the budget");
    check(!farExtraRoom(true, 3000000, 1000000, 4000000, 4000000), "budget on: spent + far at the budget");
    check(farExtraRoom(false, 9000000, 3000000, 0, 4000000) && !farExtraRoom(false, 0, 4000000, 0, 4000000), "budget off: far time alone");
}

void farCache()
{
    struct R
    {
        int id{};
    };
    FarRouteCache<R> cache(1000, 2);
    const auto       a = farCellKey(5, 100.0f, -3.0f, 200.0f);
    check(a == farCellKey(5, 109.9f, -0.1f, 209.9f), "same cell: same key");
    check(a != farCellKey(5, 110.1f, -3.0f, 200.0f), "next cell flat: other key");
    check(a != farCellKey(5, 100.0f, 2.1f, 200.0f), "another floor (5 yalms): other key");
    check(a != farCellKey(6, 100.0f, -3.0f, 200.0f), "another line: other key");
    check(farCellKey(1, -0.5f, 0.0f, 0.0f) != farCellKey(1, 0.5f, 0.0f, 0.0f), "negative cells floor (no shared cell at 0)");
    check(cache.find(a, 0) == nullptr, "empty: miss");
    check(cache.store(a, R{ 7 }, 0), "store");
    check(cache.find(a, 500) != nullptr && cache.find(a, 500)->id == 7, "hit inside the ttl");
    check(cache.find(a, 1000) == nullptr && cache.size() == 0, "expired: miss and dropped");
    cache.store(1, R{ 1 }, 0);
    cache.store(2, R{ 2 }, 100);
    // S415 R11: a full cache drops its oldest entry instead of refusing the new one.
    check(cache.store(3, R{ 3 }, 500) && cache.size() == 2, "full of live entries: stored (R10 refused)");
    check(cache.find(1, 500) == nullptr && cache.find(2, 500) != nullptr && cache.find(3, 500) != nullptr, "the oldest entry was evicted");
    check(cache.takeEvicted() == 1 && cache.takeEvicted() == 0, "eviction counted once");
    cache.store(2, R{ 22 }, 600); // a refresh makes 2 the newest
    cache.store(4, R{ 4 }, 700);
    check(cache.find(3, 700) == nullptr && cache.find(2, 700) != nullptr && cache.find(2, 700)->id == 22 && cache.find(4, 700) != nullptr,
          "a refreshed entry is the newest: the other one goes");
    check(cache.takeEvicted() == 1, "that store evicted one");
    check(cache.store(5, R{ 5 }, 1650) && cache.size() == 2 && cache.takeEvicted() == 0, "full with an expired entry: it is pruned, no live one evicted");
    check(cache.find(4, 1650) != nullptr && cache.find(5, 1650) != nullptr, "the live entry and the new one are kept");
    cache.prune(10000);
    check(cache.size() == 0, "prune drops every expired entry");
    cache.drop(5);
    check(cache.store(6, R{ 6 }, 10000) && cache.size() == 1, "store after drop");
}

// S415 R11: a long-waiting head is not starved by the window. The head (bot 1, at the front since ms 0) asks once per
// think (every 4 ticks) and last in its tick; 20 window bots ask every tick before it and re-join at the back after each grant. Without
// room, one search a tick: R10 gave every one to the window. With the head-wait bound the head runs within it.
void farSliceHeadWait()
{
    const auto run = [](FarSlice slice) -> std::int64_t
    {
        slice.setThinkMs(4 * 400);
        slice.setWindow(48);
        slice.ask(1, 0, 0, false, false, false); // the head: first in the queue (a spent budget kept it waiting)
        for (std::uint64_t tick = 1; tick <= 100; ++tick)
        {
            const auto ms = static_cast<std::int64_t>(tick) * 400;
            for (std::uint32_t bot = 2; bot <= 21; ++bot)
            {
                slice.ask(bot, tick, ms, false, true, false);
            }
            if (tick % 4 == 0 && slice.ask(1, tick, ms, false, true, false) == FarAsk::Run)
            {
                return ms;
            }
        }
        return -1;
    };
    const auto r10 = run(FarSlice(kFarCapsR10));
    const auto r11 = run(FarSlice(kFarCapsR11));
    check(r10 < 0, "R10: the head starves behind window bots that ask earlier in the tick", std::to_string(r10));
    check(r11 > 0 && r11 <= 2000 + 1600 + 1000, "R11: the head runs within the head-wait bound", std::to_string(r11) + " ms");
    // With room (6 a tick, 15 a second) the per-second cap is what the window uses up; the head still runs in the bound.
    FarSlice   roomy(kFarCapsR11);
    roomy.setThinkMs(4 * 400);
    roomy.setWindow(48);
    roomy.ask(1, 0, 0, false, false, true);
    std::int64_t at = -1;
    for (std::uint64_t tick = 1; tick <= 100 && at < 0; ++tick)
    {
        const auto ms = static_cast<std::int64_t>(tick) * 400;
        for (std::uint32_t bot = 2; bot <= 41; ++bot)
        {
            roomy.ask(bot, tick, ms, false, true, true);
        }
        if (tick % 4 == 0 && roomy.ask(1, tick, ms, false, true, true) == FarAsk::Run)
        {
            at = ms;
        }
    }
    check(at > 0 && at <= 2000 + 1600 + 1000, "R11 with room: the head runs within the bound", std::to_string(at) + " ms");
    const auto minute = roomy.takeMinute();
    check(minute.held > 0 && minute.headWaitMaxMs == at, "minute: window asks held and the head's wait", std::to_string(minute.held) + " held, " + std::to_string(minute.headWaitMaxMs) + " ms");
    // Off (headWaitMs 0) and under the bound nothing changes: a window bot still runs while the head is not asking.
    FarSlice fresh(kFarCapsR11);
    fresh.setThinkMs(4 * 400);
    fresh.setWindow(48);
    check(fresh.ask(1, 1, 0, false, true, false) == FarAsk::Run, "first asker runs");
    fresh.ask(2, 2, 400, false, true, false);
    check(fresh.ask(3, 2, 400, false, true, false) == FarAsk::Full && fresh.ask(4, 3, 800, false, true, false) == FarAsk::Run,
          "under the bound: a window bot behind the head runs when the head is not asking");
}

int main()
{
    farSliceCaps();
    farSliceRoundRobin();
    farSliceQueueAndStale();
    farSliceContinuing();
    farSliceBudget();
    farSliceSlowHeadOnBudget();
    farSliceThreeSearchPlan();
    farSliceLeaveHead();
    farSliceAdaptive();
    farSliceThinkModel();
    farExtraRoomRule();
    farCache();
    farSliceHeadWait();
    planWindow();
    planWindowKeep();
    planFifo();
    planFifoModel();
    rotated();
    planGrantShare();
    planGrantModel();
    planWaiterRule();
    sliceStats();
    planReserveCeiling();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
