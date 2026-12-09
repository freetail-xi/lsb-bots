//
// S415 R5: how the route planner, the far zone-line plans and the bot order share one tick. No server types.
// tests/path_share_test.cc compiles this header on its own. bot_route.cpp and bot_module.cpp are the callers.
//

#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <iterator>
#include <list>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots::pathshare
{

// The far zone-line plan's own slice (bot_route.cpp planFarRoute / farPath). A far search is a 2048-node navmesh
// search, the most expensive query a bot makes. It used to take the shared PATH_BUDGET_MS budget first-come in bot
// order, so a far walker early in the order spent the tick and every later route plan ("search queue") waited.
// Now a far search runs only when this slice grants it: at most perTick per module tick and perSecond in any 1000 ms,
// one bot at a time in round-robin order (the head of the queue). Its time is kept out of the shared budget and the
// planner's window, so it can never use their share; it is still the lowest priority: while the shared budget is
// spent it waits, unless the head has waited starveMs (then it runs anyway, still inside the caps).
// S415 R10: the slice is adaptive. perTick searches a tick are the base share (the R5 rule: they need only budget
// room, or the starve wait at the head). Past them, up to maxTick a tick run only while the tick's shared path time
// (PATH_BUDGET_MS spent plus this tick's far time) has room (the caller's extraRoom), always under perSecond in any
// 1000 ms. window: how many bots at the front of the queue may run when they ask. R5..R9 ran only the head, and a
// waiting bot asks only on its think (every AWAY_THINK_EVERY ticks), so the head was often not asking when the slice
// had room: ~40 searches a minute whatever the caps. The order stays FIFO: nobody behind the window runs before the
// window does, and a bot granted a search goes to the back as before. The defaults are the R5..R9 rule exactly.
struct FarCaps
{
    int          perTick{ 1 };
    int          perSecond{ 2 };
    int          maxTick{ 1 };  // S415 R10: hard per-tick ceiling, extra grants above perTick need extraRoom
    int          window{ 1 };   // S415 R10: queue positions that may run (1 = the head only)
    std::int64_t staleMs{ 3000 };  // floor: a queued bot that has not asked for staleAfter() left the queue (walk ended)
    std::int64_t starveMs{ 5000 }; // the head runs past a spent shared budget after this long at the head
    std::int64_t thinkMs{ 400 };   // S415 R6: the slowest bot's think interval (AWAY_THINK_EVERY x 400 ms)
    // S415 R11: once the head has been the head this long (and at least one think interval), only the head may take
    // the next grant: the window waits until it runs. 0 = off (R10: a window bot asking earlier in the tick could take
    // every grant the head would have had, tick after tick).
    std::int64_t headWaitMs{ 0 };
};

// S415 R6: how long a queued bot may go without asking before it counts as gone. Always more than the starve wait
// (a head waiting out starveMs must not be dropped first) and more than two think intervals (a bot that thinks
// every 3.2 s asks only that often), whatever the floor says.
inline constexpr std::int64_t kStaleOverMs = 1000;

inline auto farStaleMs(const FarCaps& caps) -> std::int64_t
{
    return std::max({ caps.staleMs, caps.starveMs + kStaleOverMs, caps.thinkMs * 2 + kStaleOverMs });
}

// S415 R6: a far plan's pending searches (bot_route.cpp farPend) are thrown away and the plan starts again only when
// the bot does not hold an ask in the slice's queue (a queued wait never counts) and its last granted search (or
// the plan's start, before any grant) is older than replanMs. Queue time can never cost a paid search.
inline auto farPendExpired(const bool heldInQueue, const std::int64_t sinceMs, const std::int64_t nowMs, const std::int64_t replanMs) -> bool
{
    return !heldInQueue && nowMs - sinceMs >= replanMs;
}

enum class FarAsk : std::uint8_t
{
    Run,    // run one far search now
    Queued, // another bot is ahead in the queue
    Full,   // this tick's or this second's slice is used
    Budget, // the shared budget is spent (lowest priority)
};

class FarSlice
{
public:
    explicit FarSlice(const FarCaps caps = {})
    : caps_(caps)
    {
    }

    // One ask per bot per far search. tickId changes every module tick; nowMs is the tick's clock.
    // continuing: the bot holds a plan with a search already paid (farPend). It goes to the front of the queue,
    // so a plan's forward / reverse / join searches run on consecutive turns and the pending plan never goes stale.
    // budgetRoom: the shared PATH_BUDGET_MS budget is not spent (always true while it is off).
    // S415 R10: extraRoom: the tick's shared path time (PATH_BUDGET_MS spent plus far time this tick) has room for
    // one more search above the base share (perTick). False keeps the R5..R9 rule.
    auto ask(const std::uint32_t bot, const std::uint64_t tickId, const std::int64_t nowMs, const bool continuing, const bool budgetRoom,
             const bool extraRoom = false) -> FarAsk
    {
        roll(tickId, nowMs);
        if (const auto it = asked_.find(bot); it == asked_.end())
        {
            asked_.emplace(bot, Entry{ nowMs, false });
            if (continuing)
            {
                queue_.push_front(bot);
            }
            else
            {
                queue_.push_back(bot);
            }
        }
        else
        {
            it->second.lastAsk = nowMs;
        }
        dropStale(bot, nowMs);
        const auto at     = position(bot);
        const auto answer = decide(at, nowMs, budgetRoom, extraRoom);
        if (const auto it = asked_.find(bot); it != asked_.end())
        {
            it->second.budget = answer == FarAsk::Budget;
        }
        if (answer == FarAsk::Run)
        {
            if (usedTick_ >= caps_.perTick)
            {
                ++minuteExtra_;
            }
            if (at > 0)
            {
                ++minuteBehind_;
            }
            else
            {
                minuteHeadWait_ = std::max(minuteHeadWait_, nowMs - headSince_);
            }
            ++usedTick_;
            grants_.push_back(nowMs);
            ++minuteRun_;
            asked_.erase(bot);
            queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(at));
            noteHead(nowMs);
        }
        else
        {
            ++minuteDeferred_;
        }
        return answer;
    }

    // S415 R6: the think interval of the slowest bot (AWAY_THINK_EVERY x tick), read each tick by the caller.
    void setThinkMs(const std::int64_t thinkMs)
    {
        caps_.thinkMs = thinkMs;
    }

    // S415 R10: queue positions that may run (the caller sets maxTick x think ticks, so the bots in the window ask
    // about maxTick times a tick between them). At least 1.
    void setWindow(const int window)
    {
        caps_.window = std::max(1, window);
    }

    [[nodiscard]] auto caps() const -> const FarCaps&
    {
        return caps_;
    }

    [[nodiscard]] auto staleAfter() const -> std::int64_t
    {
        return farStaleMs(caps_);
    }

    // S415 R6: the bot holds an ask in the queue (it is waiting for a far search, not yet granted).
    [[nodiscard]] auto holds(const std::uint32_t bot) const -> bool
    {
        return asked_.contains(bot);
    }

    // The bot no longer wants a far search (its walk ended or moved on). Called by bot_route.cpp (S415 R6) when a
    // walk ends, fails or resets its far state, and when a plan's pending searches are dropped; a stale entry is
    // dropped anyway.
    void leave(const std::uint32_t bot, const std::int64_t nowMs)
    {
        if (asked_.erase(bot) == 0)
        {
            return;
        }
        for (auto it = queue_.begin(); it != queue_.end(); ++it)
        {
            if (*it == bot)
            {
                queue_.erase(it);
                break;
            }
        }
        noteHead(nowMs);
    }

    struct Minute
    {
        std::int64_t run{};
        std::int64_t deferred{};
        std::int64_t extra{};  // S415 R10: runs above the base share (perTick) this minute
        std::int64_t behind{}; // S415 R10: runs by a bot behind the head (inside the window)
        std::int64_t held{};   // S415 R11: window asks turned away because the head had waited past headWaitMs
        std::int64_t headWaitMaxMs{}; // S415 R11: the longest a granted head had been the head
    };

    auto takeMinute() -> Minute
    {
        const Minute held{ minuteRun_, minuteDeferred_, minuteExtra_, minuteBehind_, minuteHeld_, minuteHeadWait_ };
        minuteRun_      = 0;
        minuteDeferred_ = 0;
        minuteExtra_    = 0;
        minuteBehind_   = 0;
        minuteHeld_     = 0;
        minuteHeadWait_ = 0;
        return held;
    }

    [[nodiscard]] auto waiting() const -> std::size_t
    {
        return queue_.size();
    }

private:
    void roll(const std::uint64_t tickId, const std::int64_t nowMs)
    {
        if (tickId != tickId_)
        {
            tickId_   = tickId;
            usedTick_ = 0;
        }
        while (!grants_.empty() && nowMs - grants_.front() >= 1000)
        {
            grants_.pop_front();
        }
    }

    void noteHead(const std::int64_t nowMs)
    {
        const std::uint32_t front = queue_.empty() ? 0 : queue_.front();
        if (front != head_)
        {
            head_      = front;
            headSince_ = nowMs;
        }
    }

    // S415 R10: the bot's place in the queue (queue_.size() when it is not queued).
    [[nodiscard]] auto position(const std::uint32_t bot) const -> std::size_t
    {
        const auto limit = std::min(queue_.size(), static_cast<std::size_t>(std::max(1, caps_.window)));
        for (std::size_t i = 0; i < limit; ++i)
        {
            if (queue_[i] == bot)
            {
                return i;
            }
        }
        return queue_.size();
    }

    // A queued bot is stale when it has not asked for staleAfter(). S415 R6: the time a head spends waiting out the
    // starve rule on a spent budget never counts: its staleness is measured from max(last ask, head since + starveMs).
    // S415 R10: every bot inside the window is checked (any of them may run), not only the head; the asking bot never.
    void dropStale(const std::uint32_t asking, const std::int64_t nowMs)
    {
        const auto staleMs = staleAfter();
        noteHead(nowMs);
        std::size_t i = 0;
        while (i < queue_.size() && i < static_cast<std::size_t>(std::max(1, caps_.window)))
        {
            const auto id = queue_[i];
            if (id == asking)
            {
                ++i;
                continue;
            }
            const auto it = asked_.find(id);
            if (it != asked_.end())
            {
                const bool head = i == 0;
                const auto from = head && it->second.budget ? std::max(it->second.lastAsk, headSince_ + caps_.starveMs) : it->second.lastAsk;
                if (nowMs - from < staleMs)
                {
                    ++i;
                    continue;
                }
                asked_.erase(it);
            }
            queue_.erase(queue_.begin() + static_cast<std::ptrdiff_t>(i));
            if (i == 0)
            {
                noteHead(nowMs);
            }
        }
        noteHead(nowMs);
    }

    // S415 R11: the head has waited past the head-wait threshold, so the rest of the window holds off until it runs.
    [[nodiscard]] auto headHeld(const std::int64_t nowMs) const -> bool
    {
        return caps_.headWaitMs > 0 && !queue_.empty() && nowMs - headSince_ >= std::max(caps_.headWaitMs, caps_.thinkMs);
    }

    auto decide(const std::size_t at, const std::int64_t nowMs, const bool budgetRoom, const bool extraRoom) -> FarAsk
    {
        if (at >= queue_.size() || at >= static_cast<std::size_t>(std::max(1, caps_.window)))
        {
            return FarAsk::Queued;
        }
        if (at != 0 && headHeld(nowMs))
        {
            ++minuteHeld_;
            return FarAsk::Queued;
        }
        const int ceiling = std::max(caps_.perTick, caps_.maxTick);
        if (usedTick_ >= ceiling || static_cast<int>(grants_.size()) >= caps_.perSecond)
        {
            return FarAsk::Full;
        }
        // Above the base share: only while the tick's shared path time has room (never on the starve rule).
        if (usedTick_ >= caps_.perTick && !(extraRoom && budgetRoom))
        {
            return FarAsk::Full;
        }
        if (!budgetRoom)
        {
            // Lowest priority. Only the head waits out the starve rule; the rest of the window waits behind it.
            if (at != 0)
            {
                return FarAsk::Queued;
            }
            if (nowMs - headSince_ < caps_.starveMs)
            {
                return FarAsk::Budget;
            }
        }
        return FarAsk::Run;
    }

    struct Entry
    {
        std::int64_t lastAsk{};
        bool         budget{}; // its last answer was Budget (waiting out the starve rule at the head)
    };

    FarCaps                                     caps_;
    std::deque<std::uint32_t>                   queue_;
    std::unordered_map<std::uint32_t, Entry>    asked_;
    std::deque<std::int64_t>                    grants_;
    std::uint64_t                               tickId_{};
    int                                         usedTick_{};
    std::uint32_t                               head_{};
    std::int64_t                                headSince_{};
    std::int64_t                                minuteRun_{};
    std::int64_t                                minuteDeferred_{};
    std::int64_t                                minuteExtra_{};
    std::int64_t                                minuteBehind_{};
    std::int64_t                                minuteHeld_{};
    std::int64_t                                minuteHeadWait_{};
};

