// Standalone corpus for zone presence. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. tests/presence_test.cc -o /tmp/presence_test && /tmp/presence_test

#include "bot_presence.h"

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

    auto meet = base;
    meet.onMeet = true;
    auto meetIn = shortWest();
    meetIn.bots = &meet;
    meetIn.botN = 1;
    check(bots::presence::plan(meetIn).size() == 1, "meet still in the city");

    // MEET_FIX on: an active meet assignment is never pulled, in a city or not.
    meetIn.meetFix = true;
    check(bots::presence::plan(meetIn).empty(), "MEET_FIX keeps a meet in the city");
    auto noMeet = base;
    meetIn.bots = &noMeet;
    check(bots::presence::plan(meetIn).size() == 1, "MEET_FIX still sends a bot with no meet");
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

} // namespace

int main()
{
    testFloors();
    testExclusions();
    testRoads();
    testRanking();
    testCapAndSwitch();
    testPartyAndLogin();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
