// CAMP_TABLE_WIKI rows (bot_camps_wiki.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camptable_test.cc -o /tmp/camptable_test && /tmp/camptable_test

#include "bot_band_camps.h"
#include "bot_camps_wiki.h"
#include "bot_prey_window.h"
#include "tests/base_exp_table.h"

#include <cstdint>
#include <iostream>
#include <string_view>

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

// The Campsitarus zones the bots can reach on foot (zone_settings.sql ids).
constexpr uint16_t kZones[] = {
    2,   // Carpenters_Landing
    4,   // Bibiki_Bay
    5,   // Uleguerand_Range
    7,   // Attohwa_Chasm
    103, // Valkurm_Dunes
    110, // Rolanberry_Fields
    113, // Cape_Teriggan
    118, // Buburimu_Peninsula
    119, // Meriphataud_Mountains
    120, // Sauromugue_Champaign
    121, // The_Sanctuary_of_ZiTah
    122, // RoMaeve
    125, // Western_Altepa_Desert
    126, // Qufim_Island
    127, // Behemoths_Dominion
    128, // Valley_of_Sorrows
    150, // Monastic_Cavern
    153, // The_Boyahda_Tree
    154, // Dragons_Aery
    167, // Bostaunieux_Oubliette
    173, // Korroloka_Tunnel
    174, // Kuftal_Tunnel
    184, // Lower_Delkfutts_Tower
    190, // King_Ranperres_Tomb
    195, // The_Eldieme_Necropolis
    197, // Crawlers_Nest
    198, // Maze_of_Shakhrami
    208, // Quicksand_Caves
    212, // Gustav_Tunnel
    213, // Labyrinth_of_Onzozo
};

// Skipped zones: Elshimo (no Kazham Airship Pass), Aht Urhgan (no Boarding Permit), Tavnazia (no mainland line),
// Ru'Aun Gardens (Sky).
constexpr uint16_t kSkipped[] = { 123, 124, 160, 176, 250, 51, 52, 61, 65, 68, 79, 24, 25, 130 };

auto knownZone(const uint16_t zone) -> bool
{
    for (const auto z : kZones)
    {
        if (z == zone)
        {
            return true;
        }
    }
    return false;
}

// Non-empty, no empty token, no spaces (template names use '_').
auto targetsOk(std::string_view targets) -> bool
{
    if (targets.empty())
    {
        return false;
    }
    while (true)
    {
        const auto cut   = targets.find(',');
        const auto token = targets.substr(0, cut);
        if (token.empty() || token.find(' ') != std::string_view::npos)
        {
            return false;
        }
        if (cut == std::string_view::npos)
        {
            return true;
        }
        targets.remove_prefix(cut + 1);
    }
}

