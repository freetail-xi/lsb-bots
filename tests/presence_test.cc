// Standalone corpus for zone presence. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/presence_test.cc -o /tmp/presence_test && /tmp/presence_test

#include "bot_presence.h"

#include <algorithm>
#include <iostream>
#include <string>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = {})
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name;
        if (!detail.empty())
        {
            std::cout << "  " << detail;
        }
        std::cout << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name;
    if (!detail.empty())
    {
        std::cout << "  " << detail;
    }
    std::cout << "\n";
}

auto floorOf(const uint16_t zone) -> bots::presence::Floor
{
    for (const auto& floor : bots::presence::kFloors)
    {
        if (floor.zone == zone)
        {
            return floor;
        }
    }
    return {};
}

auto botAt(const uint32_t id, const uint8_t level, const uint8_t nation, const uint16_t zone) -> bots::presence::BotFact
{
    bots::presence::BotFact bot;
    bot.id     = id;
    bot.level  = level;
    bot.nation = nation;
    bot.zone   = zone;
    bot.post   = bots::presence::Post::Idle;
    bot.inCity = true;
    bot.online = true;
    return bot;
}

auto shortWest() -> bots::presence::PlanIn
{
    static bots::presence::ZoneHave have{ 100, 0, 0, false };
    bots::presence::PlanIn          in;
    in.enabled = true;
    in.have    = &have;
    in.haveN   = 1;
    return in;
}

void testFloors()
{
    const auto& rows = bots::presence::kFloors;
    check(rows.size() == 15, "floor count", std::to_string(rows.size()));

    const uint16_t starters[] = { 100, 101, 106, 107, 115, 116 };
    for (const auto zone : starters)
    {
        const auto floor = floorOf(zone);
        check(floor.lo == 1 && floor.hi == 10 && floor.solo == 6 && floor.party == 0, "starter floor", floor.name);
    }
    check(floorOf(100).nation == 0 && floorOf(106).nation == 1 && floorOf(115).nation == 2, "starter nations");

    check(floorOf(102).lo == 6 && floorOf(102).hi == 15 && floorOf(102).solo == 3 && floorOf(102).party == 0, "La Theine is solo");
    check(floorOf(108).party == 0 && floorOf(117).party == 0, "other plateaus are solo");
    check(floorOf(102).nation == 0 && floorOf(108).nation == 1 && floorOf(117).nation == 2, "plateau nations");

    check(floorOf(103).lo == 10 && floorOf(103).hi == 18 && floorOf(103).solo == 3 && floorOf(103).party == 1, "Valkurm band");
    check(floorOf(118).lo == 12 && floorOf(118).hi == 19 && floorOf(118).party == 1 && floorOf(118).nation == 2, "Buburimu band");
    check(floorOf(104).lo == 18 && floorOf(104).hi == 25 && floorOf(104).party == 1 && floorOf(104).nation == 0, "Jugner band");
    check(floorOf(109).nation == 1 && floorOf(119).nation == 2 && floorOf(126).nation == bots::presence::kAnyNation, "marsh mountain qufim");
    check(floorOf(126).lo == 18 && floorOf(126).hi == 25 && floorOf(126).party == 1, "Qufim band");

    auto patched = bots::presence::floorTable("100=2, 103=1, 999=4");
    const auto west = std::find_if(patched.begin(), patched.end(), [](const bots::presence::Floor& floor) { return floor.zone == 100; });
    const auto dunes = std::find_if(patched.begin(), patched.end(), [](const bots::presence::Floor& floor) { return floor.zone == 103; });
    check(west != patched.end() && west->solo == 2 && west->party == 0, "override solo floor");
    check(dunes != patched.end() && dunes->solo == 1 && dunes->party == 1, "override leaves the party floor");
}

