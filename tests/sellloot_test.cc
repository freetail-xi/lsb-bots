// GILFIX (SELL_LOOT, HEALER_SPELL_GOALS): bot_sell_loot.h, bot_healer_goal.h, bot_quest_items_data.h. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/sellloot_test.cc -o /tmp/sellloot_test && /tmp/sellloot_test

#include "bot_healer_goal.h"
#include "bot_quest_items_data.h"
#include "bot_sell_loot.h"
#include "bot_shops_data.h"

#include <iostream>
#include <iterator>
#include <vector>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    ++(ok ? gPassed : gFailed);
    std::cout << (ok ? "PASS  " : "FAIL  ") << name << "\n";
}

using namespace bots::sellloot;

auto loot() -> Facts
{
    Facts f;
    f.price    = 15;
    f.category = 41;
    return f;
}

// One flag at a time on something that would otherwise be sold.
auto keeps(void (*set)(Facts&), const Keep why) -> bool
{
    auto f = loot();
    set(f);
    return keepWhy(f) == why;
}

void neverSell()
{
    check(keepWhy(loot()) == Keep::Sell, "a plain hide is sold");
    check(keeps([](Facts& f) { f.quest = true; }, Keep::Quest), "never: a quest or mission item");
    check(keeps([](Facts& f) { f.wanted = true; }, Keep::Wanted), "never: what it is farming or fetching");
    check(keeps([](Facts& f) { f.rare = true; }, Keep::Flag), "never: rare");
    check(keeps([](Facts& f) { f.exclusive = true; }, Keep::Flag), "never: exclusive");
    check(keeps([](Facts& f) { f.noSale = true; }, Keep::Flag), "never: no sale");
    check(keeps([](Facts& f) { f.linkshell = true; }, Keep::Flag), "never: a linkshell");
    check(keeps([](Facts& f) { f.isSigned = true; }, Keep::Signed), "never: signed by a person");
    check(keeps([](Facts& f) { f.augmented = true; f.equipment = true; f.gearSpare = true; }, Keep::Signed), "never: augmented gear, even spare");
    check(keeps([](Facts& f) { f.newScroll = true; }, Keep::Scroll), "never: a scroll it does not know");
    check(keeps([](Facts& f) { f.craft = true; }, Keep::Craft), "never: what its craft uses soon");
    check(keeps([](Facts& f) { f.use = true; }, Keep::Use), "never: tools, bait and the food reserve");
    check(keeps([](Facts& f) { f.busy = true; }, Keep::Busy), "never: something in a trade");
    check(keeps([](Facts& f) { f.worn = true; f.equipment = true; f.gearSpare = true; }, Keep::Worn), "never: what it wears");
    check(keeps([](Facts& f) { f.claimed = true; }, Keep::Claimed), "never: a bazaar or auction stack, or a lent bot's bag");
    check(keeps([](Facts& f) { f.equipment = true; }, Keep::Gear), "never: gear it may wear");
    check(keeps([](Facts& f) { f.price = 0; }, Keep::Free), "nothing a vendor pays 0 for");
    bool used = true;
    for (const int category : { 15, 33, 48, 49, 52, 53, 54, 55, 56, 57, 58 })
    {
        auto f     = loot();
        f.category = static_cast<std::uint8_t>(category);
        used       = used && keepWhy(f) == Keep::Use;
    }
    check(used, "never: ammunition, medicine, pet food, ninja tools, meals");
    for (const int category : { 35, 41, 42, 50, 59 })
    {
        auto f     = loot();
        f.category = static_cast<std::uint8_t>(category);
        used       = used && keepWhy(f) == Keep::Sell;
    }
    check(used, "crystals, hides, bones, beastman goods and raw meat are sold");
    auto scrap      = loot();
    scrap.equipment = true;
    scrap.gearSpare = true;
    check(keepWhy(scrap) == Keep::Sell, "spare gear is sold");
}