int main()
{
    bool rowsOk = true;
    for (const auto& row : camps::kWikiCamps)
    {
        rowsOk = rowsOk && targetsOk(row.targets) && row.lo <= row.hi && knownZone(row.zone) && !camps::levelcapRow(row) &&
                 !camps::optionalRow(row);
    }
    check(rowsOk, "every wiki row: targets non-empty, lo <= hi, a known reachable zone, not levelcap, not optional");

    bool noSkipped = true;
    for (const auto& row : camps::kWikiCamps)
    {
        for (const auto z : kSkipped)
        {
            noSkipped = noSkipped && row.zone != z;
        }
        noSkipped = noSkipped && !(row.zone >= 80 && row.zone <= 99); // the [S] zones
    }
    check(noSkipped, "no Elshimo, Aht Urhgan, Tavnazia, Sky or [S] row");

    bool capped = true;
    for (const auto& row : camps::kWikiCamps)
    {
        capped = capped && row.hi <= camps::kWikiLevelHi && row.lo <= camps::kWikiLevelHi;
    }
    check(capped, "every band ends by 75");

    // Coverage: every level 10-75 has a wiki row except level 34 (NOTES names it); the fallback pass covers it.
    bool covered = true;
    for (int level = camps::kWikiLevelLo; level <= camps::kWikiLevelHi; ++level)
    {
        covered = covered && (camps::wikiCovers(level) == (level != 34));
    }
    check(covered, "every level 10-75 but 34 has a wiki row");
    {
        bool any = false;
        for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
        {
            const auto& row = camps::kAllCamps[i];
            any = any || (camps::tableRowInPass(i, camps::RowPass::Fallback) && 34 >= row.lo && 34 <= row.hi);
        }
        check(any, "level 34 has a fallback kCamps row");
    }

    // Every row's targets are listed in kWikiTargetLevels for that row, in order, and nothing else is.
    {
        bool match = true;
        std::size_t at = 0;
        for (std::size_t r = 0; r < camps::kWikiCamps.size(); ++r)
        {
            std::string_view targets = camps::kWikiCamps[r].targets;
            while (true)
            {
                const auto cut   = targets.find(',');
                const auto token = targets.substr(0, cut);
                match = match && at < camps::kWikiTargetLevels.size() && camps::kWikiTargetLevels[at].row == r &&
                        camps::kWikiTargetLevels[at].name == token && camps::kWikiTargetLevels[at].lo <= camps::kWikiTargetLevels[at].hi;
                ++at;
                if (cut == std::string_view::npos)
                {
                    break;
                }
                targets.remove_prefix(cut + 1);
            }
        }
        check(match && at == camps::kWikiTargetLevels.size(), "kWikiTargetLevels lists exactly each row's targets");
    }

    // The band (review round): at every party level in lo..hi, every target of the row has spawn levels inside a full
    // party's window [firstAt(VT), firstAt(IT)] (bot_prey_window.h conWindow Full, the server's base exp table).
    {
        const auto exp  = [](const int level, const int mob) { return testexp::baseExp(level, mob); };
        bool       inVt = true;
        int        bad  = 0;
        for (const auto& t : camps::kWikiTargetLevels)
        {
            const auto& row = camps::kWikiCamps[t.row];
            for (int level = row.lo; level <= row.hi; ++level)
            {
                auto win = bots::preywin::conWindow(bots::preywin::Tier::Full, level, exp);
                // DELKFUTT_TOUGH_26 (owner card, Dec 22): the one row, at 26 only, that may hold Tough prey.
                if (bots::bandcamps::toughAllowed(bots::bandcamps::groupOf(row), level))
                {
                    win.lo = level + bots::bandcamps::kToughOver;
                }
                const bool ok  = static_cast<int>(t.lo) <= win.hi && static_cast<int>(t.hi) >= win.lo;
                if (!ok && bad++ < 5)
                {
                    std::cout << "      " << t.name << " " << int(t.lo) << "-" << int(t.hi) << " at " << level << ": window " << win.lo << "-"
                              << win.hi << "\n";
                }
                inVt = inVt && ok;
            }
        }
        check(inVt, "every target has spawns in VT..IT for a full party at every level of its row (Delkfutt 26: from Tough)");
        // An 11-13 party never gets the 22-27 mobs (the old Buburimu / Valkurm goblin-pugil rows).
        bool noLowHigh = true;
        for (const auto& t : camps::kWikiTargetLevels)
        {
            noLowHigh = noLowHigh && !(camps::kWikiCamps[t.row].lo <= 13 && t.lo >= 22);
        }
        check(noLowHigh, "no row puts a party of 13 or less on 22+ mobs");
    }

    // kAllCamps keeps kCamps indices.
    bool same = camps::kAllCamps.size() == camps::kCamps.size() + camps::kWikiCamps.size();
    for (std::size_t i = 0; i < camps::kCamps.size(); ++i)
    {
        same = same && camps::kAllCamps[i].zone == camps::kCamps[i].zone && camps::kAllCamps[i].lo == camps::kCamps[i].lo &&
               camps::kAllCamps[i].targets == camps::kCamps[i].targets;
    }
    check(same, "kAllCamps = kCamps then kWikiCamps; old indices unchanged");
    check(camps::kAllCamps.size() < 4096, "row index fits spotId's 12 bits");

    // Off: exactly the kCamps indices.
    bool offIsOld = true;
    for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
    {
        offIsOld = offIsOld && camps::tableRowInPass(i, camps::RowPass::Off) == (i < camps::kCamps.size());
    }
    check(offIsOld, "Off pass is kCamps only");

    // Wiki pass: wiki rows and the 76+ kCamps rows.
    {
        bool wikiOnly = true;
        for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
        {
            const bool want = camps::wikiIndex(i) || camps::levelcapRow(camps::kAllCamps[i]);
            wikiOnly        = wikiOnly && camps::tableRowInPass(i, camps::RowPass::Wiki) == want;
        }
        check(wikiOnly, "Wiki pass: wiki rows + levelcap rows only");
    }
    // Fallback pass: no wiki row, no 10-75 kCamps row in a wiki zone (Buburimu 12-19 never comes back), other zones kept.
    {
        bool fallbackOk = true;
        bool buburimuOld = false;
        bool jugnerKept  = false;
        for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
        {
            const auto& row = camps::kAllCamps[i];
            const bool  in  = camps::tableRowInPass(i, camps::RowPass::Fallback);
            fallbackOk      = fallbackOk && (!in || !camps::wikiIndex(i)) && (!in || camps::levelcapRow(row) || !camps::wikiZone(row.zone));
            buburimuOld     = buburimuOld || (in && row.zone == 118);
            jugnerKept      = jugnerKept || (in && row.zone == 104);
        }
        check(fallbackOk && !buburimuOld && jugnerKept, "Fallback pass: kCamps rows outside wiki zones (Jugner kept, Buburimu not)");
    }
    check(!camps::tableRowInPass(camps::kAllCamps.size(), camps::RowPass::Wiki), "an index past the list is never in a pass");
    check(camps::wikiLevel(10) && camps::wikiLevel(75) && !camps::wikiLevel(9) && !camps::wikiLevel(76), "the switch covers 10-75");

    // Buburimu: the split rows at 13 and 14.
    {
        const auto count = [](const int level)
        {
            int  n   = 0;
            for (std::size_t i = 0; i < camps::kAllCamps.size(); ++i)
            {
                const auto& row = camps::kAllCamps[i];
                if (row.zone == 118 && camps::tableRowInPass(i, camps::RowPass::Wiki) && level >= row.lo && level <= row.hi)
                {
                    ++n;
                }
            }
            return n;
        };
        check(count(13) == 1, "Buburimu at 13: only the Snipper row");
        check(count(14) == 2, "Buburimu at 14: Snipper and the 17-21 goblins");
        check(count(20) == 1, "Buburimu at 20: only the Gambler/Leecher/Mugger + Shoal_Pugil row");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