void testExclusions()
{
    const auto base = botAt(7, 5, 0, 230);
    auto in = shortWest();
    in.bots = &base;
    in.botN = 1;
    const auto sent = bots::presence::plan(in);
    check(sent.size() == 1 && sent[0].zone == 100 && !sent[0].party, "idle city bot is sent");

    const auto reject = [&](const char* name, const bots::presence::BotFact& bot)
    {
        auto local = shortWest();
        local.bots = &bot;
        local.botN = 1;
        check(bots::presence::plan(local).empty(), name);
    };

    auto offline = base;
    offline.online = false;
    reject("offline", offline);

    auto partied = base;
    partied.partied = true;
    reject("partied", partied);

    auto realParty = base;
    realParty.realParty = true;
    reject("real player's party", realParty);

    auto withPlayer = base;
    withPlayer.withPlayer = true;
    reject("with a player", withPlayer);

    auto mission = base;
    mission.mission = true;
    reject("mission", mission);

    auto errand = base;
    errand.errand = true;
    reject("errand", errand);

    auto shop = base;
    shop.shop = true;
    reject("shop trip", shop);

    auto crowd = base;
    crowd.crowdHeld = true;
    reject("crowd hold", crowd);

    auto other = base;
    other.post = bots::presence::Post::Other;
    reject("not idle or seeking", other);

    auto fieldIdle = base;
    fieldIdle.post   = bots::presence::Post::StandIdle;
    fieldIdle.inCity = false;
    fieldIdle.zone   = 101;
    reject("standIdle outside a city", fieldIdle);

    auto low = base;
    low.level = 0;
    reject("level outside the band", low);

    auto high = base;
    high.level = 11;
    reject("level above the starter band", high);

    auto walking = base;
    walking.onMeet = true;
    walking.inCity = false;
    walking.zone   = 100;
    reject("meet already left the city", walking);

    bots::presence::ZoneHave claimed{ 100, 0, 0, true };
    auto claimedIn = shortWest();
    claimedIn.have = &claimed;
    claimedIn.bots = &base;
    claimedIn.botN = 1;
    check(bots::presence::plan(claimedIn).empty(), "camp claim refusal");

    bots::presence::RouteFact closed{ 7, 100, 6, true };
    auto closedIn = shortWest();
    closedIn.bots    = &base;
    closedIn.botN    = 1;
    closedIn.routes  = &closed;
    closedIn.routeN  = 1;
    check(bots::presence::plan(closedIn).empty(), "closed trip");

    bots::presence::RouteFact over{ 7, 100, 25, false };
    auto overIn = shortWest();
    overIn.hopMinutes = 30;
    overIn.bots       = &base;
    overIn.botN       = 1;
    overIn.routes     = &over;
    overIn.routeN     = 1;
    check(bots::presence::plan(overIn).empty(), "over the hop offer");

    auto seeking = base;
    seeking.post = bots::presence::Post::Seeking;
    auto seekIn = shortWest();
    seekIn.bots = &seeking;
    seekIn.botN = 1;
    check(bots::presence::plan(seekIn).size() == 1, "seeking in a city");

    auto stood = base;
    stood.post = bots::presence::Post::StandIdle;
    auto stoodIn = shortWest();
    stoodIn.bots = &stood;
    stoodIn.botN = 1;
    check(bots::presence::plan(stoodIn).size() == 1, "standIdle in a city");

    auto fresh = base;
    fresh.post = bots::presence::Post::JustLogged;
    auto freshIn = shortWest();
    freshIn.bots = &fresh;
    freshIn.botN = 1;
    check(bots::presence::plan(freshIn).size() == 1, "just logged in");

    // R5: a meet is never taken, whatever MEET_FIX says, even while the bot is still in the city.
    auto meet = base;
    meet.onMeet = true;
    meet.inCity = true;
    reject("R5 meet still in the city", meet);
    auto meetSeeking = meet;
    meetSeeking.post = bots::presence::Post::Seeking;
    reject("R5 seeking bot with a meet", meetSeeking);

    // R3: the bots presenceMaintain and presenceTally leave out are not eligible either (presenceSeek uses this filter).
    auto leaving = base;
    leaving.leaving = true;
    reject("R3 logging out", leaving);
    auto citizen = base;
    citizen.citizen = true;
    reject("R3 citizen", citizen);
    auto cohort = base;
    cohort.cohort = true;
    reject("R3 cohort bot", cohort);
    auto cohortSeek = cohort;
    cohortSeek.post = bots::presence::Post::Seeking;
    reject("R3 seeking cohort bot", cohortSeek);

    // R2: a bot held for this zone is skipped; a hold on another zone does not matter.
    auto held = base;
    held.held = bots::presence::floorBit(100);
    reject("R2 held for this zone", held);
    auto heldElse = base;
    heldElse.held = bots::presence::floorBit(101);
    auto heldElseIn = shortWest();
    heldElseIn.bots = &heldElse;
    heldElseIn.botN = 1;
    check(bots::presence::plan(heldElseIn).size() == 1, "R2 a hold on another zone still sends");
}

void testHolds()
{
    bots::presence::ZoneHolds<int> holds;
    holds.add(7, 100, 15);
    check(holds.has(7, 100, 0) && holds.has(7, 100, 14), "R2 hold lasts until its time");
    check(!holds.has(7, 100, 15), "R2 hold ends at its time");
    check(!holds.has(7, 101, 0) && !holds.has(8, 100, 0), "R2 hold is per bot and zone");
    check(holds.mask(7, 0) == bots::presence::floorBit(100), "R2 mask names the held floor");
    holds.add(7, 103, 30);
    check(holds.mask(7, 20) == bots::presence::floorBit(103), "R2 mask drops an ended hold");
    holds.add(7, 103, 10);
    check(holds.has(7, 103, 25), "R2 a shorter re-add keeps the longer hold");
    holds.prune(20);
    check(holds.size() == 1, "R2 prune drops ended rows", std::to_string(holds.size()));
    check(bots::presence::floorBit(230) == 0, "R2 a city is not a floor bit");
    check(bots::presence::kHoldMinutes >= 10, "R2 hold is minutes, not one check");

    // R8: a login whose arm failed is held for that zone. The next pick for that bot goes elsewhere.
    bots::presence::ZoneHave both[] = { { 100, 0, 0, false, false }, { 101, 0, 0, false, false } };
    bots::presence::PlanIn world;
    world.enabled = true;
    world.have    = both;
    world.haveN   = 2;
    const auto first = bots::presence::loginPick(4, 0, world);
    const auto again = bots::presence::loginPick(4, 0, world, false, bots::presence::floorBit(first.zone));
    check(first.zone != 0 && again.zone != 0 && again.zone != first.zone, "R8 held login zone is not picked again",
          std::to_string(first.zone) + " then " + std::to_string(again.zone));
    bots::presence::ZoneHolds<int> landed;
    landed.add(7, 104, bots::presence::kLandedMinutes);
    check(landed.has(7, 104, 0) && !landed.has(7, 104, bots::presence::kLandedMinutes), "R8 landed login counts for a while");
}