void questTable()
{
    using bots::questitems::kItems;
    using bots::questitems::wanted;
    check(std::is_sorted(std::begin(kItems), std::end(kItems)) && std::size(kItems) > 900, "the table is sorted and not empty");
    bool ok = true;
    // Orcish axe and scales, the fetich parts, gravel, Parana shield, the charm, shell and key.
    for (const int id : { 16656, 1112, 606, 607, 608, 609, 597, 12298, 495, 494, 549 })
    {
        ok = ok && wanted(static_cast<std::uint16_t>(id));
    }
    check(ok, "nation mission items");
    // Every Gobbiebag trade.
    for (const int id : { 848, 652, 826, 788, 851, 653, 827, 798, 855, 745, 828, 797, 931, 654, 829, 808, 1634, 1635, 1636, 1637, 1738, 1739, 1740, 1741,
                          2530, 655, 830, 812, 2529, 2536, 2537, 813, 747, 2538, 2704, 2743, 1711, 1459, 2705, 2744 })
    {
        ok = ok && wanted(static_cast<std::uint16_t>(id));
    }
    check(ok, "Gobbiebag items");
    check(wanted(534) && wanted(538) && wanted(539) && wanted(1096) && wanted(1127), "wildgrass, subjob items, an artifact item, a testimony seal");
    ok = true;
    for (int id = 4096; id < 4104; ++id)
    {
        ok = ok && !wanted(static_cast<std::uint16_t>(id));
    }
    check(ok && !wanted(852) && !wanted(856) && !wanted(922), "crystals, lizard skin, rabbit hide and bat wing may be sold");
}

// The slots of one item, first to last: which stay.
auto kept(const std::vector<std::uint32_t>& slots, const std::uint32_t need, const std::uint32_t stack) -> std::string
{
    std::string   out;
    std::uint32_t before = 0;
    for (const auto quantity : slots)
    {
        out += keepsSlot(before, quantity, need, stack) ? 'k' : 's';
        before += quantity;
    }
    return out;
}

void reserves()
{
    using bots::questitems::wanted;
    check(wanted(891) && wanted(4362) && wanted(4358), "bat fang, lizard egg and hare meat are mission items");
    check(kept({ 12, 12, 7 }, questNeed(12), 12) == "kss", "one stack of them stays, the rest is sold");
    check(kept({ 5, 12 }, questNeed(12), 12) == "ks", "a started stack is enough for a trade of one");
    check(kept({ 1, 1, 1, 1, 1, 1 }, questNeed(1), 1) == "kkkkks", "five of what does not stack");
    check(kept({ 1 }, questNeed(1), 1) == "k", "a single quest item always stays");
    check(kept({ 1, 12, 12 }, 3, 12) == "kks", "a synth that takes three keeps three, whatever the slots hold");
    check(kept({ 1, 1, 1 }, 2, 1) == "kks", "two ingots for a synth of two");
}

void plans()
{
    CraftPlans plans{};
    notePlan(plans, 900, 12448, 1, 1000);
    check(planLive(plans[0], 2000) && plans[0].recipe == 900, "a plan starts with its first ingredient");
    notePlan(plans, 901, 640, 1, 1500); // an ingredient that is a synth itself
    notePlan(plans, 902, 4151, 1, 1600);
    int live = 0;
    for (const auto& plan : plans)
    {
        live += planLive(plan, 2000) ? 1 : 0;
    }
    check(live == 3, "the synth of an ingredient and another want do not end it");
    notePlan(plans, 903, 12448, 1, 5000);
    live = 0;
    for (const auto& plan : plans)
    {
        live += planLive(plan, 6000) && plan.result == 12448 ? 1 : 0;
    }
    check(live == 1 && plans[0].recipe == 903, "another recipe for the same thing takes its place");
    endPlan(plans, 12448);
    check(!planLive(plans[0], 6000), "the result ends it");
    check(!planLive(plans[1], 1500 + kPlanMs), "so do six hours without a look");
    for (std::uint32_t i = 0; i < 9; ++i)
    {
        notePlan(plans, 1000 + i, static_cast<std::uint16_t>(100 + i), 1, 10000 + i);
    }
    bool newest = false;
    for (const auto& plan : plans)
    {
        newest = newest || plan.recipe == 1008;
    }
    check(newest, "a full list drops the oldest");
    notePlan(plans, 0, 7, 1, 99999);
    check(planWant(1179, 99, false, false) == 10 && planWant(4151, 12, false, false) == 3 && planWant(4164, 12, false, false) == 3 &&
              planWant(4165, 12, false, false) == 3,
          "ten shihei, three of each medicine");
    check(planWant(12448, 1, false, false) == 1 && planWant(17318, 99, true, false) == 1 && planWant(640, 1, false, true) == 8,
          "one piece of gear, a stack of arrows, parts for a synth");
    CraftPlans tools{};
    notePlan(tools, 55, 1179, planWant(1179, 99, false, false), 0);
    check(!planMet(tools[0], 1) && !planMet(tools[0], 9) && planMet(tools[0], 10), "a plan for shihei ends at ten, not at one");
    check(!planMet(CraftPlan{}, 5), "an empty place is no plan");
    check(std::none_of(plans.begin(), plans.end(), [](const CraftPlan& p) { return p.result == 7; }), "no recipe, no plan");
}