// S415 R10: the far slice's production caps and window. One search a tick is the base share (R5); up to 6 a tick and
// 15 in any second while the tick's shared path time has room. The window is 2 x maxTick x the think interval in
// ticks (at most 64): a waiting bot asks once per think, and bots that joined the queue on the same tick share a
// think phase, so twice the bare need keeps about maxTick askers in the window on any tick.
inline constexpr FarCaps kFarCapsR10{ .perTick = 1, .perSecond = 15, .maxTick = 6, .window = 12 };

// S415 R11: R10 plus the head-wait bound. After 2 s at the head (or one think interval, if longer) only the head may
// take the next grant. The head then runs on its next ask that the caps allow: with budget room within about
// max(2 s, think) + think + 1 s (the per-second cap draining), and on a spent budget by the R5 starve rule as before.
inline constexpr FarCaps kFarCapsR11{ .perTick = 1, .perSecond = 15, .maxTick = 6, .window = 12, .headWaitMs = 2000 };

inline auto farWindow(const int maxTick, const std::int64_t thinkMs, const std::int64_t tickMs = 400) -> int
{
    const auto thinkTicks = std::max<std::int64_t>(1, (thinkMs + tickMs - 1) / std::max<std::int64_t>(1, tickMs));
    return static_cast<int>(std::clamp<std::int64_t>(2 * static_cast<std::int64_t>(std::max(1, maxTick)) * thinkTicks, 1, 64));
}