void testReplan()
{
    // R1: the top-ranked bot is refused. The zone still gets the next one in the same check.
    bots::presence::BotFact two[2] = { botAt(1, 5, 0, 230), botAt(2, 5, 0, 231) };
    bots::presence::ZoneHave west{ 100, 5, 0, false, false };
    bots::presence::PlanIn in;
    in.enabled = true;
    in.have    = &west;
    in.haveN   = 1;
    in.bots    = two;
    in.botN    = 2;
    std::vector<uint32_t> tried;
    const auto sent = bots::presence::planSends(in,
                                                [&](const bots::presence::Assign& row)
                                                {
                                                    tried.push_back(row.id);
                                                    return row.id != 1;
                                                });
    check(sent.size() == 1 && sent[0].id == 2, "R1 refused pick is replaced in the same check");
    check(tried.size() == 2 && tried[0] == 1, "R1 the refused bot is tried once");

    // R1: every send refused. Bounded, and each bot is tried once per zone.
    std::vector<bots::presence::BotFact> many;
    for (uint32_t id = 1; id <= 20; ++id)
    {
        many.push_back(botAt(id, 5, 0, 230));
    }
    bots::presence::ZoneHave open{ 100, 0, 0, false, false };
    in.have  = &open;
    in.bots  = many.data();
    in.botN  = many.size();
    int calls = 0;
    const auto none = bots::presence::planSends(in,
                                                [&](const bots::presence::Assign&)
                                                {
                                                    ++calls;
                                                    return false;
                                                });
    check(none.empty() && calls <= 3 * bots::presence::kAssignCap, "R1 refusals are bounded", std::to_string(calls));

    // R1: split mode. The starter fields on another map are short by 6 each but are not planned.
    // Valkurm on this map gets the send.
    std::vector<bots::presence::ZoneHave> split;
    for (const uint16_t zone : { 100, 101, 106, 107, 115, 116 })
    {
        split.push_back({ zone, 0, 0, false, true });
    }
    split.push_back({ 103, 0, 0, false, false });
    std::vector<bots::presence::BotFact> pool;
    for (uint32_t id = 1; id <= 10; ++id)
    {
        pool.push_back(botAt(id, id <= 5 ? 5 : 12, 0, 230));
    }
    bots::presence::PlanIn splitIn;
    splitIn.enabled = true;
    splitIn.have    = split.data();
    splitIn.haveN   = split.size();
    splitIn.bots    = pool.data();
    splitIn.botN    = pool.size();
    const auto rows = bots::presence::plan(splitIn);
    bool onlyLocal = !rows.empty();
    for (const auto& row : rows)
    {
        onlyLocal = onlyLocal && row.zone == 103;
    }
    check(onlyLocal && rows.size() == 3, "R1 zones on another map are not planned", std::to_string(rows.size()));
}

void testPostAndSwitch()
{
    // R4: ACTIVITIES off means presence is off.
    check(!bots::presence::switchOn(true, false), "R4 ACTIVITIES off turns presence off");
    check(!bots::presence::switchOn(false, true), "R4 ZONE_PRESENCE off");
    check(bots::presence::switchOn(true, true), "R4 both on");

    // R6: a starter walk, a bag turn-in trip and an endgame farm are busy, not idle.
    bots::presence::PostIn idle;
    idle.inCity = true;
    check(bots::presence::postFor(idle) == bots::presence::Post::Idle, "R6 idle in a city");
    auto walk = idle;
    walk.starterWalk = true;
    check(bots::presence::postFor(walk) == bots::presence::Post::Other, "R6 starter walk is busy");
    auto bag = idle;
    bag.bagSeek = true;
    check(bots::presence::postFor(bag) == bots::presence::Post::Other, "R6 bag turn-in trip is busy");
    auto eg = idle;
    eg.egFarm = true;
    check(bots::presence::postFor(eg) == bots::presence::Post::Other, "R6 endgame farm is busy");
    auto seekWalk = walk;
    seekWalk.seeking = true;
    check(bots::presence::postFor(seekWalk) == bots::presence::Post::Other, "R6 a seek on a starter walk is busy");
    auto seek = idle;
    seek.seeking = true;
    check(bots::presence::postFor(seek) == bots::presence::Post::Seeking, "R6 seeking");
    auto field = idle;
    field.inCity = false;
    check(bots::presence::postFor(field) == bots::presence::Post::StandIdle, "R6 empty field is a stand");
    field.occupied = true;
    check(bots::presence::postFor(field) == bots::presence::Post::Idle, "R6 field with a player is idle");
}

