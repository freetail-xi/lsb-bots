// S415 R52: errand trip caps, quest gates and groups, the Area stand, the errand death guard. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/quest_group_test.cc -o /tmp/quest_group_test && /tmp/quest_group_test

#include "bot_npc_reach.h"
#include "bot_quest_group.h"

#include <cmath>
#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = {})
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

namespace qg = bots::questgroup;

int main()
{
    // ---- (1) errand caps ----
    // The live refusals: Bastok -> La Theine (Crystal Line) and the Jeuno ring price 36-39 min (JOB_FINDINGS R34c),
    // over the 30-min hop cap. The planner compares the price with tripCapMinutes.
    check(qg::tripCapMinutes(false, "mission", 30, 90) == 30, "off: a mission keeps MOVE_HOP_MINUTES (the 41.5.32 refusal)");
    check(39.0 > qg::tripCapMinutes(false, "bag", 30, 90), "off: a 39-min Gobbiebag road is over the cap (red before R52)");
    check(qg::tripCapMinutes(true, "mission", 30, 90) == 90, "on: a mission plans against QUEST_TRIP_MINUTES");
    check(qg::tripCapMinutes(true, "subjob", 30, 90) == 90, "on: a subjob item walk keeps the errand cap");
    check(qg::legClock(true, "subjob"), "leg clock: a subjob item walk is an errand");
    check(39.0 <= qg::tripCapMinutes(true, "bag", 30, 90), "on: the 39-min Gobbiebag road fits");
    check(qg::tripCapMinutes(true, "hourglass", 30, 90) == 90, "on: the hourglass is an errand");
    check(qg::tripCapMinutes(true, "camp", 30, 90) == 30, "on: a camp head-out keeps the hop cap");
    check(qg::tripCapMinutes(true, "party", 30, 90) == 30, "on: a party walk keeps the hop cap");
    check(qg::tripCapMinutes(true, "pfollow", 30, 90) == 30, "on: pfollow keeps the hop cap");
    check(qg::tripCapMinutes(true, "citizen", 30, 90) == 30, "on: a citizen trip keeps the hop cap");
    check(qg::tripCapMinutes(true, "mission", 30, 20) == 30, "on: a quest cap under the hop cap never lowers it");
    check(qg::legClock(true, "mission") && qg::legClock(true, "bag") && !qg::legClock(true, "camp"), "leg clock: errands only");
    check(!qg::legClock(false, "mission"), "leg clock: off keeps the whole-trip clock");

    // ---- (3) gates ----
    check(qg::needLevel(qg::GateKind::Battlefield, 10, 15) == 15, "save the children: lv 10 needs 15");
    check(qg::needLevel(qg::GateKind::Farm, 10, 14) == 14, "farm: Onyx Quadav lv 14 needs 14");
    check(qg::needLevel(qg::GateKind::Farm, 12, 10) == 13, "farm refused for a link at Even Match: one level up");
    check(qg::needLevel(qg::GateKind::Farm, 10, 0) == 11, "farm: unknown level: one level up");
    check(qg::needLevel(qg::GateKind::Fight, 12, 16) == 16, "fight: Warchief Vatgit lv 16");
    check(qg::needLevel(qg::GateKind::Fight, 98, 120) == 99, "need is capped at 99");
    check(qg::gateHolds(false, 10, 15), "solo lv 10 under 15: held");
    check(!qg::gateHolds(true, 10, 15), "partied: not held (the party path takes it)");
    check(!qg::gateHolds(false, 15, 15), "at the level: open");

    // ---- (3) groups ----
    using Row = qg::GateRow;
    const Row a{ 100, 0, 2, 10, true };
    const Row b{ 200, 0, 2, 11, true };
    const Row c{ 300, 0, 2, 10, true };
    const Row other{ 150, 0, 3, 10, true };   // another step
    const Row otherNat{ 160, 1, 2, 10, true }; // another nation
    const Row busy{ 120, 0, 2, 10, false };    // partied / invited / real player
    {
        const auto ids = qg::pickGroup(a, { a, b, other, otherNat, busy }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.size() == 1 && ids[0] == 200, "battlefield: the lowest id invites the one other free bot on its step");
    }
    {
        const auto ids = qg::pickGroup(b, { a, b }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.empty(), "only the lowest id invites (no two bots inviting each other)");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b, c, Row{ 400, 0, 2, 10, true } }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.size() == 2 && ids[0] == 200 && ids[1] == 300, "group capped at 3 (leader included), lowest ids");
    }
    {
        const auto ids = qg::pickGroup(a, { a }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.empty(), "alone: no group");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b }, qg::GateKind::Battlefield, 40, qg::kGroupCap);
        check(ids.empty(), "rank-2 battlefield (floor 40) at lv 10: level first, no group");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b }, qg::GateKind::Farm, 12, qg::kGroupCap);
        check(ids.empty(), "farm: two bots are not a group (3 needed)");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b, c }, qg::GateKind::Farm, 13, qg::kGroupCap);
        check(ids.size() == 2, "farm: three lv 10-11 bots take a lv 13 dropper (Tough for each)");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b, c }, qg::GateKind::Farm, 22, qg::kGroupCap);
        check(ids.empty(), "farm: Greater Quadav lv 22 for lv 10 bots: level first");
    }
    {
        const auto ids = qg::pickGroup(a, { a, b, busy }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.size() == 1 && ids[0] == 200, "a busy bot with a lower id neither leads nor is invited");
    }

    // ---- (3b) NMs by level, not con ----
    check(qg::bossFightRefused(false, false, 1, false, 12, 16), "Warchief Vatgit lv 16, solo lv 12: refused");
    check(!qg::bossFightRefused(false, false, 1, false, 18, 16), "solo lv 18 vs lv 16 NM: taken (whatever its con says)");
    check(qg::bossFightRefused(false, false, 1, false, 17, 16), "solo lv 17 vs lv 16: refused (solo needs +2)");
    check(!qg::bossFightRefused(false, false, 2, false, 13, 16), "party of 2, lowest lv 13 vs 16: taken");
    check(qg::bossFightRefused(false, false, 2, false, 12, 16), "party of 2, lowest lv 12 vs 16: refused");
    check(!qg::bossFightRefused(false, false, 3, true, 11, 16), "party of 3 with a healer, lowest lv 11 vs 16: taken");
    check(qg::bossFightRefused(false, false, 3, false, 11, 16), "party of 3, no healer, lowest lv 11 vs 16: refused");
    check(!qg::bossFightRefused(true, false, 1, false, 10, 30), "a runner's fight is the runner's call");
    // The old "SAFE_SOLO_PICKS off: as before" case was the retired switch. An unpartied NM under the level is refused.
    check(qg::needLevel(qg::GateKind::Fight, 12, 16 - qg::bossSlack(1, false)) == 18, "an NM gate needs the NM's level + 2 solo");

    // ---- (4) the geyser box ----
    {
        const float cx = -133.1f;
        const float cz = 133.2f;
        const float x0 = -133.5f, z0 = 132.6f, x1 = -132.7f, z1 = 133.8f;
        check(!qg::insideBox(cx + 3.9f, cz, x0, z0, x1, z1), "kStand 4: arrived 3.9 yalms off the geyser, outside the box (red before R52)");
        bool all = true;
        for (int i = 0; i < 16; ++i)
        {
            const float t = static_cast<float>(i) * 3.14159265f / 8.0f;
            all       = all && qg::insideBox(cx + qg::kAreaStand * std::cos(t), cz + qg::kAreaStand * std::sin(t), x0, z0, x1, z1);
        }
        check(all, "kAreaStand: any stand within it is inside the 0.8 x 1.2 box");
        check(qg::kAreaStep < qg::kAreaStand, "the walk stops inside the stand");

        // GEYSER_STEP_FIX. Positions from the public Dangruf Wadi navmesh and the server's npcs.yaml.
        namespace nr = bots::npcreach;
        const auto slotIn = [&](const float x, const float z, const float reach)
        {
            bool any = false;
            for (int slot = 0; slot < 8; ++slot)
            {
                const float a = static_cast<float>(slot) * 3.14159265f / 4.0f;
                const float r = nr::slotRadius(slot, reach);
                any           = any || qg::insideBox(x + r * std::cos(a), z + r * std::sin(a), x0, z0, x1, z1);
            }
            return any;
        };
        check(nr::ringFits(4.0f), "a walk asked for 4 yalms takes a ring slot");
        check(!slotIn(cx, cz, 4.0f), "no slot round the point is in the box (why the event never started)");
        check(!slotIn(-133.394f, 133.122f, 0.0f), "nor round the unnamed NPC on the geyser (NPC_REACH_FIX off)");

        const float meshX = -130.0f, meshY = 2.45f, meshZ = 142.0f; // the mesh point nearest the approach
        const float rawOff = std::hypot(cx - meshX, 3.0f - meshY, cz + qg::kAreaBack - meshZ);
        check(rawOff > 4.0f && rawOff <= qg::kAreaSnap, "the approach is further from the mesh than goTo may stop, and inside the snap");
        const float in = std::hypot(cx - meshX, 3.0f - meshY, cz - meshZ);
        check(in - 4.0f > 0.72f + 4.0f, "stopping 4 short of the snapped approach is still well outside the box: walking in is an entry");
        check(qg::areaWalksIn(true, true, in + 4.0f), "from anywhere the approach may stop, the bot walks to the point itself");
        check(!qg::areaWalksIn(true, true, 60.0f), "far off (after a death, a chase): the usual walk");
        check(!qg::areaWalksIn(true, false, 5.0f), "another zone: the usual walk");
        check(!qg::areaWalksIn(false, true, 5.0f), "switch off: the usual walk");
        // moveToward asks for a path that stops at 0.75 of the step, and the server ends it up to 0.2 earlier (pathfind.cpp).
        check(qg::kAreaStep * 0.75f + 0.2f <= qg::kAreaStand + 0.001f, "the path's own end is inside the stand");
    }

    // ---- (5) death loop ----
    check(qg::runnerFarmRefused(false, 7), "THF18 vs a lv 26 Ghoul (IT), alone: refused");
    check(qg::runnerFarmRefused(false, qg::kVeryTough), "Very Tough, alone: refused");
    // The old "Tough kept" and "SAFE_SOLO_PICKS off keeps IT" cases were retired switches.
    check(qg::runnerFarmRefused(false, 5), "Tough, alone: refused");
    check(!qg::runnerFarmRefused(true, 7), "partied: kept");
    {
        qg::DeathBook book;
        const std::int64_t min = 60 * 1000;
        check(qg::noteDeath(book, 1, 3001, 0) == 1, "first death");
        check(qg::noteDeath(book, 1, 3001, 90 * 1000) == 2, "second death 1.5 min later (the Vushili loop)");
        check(qg::noteDeath(book, 1, 3001, 180 * 1000) == qg::kDeathLimit, "third death in the hour: the guard fires");
        qg::DeathBook slow;
        qg::noteDeath(slow, 0, 7, 0);
        qg::noteDeath(slow, 0, 7, 40 * min);
        check(qg::noteDeath(slow, 0, 7, 100 * min) == 2, "deaths older than the hour drop out");
        check(qg::noteDeath(slow, 0, 8, 101 * min) == 1, "another step starts over");
        check(qg::noteDeath(slow, 1, 8, 102 * min) == 1, "another trip kind starts over");
    }

    // ---- UNBLOCK_GRANTS ----
    {
        const std::int64_t h = 60LL * 60 * 1000;
        check(!qg::farmGrantDue(false, qg::GateKind::Farm, 3 * h), "grants off: no item");
        check(!qg::farmGrantDue(true, qg::GateKind::Farm, h), "farm gate 1 h: not yet");
        check(qg::farmGrantDue(true, qg::GateKind::Farm, 2 * h), "farm gate 2 h with no group: the item");
        check(!qg::farmGrantDue(true, qg::GateKind::Battlefield, 10 * h), "a battlefield is never granted");
        check(!qg::farmGrantDue(true, qg::GateKind::Fight, 10 * h), "a fight is not granted");
        check(qg::kDeathZoneLimit == 2, "no warp into a zone after 2 errand deaths there in the hour");
    }

    // ---- S415 R52c ----
    {
        // agy R52 #2: San d'Oria 1-3 (battlefield floor 15, slack 5): lv 8 low id, lv 11/12/13 higher ids.
        const Row low{ 100, 0, 2, 8, true };
        const Row r200{ 200, 0, 2, 11, true };
        const Row r300{ 300, 0, 2, 12, true };
        const Row r400{ 400, 0, 2, 13, true };
        const std::vector<Row> rows{ low, r200, r300, r400 };
        check(qg::pickGroup(low, rows, qg::GateKind::Battlefield, 15, qg::kGroupCap).empty(), "R52c: an under-levelled bot does not lead");
        const auto ids = qg::pickGroup(r200, rows, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(ids.size() == 2 && ids[0] == 300 && ids[1] == 400, "R52c: the lowest qualifying id leads the qualifying bots");
        check(qg::pickGroup(r300, rows, qg::GateKind::Battlefield, 15, qg::kGroupCap).empty(), "R52c: still only one inviter");
        // A low bot in the middle of the ids no longer takes a seat from a qualifying one.
        const Row mid{ 250, 0, 2, 8, true };
        const auto ids2 = qg::pickGroup(r200, { r200, mid, r300, r400 }, qg::GateKind::Farm, 14, qg::kGroupCap);
        check(ids2.size() == 2 && ids2[0] == 300 && ids2[1] == 400, "R52c: a farm group skips the low id and fills from the next ones");
    }
    {
        // agy R52 #1: the party path needs a group that can take the step.
        check(!qg::partyTakes(qg::GateKind::Farm, 2, 11, 13), "R52c: a farm step with 2 on it waits for the third joiner");
        check(qg::partyTakes(qg::GateKind::Farm, 3, 10, 13), "R52c: 3 on the farm step within 3 levels: the party takes it");
        check(qg::partyTakes(qg::GateKind::Battlefield, 2, 10, 15), "R52c: 2 on the battlefield within 5: taken");
        check(!qg::partyTakes(qg::GateKind::Battlefield, 2, 9, 15), "R52c: 2 on the battlefield, one 6 under: not taken");
    }
    {
        // review 3: a gate opening never lowers a death guard's backoff.
        check(qg::reopenAt(1000, 0) == 0, "R52c: no death hold: the step runs now");
        check(qg::reopenAt(1000, 500) == 0, "R52c: an old death hold is over");
        check(qg::reopenAt(1000, 7'200'000) == 7'200'000, "R52c: a live death hold is kept");
    }
    {
        // agy R52 #3: errand deaths by zone; a transit-zone death keeps the killer zone's record.
        const std::int64_t min = 60 * 1000;
        qg::ZoneDeaths deaths;
        deaths.note(194, 0, qg::kDeathWindowMs);
        deaths.note(194, 5 * min, qg::kDeathWindowMs);
        deaths.note(120, 9 * min, qg::kDeathWindowMs);
        check(deaths.count(194, 10 * min, qg::kDeathWindowMs) == 2, "R52c: two deaths in Outer Horutoto stay after a death elsewhere");
        check(deaths.count(120, 10 * min, qg::kDeathWindowMs) == 1, "R52c: the transit zone has its own count");
        check(deaths.count(194, 61 * min, qg::kDeathWindowMs) == 1, "R52c: deaths older than the hour drop out of the count");
        deaths.note(1, 200 * min, qg::kDeathWindowMs);
        check(deaths.rows.size() == 1, "R52c: old rows are pruned on the next death");
        qg::DeathBook bag;
        qg::noteDeath(bag, 4, 0, 0);
        qg::noteDeath(bag, 4, 0, min);
        check(qg::noteDeath(bag, 4, 0, 2 * min) == qg::kDeathLimit, "R52c: three Gobbiebag deaths in the hour: the guard fires");
    }
    check(qg::kGrantRetryMs == 10LL * 60 * 1000 && qg::kGateTickMs == 5000 && qg::kReinviteMs == 30LL * 60 * 1000, "R52c: retry, tick and re-invite clocks");

    // Even-only is always on. A party is never refused. The old "even only off" case was the retired switch.
    check(qg::runnerFarmRefused(false, qg::kTough), "even only: Tough, alone, refused");
    // The old "Tough refused even when SAFE_SOLO_PICKS is off" case was the retired switch. Even-only already refuses Tough.
    check(!qg::runnerFarmRefused(false, qg::kEvenMatch), "even only: Even Match, alone, kept");
    check(!qg::runnerFarmRefused(true, qg::kTough), "even only: a party keeps Tough");
    check(qg::runnerFarmRefused(false, qg::kVeryTough), "even only: Very Tough still refused");

    // farmSpotPrefer's rank: an Even Match spawn beats a Tough one in the same zone when both are up.
    {
        qg::FarmCandidate tough;
        tough.up       = true;
        tough.prefer   = true;
        tough.conKnown = true;
        tough.con      = qg::kTough;
        qg::FarmCandidate even;
        even.up       = true;
        even.prefer   = true;
        even.conKnown = true;
        even.con      = qg::kEvenMatch;
        const std::vector<qg::FarmCandidate> rows{ tough, even };
        check(qg::farmSpotIndex(rows, false) == 0, "unfiltered rank: the first up spawn in the preferred zone");
        check(qg::farmSpotIndex(rows, true) == 1, "even only: the Even Match spawn, not the Tough one");
        qg::FarmCandidate onlyTough = tough;
        check(qg::farmSpotIndex({ onlyTough }, true) == -1, "even only: no Even Match source, the step waits");
        qg::FarmCandidate down;
        down.prefer = true;
        check(qg::farmSpotIndex({ tough, down }, true) == 1, "even only: a down preferred spawn is kept when the up one is Tough");
    }

    // ERRAND_DEATH_LEVEL_GATE: held until level+1 or a party.
    check(qg::deathLevelHolds(18, 18, false), "level gate: still 18, alone, held");
    check(qg::deathLevelHolds(18, 17, false), "level gate: a lower level is still held");
    check(!qg::deathLevelHolds(18, 19, false), "level gate: level 19 lifts it");
    check(!qg::deathLevelHolds(18, 18, true), "level gate: a party lifts it");

    const std::int64_t gateAt = 1'700'000'000'000;
    const std::int64_t day    = qg::kLevelGateMaxMs;
    check(qg::deathGateWaitLevel(3, 50, 75) == false, "limit break: do not wait for a level");
    check(qg::deathGateWaitLevel(0, 75, 75) == false, "at the level cap: do not wait for a level");
    check(qg::deathGateWaitLevel(0, 18, 75), "below the cap: wait for a level");
    check(qg::deathLevelHolds(18, 18, false, true, gateAt, gateAt + day - 1), "nation: still held just before 24 h");
    check(!qg::deathLevelHolds(18, 18, false, true, gateAt, gateAt + day), "nation: the 24 h wall lifts, the mission does not freeze");
    check(qg::deathLevelHolds(50, 50, false, false, gateAt, gateAt + 60LL * 60 * 1000), "at the cap, no party: held");
    check(!qg::deathLevelHolds(50, 50, true, false, gateAt, gateAt + 60LL * 60 * 1000), "at the cap, a party lifts it");
    check(!qg::deathLevelHolds(50, 51, false, false, gateAt, gateAt + day), "at the cap: 24 h lifts it without a level");
    check(qg::errandBackoffMs(false) == qg::kLevelGateMaxMs, "solo level gate: the backoff is the 24 h wall");
    check(qg::errandBackoffMs(true) == qg::kDeathBackoffMs, "in a party: the old 2 h backoff");
    // The old "gate off: a solo bot backs off 2 h" case was the retired switch.
    check(qg::gateReplaces(1, true, 0), "a nation gate replaces a subjob gate");
    check(!qg::gateReplaces(0, true, 0), "the same kind does not replace itself");
    check(!qg::gateReplaces(1, false, 0), "nothing held: nothing to replace");

    // QUEST_GROUPS_FIX. The 6-hour loop: a throttled tick after the 5/10/20 backoff does not hold, so the solo retry starts.
    check(!qg::gateTickHolds(true, true, false), "off: a throttled tick does not hold a live gate");
    check(qg::gateTickHolds(true, false, false), "off: the unthrottled tick holds");
    check(!qg::gateTickHolds(false, false, true), "fix: a dead gate does not hold");
    check(qg::gateTickHolds(true, true, true), "fix: a throttled tick still holds, so the backoff cannot start the solo retry");

    // Save the Children: floor 15 is a solo floor. The battlefield has no entry level. lv 12-14 can enter and can group.
    check(qg::battlefieldEntryLevel(32, 140) == 0, "save the children: no entry level");
    check(!qg::belowEntry(12, qg::battlefieldEntryLevel(32, 140)), "lv 12 can enter save the children");
    check(qg::belowEntry(12, 15), "a real entry of 15 leaves a lv 12 to level");
    check(qg::groupCanTake(qg::GateKind::Battlefield, 2, 12, 15), "two lv 12 bots are inside the battlefield slack of 15");

    // Warchief Vatgit: three Windurst lv 15. The old picker needs them free, same nation and fact, and three of them.
    // Two still on the retry are not free, so the look sees one bot. The fix keys the npc, any nation, and counts them.
    {
        const auto vatgit = qg::fightKey(static_cast<std::uint8_t>(qg::GateKind::Fight), 140, 17350665u);
        const auto bastok = qg::fightKey(static_cast<std::uint8_t>(qg::GateKind::Fight), 140, 17350665u);
        const auto other  = qg::fightKey(static_cast<std::uint8_t>(qg::GateKind::Battlefield), 140, 32u);
        check(vatgit == bastok && vatgit != other, "Vatgit is one fight across nations; save the children is not that fight");
        qg::GateRow lead{ 10, 2, 139, 15, true, vatgit, 0 };
        qg::GateRow mid{ 20, 2, 139, 15, true, vatgit, 0 };
        qg::GateRow last{ 30, 2, 139, 15, true, vatgit, 0 };
        qg::GateRow bastokBot{ 40, 1, 102, 15, true, bastok, 0 };
        qg::GateRow low{ 5, 2, 139, 12, true, vatgit, 0 };
        qg::GateRow gated{ 15, 0, 9, 12, true, other, 15 };
        const int need = 16 - qg::bossSlack(1, false);
        check(need == 18, "Vatgit solo need is 18");
        qg::GateRow busyMid = mid;
        busyMid.free        = false;
        qg::GateRow busyLast = last;
        busyLast.free        = false;
        check(qg::pickGroup(lead, { lead, busyMid, busyLast }, qg::GateKind::Fight, need, qg::kGroupCap).empty(),
              "old: two bots still on the retry are not free, so three lv 15s never group");
        const auto ids = qg::pickStuck(lead, { lead, mid, last, bastokBot, low }, qg::GateKind::Fight, need, qg::kGroupCap);
        check(ids.size() == 2 && ids[0] == 20 && ids[1] == 30, "fix: the three lv 15s group; the lv 12 is outside the slack");
        const auto withBastok = qg::pickStuck(lead, { lead, mid, bastokBot }, qg::GateKind::Fight, need, qg::kGroupCap);
        check(withBastok.size() == 2 && withBastok[0] == 20 && withBastok[1] == 40, "fix: a Bastok bot on the same npc fills the third seat");
        check(qg::pickStuck(gated, { gated, qg::GateRow{ 16, 0, 9, 13, true, other, 15 } }, qg::GateKind::Battlefield, 15, qg::kGroupCap).empty(),
              "fix: an entry level of 15 does not group lv 12-13");
        qg::GateRow child{ 10, 0, 9, 12, true, other, 0 };
        qg::GateRow child2{ 20, 0, 9, 14, true, other, 0 };
        const auto kids = qg::pickStuck(child, { child, child2 }, qg::GateKind::Battlefield, 15, qg::kGroupCap);
        check(kids.size() == 1 && kids[0] == 20, "fix: save the children lv 12 and 14 group (no entry level)");
    }

    // A trusts-only party is solo for the gate and the party wait. Switch off, a party is a party.
    check(qg::partyCountsAsSolo(true, false, false), "no party: solo");
    check(!qg::partyCountsAsSolo(true, true, false), "a party of bots is not solo");
    check(!qg::partyCountsAsSolo(false, true, true), "switch off: a trust party still counts as a party");
    check(qg::partyCountsAsSolo(true, true, true), "switch on: a party formed by trusts is solo");

    // Levelling stops only when a peer is on the same fight. A lone bot, and an artifact gate, still level.
    check(!qg::groupSkipsLevel(false, true, true, 2), "fix off: the ladder is unchanged");
    check(!qg::groupSkipsLevel(true, true, true, 0), "lone bot: no peer, so it levels");
    check(qg::groupSkipsLevel(true, true, true, 1), "a peer on the fight: skip the ladder");
    check(!qg::groupSkipsLevel(true, false, true, 2), "not a fight: the ladder stays");
    check(!qg::groupSkipsLevel(true, true, false, 2), "under the slack: level, even with a peer");
    check(qg::withinGroupSlack(qg::GateKind::Fight, 15, 0, 18), "lv 15 is inside fight slack 3 of need 18");
    check(!qg::withinGroupSlack(qg::GateKind::Fight, 14, 0, 18), "lv 14 is under that slack");

    {
        const auto key = qg::fightKey(static_cast<std::uint8_t>(qg::GateKind::Fight), 140, 17350665u);
        qg::GateRow lead{ 30, 2, 139, 15, false, key, 0 };
        qg::GateRow mate{ 20, 2, 139, 15, false, key, 0 };
        qg::GateRow free{ 40, 1, 102, 15, true, key, 0 };
        qg::GateRow low{ 50, 2, 139, 12, true, key, 0 };
        const auto fill = qg::pickFill(lead, { lead, mate, free, low }, qg::GateKind::Fight, 18, 1);
        check(fill.size() == 1 && fill[0] == 40, "a short fight party invites the free bot, not the one under the slack");
        check(qg::pickFill(lead, { free }, qg::GateKind::Fight, 18, 0).empty(), "no open seat: nobody is invited");
        check(qg::fightKey(static_cast<std::uint8_t>(qg::GateKind::Fight), 0, 17350665u) == 0, "a gate with no zone is not a fight key");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