// S415 R10: extra far searches need room in the tick's shared path time. Budget on: PATH_BUDGET_MS spent (navmesh +
// planner, the shared spentNs) plus this tick's far time is under the budget. Budget off: the far time alone is under
// offLimitNs (there is no shared budget to measure against).
inline auto farExtraRoom(const bool budgetOn, const std::int64_t sharedSpentNs, const std::int64_t farTickNs, const std::int64_t limitNs,
                         const std::int64_t offLimitNs) -> bool
{
    if (!budgetOn)
    {
        return farTickNs < offLimitNs;
    }
    return sharedSpentNs + farTickNs < limitNs;
}

// S415 R10: a successful (Full) far route kept per zone line and coarse start cell, so later walkers on the same line
// from the same place reuse it instead of a new 2048-node search. The key packs the line and a cell of cellXZ yalms
// flat and cellY yalms high. Entries expire after ttlMs and the cache holds at most cap of them.
inline constexpr float        kFarCellXZ   = 10.0f;
inline constexpr float        kFarCellY    = 5.0f;
inline constexpr std::int64_t kFarCacheTtl = 30LL * 60 * 1000;
inline constexpr std::size_t  kFarCacheCap = 8192;

inline auto farCellKey(const std::uint32_t line, const float x, const float y, const float z) -> std::uint64_t
{
    const auto cell = [](const float v, const float size) -> std::uint64_t
    {
        if (!std::isfinite(v))
        {
            return 0;
        }
        const auto c = static_cast<std::int64_t>(std::floor(std::clamp(v / size, -32768.0f, 32767.0f)));
        return static_cast<std::uint64_t>(static_cast<std::uint16_t>(static_cast<std::int16_t>(std::clamp<std::int64_t>(c, -32768, 32767))));
    };
    return (static_cast<std::uint64_t>(line & 0xFFFFu) << 48) | (cell(x, kFarCellXZ) << 32) | (cell(z, kFarCellXZ) << 16) | cell(y, kFarCellY);
}