struct FakeArm
{
    bool                     allow{ true };
    bool                     claimOk{ true };
    std::vector<std::string> calls;
    auto allowed() -> bool
    {
        calls.emplace_back("allowed");
        return allow;
    }
    auto claim() -> bool
    {
        calls.emplace_back("claim");
        return claimOk;
    }
    void dropCurrent()
    {
        calls.emplace_back("drop");
    }
    auto begin() -> bool
    {
        calls.emplace_back("begin");
        return true;
    }
};

void testArmOrder()
{
    // R7: a refused claim leaves the bot's activity alone.
    FakeArm refused;
    refused.claimOk = false;
    const bool sentRefused = bots::presence::armSequence(refused);
    const bool dropped = std::find(refused.calls.begin(), refused.calls.end(), "drop") != refused.calls.end();
    check(!sentRefused && !dropped, "R7 refused claim keeps the activity");

    FakeArm blocked;
    blocked.allow = false;
    check(!bots::presence::armSequence(blocked) && blocked.calls.size() == 1, "R7 a refusal is asked before anything changes");

    FakeArm ok;
    const bool sentOk = bots::presence::armSequence(ok);
    check(sentOk && ok.calls == std::vector<std::string>{ "allowed", "claim", "drop", "begin" }, "R7 claim before drop");
}

void testCoolingAndCold()
{
    // R9: a cooling leader is not a party pick. A fresh one is, and the cooling bot can still fill a solo.
    bots::presence::BotFact pair[2] = { botAt(1, 12, 0, 230), botAt(2, 12, 0, 230) };
    pair[0].coolingLeader = true;
    bots::presence::ZoneHave dunes{ 103, 2, 0, false, false };
    bots::presence::PlanIn in;
    in.enabled    = true;
    in.botParties = true;
    in.have       = &dunes;
    in.haveN      = 1;
    in.bots       = pair;
    in.botN       = 2;
    const auto rows = bots::presence::plan(in);
    bool partyById2 = false;
    bool soloById1  = false;
    for (const auto& row : rows)
    {
        partyById2 = partyById2 || (row.party && row.id == 2);
        soloById1  = soloById1 || (!row.party && row.id == 1);
    }
    check(partyById2 && soloById1, "R9 cooling leader fills a solo, not the party");

    pair[1].coolingLeader = true;
    const auto coolOnly = bots::presence::plan(in);
    bool anyParty = false;
    for (const auto& row : coolOnly)
    {
        anyParty = anyParty || row.party;
    }
    check(!anyParty && coolOnly.size() == 1, "R9 no party send when every leader is cooling", std::to_string(coolOnly.size()));

    const auto coolLogin = bots::presence::loginPick(12, 0, in, true);
    check(!(coolLogin.zone == 103 && coolLogin.party), "R9 cooling login is not a party seed");

    // R10: uncached on-foot searches are budgeted below the per-check send cap.
    check(bots::presence::kColdPerCheck > 0 && bots::presence::kColdPerCheck < bots::presence::kAssignCap, "R10 cold search budget per check",
          std::to_string(bots::presence::kColdPerCheck));
    // A send the budget turns away (arm false) does not stop warm bots from filling the zone.
    bots::presence::BotFact mixed[3] = { botAt(1, 5, 0, 236), botAt(2, 5, 0, 230), botAt(3, 5, 0, 230) };
    bots::presence::ZoneHave west{ 100, 4, 0, false, false };
    bots::presence::PlanIn coldIn;
    coldIn.enabled = true;
    coldIn.have    = &west;
    coldIn.haveN   = 1;
    coldIn.bots    = mixed;
    coldIn.botN    = 3;
    const auto warm = bots::presence::planSends(coldIn, [](const bots::presence::Assign& row) { return row.from != 236; });
    check(warm.size() == 2, "R10 a cold start zone does not spend the zone's slots", std::to_string(warm.size()));
}

void testRoads()
{
    using bots::presence::routeMinutes;
    const auto say = [](const int minutes) { return std::to_string(minutes); };
    check(routeMinutes(235, 107) == 6, "Bastok Markets to South Gustaberg", say(routeMinutes(235, 107)));
    check(routeMinutes(236, 108) == 12, "Port Bastok to Konschtat", say(routeMinutes(236, 108)));
    check(routeMinutes(241, 117) == 12, "Windurst Woods to Tahrongi", say(routeMinutes(241, 117)));
    check(routeMinutes(241, 118) == 18, "Windurst Woods to Buburimu", say(routeMinutes(241, 118)));
    check(routeMinutes(230, 104) == 18, "San d'Oria to Jugner", say(routeMinutes(230, 104)));
    check(routeMinutes(230, 103) == 18, "San d'Oria to Valkurm", say(routeMinutes(230, 103)));
    check(routeMinutes(246, 126) == 6, "Port Jeuno to Qufim", say(routeMinutes(246, 126)));
    check(routeMinutes(245, 126) == 8, "Lower Jeuno to Qufim", say(routeMinutes(245, 126)));
    check(routeMinutes(241, 103) > bots::presence::hopOffer(30), "Windurst to Valkurm is past the offer (ferry)",
          say(routeMinutes(241, 103)));
    check(routeMinutes(230, 190) < 0, "King Ranperre's Tomb is not a road");
    check(routeMinutes(230, 230) == 0, "same zone is free");
}

