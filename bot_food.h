//
// BOT_FOOD: what a bot eats, when it eats, what it buys, and when a grant is allowed.
// No server types. tests/food_test.cc compiles this header on its own.
//
// The ids are vendor foods from this server's item scripts and shop table (bot_shops_data.h,
// item_basic.sql, scripts/items). Each one applies StatusEffect::Food. Orange juice and grape
// juice are Refresh drinks on this server, so they are not in the table. A row is ordered
// cheapest first inside its level band. Buy takes the cheapest of the highest band the purse
// can pay for, and falls back to a lower band. Eat takes the best food the bot holds.
//

#pragma once

#include <chrono>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <unordered_map>

namespace bots::food
{

inline constexpr std::uint32_t kBuyStack   = 12; // one shop stack, fewer when the purse or the item's stack is smaller
inline constexpr std::uint16_t kSingleBuy  = 3;  // a food that stacks to 1 is bought up to three singles
inline constexpr std::uint16_t kGrantStack = 4;  // the unblock grant is a small stack, not the shop stack
inline constexpr std::int64_t  kDrySeconds = 2 * 60 * 60;
inline constexpr auto          kGrantGap   = std::chrono::hours{ 6 };
inline constexpr auto          kEatGap     = std::chrono::seconds{ 30 };

enum class Role : std::uint8_t
{
    Melee,
    Tank,
    Ranged,
    Caster,
    Healer,
};

// price is the cheapest in-era vendor list price. stack is item_basic.stackSize.
// minLevel is the band this food is for. rank is which held food to eat: higher wins.
struct Food
{
    std::uint16_t id{};
    std::uint32_t price{};
    std::uint8_t  stack{};
    std::uint8_t  minLevel{};
    std::uint8_t  rank{};
};

struct Buy
{
    std::uint16_t id{};
    std::uint16_t qty{};
};

struct EatFacts
{
    bool enabled{};
    bool hasFood{};
    bool engaged{};
    bool cutscene{};
    bool zoning{};
    bool teleporting{};
    bool holdsFood{};
    bool throttleOpen{};
    bool canAct{};
    bool partyFight{};
    bool huntPull{};
    bool mobOnSelf{};  // the mob's battle target is this bot
    bool mobOnParty{}; // the mob is engaged with someone in this party
    bool resting{};    // sitting out a fight
    bool healing{};    // StatusEffect::Healing
};

struct GrantFacts
{
    bool          grantsOn{};
    bool          inParty{};
    bool          hasFood{};
    bool          holdsFood{};
    bool          canAfford{};
    std::int64_t  drySeconds{};
    bool          grantedRecently{};
};

struct Census
{
    std::uint32_t fed{};
    std::uint32_t bought{};
    std::uint32_t grants{};
    std::uint32_t skipped{};
};

// Melee. Meat jerky (Bastok, San d'Oria, Windurst, 120g, attack). Roast mutton (Upper Jeuno, 720g).
// From 25 to 40, mutton is eaten ahead of roast pipira: the attack matches and it lasts 3 hours.
// Past 40, pipira's higher attack cap wins when both are held. The buy stays on the cheaper mutton until stew.
// Dhalmel stew (Windurst Waters, 2595g) is the high band.
inline constexpr Food kMelee[] = {
    Food{ 4376, 120, 12, 1, 1 },
    Food{ 4437, 720, 1, 25, 2 },
    Food{ 4538, 920, 12, 25, 3 },
    Food{ 4433, 2595, 1, 50, 4 },
};

// Tank. Boiled crayfish (Port San d'Oria, 400g, defense). Fish mithkabob (Kazham, 1080g, higher defense cap).
inline constexpr Food kTank[] = {
    Food{ 4535, 400, 12, 1, 1 },
    Food{ 4398, 1080, 12, 25, 2 },
};

// Ranged. Pickled herring (Selbina, 480g). Roast pipira (920g). Windurst salad (1860g, ranged accuracy).
inline constexpr Food kRanged[] = {
    Food{ 4490, 480, 12, 1, 1 },
    Food{ 4538, 920, 12, 25, 2 },
    Food{ 4555, 1860, 1, 50, 3 },
};

// Caster. Baked apple (Upper Jeuno, 440g, MP). Windurst salad (1860g, MP). Icecap rolanberry (Lower Jeuno, 5544g, MP%).
inline constexpr Food kCaster[] = {
    Food{ 4406, 440, 12, 1, 1 },
    Food{ 4555, 1860, 1, 25, 2 },
    Food{ 4556, 5544, 1, 50, 3 },
};

// Healer. Roast mushroom (Kazham, 344g, MND and MP). Goblin mushpot (Lower Jeuno, 1140g, MND).
inline constexpr Food kHealer[] = {
    Food{ 4410, 344, 12, 1, 1 },
    Food{ 4543, 1140, 1, 25, 2 },
};

constexpr auto roleOf(const std::uint8_t job) -> Role
{
    switch (job)
    {
        case 3:  // WHM
        case 5:  // RDM
        case 20: // SCH
            return Role::Healer;
        case 7:  // PLD
        case 13: // NIN
        case 22: // RUN
            return Role::Tank;
        case 11: // RNG
        case 17: // COR
            return Role::Ranged;
        case 4:  // BLM
        case 10: // BRD
        case 15: // SMN
        case 21: // GEO
            return Role::Caster;
        default:
            return Role::Melee;
    }
}

constexpr auto foodsFor(const Role role) -> std::span<const Food>
{
    switch (role)
    {
        case Role::Tank:
            return kTank;
        case Role::Ranged:
            return kRanged;
        case Role::Caster:
            return kCaster;
        case Role::Healer:
            return kHealer;
        case Role::Melee:
            return kMelee;
    }
    return kMelee;
}

// A food that does not stack is one shop line per single. buyOne and the server both clamp a line to stack size.
struct FoodLines
{
    std::uint16_t count{}; // lines to append
    std::uint16_t each{};  // quantity on each line
};

constexpr auto foodLines(const std::uint8_t stack, const std::uint16_t qty, const std::uint16_t room) -> FoodLines
{
    if (qty == 0 || room == 0)
    {
        return {};
    }
    if (stack <= 1)
    {
        auto count = qty;
        if (count > room)
        {
            count = room;
        }
        return FoodLines{ count, 1 };
    }
    return FoodLines{ 1, qty };
}

// How many a trip may buy. A stack of 12 stops at 12. A food that does not stack stops at kSingleBuy.
constexpr auto buyLimit(const std::uint8_t stack) -> std::uint16_t
{
    if (stack <= 1)
    {
        return kSingleBuy;
    }
    auto cap = static_cast<std::uint32_t>(stack);
    if (cap > kBuyStack)
    {
        cap = kBuyStack;
    }
    return static_cast<std::uint16_t>(cap);
}

constexpr auto buyQty(const std::uint32_t price, const std::uint32_t purse, const std::uint8_t stack) -> std::uint16_t
{
    if (price == 0 || purse < price)
    {
        return 0;
    }
    const auto limit = static_cast<std::uint32_t>(buyLimit(stack));
    auto       qty   = purse / price;
    if (qty > limit)
    {
        qty = limit;
    }
    return static_cast<std::uint16_t>(qty);
}

constexpr auto grantQty(const std::uint8_t stack) -> std::uint16_t
{
    std::uint16_t cap = stack;
    if (stack == 0)
    {
        cap = 1;
    }
    if (cap > kGrantStack)
    {
        cap = kGrantStack;
    }
    return cap;
}

// Highest band the purse can pay one of, then the cheapest row in that band.
constexpr auto pickBuy(const std::span<const Food> rows, const std::uint8_t level, const std::uint32_t purse) -> Buy
{
    Buy          best{};
    std::uint8_t band      = 0;
    std::uint32_t bestPrice = 0;
    bool         have      = false;
    for (const auto& row : rows)
    {
        if (row.minLevel > level || row.price == 0 || purse < row.price)
        {
            continue;
        }
        const bool higher  = !have || row.minLevel > band;
        const bool cheaper = have && row.minLevel == band && (row.price < bestPrice || (row.price == bestPrice && row.id < best.id));
        if (!higher && !cheaper)
        {
            continue;
        }
        have      = true;
        band      = row.minLevel;
        bestPrice = row.price;
        best.id   = row.id;
        best.qty  = buyQty(row.price, purse, row.stack);
    }
    return best;
}

// Mutton outranks pipira from 25 to 40. Pipira's own rank is the higher attack cap, and it wins after 40.
constexpr auto eatRank(const Food& row, const std::uint8_t level) -> std::uint8_t
{
    if (level <= 40)
    {
        if (row.id == 4437)
        {
            return 3;
        }
        if (row.id == 4538)
        {
            return 2;
        }
    }
    return row.rank;
}

// Best held food at or under this level. A higher-band food the bot already holds is eaten when nothing in band is held.
template <class Held>
inline auto pickEat(const std::span<const Food> rows, const std::uint8_t level, Held held) -> std::uint16_t
{
    const Food* best = nullptr;
    const Food* any  = nullptr;
    for (const auto& row : rows)
    {
        if (!held(row.id))
        {
            continue;
        }
        const auto rank = eatRank(row, level);
        if (any == nullptr || rank > eatRank(*any, level) || (rank == eatRank(*any, level) && row.id < any->id))
        {
            any = &row;
        }
        if (row.minLevel > level)
        {
            continue;
        }
        if (best == nullptr || rank > eatRank(*best, level) || (rank == eatRank(*best, level) && row.id < best->id))
        {
            best = &row;
        }
    }
    if (best != nullptr)
    {
        return best->id;
    }
    if (any != nullptr)
    {
        return any->id;
    }
    return 0;
}

// The food this job eats at this level: the best in-band row, as if the bag held every one.
inline auto eatId(const std::span<const Food> rows, const std::uint8_t level) -> std::uint16_t
{
    return pickEat(rows, level, [&](const std::uint16_t id) -> bool {
        for (const auto& row : rows)
        {
            if (row.id == id && row.minLevel <= level)
            {
                return true;
            }
        }
        return false;
    });
}

// How many of this id to keep. 0 when it is not the food this job eats or buys at this level.
// The buy id is kept as well, so a level that eats one food and buys another does not sell the purchase.
inline auto keepCount(const std::span<const Food> rows, const std::uint8_t level, const std::uint16_t id) -> std::uint16_t
{
    if (id == 0)
    {
        return 0;
    }
    const auto eat = eatId(rows, level);
    const auto buy = pickBuy(rows, level, 0xFFFFFFFFu).id;
    if (id != eat && id != buy)
    {
        return 0;
    }
    for (const auto& row : rows)
    {
        if (row.id == id)
        {
            return buyLimit(row.stack);
        }
    }
    return 0;
}

// A vendor sell and the bag purge drop a whole slot. Slots already under the cap stay, including the first.
constexpr auto keepSlot(const std::uint16_t keep, const std::uint32_t keptBefore, const std::uint32_t slotQty) -> bool
{
    if (keep == 0 || slotQty == 0 || keptBefore >= keep)
    {
        return false;
    }
    if (keptBefore == 0)
    {
        return true;
    }
    return keptBefore + slotQty <= keep;
}

constexpr auto grantOf(const std::span<const Food> rows, const std::uint8_t level) -> Buy
{
    auto buy = pickBuy(rows, level, 0xFFFFFFFFu);
    if (buy.id == 0)
    {
        return {};
    }
    for (const auto& row : rows)
    {
        if (row.id == buy.id)
        {
            buy.qty = grantQty(row.stack);
            return buy;
        }
    }
    return {};
}

inline auto shouldEat(const EatFacts& facts) -> bool
{
    if (!facts.enabled || facts.hasFood || facts.engaged || facts.cutscene || facts.zoning || facts.teleporting || !facts.holdsFood || !facts.throttleOpen ||
        !facts.canAct || facts.mobOnSelf || facts.mobOnParty || facts.resting || facts.healing)
    {
        return false;
    }
    return facts.partyFight || facts.huntPull;
}

// The 30s stamp stays after a refusal. The fight continues unless the item state started. Fed is the Food effect, not the start.
struct EatTry
{
    bool keepStamp{};
    bool blockFight{};
    bool fed{};
};

constexpr auto eatTry(const bool itemStarted, const bool foodLanded) -> EatTry
{
    EatTry out;
    out.keepStamp  = true;
    out.blockFight = itemStarted;
    out.fed        = foodLanded;
    return out;
}

// One line the chosen counter would buy, priced on a candidate counter. otherPay 0 means it does not sell the line.
struct ZoneLine
{
    std::uint32_t chosenPay{};
    std::uint32_t otherPay{};
    std::uint16_t qty{};
};

// Gil left after those lines, when every line is on the candidate at an equal or lower price and the total still fits.
// Empty means there is no purchase to move, so this is not a trip for food.
constexpr auto sameZoneLeft(const std::span<const ZoneLine> lines, const std::uint32_t share) -> std::optional<std::uint32_t>
{
    if (lines.empty())
    {
        return std::nullopt;
    }
    std::uint64_t cost = 0;
    for (const auto& line : lines)
    {
        if (line.qty == 0 || line.chosenPay == 0 || line.otherPay == 0 || line.otherPay > line.chosenPay)
        {
            return std::nullopt;
        }
        cost += static_cast<std::uint64_t>(line.otherPay) * line.qty;
        if (cost > share)
        {
            return std::nullopt;
        }
    }
    return static_cast<std::uint32_t>(share - static_cast<std::uint32_t>(cost));
}

inline auto shouldGrant(const GrantFacts& facts) -> bool
{
    return facts.grantsOn && facts.inParty && !facts.hasFood && !facts.holdsFood && !facts.canAfford && facts.drySeconds >= kDrySeconds && !facts.grantedRecently;
}

inline auto isTableFood(const std::uint16_t id) -> bool
{
    if (id == 0)
    {
        return false;
    }
    for (const auto role : { Role::Melee, Role::Tank, Role::Ranged, Role::Caster, Role::Healer })
    {
        for (const auto& row : foodsFor(role))
        {
            if (row.id == id)
            {
                return true;
            }
        }
    }
    return false;
}

inline auto stackOf(const std::uint16_t id) -> std::uint8_t
{
    for (const auto role : { Role::Melee, Role::Tank, Role::Ranged, Role::Caster, Role::Healer })
    {
        for (const auto& row : foodsFor(role))
        {
            if (row.id == id)
            {
                return row.stack;
            }
        }
    }
    return 1;
}

inline auto censusLine(const Census& census) -> std::string
{
    return "bots: food: " + std::to_string(census.fed) + " fed, " + std::to_string(census.bought) + " bought, " + std::to_string(census.grants) +
           " grants, " + std::to_string(census.skipped) + " skipped (unaffordable)";
}

// One food grant per character per 6 hours.
template <class TimePoint>
class GrantLedger
{
public:
    auto due(const std::uint32_t charId, const TimePoint now) const -> bool
    {
        const auto it = last_.find(charId);
        return it == last_.end() || now - it->second >= kGrantGap;
    }

    void stamp(const std::uint32_t charId, const TimePoint now)
    {
        last_[charId] = now;
    }

private:
    std::unordered_map<std::uint32_t, TimePoint> last_;
};

} // namespace bots::food