// S415 R11: a full cache drops its oldest entry (by store time) for the new one instead of refusing it. order_ keeps
// the keys oldest first; a refreshed key moves to the back.
template <class Route>
class FarRouteCache
{
public:
    explicit FarRouteCache(const std::int64_t ttlMs = kFarCacheTtl, const std::size_t cap = kFarCacheCap)
    : ttlMs_(ttlMs)
    , cap_(std::max<std::size_t>(1, cap))
    {
    }

    // The route for this key, or nullptr (none, or expired: an expired entry is dropped).
    auto find(const std::uint64_t key, const std::int64_t nowMs) -> const Route*
    {
        const auto it = rows_.find(key);
        if (it == rows_.end())
        {
            return nullptr;
        }
        if (nowMs - it->second.storedMs >= ttlMs_)
        {
            erase(it);
            return nullptr;
        }
        return &it->second.route;
    }

    // Keep (or refresh) a route. When the cache is full of live entries the oldest one is dropped (counted in
    // evicted()). Always true (R10 returned false when full).
    auto store(const std::uint64_t key, Route route, const std::int64_t nowMs) -> bool
    {
        if (const auto it = rows_.find(key); it != rows_.end())
        {
            it->second.route    = std::move(route);
            it->second.storedMs = nowMs;
            order_.splice(order_.end(), order_, it->second.at);
            return true;
        }
        if (rows_.size() >= cap_)
        {
            prune(nowMs);
        }
        while (rows_.size() >= cap_ && !order_.empty())
        {
            erase(rows_.find(order_.front()));
            ++evicted_;
        }
        order_.push_back(key);
        rows_.emplace(key, Entry{ std::move(route), nowMs, std::prev(order_.end()) });
        return true;
    }