void testRanking()
{
    // Same nation wins even when the other nation has the shorter injected route.
    bots::presence::BotFact bots[2];
    bots[0] = botAt(1, 8, 0, 245); // San d'Oria, far
    bots[1] = botAt(2, 8, 1, 230); // Bastok, near on the injected route
    bots::presence::RouteFact routes[2] = {
        { 1, 102, 20, false },
        { 2, 102, 4, false },
    };
    bots::presence::ZoneHave have{ 102, 0, 0, false };
    bots::presence::PlanIn in;
    in.enabled = true;
    in.cap     = 1;
    in.have    = &have;
    in.haveN   = 1;
    in.bots    = bots;
    in.botN    = 2;
    in.routes  = routes;
    in.routeN  = 2;
    const auto nation = bots::presence::plan(in);
    check(nation.size() == 1 && nation[0].id == 1, "same nation before a shorter foreign route");

    routes[0].minutes = 18;
    routes[1]         = { 3, 102, 6, false };
    bots[1]           = botAt(3, 8, 0, 231); // also San d'Oria, closer
    const auto nearer = bots::presence::plan(in);
    check(nearer.size() == 1 && nearer[0].id == 3, "same nation, nearer route");

    // No injected route: a San d'Orian in Southern San d'Oria is offered La Theine, a Bastokan is past the offer.
    bots::presence::BotFact home[2] = { botAt(4, 10, 0, 230), botAt(5, 10, 1, 235) };
    bots::presence::PlanIn roads;
    roads.enabled = true;
    roads.cap     = 1;
    roads.have    = &have;
    roads.haveN   = 1;
    roads.bots    = home;
    roads.botN    = 2;
    const auto plateau = bots::presence::plan(roads);
    check(plateau.size() == 1 && plateau[0].id == 4, "road table keeps the home plateau");
    check(bots::presence::routeMinutes(230, 102) == 12, "San d'Oria to La Theine", std::to_string(bots::presence::routeMinutes(230, 102)));
    check(bots::presence::routeMinutes(235, 102) > bots::presence::hopOffer(30), "Bastok to La Theine is past the offer");
}

void testCapAndSwitch()
{
    std::vector<bots::presence::BotFact> bots;
    for (uint32_t id = 1; id <= 9; ++id)
    {
        bots.push_back(botAt(id, 5, 0, 230));
    }
    bots::presence::ZoneHave have{ 100, 0, 0, false };
    bots::presence::PlanIn in;
    in.enabled        = true;
    in.floorOverride  = "100=9";
    in.have           = &have;
    in.haveN          = 1;
    in.bots           = bots.data();
    in.botN           = bots.size();
    const auto capped = bots::presence::plan(in);
    check(static_cast<int>(capped.size()) == bots::presence::kAssignCap, "per-check cap", std::to_string(capped.size()));
    check(!capped.empty() && capped.front().have == 0 && capped.back().have == 7, "have climbs inside the cap");

    in.enabled = false;
    check(bots::presence::plan(in).empty(), "off switch assigns nobody");

    in.enabled = true;
    bots::presence::PlanIn loginWorld;
    loginWorld.enabled = false;
    loginWorld.have    = &have;
    loginWorld.haveN   = 1;
    const auto logged = bots::presence::loginPick(5, 0, loginWorld);
    check(logged.id == 0, "off switch login is a no-op");
}

void testPartyAndLogin()
{
    bots::presence::ZoneHave dunes{ 103, 3, 0, false };
    auto who = botAt(9, 14, 0, 230);
    bots::presence::PlanIn in;
    in.enabled    = true;
    in.botParties = false;
    in.have       = &dunes;
    in.haveN      = 1;
    in.bots       = &who;
    in.botN       = 1;
    check(bots::presence::plan(in).empty(), "party floor waits for BOT_PARTIES");

    in.botParties = true;
    const auto party = bots::presence::plan(in);
    check(party.size() == 1 && party[0].party && party[0].zone == 103 && party[0].have == 0 && party[0].floor == 1, "one party at the dunes");

    dunes.solo = 1;
    in.cap     = 2;
    const auto both = bots::presence::plan(in);
    check(both.size() == 1 && both[0].party, "the party is the first send when both floors are short");

    bots::presence::ZoneHave openWest{ 100, 0, 0, false };
    bots::presence::PlanIn world;
    world.enabled = true;
    world.have    = &openWest;
    world.haveN   = 1;
    const auto login = bots::presence::loginPick(4, 0, world);
    check(login.zone == 100 && !login.party, "login takes the short starter", bots::presence::zoneName(login.zone));

    world.enabled = true;
    bots::presence::ZoneHave fullStarters[] = {
        { 100, 6, 0, false },
        { 101, 6, 0, false },
        { 102, 0, 0, false },
    };
    world.have  = fullStarters;
    world.haveN = 3;
    const auto plateau = bots::presence::loginPick(8, 0, world);
    check(plateau.zone == 102, "login steps up to the home plateau", bots::presence::zoneName(plateau.zone));

    const auto none = bots::presence::loginPick(60, 0, world);
    check(none.id == 0, "login leaves a level the table does not cover");
}