void claims()
{
    ClaimFacts f;
    check(!bazaarClaims(f), "nothing offered: no claim");
    f.offered = true;
    check(bazaarClaims(f), "goods wait for the sit");
    f.sat = true;
    check(!bazaarClaims(f), "not after it ended unsold");
    f.sat     = false;
    f.expired = true;
    check(!bazaarClaims(f), "not for ever");
    f.expired = false;
    f.counter = true;
    check(!bazaarClaims(f), "not at a counter the bot goes to anyway");
    f.sitting = true;
    check(bazaarClaims(f), "always during a sit");
}

void gear()
{
    const Piece cap{ 1u << 4, 1, 2, 0, 0, 0, true };
    const Piece brass{ 1u << 4, 11, 5, 0, 0, 0, true };
    const Piece circlet{ 1u << 4, 5, 1, 0, 0, 0, false };
    check(beats(brass, cap) && !beats(cap, brass) && !beats(cap, cap), "better armour beats worse, never itself");
    check(!beats(brass, circlet), "a piece with a bonus is never called worse");
    check(!beats(Piece{ 1u << 5, 11, 9, 0, 0, 0, true }, cap), "another slot does not compare");
    const Piece knife{ 3, 1, 0, 2, 3, 183, true };
    const Piece dagger{ 3, 10, 0, 2, 8, 183, true };
    check(beats(dagger, knife) && !beats(Piece{ 3, 10, 0, 3, 20, 240, true }, knife), "weapons compare within a skill");
    check(!beats(Piece{ 1u << 9, 20, 0, 0, 0, 0, true }, Piece{ 1u << 9, 1, 0, 0, 0, 0, true }), "a necklace is not judged by defense");

    const std::array nobody{ Wear{}, Wear{} };
    const std::array later{ Wear{}, Wear{ false, true, false } };
    const std::array now{ Wear{ true, false, false } };
    const std::array beaten{ Wear{ true, false, true } };
    const std::array half{ Wear{ true, false, true }, Wear{ true, false, false } };
    check(gearSpare({}, nobody), "no job wears it: spare");
    check(!gearSpare({}, later), "a job wears it later: kept");
    check(!gearSpare({}, now) && gearSpare({}, beaten), "worn by a job: kept unless a better one is held");
    check(!gearSpare({}, half), "one job without a better piece keeps it");
    GearFacts g;
    g.planned = true;
    check(!gearSpare(g, beaten), "a planned piece is kept");
    g.copies = 1;
    check(gearSpare(g, now), "a second cap is spare");
    g.useful = 2;
    check(!gearSpare(g, now), "a second ring or sword is kept");
    g        = {};
    g.stacks = true;
    check(!gearSpare(g, nobody), "ammunition is not gear to sell");
    g     = {};
    g.odd = true;
    check(!gearSpare(g, nobody) && !gearSpare({}, {}), "what it cannot judge stays");
}

