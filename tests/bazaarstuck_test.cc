// BAZAAR_STUCK_FIX. A stuck bazaar walk bans the spot and, after 2 stucks in 5 min, cools bazaar down for 10 min.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/bazaarstuck_test.cc -o /tmp/bazaarstuck_test && /tmp/bazaarstuck_test

#include "bot_bazaar_stuck.h"

#include <chrono>
#include <cstdint>
#include <iostream>
#include <optional>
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

namespace
{
using namespace bots::bazaarstuck;
using std::chrono::milliseconds;
using std::chrono::minutes;

constexpr std::uint16_t kUpper = 244;
constexpr std::uint8_t  kSpots = 6;

// The picker: lowest spot this bot may take (spotOk with the switch on).
auto pick(const Book& book, const std::uint32_t charId, const TimePoint now) -> std::optional<std::uint8_t>
{
    for (std::uint8_t index = 0; index < kSpots; ++index)
    {
        if (!spotBanned(book, charId, kUpper, index, now))
        {
            return index;
        }
    }
    return std::nullopt;
}

struct Run
{
    int stucks{};
    int sits{};
    int otherActivity{};
};

// The logged cadence: one take-up -> off mesh -> stuck cycle every ~1.6 s (~37/min).
auto simulate(Book& book, const std::uint32_t charId, const TimePoint start, const minutes span, const std::uint8_t offMeshMask) -> Run
{
    Run run;
    for (auto now = start; now < start + span; now += milliseconds(1620))
    {
        if (coolingDown(book, charId, now))
        {
            ++run.otherActivity;
            continue;
        }
        const auto spot = pick(book, charId, now);
        if (!spot)
        {
            ++run.otherActivity;
            continue;
        }
        if ((offMeshMask & (1u << *spot)) != 0)
        {
            ++run.stucks;
            noteStuck(book, charId, kUpper, *spot, true, true, now);
            continue;
        }
        ++run.sits;
        break;
    }
    return run;
}
} // namespace

