// FARM_WALK_FIX. A stuck farm is not picked again, and a fight pause resumes only when the walk is still that walk.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/farmloop_test.cc -o /tmp/farmloop_test && /tmp/farmloop_test

#include "bot_farm_loop.h"

#include <chrono>
#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail)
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

auto main() -> int
{
    using bots::farmloop::AfterPause;
    using bots::farmloop::Approach;
    using bots::farmloop::Ban;
    using bots::farmloop::Door;
    using bots::farmloop::PauseKind;
    using bots::farmloop::PlanHop;
    using bots::farmloop::StuckBans;
    using Clock = std::chrono::steady_clock;

    StuckBans<Clock::time_point> book;
    const auto                   start = Clock::time_point{};
    const Ban                    skull{ .item = 538, .zone = 194, .line = 1 };
    const Ban                    other{ .item = 540, .zone = 118, .line = 2 };

    check(book.ban(7, skull, start) && book.banned(7, skull, start), "ban", "item 538 in zone 194 via line 1 is banned for this bot");
    check(book.bannedZone(7, 538, 194, start) && !book.bannedZone(7, 538, 116, start) && !book.bannedZone(7, 540, 194, start), "zone",
          "any banned line into that zone counts when there is no entry line to name");
    check(!book.banned(8, skull, start) && !book.banned(7, other, start), "other", "another bot, and another triple, are not banned");
    check(!book.ban(7, Ban{ .item = 0, .zone = 194, .line = 1 }, start) && book.size(7) == 1, "item", "an item of 0 is not stored");

    const auto almost = start + std::chrono::hours(2) - std::chrono::seconds(1);
    const auto done   = start + std::chrono::hours(2);
    check(book.banned(7, skull, almost) && !book.banned(7, skull, done) && book.size(7) == 0, "expiry",
          "the ban holds until 2 hours and is gone on the hour");

    book.ban(7, skull, start);
    check(book.ban(7, skull, start + std::chrono::minutes(5)) && book.size(7) == 1, "refresh", "the same triple refreshes and does not take a second slot");

    for (std::uint32_t line = 1; line <= 8; ++line)
    {
        book.ban(3, Ban{ .item = 538, .zone = 194, .line = line }, start);
    }
    check(book.size(3) == 8, "full", "eight bans fill the bot");
    check(book.ban(3, Ban{ .item = 538, .zone = 194, .line = 9 }, start) && book.size(3) == 8, "cap", "a ninth ban stays inside eight slots");
    check(!book.banned(3, Ban{ .item = 538, .zone = 194, .line = 1 }, start) && book.banned(3, Ban{ .item = 538, .zone = 194, .line = 9 }, start), "drop",
          "the earliest slot is the one replaced");

    for (std::uint32_t id = 1; id <= 257; ++id)
    {
        book.ban(id, Ban{ .item = 1, .zone = 1, .line = 1 }, start);
    }
    check(book.botCount() <= 256 && book.banned(257, Ban{ .item = 1, .zone = 1, .line = 1 }, start), "bots",
          "the book stays within 256 bots and keeps the newest");

    // A fresh book: 300 approach lines, and 300 live-ban reads, must not open a book or evict the one ban.
    StuckBans<Clock::time_point> walkers;
    Approach                     walked[300]{};
    check(walkers.ban(1, skull, start), "walkers-ban", "one idle bot is banned");
    for (int i = 0; i < 300; ++i)
    {
        bots::farmloop::rememberApproach(walked[i], 538, 194, static_cast<std::uint32_t>(i + 1));
        (void)walkers.hasLive(static_cast<std::uint32_t>(i + 2), start);
    }
    check(walkers.botCount() == 1 && walkers.banned(1, skull, start) && walkers.hasLive(1, start), "walkers",
          "300 walking bots do not open a book, so the ban is not evicted");

    check(book.ban(9, Ban{ .item = 538, .zone = 194, .line = 0 }, start) && book.zoneWide(9, 538, 194, start), "noline",
          "a stuck with no line stores a zone ban");
    check(book.banned(9, Ban{ .item = 538, .zone = 194, .line = 0x388 }, start) && book.banned(9, Ban{ .item = 538, .zone = 194, .line = 0x38c }, start) &&
              book.bannedZone(9, 538, 194, start),
          "noline-doors", "that zone ban covers every door, and the zone itself");
    check(!book.banned(9, Ban{ .item = 540, .zone = 194, .line = 0x388 }, start) && !book.zoneWide(9, 538, 116, start), "noline-other",
          "another item, and another zone, are not covered");

    const Door        doors[] = { Door{ .line = 0x388, .away = 10.0f }, Door{ .line = 0x38c, .away = 40.0f } };
    const std::uint32_t first[] = { 0x388 };
    const std::uint32_t both[]  = { 0x388, 0x38c };
    check(bots::farmloop::nextOpenDoor(doors, first, false) == 0x38c, "second", "the closer door is banned, so the next direct door is used");
    check(!bots::farmloop::dropFarmZone(doors, first, false, 0, true), "keep", "one open door keeps the zone");
    check(bots::farmloop::dropFarmZone(doors, both, false, 0, true) && bots::farmloop::nextOpenDoor(doors, both, false) == 0, "all",
          "every direct door banned drops the zone");
    check(bots::farmloop::dropFarmZone(doors, first, true, 0, true) && bots::farmloop::nextOpenDoor(doors, first, true) == 0, "wide",
          "a zone ban drops the zone even when a door looks open");

    const PlanHop hops[] = { PlanHop{ .line = 5, .enters = 116 }, PlanHop{ .line = 0x388, .enters = 194 }, PlanHop{ .line = 99, .enters = 100 } };
    const auto    entry  = bots::farmloop::planEntryLine(hops, 194);
    check(entry == 0x388 && bots::farmloop::stuckBanLine(entry, 5) == 0x388, "entry",
          "a stuck on a middle hop bans the door into the farm zone, not the middle line");
    check(bots::farmloop::stuckBanLine(0, 0x388) == 0x388, "stored", "after the walk is dropped the stored entry line is the ban");
    check(bots::farmloop::stuckBanLine(0, 0) == 0, "none", "no plan line and no stored line is a zone ban");

    Approach kept;
    bots::farmloop::rememberApproach(kept, 538, 194, 0x388);
    check(bots::farmloop::approachLine(kept, 538, 194) == 0x388 && bots::farmloop::approachLine(kept, 540, 194) == 0, "approach",
          "the entry line is remembered for that item and zone");
    bots::farmloop::clearApproach(kept);
    check(bots::farmloop::approachLine(kept, 538, 194) == 0, "clear", "a new walk drops an hours-old line");

    const auto ride   = bots::farmloop::pauseKindOf("ride");
    const auto zoning = bots::farmloop::pauseKindOf("zoning");
    const auto fight  = bots::farmloop::pauseKindOf("fight");
    const auto rest   = bots::farmloop::pauseKindOf("rest");
    const auto crossed = bots::farmloop::farmAfterPause(false, bots::farmloop::pauseZoneDropsHops(ride), false);
    const auto fought  = bots::farmloop::farmAfterPause(false, bots::farmloop::pauseZoneDropsHops(fight), false);
    check(ride == PauseKind::Cross && zoning == PauseKind::Cross && !bots::farmloop::pauseZoneDropsHops(ride) && !bots::farmloop::pauseZoneDropsHops(zoning) &&
              bots::farmloop::pauseResumes(crossed) && fight == PauseKind::Fight && rest == PauseKind::Rest && fought == AfterPause::Zoned,
          "crossing", "a ride or a zone-out that lands keeps the hops; a fight that ends in another zone does not");
    check(bots::farmloop::farmGapRestarts(true, true, PauseKind::Fight) && bots::farmloop::farmGapRestarts(true, true, PauseKind::Rest) &&
              !bots::farmloop::farmGapRestarts(true, true, PauseKind::Cross) && !bots::farmloop::farmGapRestarts(false, true, PauseKind::Fight) &&
              !bots::farmloop::farmGapRestarts(true, false, PauseKind::Fight),
          "gap", "the farm no-progress clock restarts only after a fight or a rest");

    const bool resumes = bots::farmloop::pauseResumes(bots::farmloop::farmAfterPause(false, false, false));
    const auto died    = bots::farmloop::farmAfterPause(true, true, false);
    const auto zoned   = bots::farmloop::farmAfterPause(false, true, false);
    const auto stopped = bots::farmloop::farmAfterPause(false, false, true);
    check(resumes && died == AfterPause::Died && zoned == AfterPause::Zoned && stopped == AfterPause::Stopped, "resume",
          "a pause resumes unless the bot died, changed zone, or the farm was stopped");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