void testFixR2()
{
    using bots::presence::ArmResult;
    // R2-1: a row tagged for a cohort whose switch is off is a pool bot (the same rule as botCohort), so the
    // login placement, the tally, the facts and the arm all treat it alike. With the switch on it is a cohort bot.
    check(bots::presence::entryCohort(4, false, true, true, true, false) == 0, "R2-1 harem tag with HAREM off is a pool bot");
    check(bots::presence::entryCohort(1, true, true, false, true, true) == 0, "R2-1 key tag with KEY_BOTS off is a pool bot");
    check(bots::presence::entryCohort(4, false, false, false, false, true) == 4, "R2-1 harem tag with HAREM on is cohort 4");
    check(bots::presence::entryCohort(1, true, false, true, false, false) == 1, "R2-1 key tag with KEY_BOTS on is cohort 1");
    check(bots::presence::entryCohort(2, false, false, true, true, true) == 0 && bots::presence::entryCohort(3, false, true, true, false, true) == 0,
          "R2-1 Yamato / Famiglia tags with their switch off are pool bots");
    check(bots::presence::entryCohort(0, false, true, true, true, true) == 0, "R2-1 untagged row is a pool bot");
    // Effective cohort 0 -> fact.cohort false -> eligible, and the tally counts the same bot once it is there.
    auto tagged = botAt(9, 5, 0, 230);
    tagged.cohort = bots::presence::entryCohort(4, false, true, true, true, false) != 0;
    auto taggedIn = shortWest();
    taggedIn.bots = &tagged;
    taggedIn.botN = 1;
    check(bots::presence::plan(taggedIn).size() == 1, "R2-1 switched-off cohort bot is planned like any pool bot");

    // R2-2: every built spot in the zone is taken (a zone-wide refusal). The zone closes for the check; the next
    // bot is not tried there, no bot is held, and the other short zone still gets its sends.
    std::vector<bots::presence::BotFact> pool;
    for (uint32_t id = 1; id <= 20; ++id)
    {
        pool.push_back(botAt(id, 5, 0, 230));
    }
    bots::presence::ZoneHave two[] = { { 100, 0, 0, false, false }, { 101, 3, 0, false, false } };
    bots::presence::PlanIn in;
    in.enabled = true;
    in.have    = two;
    in.haveN   = 2;
    in.bots    = pool.data();
    in.botN    = pool.size();
    int westTries = 0;
    int eastTries = 0;
    const auto sent = bots::presence::planSends(in,
                                                [&](const bots::presence::Assign& row)
                                                {
                                                    if (row.zone == 100)
                                                    {
                                                        ++westTries;
                                                        return ArmResult::Zone;
                                                    }
                                                    ++eastTries;
                                                    return ArmResult::Sent;
                                                });
    bool allEast = !sent.empty();
    for (const auto& row : sent)
    {
        allEast = allEast && row.zone == 101;
    }
    check(westTries == 1, "R2-2 a full zone is tried once per check", std::to_string(westTries));
    check(allEast && sent.size() == 3 && eastTries == 3, "R2-2 a full zone does not starve the other short zone",
          std::to_string(sent.size()) + " sent, " + std::to_string(eastTries) + " east tries");
    check(pool[0].held == 0, "R2-2 a zone-wide refusal holds no bot");

    // A per-bot refusal still re-plans with the next bot in the same zone.
    bots::presence::ZoneHave west{ 100, 5, 0, false, false };
    in.have  = &west;
    in.haveN = 1;
    std::vector<uint32_t> tried;
    const auto perBot = bots::presence::planSends(in,
                                                  [&](const bots::presence::Assign& row)
                                                  {
                                                      tried.push_back(row.id);
                                                      return row.id == 1 ? ArmResult::Bot : ArmResult::Sent;
                                                  });
    check(perBot.size() == 1 && perBot[0].id == 2 && tried.size() == 2, "R2-2 a per-bot refusal re-plans with the next bot");

    // A party seed refused zone-wide (no place to stand) shuts the zone; a solo refusal leaves the party seed.
    bots::presence::ZoneHave dunes{ 103, 3, 0, false, false };
    bots::presence::closeZone(dunes, false);
    check(dunes.claimRefused && !dunes.shut && !bots::presence::zoneClosed(dunes, true) && bots::presence::zoneClosed(dunes, false),
          "R2-2 a full solo zone still takes a party seed");
    bots::presence::closeZone(dunes, true);
    check(dunes.shut && bots::presence::zoneClosed(dunes, true), "R2-2 a zone with no stand is shut");
    bots::presence::ZoneHave shutWest{ 100, 0, 0, false, false, true };
    auto shutIn = in;
    shutIn.have  = &shutWest;
    shutIn.haveN = 1;
    check(bots::presence::plan(shutIn).empty(), "R2-2 a shut zone is not planned");
    check(bots::presence::armResult(false) == ArmResult::Bot && bots::presence::armResult(true) == ArmResult::Sent, "R2-2 bool arm is per bot");

    // R2-3: the 30-minute stop short of the destination holds that bot for that zone. Arrived, or no fill: no hold.
    check(bots::presence::holdOnTimeStop(100, 230), "R2-3 timed out on the way is held");
    check(!bots::presence::holdOnTimeStop(100, 100), "R2-3 timed out in the zone is not held");
    check(!bots::presence::holdOnTimeStop(0, 230), "R2-3 no presence walk, no hold");

    // R2-4: the cold budget is spent only when the on-foot search runs. A closed trip is refused first, for free.
    int  budget   = 1;
    int  searches = 0;
    auto search   = [&] { ++searches; return true; };
    check(bots::presence::routeGate(false, true, budget, search) == bots::presence::RouteGate::Refused && budget == 1 && searches == 0,
          "R2-4 hop-held route spends no cold budget");
    check(bots::presence::routeGate(false, false, budget, search) == bots::presence::RouteGate::Go && budget == 0 && searches == 1,
          "R2-4 uncached search spends one");
    check(bots::presence::routeGate(false, false, budget, search) == bots::presence::RouteGate::Cold && searches == 1, "R2-4 spent budget is Cold");
    check(bots::presence::routeGate(true, false, budget, search) == bots::presence::RouteGate::Go && searches == 2, "R2-4 cached search needs no budget");
    check(bots::presence::routeGate(true, false, budget, [] { return false; }) == bots::presence::RouteGate::Refused, "R2-4 over the hop cap is refused");
}