auto main() -> int
{
    const TimePoint t0 = TimePoint{} + std::chrono::hours(5);

    {
        // Natenete's loop with one spot off the mesh, 10 minutes at ~37/min. Old code: ~370 stucks on spot 0.
        Book       book;
        const auto run = simulate(book, 1, t0, minutes(10), 0b000001);
        check(run.stucks == 1 && run.sits == 1, "cadence_one_offmesh_spot_then_sit",
              "stucks " + std::to_string(run.stucks) + " sits " + std::to_string(run.sits));
    }
    {
        // Every spot off the mesh: two stucks, then the 10-min cooldown; at most a handful in 30 min.
        Book       book;
        const auto run = simulate(book, 1, t0, minutes(10), 0b111111);
        check(run.stucks == 2 && run.otherActivity > 300, "cadence_all_offmesh_cools_down",
              "stucks " + std::to_string(run.stucks) + " other " + std::to_string(run.otherActivity));
        check(book.count.cooldowns == 1 && book.count.serverBans == 2, "cadence_census_counts", censusLine(book.count));
        Book       wide;
        const auto half = simulate(wide, 1, t0, minutes(30), 0b111111);
        check(half.stucks <= 6, "cadence_30min_bounded", "stucks " + std::to_string(half.stucks) + " (old code ~1100)");
    }
    {
        // Server-wide: an off-mesh spot one bot found is skipped by the next bot.
        Book book;
        noteStuck(book, 1, kUpper, 0, true, true, t0);
        check(spotBanned(book, 2, kUpper, 0, t0 + minutes(1)), "offmesh_bans_every_bot", "bot 2 skips spot 0");
        check(!coolingDown(book, 2, t0 + minutes(1)), "offmesh_no_cooldown_for_others", "bot 2 not cooling");
        check(!spotBanned(book, 2, kUpper, 0, t0 + minutes(31)), "server_ban_expires_30min", "free at 31 min");
    }
    {
        // A plain stuck (not off mesh) bans the spot for this bot only.
        Book book;
        noteStuck(book, 1, kUpper, 3, true, false, t0);
        check(spotBanned(book, 1, kUpper, 3, t0 + minutes(29)), "stuck_bans_self_30min", "bot 1 spot 3 at 29 min");
        check(!spotBanned(book, 1, kUpper, 3, t0 + minutes(30)), "stuck_ban_ends", "free at 30 min");
        check(!spotBanned(book, 2, kUpper, 3, t0), "stuck_not_server_wide", "bot 2 may take spot 3");
        check(!coolingDown(book, 1, t0), "one_stuck_no_cooldown", "one stuck only");
    }
    {
        // Two stucks 6 min apart: no cooldown. 4 min apart: cooldown 10 min.
        Book book;
        noteStuck(book, 1, kUpper, 0, true, false, t0);
        noteStuck(book, 1, kUpper, 1, true, false, t0 + minutes(6));
        check(!coolingDown(book, 1, t0 + minutes(6)), "gap_over_5min_no_cooldown", "6 min apart");
        noteStuck(book, 1, kUpper, 2, true, false, t0 + minutes(10));
        check(coolingDown(book, 1, t0 + minutes(19)), "two_in_5min_cools_down", "4 min apart, still at +9");
        check(!coolingDown(book, 1, t0 + minutes(20)), "cooldown_ends_10min", "free at +10");
    }
    {
        // Bounds: 300 bots keep 256 rows; 40 off-mesh spots keep 32 server bans; 10 bans on one bot keep 6 slots.
        Book book;
        for (std::uint32_t id = 1; id <= 300; ++id)
        {
            noteStuck(book, id, kUpper, 0, true, false, t0 + milliseconds(id));
        }
        check(book.bots.size() == kBotCap, "bot_cap", std::to_string(book.bots.size()));
        check(!book.bots.contains(1) && book.bots.contains(300), "bot_cap_evicts_oldest", "bot 1 gone, bot 300 kept");
        Book wide;
        for (std::uint16_t zone = 1; zone <= 40; ++zone)
        {
            noteStuck(wide, 7, zone, 0, true, true, t0);
        }
        check(wide.server.size() == kServerBanCap, "server_cap", std::to_string(wide.server.size()));
        Book one;
        for (std::uint8_t index = 0; index < 10; ++index)
        {
            noteStuck(one, 9, kUpper, index, true, false, t0 + minutes(index));
        }
        check(spotBanned(one, 9, kUpper, 0, t0 + minutes(10)) && !spotBanned(one, 9, kUpper, 9, t0 + minutes(10)), "full_table_keeps_active_bans",
              "spot 0 kept, spot 9 skipped");
        check(coolingDown(one, 9, t0 + minutes(10)), "full_table_still_cools_down", "cooldown applies");
    }
    {
        // A give-up on the way (a line, a door, another zone) bans nothing but counts toward the cooldown.
        Book       book;
        const auto first = noteStuck(book, 1, kUpper, 0, false, true, t0);
        check(!first.banned && !first.serverWide && !spotBanned(book, 1, kUpper, 0, t0) && !spotBanned(book, 2, kUpper, 0, t0), "away_no_ban",
              "spot 0 free for both bots");
        const auto second = noteStuck(book, 1, kUpper, 0, false, false, t0 + minutes(2));
        check(second.cooldown && coolingDown(book, 1, t0 + minutes(3)), "away_counts_cooldown", "2 away stucks in 2 min cool down");
        const auto at = noteStuck(book, 3, kUpper, 2, true, false, t0);
        check(at.banned && spotBanned(book, 3, kUpper, 2, t0), "at_spot_bans", "bot 3 spot 2 banned");
    }
    {
        // Logout drops the bot's row.
        Book book;
        noteStuck(book, 1, kUpper, 0, true, false, t0);
        forget(book, 1);
        check(!book.bots.contains(1) && !spotBanned(book, 1, kUpper, 0, t0), "logout_forgets", "row gone");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