void trips()
{
    GoFacts f;
    f.slots = 2;
    f.value = 120;
    check(go(f) == Go::No, "no vendor here and not broke: no walk");
    f.broke = true;
    check(go(f) == Go::Far, "a failed purchase walks to a vendor");
    f.value = 99;
    check(go(f) == Go::No && !farWorth(30) && farWorth(100), "one cheap stack is not a walk to another zone");
    f.value = 120;
    f.tied  = true;
    check(go(f) == Go::No, "not off a field spot");
    f.tied  = false;
    f.party = true;
    check(go(f) == Go::No, "never out of a party");
    f.near = true;
    check(go(f) == Go::Near, "an idle party sells in its town");
    f.value = 12;
    check(go(f) == Go::No, "a few gil are not a walk");
    f.slots = 3;
    check(go(f) == Go::Near, "three slots are");
    f.slots = 0;
    check(go(f) == Go::No, "nothing to sell");

    CrowdBook book;
    for (int i = 1; i <= kCrowdMax; ++i)
    {
        noteCrowd(book, 7, 1000 * i);
    }
    check(crowdAt(book, 7, 6000) == kCrowdMax && crowdAt(book, 8, 6000) == 0, "a vendor fills up");
    check(crowdAt(book, 7, 6000 + kCrowdMs) == 0, "and empties");

    const std::array stacks{ Stack{ 3, 180, false }, Stack{ 5, 30, false }, Stack{ 9, 10, true } };
    check(giveUp(stacks, 1, 0, true) == 0, "with something to sell, a bag with room gives up nothing");
    check(giveUp(stacks, 0, 1, true) == 0, "nor when junk already went");
    check(giveUp(stacks, 0, 0, true) == 5, "a full bag gives up the cheapest for sale, before craft goods");
    check(giveUp({}, 0, 0, false) == 0, "nothing to give up");
    const std::array fresh{ Stack{ 3, 15, false } };
    check(giveUp(fresh, 1, 0, true) == 0 && giveUp(fresh, 4, 0, true) == 0 && giveUp(fresh, 0, 0, true) == 3,
          "new loot after a sale is deleted only from a full bag");
    // After a sale: 1 to 4 free, and only craft goods and meals left. One goes at a time until a farm can run again.
    const std::array left{ Stack{ 2, 90, true }, Stack{ 4, 20, true }, Stack{ 6, 40, true }, Stack{ 8, 60, true } };
    int              free = 1;
    std::array<int, 4> order{};
    std::vector<Stack> bag(left.begin(), left.end());
    for (int i = 0; giveUp(bag, free, 0, false) != 0; ++i, ++free)
    {
        const auto slot                      = giveUp(bag, free, 0, false);
        order[static_cast<std::size_t>(i)] = slot;
        std::erase_if(bag, [&](const Stack& s) { return s.slot == slot; });
    }
    check(free == kMargin && order == std::array<int, 4>{ 4, 6, 8, 2 }, "nothing left to sell: down to five free, cheapest first");
    check(giveUp(left, kMargin, 0, false) == 0, "and no further");
}