// R3: presencePoint finds a stand by the bot's level, so "no place to stand" for a loaded zone is that bot's refusal.
void testFixR3()
{
    using bots::presence::ArmResult;
    check(bots::presence::noPlaceResult(true) == ArmResult::Bot, "FR3 no stand at this level is per bot");
    check(bots::presence::noPlaceResult(false) == ArmResult::Zone, "FR3 a zone not running here is zone-wide");

    // West Ronfaure (1-10) one short. The L10 is picked first (lower id) and has no stand at its level; the L4 does.
    std::vector<bots::presence::BotFact> pair{ botAt(1, 10, 0, 230), botAt(2, 4, 0, 230) };
    bots::presence::ZoneHave west{ 100, 5, 0, false, false };
    bots::presence::PlanIn   in;
    in.enabled = true;
    in.have    = &west;
    in.haveN   = 1;
    in.bots    = pair.data();
    in.botN    = pair.size();
    // The same answer presenceTry gives once presencePoint(zone, level) is empty in a loaded zone.
    auto byLevel = [](const bots::presence::Assign& row) { return row.level >= 10 ? bots::presence::noPlaceResult(true) : ArmResult::Sent; };
    check(bots::presence::plan(in).front().id == 1, "FR3 the L10 is the first pick for the starter");
    std::vector<uint32_t> tried;
    const auto sent = bots::presence::planSends(in,
                                                [&](const bots::presence::Assign& row)
                                                {
                                                    tried.push_back(row.id);
                                                    return byLevel(row);
                                                });
    check(tried.size() == 2 && tried[0] == 1 && tried[1] == 2, "FR3 the L10 is tried once, then the L4", std::to_string(tried.size()) + " tries");
    check(sent.size() == 1 && sent[0].id == 2 && sent[0].zone == 100 && !west.claimRefused && !west.shut,
          "FR3 the L10 is held and the next round sends the L4; the zone stays open");

    // Before R3 the same refusal closed the zone: nobody was sent and the L10 was picked first again next check.
    const auto old = bots::presence::planSends(in, [](const bots::presence::Assign& row) { return row.level >= 10 ? ArmResult::Zone : ArmResult::Sent; });
    check(old.empty(), "FR3 (contrast) a zone-wide answer for a level refusal starves the floor");

    // Next check: the L10's hold (presenceRefused) is in its mask, so the plan goes straight to the L4.
    pair[0].held = bots::presence::floorBit(100);
    const auto next = bots::presence::plan(in);
    check(next.size() == 1 && next[0].id == 2, "FR3 the held L10 is skipped at the next check");
    pair[0].held = 0;

    // A party seed with no stand at its level (no built spots in its row, no findCamps camp) holds that bot only:
    // the zone is not shut, so a solo still goes there.
    std::vector<bots::presence::BotFact> dunesPool{ botAt(1, 12, 0, 230), botAt(2, 14, 0, 230), botAt(3, 15, 0, 230) };
    bots::presence::ZoneHave dunes{ 103, 2, 0, false, false };
    bots::presence::PlanIn   din;
    din.enabled    = true;
    din.botParties = true;
    din.cap        = 2;
    din.have       = &dunes;
    din.haveN      = 1;
    din.bots       = dunesPool.data();
    din.botN       = dunesPool.size();
    int partyTries = 0;
    const auto dSent = bots::presence::planSends(din,
                                                 [&](const bots::presence::Assign& row)
                                                 {
                                                     if (row.party)
                                                     {
                                                         ++partyTries;
                                                         return bots::presence::noPlaceResult(true);
                                                     }
                                                     return ArmResult::Sent;
                                                 });
    bool soloDunes = !dSent.empty();
    for (const auto& row : dSent)
    {
        soloDunes = soloDunes && row.zone == 103 && !row.party;
    }
    check(partyTries >= 1 && soloDunes, "FR3 a party seed refused for its level leaves the zone open to solos",
          std::to_string(dSent.size()) + " sent, " + std::to_string(partyTries) + " party tries");

    // A zone not running here still shuts it for the party and the solos.
    int dTries = 0;
    const auto shutSent = bots::presence::planSends(din,
                                                    [&](const bots::presence::Assign& row)
                                                    {
                                                        ++dTries;
                                                        return row.party ? bots::presence::noPlaceResult(false) : ArmResult::Sent;
                                                    });
    check(shutSent.empty() && dTries == 1, "FR3 a zone-wide party refusal shuts the zone", std::to_string(dTries) + " tries");
}

} // namespace

