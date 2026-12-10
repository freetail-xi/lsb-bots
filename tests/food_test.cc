// BOT_FOOD: table pick, eat, buy, and the unblock grant (bot_food.h). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/food_test.cc -o /tmp/food_test && /tmp/food_test

#include "bot_food.h"

#include <array>
#include <chrono>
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

using Clock = std::chrono::steady_clock;
using namespace std::chrono_literals;
namespace food = bots::food;

auto buy(const food::Role role, const std::uint8_t level, const std::uint32_t purse) -> food::Buy
{
    return food::pickBuy(food::foodsFor(role), level, purse);
}

int main()
{
    // 1. Job and level pick the row. Cheapest of the highest band the purse can pay.
    check(food::roleOf(1) == food::Role::Melee && food::roleOf(2) == food::Role::Melee && food::roleOf(8) == food::Role::Melee, "WAR MNK DRK are melee");
    check(food::roleOf(7) == food::Role::Tank && food::roleOf(13) == food::Role::Tank && food::roleOf(22) == food::Role::Tank, "PLD NIN RUN are tanks");
    check(food::roleOf(11) == food::Role::Ranged && food::roleOf(17) == food::Role::Ranged, "RNG COR are ranged");
    check(food::roleOf(4) == food::Role::Caster && food::roleOf(10) == food::Role::Caster && food::roleOf(15) == food::Role::Caster &&
              food::roleOf(21) == food::Role::Caster,
          "BLM BRD SMN GEO are casters");
    check(food::roleOf(3) == food::Role::Healer && food::roleOf(5) == food::Role::Healer && food::roleOf(20) == food::Role::Healer, "WHM RDM SCH are healers");
    check(food::roleOf(0) == food::Role::Melee && food::roleOf(9) == food::Role::Melee, "unknown and BST stay melee");

    check(buy(food::Role::Melee, 1, 100000).id == 4376, "melee 1: meat jerky");
    check(buy(food::Role::Melee, 24, 100000).id == 4376, "melee 24 still jerky");
    check(buy(food::Role::Melee, 25, 100000).id == 4437, "melee 25: roast mutton, not the dearer pipira");
    check(buy(food::Role::Melee, 25, 800).id == 4437, "melee 25 with 800: mutton");
    check(buy(food::Role::Melee, 25, 500).id == 4376, "melee 25 with 500: falls back to jerky");
    check(buy(food::Role::Melee, 60, 100000).id == 4433, "melee 60: dhalmel stew");
    check(buy(food::Role::Melee, 60, 1000).id == 4437, "melee 60 with 1000: mutton, stew is 2595");
    check(buy(food::Role::Melee, 60, 120).id == 4376, "melee 60 with 120: jerky");
    check(buy(food::Role::Melee, 60, 50).id == 0, "melee 60 with 50: nothing");

    check(buy(food::Role::Tank, 10, 100000).id == 4535, "tank low: boiled crayfish");
    check(buy(food::Role::Tank, 40, 100000).id == 4398, "tank 40: fish mithkabob");
    check(buy(food::Role::Tank, 40, 500).id == 4535, "tank 40 short: crayfish");
    check(buy(food::Role::Ranged, 5, 100000).id == 4490, "ranged low: pickled herring");
    check(buy(food::Role::Ranged, 30, 100000).id == 4538, "ranged 30: roast pipira");
    check(buy(food::Role::Ranged, 60, 100000).id == 4555, "ranged 60: windurst salad");
    check(buy(food::Role::Caster, 5, 100000).id == 4406, "caster low: baked apple");
    check(buy(food::Role::Caster, 30, 100000).id == 4555, "caster 30: windurst salad");
    check(buy(food::Role::Caster, 60, 100000).id == 4556, "caster 60: icecap rolanberry");
    check(buy(food::Role::Caster, 60, 2000).id == 4555, "caster 60 with 2000: salad, not the 5544 rolanberry");
    check(buy(food::Role::Healer, 5, 100000).id == 4410, "healer low: roast mushroom");
    check(buy(food::Role::Healer, 40, 100000).id == 4543, "healer 40: goblin mushpot");

    // Purse buys a stack of up to 12, fewer when the purse or the stack is smaller.
    check(buy(food::Role::Melee, 1, 500).qty == 4, "500 gil buys 4 jerky at 120");
    check(buy(food::Role::Melee, 1, 100000).qty == 12, "a rich purse still stops at 12");
    check(buy(food::Role::Melee, 25, 5000).qty == 3, "mutton stacks to 1, so a trip buys 3");
    check(buy(food::Role::Melee, 25, 1440).qty == 2, "1440 gil buys 2 mutton");
    check(buy(food::Role::Melee, 25, 800).qty == 1, "800 gil buys 1 mutton");
    check(buy(food::Role::Melee, 60, 100000).qty == 3, "stew stacks to 1, so a trip buys 3");
    check(buy(food::Role::Caster, 60, 20000).qty == 3, "rolanberry stacks to 1, so a trip buys 3");
    check(food::kBuyStack == 12 && food::kSingleBuy == 3, "shop stack is 12, a single is 3");
    check(food::buyQty(0, 100, 12) == 0, "a free price buys nothing");
    const auto muttonLines = food::foodLines(1, 3, 9);
    check(muttonLines.count == 3 && muttonLines.each == 1, "three mutton are three shop lines of one");
    const auto jerkyLines = food::foodLines(12, 12, 9);
    check(jerkyLines.count == 1 && jerkyLines.each == 12, "a stack stays one line");
    const auto tight = food::foodLines(1, 3, 1);
    check(tight.count == 1 && tight.each == 1, "one free trip line buys one single");
    check(food::foodLines(1, 3, 0).count == 0, "no free trip line buys nothing");

    // 2. Eat. Food effect, engaged, empty hands, and the throttle all refuse. A party fight or a hunt pull allows it.
    food::EatFacts eat{};
    eat.enabled      = true;
    eat.holdsFood    = true;
    eat.throttleOpen = true;
    eat.canAct       = true;
    eat.partyFight   = true;
    check(food::shouldEat(eat), "party fight, holding food, throttle open");
    eat.partyFight = false;
    eat.huntPull   = true;
    check(food::shouldEat(eat), "hunt pull allows it");
    eat.huntPull = false;
    check(!food::shouldEat(eat), "neither a party fight nor a hunt pull");
    eat.partyFight = true;
    eat.hasFood    = true;
    check(!food::shouldEat(eat), "already has Food");
    eat.hasFood = false;
    eat.engaged = true;
    check(!food::shouldEat(eat), "engaged");
    eat.engaged   = false;
    eat.holdsFood = false;
    check(!food::shouldEat(eat), "holds nothing from the table");
    eat.holdsFood    = true;
    eat.throttleOpen = false;
    check(!food::shouldEat(eat), "throttle closed");
    eat.throttleOpen = true;
    eat.cutscene     = true;
    check(!food::shouldEat(eat), "cutscene");
    eat.cutscene = false;
    eat.zoning   = true;
    check(!food::shouldEat(eat), "zoning");
    eat.zoning      = false;
    eat.teleporting = true;
    check(!food::shouldEat(eat), "teleport");
    eat.teleporting = false;
    eat.enabled     = false;
    check(!food::shouldEat(eat), "switch off");
    eat.enabled = true;
    eat.canAct  = false;
    check(!food::shouldEat(eat), "cannot act");
    eat.canAct    = true;
    eat.mobOnSelf = true;
    check(!food::shouldEat(eat), "a mob is already on this bot");
    eat.mobOnSelf  = false;
    eat.mobOnParty = true;
    check(!food::shouldEat(eat), "a mob is fighting the party");
    eat.mobOnParty = false;
    eat.resting    = true;
    check(!food::shouldEat(eat), "resting in a fight");
    eat.resting = false;
    eat.healing = true;
    check(!food::shouldEat(eat), "Healing");
    eat.healing = false;
    check(food::shouldEat(eat), "standing, nothing on the bot yet");
    check(food::kEatGap == 30s, "one try per 30s");

    // A refusal keeps the stamp and does not hold the fight. Fed is a finished eat.
    const auto refused = food::eatTry(false, false);
    check(refused.keepStamp && !refused.blockFight && !refused.fed, "a refused eat keeps the 30s stamp and the fight goes on");
    const auto started = food::eatTry(true, false);
    check(started.keepStamp && started.blockFight && !started.fed, "a started eat is not fed");
    const auto landed = food::eatTry(true, true);
    check(landed.keepStamp && landed.blockFight && landed.fed, "fed counts a completed eat");

    const auto melee = food::foodsFor(food::Role::Melee);
    const auto holds = [](const std::uint16_t id) { return id == 4376 || id == 4433; };
    check(food::pickEat(melee, 60, holds) == 4433, "level 60 holding jerky and stew eats stew");
    check(food::pickEat(melee, 10, holds) == 4376, "level 10 holding both eats jerky, the band it is in");
    const auto stewOnly = [](const std::uint16_t id) { return id == 4433; };
    check(food::pickEat(melee, 10, stewOnly) == 4433, "level 10 holding only stew still eats it");
    const auto none = [](const std::uint16_t) { return false; };
    check(food::pickEat(melee, 60, none) == 0, "holding nothing eats nothing");
    const auto muttonAndPipira = [](const std::uint16_t id) { return id == 4437 || id == 4538; };
    check(food::pickEat(melee, 25, muttonAndPipira) == 4437, "level 25 prefers mutton over pipira");
    check(food::pickEat(melee, 40, muttonAndPipira) == 4437, "level 40 prefers mutton over pipira");
    check(food::pickEat(melee, 41, muttonAndPipira) == 4538, "level 41 pipira's attack cap wins");
    const auto pipiraAndJerky = [](const std::uint16_t id) { return id == 4538 || id == 4376; };
    check(food::pickEat(melee, 30, pipiraAndJerky) == 4538, "level 30 still eats pipira ahead of jerky");

    // 3. Grant. UNBLOCK_GRANTS, two hours without food, cannot afford, once per 6 hours.
    food::GrantFacts grant{};
    grant.grantsOn   = true;
    grant.inParty    = true;
    grant.drySeconds = food::kDrySeconds;
    check(food::shouldGrant(grant), "2h in a party, cannot afford, grants on");
    grant.grantsOn = false;
    check(!food::shouldGrant(grant), "UNBLOCK_GRANTS off");
    grant.grantsOn = true;
    grant.inParty  = false;
    check(!food::shouldGrant(grant), "not in a party");
    grant.inParty    = true;
    grant.drySeconds = food::kDrySeconds - 1;
    check(!food::shouldGrant(grant), "one second short of 2h");
    grant.drySeconds = food::kDrySeconds;
    grant.canAfford  = true;
    check(!food::shouldGrant(grant), "can afford: no grant");
    grant.canAfford = false;
    grant.hasFood   = true;
    check(!food::shouldGrant(grant), "already has Food");
    grant.hasFood   = false;
    grant.holdsFood = true;
    check(!food::shouldGrant(grant), "holds food");
    grant.holdsFood        = false;
    grant.grantedRecently  = true;
    check(!food::shouldGrant(grant), "granted within 6h");

    const auto given = food::grantOf(melee, 60);
    check(given.id == 4433 && given.qty == 1, "grant is the level's food; stew stacks to 1");
    const auto jerky = food::grantOf(melee, 1);
    check(jerky.id == 4376 && jerky.qty == food::kGrantStack, "jerky grant is a small stack of 4");
    check(food::grantQty(12) == 4 && food::grantQty(1) == 1 && food::grantQty(0) == 1, "small stack caps at 4, a stack of 1 stays 1");
    check(food::kGrantStack == 4, "grant stack is 4");

    const Clock::time_point t0{ 1h };
    food::GrantLedger<Clock::time_point> ledger;
    check(ledger.due(5, t0), "first grant is due");
    ledger.stamp(5, t0);
    check(!ledger.due(5, t0 + 5h), "not again at 5h");
    check(ledger.due(5, t0 + 6h), "due again at 6h");
    check(ledger.due(6, t0), "per charId");

    // 4. The census line, and a non-food id is not kept.
    const food::Census census{ 3, 12, 1, 4 };
    check(food::censusLine(census) == "bots: food: 3 fed, 12 bought, 1 grants, 4 skipped (unaffordable)", "census line");
    check(food::isTableFood(4376) && food::isTableFood(4555) && !food::isTableFood(4151) && !food::isTableFood(0), "table ids, not echo drops");
    check(food::stackOf(4376) == 12 && food::stackOf(4437) == 1, "jerky stacks, mutton does not");

    // Kept set is the food this job eats and buys at this level. A job change drops the old one.
    check(food::keepCount(melee, 10, 4376) == 12, "level 10 keeps one stack of jerky");
    check(food::keepCount(melee, 10, 4437) == 0 && food::keepCount(melee, 10, 4538) == 0, "level 10 does not keep mutton or pipira");
    check(food::keepCount(melee, 30, 4437) == 3, "level 30 keeps three mutton");
    check(food::keepCount(melee, 30, 4376) == 0 && food::keepCount(melee, 30, 4538) == 0 && food::keepCount(melee, 30, 4433) == 0,
          "level 30 does not keep jerky, pipira, or stew");
    check(food::keepCount(melee, 45, 4437) == 3 && food::keepCount(melee, 45, 4538) == 12, "level 45 keeps the mutton it buys and the pipira it would eat");
    check(food::keepCount(melee, 60, 4433) == 3 && food::keepCount(melee, 60, 4437) == 0, "level 60 keeps stew, not mutton");
    const auto healer = food::foodsFor(food::Role::Healer);
    check(food::keepCount(healer, 30, 4376) == 0 && food::keepCount(healer, 30, 4437) == 0, "a job change to healer frees the melee food");
    check(food::keepCount(healer, 10, 4410) == 12, "healer 10 keeps one stack of roast mushroom");
    check(food::keepCount(healer, 30, 4543) == 3 && food::keepCount(healer, 30, 4410) == 0, "healer 30 keeps mushpot, not mushroom");
    check(food::keepSlot(12, 0, 12) && !food::keepSlot(12, 12, 12), "the first stack stays and the second can be sold");
    check(food::keepSlot(3, 0, 1) && food::keepSlot(3, 2, 1) && !food::keepSlot(3, 3, 1), "three singles stay");
    check(!food::keepSlot(0, 0, 12), "an id this job does not eat is not kept");

    // A dearer counter, or one missing a line, does not take the supply trip.
    const std::array<food::ZoneLine, 1> cheaper{ food::ZoneLine{ 200, 180, 2 } };
    const auto                          cheapLeft = food::sameZoneLeft(cheaper, 500);
    check(cheapLeft.has_value() && *cheapLeft == 140, "a cheaper counter keeps the purchase and leaves the rest");
    const std::array<food::ZoneLine, 1> samePrice{ food::ZoneLine{ 200, 200, 1 } };
    const auto                          sameLeft = food::sameZoneLeft(samePrice, 500);
    check(sameLeft.has_value() && *sameLeft == 300, "the same price leaves the gil after the want");
    const std::array<food::ZoneLine, 1> dearer{ food::ZoneLine{ 200, 210, 1 } };
    check(!food::sameZoneLeft(dearer, 200).has_value(), "a dearer counter is refused");
    const std::array<food::ZoneLine, 1> missing{ food::ZoneLine{ 200, 0, 1 } };
    check(!food::sameZoneLeft(missing, 500).has_value(), "a counter missing the want is refused");
    const std::array<food::ZoneLine, 1> freePrice{ food::ZoneLine{ 0, 100, 1 } };
    check(!food::sameZoneLeft(freePrice, 500).has_value(), "a zero price is not a purchase to move");
    check(!food::sameZoneLeft({}, 500).has_value(), "no purchase is not a food trip");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
