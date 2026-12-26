#pragma once

// JOBQUEST_NOPATH_FIX (default false). NOPATH: Yseult (lv 30 WAR, 41.5.84-.90) had "unlock SAM" current. The first
// Forge Your Destiny step talks to Jaucribaix in Norg (zone 252, bot_job_data.h), which is in Elshimo; Elshimo has no
// walking link to the mainland, only the Kazham airship (pass key item), an outpost or a registered warp. The route
// failed "needs kazham airship pass", stopTrip("no path") put only the 30 s job gap on jobNext, the goal kept jobWant
// on SAM, and the runner retried the same step about 118 times an hour, restarting the bot's farm each time.
// With the switch on: a no-path stop of a job-quest step backs off 30 s, 5 min, 20 min, 1 h, then 6 h per (bot, step),
// reset when the step's zone is reached or at logout; a route fail that names a missing pass, permit or ticket parks
// that unlock for that bot 6 h (a ferry ticket: 1 h) so the goal picker takes the next goal. Off: nothing here is read.
// No server types: tests/job_nopath_test.cc compiles this header alone.

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace bots::jobnopath
{

inline constexpr std::array<std::int64_t, 5> kLadderMs = {
    30LL * 1000, 5LL * 60 * 1000, 20LL * 60 * 1000, 60LL * 60 * 1000, 6LL * 60 * 60 * 1000,
};
inline constexpr std::int64_t kParkMs = 6LL * 60 * 60 * 1000;
// TURNIN2: "ferry ticket" is only a bot short of 100 gil, which it earns itself. The hour of the older ferry check.
inline constexpr std::int64_t kSoonParkMs = 60LL * 60 * 1000;

inline auto parkMs(const std::string_view what) -> std::int64_t
{
    return what == "ferry ticket" ? kSoonParkMs : kParkMs;
}
// Steps remembered per bot. A fifth step takes the oldest slot, so the row never grows.
inline constexpr std::size_t kSlots = 4;
inline constexpr std::uint16_t kNoStep = 0xFFFF;

struct Slot
{
    std::uint16_t step{ kNoStep };
    std::uint8_t  rung{}; // stops so far on this step; the next wait is kLadderMs[min(rung, 4)]
};

struct Row
{
    std::array<Slot, kSlots> slots{};
    std::uint8_t             evict{};    // next slot a new step takes once all are used
    std::uint8_t             job{};      // the unlock the job runner is walking now (noteJob)
    std::string              need;       // "needs ..." from the route fail, consumed by the next stop
    std::uint8_t             parkJob{};  // 0 none
    std::int64_t             parkUntilMs{};
    std::string              parkWhat;
};

struct Book
{
    std::map<std::uint32_t, Row> bots; // one row per bot that has stopped "no path" on a job step
};

// The wait before this no-path stop's step may start again. The rung then moves up; 6 h repeats.
inline auto stopWaitMs(Book& book, const std::uint32_t charId, const std::uint16_t step) -> std::int64_t
{
    auto& row = book.bots[charId];
    Slot* slot = nullptr;
    for (auto& s : row.slots)
    {
        if (s.step == step)
        {
            slot = &s;
            break;
        }
    }
    if (slot == nullptr)
    {
        for (auto& s : row.slots)
        {
            if (s.step == kNoStep)
            {
                slot = &s;
                break;
            }
        }
    }
    if (slot == nullptr)
    {
        slot = &row.slots[row.evict % kSlots];
        row.evict = static_cast<std::uint8_t>((row.evict + 1) % kSlots);
    }
    if (slot->step != step)
    {
        slot->step = step;
        slot->rung = 0;
    }
    const auto at = slot->rung < kLadderMs.size() ? slot->rung : kLadderMs.size() - 1;
    if (slot->rung < kLadderMs.size())
    {
        ++slot->rung;
    }
    return kLadderMs[at];
}

// Where a stop's wait goes. The licence walk (Chocobo's Wounds started by the licence runner) ignores jobNext and has
// its own hold, so its ladder goes there and jobNext, every other unlock's clock, keeps the short gap.
struct Waits
{
    std::int64_t jobMs{};     // for bot.jobNext
    std::int64_t licenceMs{}; // for the licence hold; 0 when this is not the licence walk
};

// what: the missing pass, permit or ticket of this stop, or empty. The ladder does not outlast that thing's own park.
inline auto stopWaits(Book& book, const std::uint32_t charId, const std::uint16_t step, const bool licence, const std::string_view what,
                      const std::int64_t gapMs) -> Waits
{
    const auto wait = std::min(stopWaitMs(book, charId, step), parkMs(what));
    if (licence)
    {
        return Waits{ gapMs, wait };
    }
    return Waits{ wait, 0 };
}

// The step's zone was reached: its ladder starts again at 30 s.
inline void succeeded(Book& book, const std::uint32_t charId, const std::uint16_t step)
{
    const auto it = book.bots.find(charId);
    if (it == book.bots.end())
    {
        return;
    }
    for (auto& s : it->second.slots)
    {
        if (s.step == step)
        {
            s = Slot{};
        }
    }
}

// "needs kazham airship pass" -> "kazham airship pass". Empty for any other reason.
inline auto missingFrom(const std::string_view why) -> std::string_view
{
    constexpr std::string_view kNeeds = "needs ";
    if (why.size() <= kNeeds.size() || why.substr(0, kNeeds.size()) != kNeeds)
    {
        return {};
    }
    return why.substr(kNeeds.size());
}

// Park this unlock for this bot. True when the park is new (the caller logs it once); an active park of the same
// job is kept as it is, so a second stop inside the 6 h does not move the clock or log again.
inline auto park(Book& book, const std::uint32_t charId, const std::uint8_t job, const std::string_view what, const std::int64_t nowMs) -> bool
{
    if (job == 0 || what.empty())
    {
        return false;
    }
    auto& row = book.bots[charId];
    if (row.parkJob == job && nowMs < row.parkUntilMs)
    {
        return false;
    }
    row.parkJob     = job;
    row.parkUntilMs = nowMs + parkMs(what);
    row.parkWhat    = std::string(what);
    return true;
}

// The end of this job's park for this bot, or 0 when it is not parked.
inline auto parkedUntilMs(const Book& book, const std::uint32_t charId, const std::uint8_t job, const std::int64_t nowMs) -> std::int64_t
{
    const auto it = book.bots.find(charId);
    if (it == book.bots.end() || job == 0 || it->second.parkJob != job || nowMs >= it->second.parkUntilMs)
    {
        return 0;
    }
    return it->second.parkUntilMs;
}

// ---- FAMCAP item 2: a job-quest step that stops "cutscene N unknown" ----
// Yajhi (41.5.91, 02:30-02:54) looped "job quest crest accepted" / "job quest stopped: cutscene 601 unknown" every
// 2 min. The Holy Crest step "crest accepted" talks to Morjean (Northern San d'Oria, 231) for cs 65. Morjean is listed
// in Northern_San_dOria/DefaultActions.lua as { event = 601 }; the interaction framework alternates between that
// default handler and Morjean.lua's onTrigger (UseFallback local var), so the first talk plays 601 (a plain greeting,
// no onEventFinish) and only the next talk plays 65 (or 62 for the egg). The bot cancelled 601 and stopped the trip.
inline constexpr std::uint32_t kMorjean          = 17723419; // Northern San d'Oria
inline constexpr std::uint16_t kNorthernSandoria = 231;
inline constexpr std::uint16_t kCutsceneKeyBit   = 0x8000;   // job facts are below 6000

// True when the cutscene that opened is Morjean's default greeting where a Holy Crest talk expected 65 or 62, and this
// step has not re-talked yet: the greeting is cancelled (as before) and the same talk is sent again.
inline auto defaultGreetingRetalk(const std::uint16_t zone, const std::uint32_t npc, const std::uint16_t eventId, const std::uint16_t expectCsid,
                                  const std::uint8_t retalks) -> bool
{
    return zone == kNorthernSandoria && npc == kMorjean && eventId == 601 && (expectCsid == 65 || expectCsid == 62) && retalks == 0;
}

// "cutscene 601 unknown": the stop reason of an unexpected cutscene.
inline auto cutsceneStop(const std::string_view why) -> bool
{
    constexpr std::string_view kHead = "cutscene ";
    constexpr std::string_view kTail = " unknown";
    if (why.size() <= kHead.size() + kTail.size() || !why.starts_with(kHead) || !why.ends_with(kTail))
    {
        return false;
    }
    const auto number = why.substr(kHead.size(), why.size() - kHead.size() - kTail.size());
    return std::ranges::all_of(number, [](const char c) { return c >= '0' && c <= '9'; });
}

// The ladder slot of a step's cutscene stops: its own key, so reaching the step's zone (succeeded) does not reset it;
// the bot is always in that zone when the cutscene opens.
inline auto cutsceneKey(const std::uint16_t step) -> std::uint16_t
{
    return static_cast<std::uint16_t>(step | kCutsceneKeyBit);
}

// Logout: the ladder starts again next session. A park is a 6 h clock on the bot and stays.
inline void forget(Book& book, const std::uint32_t charId)
{
    const auto it = book.bots.find(charId);
    if (it == book.bots.end())
    {
        return;
    }
    auto& row = it->second;
    if (row.parkJob == 0)
    {
        book.bots.erase(it);
        return;
    }
    row.slots = {};
    row.evict = 0;
    row.need.clear();
    row.job = 0;
}

} // namespace bots::jobnopath
