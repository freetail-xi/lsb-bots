// QUFIM_BAND_CAMPS / DELKFUTT_BAND_CAMPS / DELKFUTT_TOUGH_26 (bot_band_camps.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/band_camps_test.cc -o /tmp/band_camps_test && /tmp/band_camps_test

#include "bot_band_camps.h"
#include "bot_camps_wiki.h"
#include "bot_prey_window.h"
#include "tests/base_exp_table.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <iostream>
#include <iterator>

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

namespace camps = bots::camps;
namespace band  = bots::bandcamps;

constexpr std::size_t kFirst = 71; // kWikiCamps rows before the three added ones

// Wiki-pass rows of a zone a party of this level sees.
auto rowsFor(const uint16_t zone, const int level, const bool qufimOn, const bool delkfuttOn, const bool toughOn = false) -> int
{
    int n = 0;
    for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
    {
        const auto& row = camps::kAllCamps[i];
        if (row.zone == zone && camps::tableRowInPass(i, camps::RowPass::Wiki) && camps::campCovers(row, level, false) &&
            band::rowOn(row, qufimOn, delkfuttOn, toughOn))
        {
            ++n;
        }
    }
    return n;
}

} // namespace

int main()
{
    // Exactly the three added rows are band rows, and they are the last ones (older indices keep their meaning).
    bool only = camps::kWikiCamps.size() == kFirst + 3;
    for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
    {
        const bool added = i >= camps::kCamps.size() + kFirst;
        only             = only && (band::groupOf(camps::kAllCamps[i]) != band::Group::None) == added;
    }
    check(only, "only the last three wiki rows are band rows");

    // Off: today's bands.
    check(rowsFor(126, 24, false, false) == 1 && rowsFor(126, 25, false, false) == 0 && rowsFor(126, 27, false, false) == 0, "off: Qufim ends at 24");
    check(rowsFor(184, 25, false, false) == 1 && rowsFor(184, 26, false, false) == 0 && rowsFor(184, 28, false, false) == 1,
          "off: Delkfutt keeps its 26-27 gap");

    // On: each switch opens its own zone only. Qufim 25 is dropped (below), 26 stays empty (night-only Banshee).
    check(rowsFor(126, 24, true, false) == 1 && rowsFor(126, 25, true, false) == 0 && rowsFor(126, 26, true, false) == 0 &&
              rowsFor(126, 27, true, false) == 1 && rowsFor(126, 29, true, false) == 1 && rowsFor(126, 30, true, false) == 0,
          "Qufim on: 27-29, not 25, 26 or 30");
    check(rowsFor(184, 26, true, false) == 0 && rowsFor(126, 27, false, true) == 0, "one switch does not open the other zone");
    check(rowsFor(184, 25, false, true) == 1 && rowsFor(184, 26, false, true) == 1 && rowsFor(184, 27, false, true) == 1 &&
              rowsFor(184, 28, false, true) == 1,
          "Delkfutt on: 22-30 without a gap or an overlap");

    // Why Qufim 25 has no row. Each Gigas 29-30 region (data/zones/qufim_island), the nearest monster 7+ levels over a level
    // 25 party that spawns by itself, and how far its region is from the middle of the Gigas' (0: the middle is inside it).
    {
        struct GigasRegion
        {
            const char* region;
            const char* monster;
            int         top; // its highest level
            int         away;
        };
        constexpr GigasRegion kGigas[] = {
            { "c_175", "Acrophies", 34, 0 },
            { "c_186", "Acrophies", 34, 0 },
            { "c_195", "Acrophies", 34, 0 },
            { "e_130", "Banshee", 32, 44 },
            { "e_19", "Light_Elemental", 36, 0 },
            { "e_55", "Light_Elemental", 36, 0 },
            { "e_59", "Light_Elemental", 36, 0 },
            { "e_78", "Light_Elemental", 36, 0 },
            { "e_97", "Light_Elemental", 36, 0 },
            { "n_226", "Acrophies", 34, 0 },
            { "n_252", "Acrophies", 34, 0 },
        };
        constexpr int kOver  = 7;
        constexpr int kReach = 45; // CAMP_DANGER's pull distance for linking monsters
        int           shared = 0;
        int           clear  = 0;
        bool          over   = true;
        for (const auto& one : kGigas)
        {
            over = over && one.top >= 25 + kOver;
            shared += one.away == 0 ? 1 : 0;
            clear += one.away > kReach ? 1 : 0;
        }
        check(over && std::size(kGigas) == 11, "Qufim 25: all 11 Gigas regions, each with a monster 7+ over the party");
        check(clear < 2 && std::size(kGigas) - shared <= 2, "Qufim 25: under two Gigas regions are clear, so no row");
    }

    // Qufim 26: neither row's mobs are in the window, so the gap is the data's.
    {
        const auto exp = [](const int level, const int mob) { return testexp::baseExp(level, mob); };
        const auto win = bots::preywin::conWindow(bots::preywin::Tier::Full, 26, exp);
        check(win.lo > 30 && win.hi < 33, "a full party at 26 wants 31-32: above the Gigas (30), below Acrophies (33)");
    }

    // The limit and the real player rule.
    using band::Group;
    check(!band::pickRefused(Group::None, 9, true, false), "other rows are never refused here");
    check(!band::pickRefused(Group::Qufim, 1, false, false) && band::pickRefused(Group::Qufim, 2, false, false), "Qufim: two parties a row");
    check(!band::pickRefused(Group::Delkfutt, 0, false, false) && band::pickRefused(Group::Delkfutt, 1, false, false), "Delkfutt: one party");
    check(band::pickRefused(Group::Qufim, 0, true, false), "a real player in the zone: no fresh pick");
    check(!band::pickRefused(Group::Qufim, 2, true, true), "a chained walk to its own camp is kept");

    // Arrival, spacing, the dry wait.
    check(band::arrivalRefused(Group::Delkfutt, false, 0), "arrival: no built spot left, pick again");
    check(band::arrivalRefused(Group::Delkfutt, true, 1) && !band::arrivalRefused(Group::Delkfutt, true, 0) && !band::arrivalRefused(Group::Qufim, true, 1),
          "arrival: only the party past the limit leaves");
    check(!band::arrivalRefused(Group::None, false, 9), "arrival: other rows as before");
    check(band::spacingCounts(true, false) && band::spacingCounts(false, true) && band::spacingCounts(true, true) && !band::spacingCounts(false, false),
          "spacing: band and older camps see each other, older ones judge each other as before");
    check(band::kDelkfuttDryMin * 60 > 300, "Delkfutt: the dry wait is longer than the 300 s respawn");

    // Spawns by region centre (data/zones/<zone>/regions.yaml).
    check(!band::spawnOk(Group::Qufim, -270.7f, -20.1f, 33.5f) && !band::spawnOk(Group::Qufim, -192.0f, -20.5f, 71.5f), "Qufim: not by Atkorkamuy");
    check(!band::spawnOk(Group::Qufim, -123.9f, -20.4f, 365.0f), "Qufim: not in Qoofim's region");
    check(band::spawnOk(Group::Qufim, -203.8f, -20.4f, 225.1f) && band::spawnOk(Group::Qufim, -129.1f, -20.1f, 255.5f) &&
              band::spawnOk(Group::Qufim, -215.5f, -19.9f, 364.1f),
          "Qufim: the three Acrophies regions by the tower stay");
    check(band::spawnOk(Group::Delkfutt, 539.3f, -15.6f, 19.9f), "Delkfutt: the three Bogies one floor up");
    check(!band::spawnOk(Group::Delkfutt, 580.6f, 23.3f, 98.3f) && !band::spawnOk(Group::Delkfutt, 468.4f, 24.0f, -53.6f) &&
              !band::spawnOk(Group::Delkfutt, 342.0f, 0.0f, 13.0f) && !band::spawnOk(Group::Delkfutt, 459.8f, -31.6f, -57.2f),
          "Delkfutt: not the basement, the key door room or the Magic Pot pair");
    check(band::spawnOk(Group::None, 0.0f, 0.0f, 0.0f), "other rows keep every spawn");

    // ---- DELKFUTT_TOUGH_26 ----
    constexpr std::size_t kToughRow = camps::kCamps.size() + kFirst + 2;
    const auto            exp       = [](const int level, const int mob) { return testexp::baseExp(level, mob); };
    using bots::preywin::fitFor;
    using bots::preywin::Fit;

    // The row is the last one, so every older row number (and spot id) keeps its meaning.
    check(kToughRow == camps::kAllCamps.size() - 1 && band::groupOf(camps::kAllCamps[kToughRow]) == Group::DelkfuttTough &&
              band::groupOf(camps::kAllCamps[kToughRow - 1]) == Group::Delkfutt && camps::kAllCamps[kToughRow - 1].hi == 27 &&
              band::groupOf(camps::kAllCamps[kToughRow - 2]) == Group::Qufim,
          "tough: appended last, the two older band rows keep their numbers");

    // 25, 26, 27, with DELKFUTT_BAND_CAMPS off and on.
    check(rowsFor(184, 25, false, false, true) == 1 && rowsFor(184, 26, false, false, true) == 1 && rowsFor(184, 27, false, false, true) == 0 &&
              rowsFor(184, 28, false, false, true) == 1,
          "tough on alone: a Delkfutt row at 26, none at 27, 25 and 28 as before");
    check(rowsFor(184, 25, false, true, true) == 1 && rowsFor(184, 26, false, true, true) == 2 && rowsFor(184, 27, false, true, true) == 1,
          "both Delkfutt switches: two rows at 26, the Bogies alone at 27");
    check(!band::rowOn(camps::kAllCamps[kToughRow], true, true, false), "tough off: the row is hidden, whatever the other switches say");
    check(rowsFor(126, 26, false, false, true) == 0, "tough on: nothing in Qufim");

    // The window: only this row, only at 26.
    bool onlyHere = true;
    for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
    {
        for (int level = 1; level <= 75; ++level)
        {
            onlyHere = onlyHere && band::toughAllowed(band::groupOf(camps::kAllCamps[i]), level) == (i == kToughRow && level == 26);
        }
    }
    check(onlyHere, "Tough is allowed on this row at 26 and nowhere else");
    {
        const Fit full = fitFor(26, 6, std::nullopt, exp);
        const Fit wide = bots::preywin::allowTough(full, 26, band::kToughOver);
        check(full.win.lo == 31 && full.win.hi == 32, "26, a full party elsewhere: 31-32");
        check(wide.win.lo == 29 && wide.win.hi == full.win.hi && wide.con.hi == full.con.hi && wide.live.lo == full.live.lo && wide.live.hi == full.live.hi &&
                  wide.packsOk == full.packsOk,
              "26 on the row: 29-32 preferred, no top and no pull limit moves");
        using bots::SoloCon;
        check(bots::preywin::conOf(26, 29, exp) == SoloCon::Tough && bots::preywin::conOf(26, 30, exp) == SoloCon::Tough &&
                  bots::preywin::conOf(26, 31, exp) == SoloCon::VeryTough,
              "26: 29 and 30 are Tough, 31 is Very Tough");
        check(!bots::preywin::mobRanks(full, 30, true) && bots::preywin::mobRanks(wide, 30, true) && bots::preywin::mobRanks(wide, 29, true) &&
                  !bots::preywin::mobRanks(wide, 28, true) && !bots::preywin::mobRanks(wide, 33, true),
              "26: a Gigas of 29-30 is preferred only with the row's window");
        // Smaller or low-healer parties are not Full: nothing changes for them.
        const Fit five = fitFor(26, 5, std::nullopt, exp);
        const Fit low  = fitFor(26, 6, 1, exp);
        check(bots::preywin::allowTough(five, 26, band::kToughOver).win.lo == five.win.lo && bots::preywin::allowTough(low, 26, band::kToughOver).win.lo == low.win.lo,
              "26: five, or a low healer: the window is their own");
        // The rank: prey in the camp window with it, only in the pull window without it.
        bots::preywin::RowPrey prey;
        for (const auto& t : camps::kWikiTargetLevels)
        {
            if (t.row == kFirst + 2)
            {
                prey.families.push_back({ t.name, t.lo, t.hi, true, 1 });
            }
        }
        check(prey.families.size() == 7 && bots::preywin::rankTier(bots::preywin::rankScore(&prey, wide, 26, 26, 26)) == 0 &&
                  bots::preywin::rankTier(bots::preywin::rankScore(&prey, full, 26, 26, 26)) == 1,
              "26: the row ranks with the VT..IT camps only with its window");
    }

    // Bot-only parties, the crowd limits of the other band rows, the respawn wait.
    check(band::playerPartyRefused(Group::DelkfuttTough, true) && !band::playerPartyRefused(Group::DelkfuttTough, false) &&
              !band::playerPartyRefused(Group::Delkfutt, true) && !band::playerPartyRefused(Group::None, true),
          "tough: never for a party with a real player; other rows as before");
    check(!band::pickRefused(Group::DelkfuttTough, 1, false, false) && band::pickRefused(Group::DelkfuttTough, 2, false, false) &&
              band::pickRefused(Group::DelkfuttTough, 0, true, false) && band::arrivalRefused(Group::DelkfuttTough, false, 0),
          "tough: two parties, no pick beside a real player, built spots only");
    check(band::waitsRespawn(Group::Delkfutt) && band::waitsRespawn(Group::DelkfuttTough) && !band::waitsRespawn(Group::Qufim) &&
              !band::waitsRespawn(Group::None),
          "both Delkfutt rows wait out the respawn");

    // The spot rule (QUFIM25): each Gigas / Goblin region (data/zones/lower_delkfutts_tower), its middle, and how far in
    // yalms (floors included) the ground of the nearest aggressive monster of 33+ is: one that spawns by itself, and a
    // scripted one. A spot needs more than 45 for both. clear false: left out for
    // another reason (an NM on the same ground; c_140's middle is 10 yalms off the mesh, right above Epialtes' ground).
    {
        struct PreyRegion
        {
            const char* region;
            float       x, y, z;
            float       own;
            float       scripted;
            bool        clear;
        };
        constexpr PreyRegion kRegions[] = {
            { "c_140", 450.9f, -15.7f, 25.5f, 52.7f, 69.3f, false },  // Light_Elemental, Magic_Urn; Akvan
            { "c_2", 462.6f, -0.1f, 15.7f, 45.6f, 64.5f, false },     // Epialtes (32); Light_Elemental, Magic_Urn
            { "c_200", 458.5f, -31.7f, 6.8f, 58.6f, 72.0f, true },    // Light_Elemental 35-36; Akvan
            { "e_165", 571.1f, -16.1f, 23.5f, 25.9f, 61.3f, true },   // Tyrant 40-42
            { "n_184", 487.2f, -32.1f, 72.7f, 69.8f, 28.5f, true },   // Akvan 94-95
            { "n_53", 529.0f, 0.0f, 88.2f, 47.7f, 33.5f, true },      // Orna 40
            { "nw_127", 396.6f, -16.0f, 88.3f, 102.6f, 33.8f, true }, // Akvan
            { "nw_71", 384.6f, 0.1f, 87.6f, 101.3f, 37.5f, true },    // Akvan
            { "s_33", 521.4f, 0.0f, -78.7f, 76.4f, 55.6f, true },     // Gigas 34-35; Illusory_Pot 45-50
            { "se_39", 557.9f, 0.0f, -36.2f, 28.6f, 6.5f, true },     // Gigas; Illusory_Pot
            { "sw_107", 378.1f, -15.6f, -46.6f, 49.8f, 53.0f, true }, // Light_Elemental, Magic_Urn 34-35; Akvan
            { "sw_16", 384.5f, 0.1f, -53.6f, 40.8f, 44.8f, true },    // Light_Elemental, Magic_Urn; Akvan
            { "sw_237", 402.3f, -31.1f, -35.6f, 48.8f, 49.9f, false }, // Eurymedon (32)
            { "w_119", 341.9f, -15.8f, 20.6f, 81.6f, 90.7f, false },  // Hippolytos (32)
            { "w_220", 410.1f, -31.8f, 51.8f, 76.2f, 74.2f, true },   // Light_Elemental; Akvan
        };
        constexpr float kReach = 45.0f;
        bool            same   = true;
        std::size_t     kept   = 0;
        for (const auto& one : kRegions)
        {
            const bool passes = one.own > kReach && one.scripted > kReach && one.clear;
            same              = same && band::spawnOk(Group::DelkfuttTough, one.x, one.y, one.z) == passes;
            kept += passes ? 1 : 0;
        }
        check(same && kept == band::kToughRegions.size() && kept == 4, "tough: spots are the four regions that pass the 45 yalm rule, no others");
        check(!band::spawnOk(Group::DelkfuttTough, 539.3f, -15.6f, 19.9f), "tough: not the Bogies' ring");
        // Built spots are the region middles: no two are close enough to merge (55 flat on one floor) or to crowd (40).
        bool apart = true;
        for (std::size_t i = 0; i < band::kToughRegions.size(); ++i)
        {
            for (std::size_t j = i + 1; j < band::kToughRegions.size(); ++j)
            {
                const auto& a = band::kToughRegions[i];
                const auto& b = band::kToughRegions[j];
                apart         = apart && std::hypot(a.x - b.x, a.z - b.z) > 55.0f;
            }
        }
        check(apart, "tough: the four spots stay four");
    }

    // One floor only: region middles and the nearest ground of the floor above and below (regions.yaml).
    {
        const auto off = [](const float camp, const float mob) { return band::floorRefused(Group::DelkfuttTough, camp, mob); };
        check(off(-15.6f, -31.1f) && off(-15.6f, -28.67f), "sw_107: a Gigas one floor up (sw_237, Eurymedon's room) is refused, its lowest ground too");
        check(off(-15.6f, 0.1f) && off(-15.6f, -0.71f), "sw_107: one floor down (sw_16) is refused");
        check(off(-31.6f, -15.7f) && off(-31.6f, -16.47f) && off(-31.8f, -16.5f) && off(-31.6f, -0.1f), "c_200 and w_220: the floors below are refused");
        check(!off(-15.6f, -14.83f) && !off(-15.6f, -16.01f) && !off(-31.6f, -29.11f) && !off(-31.6f, -32.71f) && !off(-31.8f, -31.0f) && !off(0.0f, 0.25f),
              "all four spots: their own ground, at its highest and lowest, is accepted");
        check(!band::floorRefused(Group::None, 0.0f, 40.0f) && !band::floorRefused(Group::Qufim, 0.0f, 40.0f) && !band::floorRefused(Group::Delkfutt, 0.0f, 40.0f),
              "other rows: no floor limit");

        // The next spot by walk, not by straight line: from s_33 (straight: sw_107 148, c_200 111, as in the review).
        check(band::spotAway(Group::DelkfuttTough, 148.0f, 15.6f) < band::spotAway(Group::DelkfuttTough, 111.0f, 31.7f) &&
                  band::spotAway(Group::None, 111.0f, 31.7f) == 111.0f && band::spotAway(Group::Delkfutt, 111.0f, 31.7f) == 111.0f,
              "the row: sw_107 before c_200 from s_33; other rows by straight line");

        // Notorious monsters: at the target, on the way, at the camp, and clear of it.
        const band::Point camp{ 0.0f, 0.0f, 0.0f };
        const band::Point mob{ 40.0f, 0.0f, 0.0f };
        const auto        near = [&](const band::Point& nm) { return band::nmRefuses(band::wayAway(nm, mob, camp), 15.0f, 8.0f, 8.0f); };
        check(near({ 50.0f, 0.0f, 0.0f }) && near({ 20.0f, 0.0f, 14.0f }) && near({ -10.0f, 0.0f, 0.0f }) && near({ 20.0f, -13.0f, 0.0f }),
              "an NM within 15 of the target, the way or the camp, or right above the way: refused");
        check(!near({ 56.0f, 0.0f, 0.0f }) && !near({ 20.0f, 0.0f, 16.0f }) && !near({ 20.0f, -16.0f, 0.0f }), "an NM out of its range: allowed");
        check(band::nmRefuses(9.0f, 0.0f, 0.0f, 10.0f) && !band::nmRefuses(10.0f, 0.0f, 0.0f, 10.0f), "the link range counts alone");
    }

    // ---- QUFIM_NM_GUARD ----
    {
        // The row's three spots, and Trickster Kinetix at the nearest point of its ground to the first two (7.6 and 16.7).
        const char* const kTrickster = "Trickster_Kinetix";
        const char* const kElemental = "Light_Elemental";
        check(band::spotBlockedBy(true, Group::Qufim, kTrickster, 7.6f) && band::spotBlockedBy(true, Group::Qufim, kTrickster, 16.7f) &&
                  band::spotBlockedBy(true, Group::Qufim, kElemental, 45.0f),
              "guard: a spot with one up within 45 is blocked");
        check(!band::spotBlockedBy(true, Group::Qufim, kTrickster, 45.1f) && !band::spotBlockedBy(true, Group::Qufim, kElemental, 80.0f), "guard: out of range is not");
        check(!band::spotBlockedBy(true, Group::Qufim, "Dancing_Weapon", 0.0f) && !band::spotBlockedBy(true, Group::Qufim, "Acrophies", 0.0f),
              "guard: not up (its placeholder is), or the prey itself: free");
        check(!band::spotBlockedBy(false, Group::Qufim, kTrickster, 0.0f), "guard off: never blocked");
        check(!band::spotBlockedBy(true, Group::DelkfuttTough, kElemental, 0.0f) && !band::spotBlockedBy(true, Group::Delkfutt, kElemental, 0.0f) &&
                  !band::spotBlockedBy(true, Group::None, kElemental, 0.0f),
              "guard: no other row, Delkfutt's Light Elementals included");

        using band::GuardStep;
        check(band::guardStep(true, false, true, false) == GuardStep::NextSpot, "camped, one appears: the next free spot");
        check(band::guardStep(true, false, false, false) == GuardStep::PickAgain, "camped, the clear spots taken: another camp");
        check(band::guardStep(true, false, false, true) == GuardStep::Stay, "camped, all blocked: stays");
        check(band::guardStep(true, true, true, false) == GuardStep::Stay && band::guardStep(true, true, false, false) == GuardStep::Stay, "moved once: not again");
        check(band::guardStep(false, false, true, false) == GuardStep::Stay, "not blocked: stays");

        check(band::guardMayMove(false, false, false, true) && !band::guardMayMove(true, false, false, true) && !band::guardMayMove(false, true, false, true) &&
                  !band::guardMayMove(false, false, true, true) && !band::guardMayMove(false, false, false, false),
              "camped: held by a fight, a pull out or coming back, a mob on a member, or a rest");

        check(band::pullKeepsClear(Group::Qufim, true, kTrickster) && band::pullKeepsClear(Group::Qufim, false, kElemental) &&
                  !band::pullKeepsClear(Group::Qufim, true, "Qoofim") && !band::pullKeepsClear(Group::Qufim, false, "Acrophies"),
              "pulls on the Qufim row keep clear of those two only");
        check(band::pullKeepsClear(Group::DelkfuttTough, true, "Eurymedon") && !band::pullKeepsClear(Group::DelkfuttTough, false, kElemental) &&
                  !band::pullKeepsClear(Group::None, true, kTrickster),
              "Delkfutt: notorious monsters, as before; other rows: none");
        check(camps::kAllCamps.size() == 142 && camps::kAllCamps[139].targets == "Acrophies" && camps::kAllCamps[139].lo == 27, "row numbers unchanged");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
