// CAMP_ANCHORS (bot_camp_anchor.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_anchor_test.cc -o /tmp/camp_anchor_test && /tmp/camp_anchor_test

#include "bot_camp_anchor.h"
#include "bot_camps_wiki.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>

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

int main()
{
    // Table: every anchor names a real wiki row, rows ascend and appear once, each has a party count.
    {
        bool ok      = true;
        int  lastRow = -1;
        for (const auto& one : camps::kWikiAnchors)
        {
            ok = ok && one.row < camps::kWikiCamps.size() && static_cast<int>(one.row) > lastRow && one.parties >= 1;
            lastRow = one.row;
        }
        check(ok, "anchors name wiki rows, ascending, once each, parties >= 1");
    }
    // CAMPSPOTS2: each anchor's zone is its row's zone; slot 9's point is at least 40 yalms from slot 8's.
    {
        bool zoneOk = true;
        bool apart  = true;
        for (const auto& one : camps::kWikiAnchors)
        {
            zoneOk = zoneOk && one.row < camps::kWikiCamps.size() && camps::kWikiCamps[one.row].zone == one.zone;
            if (camps::anchorSlots(one) == 2)
            {
                const auto a = camps::anchorPoint(one, 0);
                const auto b = camps::anchorPoint(one, 1);
                apart        = apart && std::hypot(a.x - b.x, a.z - b.z) >= 40.0f;
            }
        }
        check(zoneOk, "every anchor's zone matches its wiki row");
        check(apart, "slots 8 and 9 stand at least 40 yalms apart");
    }
    check(camps::anchorSlots(camps::Anchor{ 0, 103, 0, 0, 0, 2 }) == 1, "a 2-party post with no second cluster gets one slot");
    {
        const camps::Anchor two{ 0, 103, 1.0f, 2.0f, 3.0f, 2, true, 50.0f, 6.0f, 7.0f };
        check(camps::anchorPoint(two, 0).x == 1.0f && camps::anchorPoint(two, 1).x == 50.0f && camps::anchorPoint(two, 1).z == 7.0f,
              "slot 8 stands on the anchor, slot 9 on the second point");
    }
    check(camps::anchorFor(18).has_value() && camps::anchorFor(66).has_value(), "CAMPSPOTS2 rows 18 and 66 have anchors");
    check(!camps::anchorFor(53), "row 53 (Quicksand Antica, entrance by grid guess only) has no anchor");

    // Spot index: built spots use 0-3; the anchor base and its slots fit the 4-bit index of a spot id.
    check(!camps::anchorSpotIndex(3) && camps::anchorSpotIndex(camps::kAnchorSpotBase), "anchor index is past the built spots");
    check(camps::kAnchorSpotBase + camps::kAnchorSlotsMax <= 16, "anchor slots fit the spot id index bits");

    // Lookup.
    check(camps::anchorFor(0).has_value() && camps::kWikiCamps[0].zone == 103, "row 0 (Valkurm Hill Lizard) has an anchor");
    check(!camps::anchorFor(3), "row 3 (tier-1 goblins, no post camp) has no anchor");
    check(!camps::anchorFor(20), "row 20 (Meriphataud, no landmark matched) has no anchor");
    check(!camps::anchorFor(9999), "an out-of-range row has no anchor");
    {
        const auto beetle = camps::anchorFor(5);
        check(beetle.has_value() && camps::kWikiCamps[5].zone == 120 && beetle->parties == 1, "Sauromugue Diving Beetle anchor supports 1 party");
    }

    // 1-party rule: slots = parties, at most 2.
    check(camps::anchorSlots(camps::Anchor{ 0, 103, 0, 0, 0, 1, true, 50.0f, 0.0f, 0.0f }) == 1, "a 1-party post gets one slot");
    check(camps::anchorSlots(camps::Anchor{ 0, 103, 0, 0, 0, 2, true, 50.0f, 0.0f, 0.0f }) == 2, "a 2-party post gets two slots");
    check(camps::anchorSlots(camps::Anchor{ 0, 103, 0, 0, 0, 8, true, 50.0f, 0.0f, 0.0f }) == camps::kAnchorSlotsMax, "an 8-party post is capped");

    // Nearest-spawn ordering: same floor only, nearest first, stop past the max radius.
    {
        const camps::Anchor             at{ 0, 103, 0.0f, 0.0f, 0.0f, 1 };
        const std::array<camps::SpawnAt, 5> spawns{ {
            { 30.0f, 0.0f, 0.0f, 0.0f },   // 30
            { 0.0f, 2.0f, 50.0f, 5.0f },   // 50 + spread 5
            { 10.0f, 40.0f, 0.0f, 0.0f },  // another floor
            { 200.0f, 0.0f, 0.0f, 0.0f },  // past the max
            { 0.0f, 0.0f, -10.0f, 0.0f },  // 10
        } };
        const auto reach = camps::anchorReach(at, spawns, 12.0f, 25.0f, 80.0f);
        check(reach.inside == 3, "reach takes the 3 same-floor spawns within 80");
        check(reach.radius > 54.9f && reach.radius < 55.1f, "radius covers the farthest taken spawn plus its spread");
        const std::array<camps::SpawnAt, 1> close{ { { 3.0f, 0.0f, 4.0f, 0.0f } } };
        check(camps::anchorReach(at, close, 12.0f, 25.0f, 80.0f).radius == 25.0f, "radius is at least the minimum");
        const std::array<camps::SpawnAt, 1> wide{ { { 70.0f, 0.0f, 0.0f, 40.0f } } };
        check(camps::anchorReach(at, wide, 12.0f, 25.0f, 80.0f).radius == 80.0f, "a wide roam region is capped at the maximum");
    }

    // Choice: switch off is today's pick whatever the row has.
    check(camps::chooseAnchor(false, true, true) == camps::AnchorChoice::TodaysPick, "switch off: today's pick");
    check(camps::chooseAnchor(true, false, true) == camps::AnchorChoice::TodaysPick, "no anchor on the row: today's pick");
    check(camps::chooseAnchor(true, true, false) == camps::AnchorChoice::TodaysPick, "anchor claimed or dry: today's pick");
    check(camps::chooseAnchor(true, true, true) == camps::AnchorChoice::Anchor, "anchor free with prey: the anchor");

    // Fix round 1b: an in-zone walk failure to an anchor bans the point and does not count against the zone.
    {
        const auto anchorInZone = camps::anchorWalkFail(true, true);
        check(anchorInZone.banPoint && !anchorInZone.countZone, "anchor walk ran out in zone: ban the point, zone not counted");
        const auto anchorRoad = camps::anchorWalkFail(true, false);
        check(!anchorRoad.banPoint && anchorRoad.countZone, "anchor walk short of the zone: zone counted as before");
        const auto builtInZone = camps::anchorWalkFail(false, true);
        check(!builtInZone.banPoint && builtInZone.countZone, "built spot walk: zone counted as before");
        bots::campreach::CampBanBook book;
        check(!bots::campreach::campPointBanned(book, 103, 888.3f, -244.5f, 1000), "point not banned before the failure");
        camps::banAnchorPoint(book, 103, 888.3f, -244.5f, 1000);
        check(bots::campreach::campPointBanned(book, 103, 888.3f, -244.5f, 2000), "one failure bans an anchor point");
        check(!bots::campreach::campPointBanned(book, 103, 888.3f, -244.5f, 1000 + bots::campreach::kCampBanMs), "the ban ends after a day");
        check(!bots::campreach::campPointBanned(book, 120, 888.3f, -244.5f, 2000), "the ban is per zone");
    }
    // Fix round 2: the 40-yalm guard around a held 1-party anchor.
    {
        const camps::XZ                 at{ 0.0f, 0.0f };
        const std::array<camps::XZ, 3>  spots{ { { 10.0f, 0.0f }, { 0.0f, 39.0f }, { 60.0f, 0.0f } } };
        const auto                      held = camps::anchorGuardKeep(spots, at, true);
        check(!held[0] && !held[1] && held[2], "held 1-party anchor: spots within 40 are skipped, the far one kept");
        const auto free = camps::anchorGuardKeep(spots, at, false);
        check(free[0] && free[1] && free[2], "anchor not held: every spot kept");
        const std::array<camps::XZ, 2> close{ { { 5.0f, 5.0f }, { -20.0f, 0.0f } } };
        const auto                     all = camps::anchorGuardKeep(close, at, true);
        check(all[0] && all[1], "every spot within 40: all kept (today's pick, no wait)");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