void healer()
{
    using namespace bots::healergoal;
    check(wants(true, 3) && wants(true, 5) && !wants(true, 4) && !wants(true, 7) && !wants(false, 3), "white and red mages, with the switch");
    check(isGoal(true, 4610) && !isGoal(false, 4610) && !isGoal(true, 4611), "Cure II only");
    check(canPay(650, 650) && !canPay(649, 650) && !canPay(650, 0), "all the gil above the floor");
    // Whatever a mage saves for, an earmark or a cached answer from before the party starts no walk out of it.
    const Goals both{ true, true };
    bool        stays = true;
    for (const std::uint16_t item : { kScroll, bots::sleepfix::kSleepScroll })
    {
        stays = stays && savingGoal(both, item) && !wageMayWalk(both, true, item) && wageMayWalk(both, false, item) && wageMayWalk({}, true, item);
    }
    check(stays, "a leftover Cure II or Sleep earmark never leaves a party; alone, or switched off, it may");
    check(!wageMayWalk({ false, true }, true, kScroll) && wageMayWalk({ true, false }, true, kScroll), "Cure II with its own switch only");
    check(wageMayWalk(both, true, 4772) && wageMayWalk(both, true, 12448) && wageMayWalk(both, true, 0), "other wage walks are unchanged");
    check(maySpend(true, true, 2500, kCureIi, 650), "a red mage saving for Sleep still buys Cure II");
    check(!maySpend(true, true, 2500, 56, 250) && maySpend(true, true, 2500, 254, 65), "with Cure II owed, others only up to 65 gil");
    check(!maySpend(false, true, 2500, 56, 251) && maySpend(false, true, 2500, 56, 250) && !maySpend(false, true, 2500, kCureIi, 650),
          "saving for Sleep alone is as before");
    check(maySpend(false, false, 0, 56, 9999), "saving for nothing, everything passes");
    check(bots::sleepfix::queueing(true, canPay(700, 650), false, 5) && !bots::sleepfix::queueing(true, canPay(700, 650), true, 5) &&
              !bots::sleepfix::queueing(true, canPay(600, 650), false, 5),
          "waiting for its turn, a healer sets nothing aside and may buy its first weapon");
    check(keepsEarmark(true, true, 0) && !keepsEarmark(true, false, 0) && !keepsEarmark(true, true, 650) && !keepsEarmark(false, true, 0),
          "a sale of surplus neither waits for an earmark nor drops it");
    HoldFacts h;
    h.wants   = true;
    h.counter = true;
    check(holds(h), "gear waits while a counter in reach sells it");
    h.counter = false;
    check(!holds(h), "no counter in reach (Windurst in third place): gear, ammunition and medicine are bought");
    h.inBag = true;
    check(holds(h), "a scroll in the bag is read first");
    h.inBag   = false;
    h.counter = true;
    h.resting = true;
    check(!holds(h), "nor after the walk to Selbina failed");
    h.resting = false;
    h.known   = true;
    check(!holds(h), "nor once it is known");
    check(walkFailed("no path") && walkFailed("stuck") && walkFailed("too long") && !walkFailed("joined a party") && !walkFailed("meet"),
          "a party or a meet is not a failed walk");
    bool vendors = true;
    for (const auto& row : kRows)
    {
        bool found = false;
        for (const auto& vendor : bots::shops::kVendors)
        {
            found = found || (vendor.zone == row.zone && vendor.name == row.vendor);
        }
        vendors = vendors && found;
    }
    check(vendors, "every row is a vendor the bots walk to");
    const auto shelf = [](const int zone, const char* name, const int rank)
    {
        const auto* row = rowAt(static_cast<std::uint16_t>(zone), name);
        return row != nullptr && bots::sleepfix::onShelf(row->place, static_cast<std::uint8_t>(rank), false);
    };
    check(shelf(248, "Quelpia", 0), "Selbina always sells it");
    check(shelf(235, "Sororo", 1) && shelf(235, "Sororo", 2) && !shelf(235, "Sororo", 3), "a city while its nation is first or second");
}

void hour()
{
    Hour h;
    h.earned = 700;
    h.sales  = 3;
    h.spend(Spend::Scroll, 650);
    h.spend(Spend::Food, 120);
    h.deleted    = 2;
    h.deletedGil = 45;
    h.purse[1]   = { band(12), 100 };
    h.purse[2]   = { band(19), 300 };
    h.purse[3]   = { band(5), 40 };
    check(hourLine(h) == "bots: gil hour: sold 700 in 3 sales; spent 770 (scrolls 650, food 120); deleted 2 stacks worth 45; purse lv 1+ 40 (1), lv 10+ 200 (2)",
          "the hourly line");
    h.hop(Hop::Home, 500, true);
    h.hop(Hop::Guide, 1000, false);
    h.hop(Hop::Outpost, 150, true);
    h.hop(Hop::Chocobo, 70, false);
    h.hop(Hop::Ferry, 100, false);
    h.keptSpell = { 2, 1500 };
    h.keptCap   = { 1, 500 };
    check(hourLine(h) == "bots: gil hour: sold 700 in 3 sales; spent 2490 (scrolls 650, food 120, travel 1720); deleted 2 stacks worth 45; purse lv 1+ 40 (1), "
                         "lv 10+ 200 (2); travel by kind: home point 500, guide 1000, outpost 150, chocobo 70, ferry 100 (ferry not in spent); by trip: party 650, solo 1170; "
                         "kept for spells 1500 on 2 walks; kept by the purse cap 500 on 1 walks",
          "travel by kind adds up to the travel total, the ferry apart, and the kept gil");
    h.clear();
    check(hourLine(h) == "bots: gil hour: sold 0 in 0 sales; spent 0; deleted 0 stacks worth 0; purse n/a", "an empty hour");
    check(band(75) == 7 && band(99) == 7 && band(0) == 0, "level bands");
}

} // namespace

int main()
{
    neverSell();
    questTable();
    reserves();
    plans();
    claims();
    gear();
    trips();
    healer();
    hour();
    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