    void drop(const std::uint64_t key)
    {
        if (const auto it = rows_.find(key); it != rows_.end())
        {
            erase(it);
        }
    }

    // Entries are stored in time order (a refresh moves to the back), so the expired ones are at the front.
    void prune(const std::int64_t nowMs)
    {
        while (!order_.empty())
        {
            const auto it = rows_.find(order_.front());
            if (nowMs - it->second.storedMs < ttlMs_)
            {
                break;
            }
            erase(it);
        }
    }

    [[nodiscard]] auto size() const -> std::size_t
    {
        return rows_.size();
    }

    // S415 R11: live entries dropped to make room since the last takeEvicted().
    auto takeEvicted() -> std::int64_t
    {
        return std::exchange(evicted_, 0);
    }

private:
    struct Entry
    {
        Route                                   route;
        std::int64_t                            storedMs{};
        std::list<std::uint64_t>::iterator      at;
    };

    void erase(const typename std::unordered_map<std::uint64_t, Entry>::iterator it)
    {
        order_.erase(it->second.at);
        rows_.erase(it);
    }

    std::int64_t                               ttlMs_;
    std::size_t                                cap_;
    std::unordered_map<std::uint64_t, Entry>   rows_;
    std::list<std::uint64_t>                   order_;
    std::int64_t                               evicted_{};
};

// The route planner's per-tick cap (MOVE_PLANS_PER_TICK plans, MOVE_PLAN_MS of search). Before R5 the milliseconds
// were a wall-clock window opened by the tick's first plan: every other bot's think between two plans (a far search
// of several ms above all) closed it, and the bots later in the order never got a slot. Now only the planner's own
// search time is counted.
// S415 R8: how a planner slice was granted (PlanWindow::grant).
enum class PlanGrant : std::uint8_t
{
    No,       // MOVE_PLANS_PER_TICK new plans started, or MOVE_PLAN_MS of planner time used this tick
    Budget,   // the shared PATH_BUDGET_MS budget is spent and the tick's reserved slices are used
    Reserved, // one of the tick's first MOVE_PLAN_MIN_SLICES slices: the shared budget is not asked, before or during it
    Shared,   // the shared budget had room; the slice stops when the shared budget is spent
    Required, // a real player's follow past a spent budget (one per tick)
};

// S415 R8: what a slice ask needs to know besides the tick.
struct PlanAsk
{
    int          maxPlans{ 8 };      // MOVE_PLANS_PER_TICK (new plans only)
    std::int64_t limitNs{ 2000000 }; // MOVE_PLAN_MS: the planner's own time ceiling, always applies
    int          minSlices{ 8 };     // MOVE_PLAN_MIN_SLICES: slices per tick that do not depend on the shared budget
    bool         continuing{};       // the search already had a slice (S415 R7: not a new plan)
    bool         budgetRoom{ true }; // the shared PATH_BUDGET_MS budget is not spent (true while it is off)
    bool         required{};         // a real player's follow
    // S415 R9: the reserve's own ceiling. False once the tick's shared path time (navmesh + planner) has reached
    // PATH_BUDGET_MS + MOVE_PLAN_MS, so reserved slices can never take the tick past that total (true while the budget
    // is off). Live R8: MOVE_PLAN_MIN_SLICES 8 let the planner spend 8.6 ms on top of a spent 4 ms budget every tick.
    bool         reserveRoom{ true };
};