// S415 R1: pinned fills (stayZone), invites to them (stayRefuses), the invited exclusion, the check summary.
void testStayR1()
{
    using bots::presence::StayIn;
    using bots::presence::stayZone;
    using bots::presence::stayRefuses;
    StayIn walk{ 103, 103, 236, false, false, 12, false };
    check(stayZone(walk) == 103, "R1 walking to Valkurm on the send is pinned");
    StayIn gone = walk;
    gone.sentZone = 0;
    check(stayZone(gone) == 0, "R1 walk ended short (route failed, time) is not pinned");
    StayIn there{ 103, 0, 103, true, false, 12, false };
    check(stayZone(there) == 103, "R1 arrived, solo over, inside the stay: pinned");
    StayIn over = there;
    over.expired = true;
    check(stayZone(over) == 0, "R1 stay over: free");
    StayIn left = there;
    left.here = 230;
    check(stayZone(left) == 0, "R1 left the zone (died, home point): free");
    StayIn grown = there;
    grown.level = 19;
    check(stayZone(grown) == 0, "R1 levelled out of the 10-18 band: free");
    StayIn real = there;
    real.realParty = true;
    check(stayZone(real) == 0, "R1 real player's company: free");
    StayIn notFloor{ 230, 230, 230, false, false, 12, false };
    check(stayZone(notFloor) == 0, "R1 a city is never a stay");
    StayIn none{};
    check(stayZone(none) == 0, "R1 never sent: free");

    check(!stayRefuses(0, false, 103, 230), "R1 unpinned bot: any invite");
    check(!stayRefuses(103, true, 236, 230), "R1 real player invite always taken");
    check(stayRefuses(103, false, 236, 236), "R1 bot party in the town the fill walks from: refused");
    check(stayRefuses(103, false, 103, 248), "R1 bot party camping elsewhere: refused");
    check(!stayRefuses(103, false, 103, 103), "R1 bot party forming in the fill's zone: taken");
    check(stayRefuses(103, false, 236, 103), "R1 still walking, party in Valkurm: waits until it arrives");

    // The send-then-invite race: a picked bot is not planned.
    auto in  = shortWest();
    auto bot = botAt(1, 5, 0, 230);
    bot.invited = true;
    in.bots = &bot;
    in.botN = 1;
    check(bots::presence::plan(in).empty(), "R1 a bot on a leader's invite list is not sent");
    bot.invited = false;
    check(!bots::presence::plan(in).empty(), "R1 contrast: the same bot without the invite is sent");

    // Summary: West Ronfaure 2/6 short, La Theine 3/3 met, Valkurm solo met but party 0/1 short with BOT_PARTIES.
    const auto floors = bots::presence::floorTable();
    std::vector<bots::presence::ZoneHave> have{ { 100, 2, 0, false }, { 102, 3, 0, false }, { 103, 3, 0, false } };
    auto sum = bots::presence::summarize(floors, have, true);
    check(sum.zones == 3 && sum.shortZones == 2, "R1 summary with party floors", std::to_string(sum.shortZones));
    sum = bots::presence::summarize(floors, have, false);
    check(sum.shortZones == 1, "R1 summary without BOT_PARTIES", std::to_string(sum.shortZones));
    have[0].remote = true;
    sum = bots::presence::summarize(floors, have, false);
    check(sum.zones == 2 && sum.shortZones == 0, "R1 remote zone is not counted");
}

int main()
{
    testFloors();
    testExclusions();
    testRoads();
    testRanking();
    testCapAndSwitch();
    testPartyAndLogin();
    testHolds();
    testReplan();
    testPostAndSwitch();
    testArmOrder();
    testCoolingAndCold();
    testFixR2();
    testFixR3();
    testStayR1();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