struct PlanWindow
{
    std::uint64_t tickId{};
    int           plans{};
    std::int64_t  spentNs{};
    int           slices{};       // S415 R8: slices granted this tick (new and continuing)
    bool          requiredUsed{}; // S415 R8: this tick's one real-player follow past a spent budget is used

    // A new tick resets the window. True: a search slice may run (the caller then counts a new plan).
    // S415 R7: continuing: the search already had a slice (a plan in progress). It keeps its slot until done: only
    // the planner's own time (limitNs) bounds it, not the MOVE_PLANS_PER_TICK count of plans started this tick.
    // Before R7 every slice of an unfinished search took one of the 8 "plans", so 8 slices of 48 zones were the
    // whole tick's capacity (the 2 ms was rarely reached) and a half-done plan competed with every new one.
    auto room(const std::uint64_t tick, const int maxPlans, const std::int64_t limitNs, const bool continuing = false) -> bool
    {
        if (tick != tickId)
        {
            tickId       = tick;
            plans        = 0;
            spentNs      = 0;
            slices       = 0;
            requiredUsed = false;
        }
        if (spentNs >= limitNs)
        {
            return false;
        }
        return continuing || plans < maxPlans;
    }

    // S415 R8: the slot rule with the planner's guaranteed share. Live data (784 bots, PATH_BUDGET_MS 4): the bots in
    // a real player's zone think first and spent the shared budget every tick, so the planner, which asked the same
    // budget, got about one slice per tick (mostly the one real-player follow allowed past it), whatever MOVE_PLAN_MS
    // was. Now the first minSlices slices of each tick do not ask the shared budget at all (Reserved); after them a
    // slice needs budget room (Shared), or is the tick's one real-player follow (Required). MOVE_PLAN_MS (limitNs)
    // and MOVE_PLANS_PER_TICK (new plans) bound every slice, so the planner's tick cost is still at most MOVE_PLAN_MS
    // plus one node step. peek: answer without taking the slot (the memberPlan gate).
    auto grant(const std::uint64_t tick, const PlanAsk& ask, const bool peek = false) -> PlanGrant
    {
        if (!room(tick, ask.maxPlans, ask.limitNs, ask.continuing))
        {
            return PlanGrant::No;
        }
        PlanGrant answer = PlanGrant::Budget;
        if (slices < ask.minSlices && ask.reserveRoom)
        {
            answer = PlanGrant::Reserved;
        }
        else if (ask.budgetRoom)
        {
            answer = PlanGrant::Shared;
        }
        else if (ask.required && !requiredUsed)
        {
            answer = PlanGrant::Required;
        }
        if (peek || answer == PlanGrant::Budget)
        {
            return answer;
        }
        if (answer == PlanGrant::Required)
        {
            requiredUsed = true;
        }
        ++slices;
        if (!ask.continuing)
        {
            ++plans;
        }
        return answer;
    }

    // A search slice in progress: openNs is its own time so far.
    [[nodiscard]] auto over(const std::int64_t openNs, const std::int64_t limitNs) const -> bool
    {
        return spentNs + openNs >= limitNs;
    }
};

// S415 R8: a walk counts as a planner waiter (FIFO order, "queued" / "in progress" / "oldest waiter" on the minute
// line) only while it has a search to run, or stands at the memberPlan gate refused a slot, AND it asked the planner
// within liveMs. Before R8 an empty hop list counted as waiting and the age ran from the last routeToZone call, so a
// walk whose search was dropped (the voyage deck) or that never got back to the planner (a fight pause refreshes
// routeTick) aged on the minute line for good.
inline auto planWaiterLive(const bool stamped, const bool hasSearch, const bool atGate, const std::int64_t sinceAskMs, const std::int64_t liveMs) -> bool
{
    return stamped && (hasSearch || atGate) && sinceAskMs >= 0 && sinceAskMs <= liveMs;
}

// S415 R9: where a slice's time goes, per settled node (bot_route.cpp resumeSearch). Pick: the scan for the cheapest
// open node. Load: a zone's first file read and the door type reads (citizen / shop trips). Warps, Rides, Services:
// considerWarps / considerRides / considerServices. Lines: the zone-line loops and relaxLine.
enum class SlicePhase : std::uint8_t
{
    Pick = 0,
    Load,
    Warps,
    Rides,
    Services,
    Lines,
    Count,
};

// S415 R8: what the planner's slices cost this minute (bot_route.cpp resumeSearch).
struct SliceStats
{
    static constexpr std::size_t kPhases = static_cast<std::size_t>(SlicePhase::Count);

    std::int64_t count{};
    std::int64_t totalNs{};
    std::int64_t maxNs{};
    std::int64_t nodes{}; // zone nodes settled
    std::int64_t files{}; // zone files read (first load of a zone in this process)
    std::array<std::int64_t, kPhases> phaseNs{}; // S415 R9

    void addPhase(const SlicePhase phase, const std::int64_t ns)
    {
        const auto at = static_cast<std::size_t>(phase);
        if (at < kPhases && ns > 0)
        {
            phaseNs[at] += ns;
        }
    }

    // S415 R9: average microseconds of this phase per settled node (0 when no node settled).
    [[nodiscard]] auto phaseUsPerNode(const SlicePhase phase) const -> double
    {
        const auto at = static_cast<std::size_t>(phase);
        if (at >= kPhases || nodes <= 0)
        {
            return 0.0;
        }
        return static_cast<double>(phaseNs[at]) / 1000.0 / static_cast<double>(nodes);
    }

    // S415 R9: average microseconds of a whole slice per settled node.
    [[nodiscard]] auto usPerNode() const -> double
    {
        return nodes > 0 ? static_cast<double>(totalNs) / 1000.0 / static_cast<double>(nodes) : 0.0;
    }

    void add(const std::int64_t ns, const int settled, const int loaded)
    {
        ++count;
        totalNs += ns;
        maxNs = std::max(maxNs, ns);
        nodes += settled;
        files += loaded;
    }

    [[nodiscard]] auto avgNs() const -> std::int64_t
    {
        return count > 0 ? totalNs / count : 0;
    }

    auto take() -> SliceStats
    {
        const SliceStats held = *this;
        *this                 = SliceStats{};
        return held;
    }
};

// S415 R7: FIFO for the route planner. A bot whose route search waits for a plan slot, or holds a plan that is not
// finished, thinks before the other away bots, oldest wait first (sinceMs: when this search first asked; ties by
// bot id). The planner's slots go to the first bots that ask in a tick, so this order is the slot order: a bot that
// waited goes first next tick and a plan in progress keeps its turn until it is done. A waiter that does not think
// this tick (AWAY_THINK_EVERY, a fight) simply leaves its turn to the next one, so no slot is held empty.
struct PlanWaiter
{
    std::size_t   index{};   // the caller's index (online_)
    std::int64_t  sinceMs{}; // when the search first asked for a slot
    std::uint32_t id{};      // the bot, for a stable tie break
};

inline auto planFirstOrder(std::vector<PlanWaiter> waiters) -> std::vector<std::size_t>
{
    std::sort(waiters.begin(), waiters.end(), [](const PlanWaiter& a, const PlanWaiter& b)
              { return a.sinceMs != b.sinceMs ? a.sinceMs < b.sinceMs : a.id < b.id; });
    std::vector<std::size_t> out;
    out.reserve(waiters.size());
    for (const auto& one : waiters)
    {
        out.push_back(one.index);
    }
    return out;
}

// Where this tick's walk over the away bots starts (bot_module.cpp). The bots in a real player's zone still go first;
// the rest used to run in login order every tick, so the same early bots spent the shared budget and the plan slots
// first and a late login's route plan waited behind them forever. The start moves count / kOrderTurns + 1 bots per
// tick, so every away bot is among the first few of the order at least once every ~kOrderTurns ticks (64 = 26 s).
inline constexpr std::size_t kOrderTurns = 64;

inline auto rotatedStart(const std::size_t count, const std::uint64_t turn) -> std::size_t
{
    if (count == 0)
    {
        return 0;
    }
    const std::size_t stride = count / kOrderTurns + 1;
    return static_cast<std::size_t>((turn % count) * stride % count);
}

} // namespace bots::pathshare
