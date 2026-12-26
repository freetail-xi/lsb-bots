#pragma once

// SELL_LOOT (default false, needs SHOPPING). The test server's count on Dec 22: 1,061 bots sold loot 15 times in 2.5 hours, carried two
// to five times their purse in unsold loot, and 619 of them went shopping without gil. On, a bot sells before it buys, sells
// when it is in a town with a vendor, and walks to one when it gave up a purchase for lack of gil. The purge spares what a
// vendor would buy until the bag is full.
// What is never sold comes first: selling a mission item does more harm than being poor.
// No server types: tests/sellloot_test.cc compiles this header. bot_shop.cpp and bot_gear.cpp are the callers.

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>

namespace bots::sellloot
{

// ---- What is never sold ----
enum class Keep : std::uint8_t
{
    Sell = 0,
    Busy,    // in a trade, a synth or another transaction
    Worn,    // equipped, ammunition in the slot included
    Claimed, // priced in a bazaar, or an auction or bazaar trip counts on it
    Flag,    // the server will not take it, or it is rare, exclusive or a linkshell
    Quest,   // a quest, a mission or an errand asks for it (bot_quest_items_data.h)
    Wanted,  // what this bot is farming, fetching or about to read
    Signed,  // carries a name: a person made it
    Scroll,  // a spell it does not know
    Use,     // food, medicine, ninja tools, pet food, ammunition, gathering and fishing kit
    Craft,   // its craft uses it soon
    Gear,    // a job it uses wears this, now or later
    Free,    // a vendor pays nothing
};

struct Facts
{
    bool          busy{};
    bool          worn{};
    bool          claimed{};
    bool          noSale{};
    bool          rare{};
    bool          exclusive{};
    bool          linkshell{};
    bool          quest{};
    bool          wanted{};
    bool          isSigned{};
    bool          augmented{};
    bool          newScroll{};
    bool          use{}; // the module's own lists: tools, bait, food reserve
    bool          craft{};
    bool          equipment{};
    bool          gearSpare{}; // gearSpare() below, asked for equipment only
    std::uint8_t  category{};  // item_basic.aH
    std::uint32_t price{};
};

// Auction categories a bot uses up: medicine 33, pet items 48, ninja tools 49, meals 52-58. Ammunition is 15.
inline constexpr auto usedUp(const std::uint8_t category) -> bool
{
    return category == 15 || category == 33 || category == 48 || category == 49 || (category >= 52 && category <= 58);
}

inline constexpr auto keepWhy(const Facts& f) -> Keep
{
    if (f.busy)
    {
        return Keep::Busy;
    }
    if (f.worn)
    {
        return Keep::Worn;
    }
    if (f.claimed)
    {
        return Keep::Claimed;
    }
    if (f.noSale || f.rare || f.exclusive || f.linkshell)
    {
        return Keep::Flag;
    }
    if (f.quest)
    {
        return Keep::Quest;
    }
    if (f.wanted)
    {
        return Keep::Wanted;
    }
    if (f.isSigned || f.augmented)
    {
        return Keep::Signed;
    }
    if (f.newScroll)
    {
        return Keep::Scroll;
    }
    if (f.use || usedUp(f.category))
    {
        return Keep::Use;
    }
    if (f.craft)
    {
        return Keep::Craft;
    }
    if (f.equipment && !f.gearSpare)
    {
        return Keep::Gear;
    }
    return f.price == 0 ? Keep::Free : Keep::Sell;
}

// A reserve of one item over its slots, first slot first. need: what a trade or a synth takes. stack: up to one stack stays.
inline constexpr auto keepsSlot(const std::uint32_t before, const std::uint32_t quantity, const std::uint32_t need, const std::uint32_t stack) -> bool
{
    return before < need || before + quantity <= stack;
}

// What does not stack: the most copies any quest on the server takes in one trade.
inline constexpr std::uint32_t kQuestSingles = 5;

inline constexpr auto questNeed(const std::uint32_t stack) -> std::uint32_t
{
    return stack <= 1 ? kQuestSingles : 1;
}

// The synths a bot is collecting for, by what they make. Every ingredient and the crystal stay until the plan ends: the
// wanted number is held, or nobody came back to it for kPlanMs.
inline constexpr std::int64_t kPlanMs = 6LL * 60 * 60 * 1000;

struct CraftPlan
{
    std::uint32_t recipe{};
    std::uint16_t result{};
    std::int64_t  until{};
    std::uint32_t want{ 1 }; // the plan ends once this many are held
};

using CraftPlans = std::array<CraftPlan, 6>;

inline constexpr auto planLive(const CraftPlan& plan, const std::int64_t now) -> bool
{
    return plan.recipe != 0 && now < plan.until;
}

// How many a bot goes on fetching: under this it asks again (bot_ai.cpp considerWants).
inline constexpr std::uint32_t kShiheiWant   = 10;
inline constexpr std::uint32_t kMedicineWant = 3;
inline constexpr std::uint32_t kPartWant     = 8;  // an ingredient that is a synth itself: the most one synth takes
inline constexpr std::uint32_t kSupplyWant   = 12;

inline constexpr auto planWant(const std::uint16_t item, const std::uint32_t quantity, const bool ammunition, const bool part) -> std::uint32_t
{
    if (part)
    {
        return kPartWant;
    }
    if (ammunition) // the next stack is asked for at none
    {
        return 1;
    }
    switch (item)
    {
        case 1179: // shihei
            return kShiheiWant;
        case 4151: // echo drops, prism powder, silent oil
        case 4164:
        case 4165:
            return kMedicineWant;
        default:
            return quantity > 0 ? quantity : 1;
    }
}

inline constexpr auto planMet(const CraftPlan& plan, const std::uint32_t held) -> bool
{
    return plan.result != 0 && held >= plan.want;
}

inline constexpr void notePlan(CraftPlans& plans, const std::uint32_t recipe, const std::uint16_t result, const std::uint32_t want, const std::int64_t now)
{
    if (recipe == 0)
    {
        return;
    }
    CraftPlan* spot = nullptr;
    for (auto& plan : plans)
    {
        if (plan.result == result)
        {
            spot = &plan;
            break;
        }
        if (spot == nullptr || plan.until < spot->until)
        {
            spot = &plan;
        }
    }
    *spot = { recipe, result, now + kPlanMs, want };
}

inline constexpr void endPlan(CraftPlans& plans, const std::uint16_t result)
{
    for (auto& plan : plans)
    {
        if (plan.result == result)
        {
            plan = {};
        }
    }
}

// The bazaar's claim on goods from a fishing, craft or gathering trip. It ends with an unsold sit, after kClaimMs, and at a
// vendor's counter the bot goes to anyway.
inline constexpr std::int64_t kClaimMs = 2LL * 60 * 60 * 1000;

struct ClaimFacts
{
    bool sitting{}; // on the way to a sit, or in it; a farm or town-life sale included
    bool offered{};
    bool sat{};     // a timed sit ended and this is what is left
    bool expired{};
    bool counter{}; // on a trip to a vendor
};

inline constexpr auto bazaarClaims(const ClaimFacts& f) -> bool
{
    return f.sitting || (f.offered && !f.sat && !f.expired && !f.counter);
}

// ---- Gear ----
struct Piece
{
    std::uint16_t slots{}; // the equip slot mask
    int           level{};
    int           defense{};
    int           skill{};  // 0: armour
    int           damage{};
    int           delay{};
    bool          plain{}; // no bonus besides defense
};

inline constexpr std::uint16_t kArmour = (1u << 1) | (1u << 4) | (1u << 5) | (1u << 6) | (1u << 7) | (1u << 8); // sub, head, body, hands, legs, feet

// `have` does everything `piece` does, and something better. A piece with a bonus is never called worse.
inline constexpr auto beats(const Piece& have, const Piece& piece) -> bool
{
    if (!piece.plain || have.slots != piece.slots || have.skill != piece.skill || have.level < piece.level)
    {
        return false;
    }
    if (piece.skill != 0)
    {
        if (have.delay <= 0 || piece.delay <= 0)
        {
            return false;
        }
        const auto mine   = static_cast<std::int64_t>(have.damage) * piece.delay;
        const auto theirs = static_cast<std::int64_t>(piece.damage) * have.delay;
        return have.damage >= piece.damage && mine >= theirs && (have.damage > piece.damage || mine > theirs);
    }
    return (piece.slots & kArmour) != 0 && have.defense > piece.defense;
}

// One job the bot uses.
struct Wear
{
    bool now{};    // its level wears the piece
    bool later{};  // a higher level will
    bool better{}; // it holds a piece this job wears now that beats it
};

struct GearFacts
{
    bool          odd{};     // item level, or it blocks another slot: not judged
    bool          planned{}; // the bot's own gear plan names it
    bool          stacks{};  // ammunition and thrown things
    std::uint8_t  copies{};  // the same piece, worn or in an earlier slot
    std::uint8_t  useful{ 1 }; // two for weapons, earrings and rings
};

inline constexpr auto gearSpare(const GearFacts& g, const std::span<const Wear> jobs) -> bool
{
    if (g.odd || g.stacks || jobs.empty())
    {
        return false;
    }
    if (g.copies >= g.useful)
    {
        return true;
    }
    if (g.planned)
    {
        return false;
    }
    for (const auto& job : jobs)
    {
        if (job.later || (job.now && !job.better))
        {
            return false;
        }
    }
    return true;
}

// ---- When to go ----
inline constexpr std::uint32_t kNearGil   = 40;  // a vendor in this zone
inline constexpr std::uint32_t kFarGil    = 100; // another zone: never for less
inline constexpr int           kNearSlots = 3;
inline constexpr std::int64_t  kNearWaitMs = 10LL * 60 * 1000;
inline constexpr std::int64_t  kFarWaitMs  = 45LL * 60 * 1000;
inline constexpr std::int64_t  kBrokeMs    = 10LL * 60 * 1000; // how long "no gil" is remembered

inline constexpr auto farWorth(const std::uint32_t value) -> bool
{
    return value >= kFarGil;
}

struct GoFacts
{
    bool          near{};   // a vendor stands in this zone
    bool          party{};  // idle in a town with a bot party
    bool          broke{};  // it gave up a purchase for lack of gil
    bool          tied{};   // a field spot or a starter walk holds it to this zone
    int           slots{};
    std::uint32_t value{};
};

enum class Go : std::uint8_t
{
    No = 0,
    Near,
    Far,
};

inline constexpr auto go(const GoFacts& f) -> Go
{
    if (f.slots <= 0 || f.value == 0)
    {
        return Go::No;
    }
    if (f.near)
    {
        return f.value >= kNearGil || f.slots >= kNearSlots ? Go::Near : Go::No;
    }
    return !f.party && f.broke && !f.tied && farWorth(f.value) ? Go::Far : Go::No;
}

// Gil set aside for a purchase outlives a sale of surplus: selling never waits for it, and never drops it.
inline constexpr auto keepsEarmark(const bool lootOn, const bool selling, const std::uint32_t fundGil) -> bool
{
    return lootOn && selling && fundGil == 0;
}

// Who is walking to which vendor. The nearest one with room wins; a crowd counts as distance.
inline constexpr std::int64_t kCrowdMs  = 90LL * 1000;
inline constexpr int          kCrowdMax = 5;  // walks started to one vendor in kCrowdMs
inline constexpr int          kCrowdYalms = 30;

struct CrowdBook
{
    std::map<std::uint16_t, std::array<std::int64_t, kCrowdMax>> starts;
};

inline auto crowdAt(const CrowdBook& book, const std::uint16_t vendor, const std::int64_t now) -> int
{
    const auto it = book.starts.find(vendor);
    if (it == book.starts.end())
    {
        return 0;
    }
    int n = 0;
    for (const auto at : it->second)
    {
        n += at != 0 && now - at < kCrowdMs ? 1 : 0;
    }
    return n;
}

inline void noteCrowd(CrowdBook& book, const std::uint16_t vendor, const std::int64_t now)
{
    auto&       row    = book.starts[vendor];
    std::size_t oldest = 0;
    for (std::size_t i = 1; i < row.size(); ++i)
    {
        oldest = row[i] < row[oldest] ? i : oldest;
    }
    row[oldest] = now;
}

// ---- The purge ----
struct Stack
{
    std::uint8_t  slot{};
    std::uint32_t value{};
    bool          useful{}; // not for sale: its craft, a meal, a medicine
};

// Free slots a bag should have: under 5 a farm stops with "bag full" and nothing is gathered (bot_ai.cpp kBagNearlyFull).
inline constexpr int kMargin = 5;

// The one stack the purge takes now: the cheapest one for sale, and only then the cheapest of the rest. 0: none.
// canSell: something is for sale, so only a full bag gives a stack up, whatever the sale clocks say. Nothing for sale: the
// kept goods go down to the margin, as before this switch.
inline constexpr auto giveUp(const std::span<const Stack> stacks, const int freeSlots, const int alreadyFreed, const bool canSell) -> std::uint8_t
{
    if (freeSlots >= (canSell ? 1 : kMargin) || alreadyFreed > 0 || stacks.empty())
    {
        return 0;
    }
    const Stack* best = nullptr;
    for (const auto& s : stacks)
    {
        if (best == nullptr || (best->useful && !s.useful) || (best->useful == s.useful && s.value < best->value))
        {
            best = &s;
        }
    }
    return best->slot;
}

// ---- The hourly line ----
enum class Spend : std::uint8_t
{
    Scroll = 0,
    Gear,
    Food,
    Medicine,
    Tool,
    Other,
    Travel,
    Count,
};

inline constexpr std::array<const char*, static_cast<std::size_t>(Spend::Count)> kSpendNames{ "scrolls", "gear", "food", "medicine", "tools", "other", "travel" };

// Travel by kind. A ferry ticket is not in Spend::Travel, nor in the line's total: it never was.
enum class Hop : std::uint8_t
{
    Home = 0,
    Guide,
    Outpost,
    Chocobo,
    Ferry,
    Count,
};

inline constexpr std::array<const char*, static_cast<std::size_t>(Hop::Count)> kHopNames{ "home point", "guide", "outpost", "chocobo", "ferry" };

inline constexpr int kBands = 8; // 1-9, 10-19 ... 70+

inline constexpr auto band(const int level) -> int
{
    const auto at = level / 10;
    return at < 0 ? 0 : at >= kBands ? kBands - 1 : at;
}

struct Hour
{
    std::uint32_t                                                         sales{};
    std::uint64_t                                                         earned{};
    std::array<std::uint64_t, static_cast<std::size_t>(Spend::Count)>     spent{};
    std::uint32_t                                                         deleted{};
    std::uint64_t                                                         deletedGil{};
    std::map<std::uint32_t, std::pair<int, std::uint32_t>>                purse; // char id -> band, gil
    std::array<std::uint64_t, static_cast<std::size_t>(Hop::Count)>       hops{};
    std::uint64_t                                                         partyGil{}; // the same hops, by who the trip was for
    std::uint64_t                                                         soloGil{};
    struct Kept
    {
        std::uint32_t walks{};
        std::uint64_t gil{};
    };
    Kept                                                                  keptSpell; // SPELL_FUND_KEEP
    Kept                                                                  keptCap;   // HOP_PURSE_CAP

    void spend(const Spend kind, const std::uint32_t gil)
    {
        if (kind < Spend::Count)
        {
            spent[static_cast<std::size_t>(kind)] += gil;
        }
    }
    void hop(const Hop kind, const std::uint32_t gil, const bool partyTrip)
    {
        if (kind >= Hop::Count)
        {
            return;
        }
        hops[static_cast<std::size_t>(kind)] += gil;
        (partyTrip ? partyGil : soloGil) += gil;
        if (kind != Hop::Ferry)
        {
            spend(Spend::Travel, gil);
        }
    }
    void clear()
    {
        *this = Hour{};
    }
};

inline auto hourLine(const Hour& h) -> std::string
{
    std::uint64_t spent = 0;
    std::string   kinds;
    for (std::size_t i = 0; i < h.spent.size(); ++i)
    {
        spent += h.spent[i];
        if (h.spent[i] != 0)
        {
            kinds += (kinds.empty() ? "" : ", ") + std::string(kSpendNames[i]) + " " + std::to_string(h.spent[i]);
        }
    }
    std::array<std::uint64_t, kBands> sum{};
    std::array<std::uint64_t, kBands> n{};
    for (const auto& [id, row] : h.purse)
    {
        const auto at = static_cast<std::size_t>(row.first);
        sum[at] += row.second;
        ++n[at];
    }
    std::string purses;
    for (std::size_t i = 0; i < sum.size(); ++i)
    {
        if (n[i] != 0)
        {
            purses += (purses.empty() ? "" : ", ") + std::string("lv ") + std::to_string(i == 0 ? 1 : i * 10) + "+ " + std::to_string(sum[i] / n[i]) + " (" +
                      std::to_string(n[i]) + ")";
        }
    }
    std::string hops;
    for (std::size_t i = 0; i < h.hops.size(); ++i)
    {
        if (h.hops[i] != 0)
        {
            hops += (hops.empty() ? "; travel by kind: " : ", ") + std::string(kHopNames[i]) + " " + std::to_string(h.hops[i]);
        }
    }
    if (h.hops[static_cast<std::size_t>(Hop::Ferry)] != 0)
    {
        hops += " (ferry not in spent)";
    }
    if (h.partyGil + h.soloGil != 0)
    {
        hops += "; by trip: party " + std::to_string(h.partyGil) + ", solo " + std::to_string(h.soloGil);
    }
    if (h.keptSpell.walks != 0)
    {
        hops += "; kept for spells " + std::to_string(h.keptSpell.gil) + " on " + std::to_string(h.keptSpell.walks) + " walks";
    }
    if (h.keptCap.walks != 0)
    {
        hops += "; kept by the purse cap " + std::to_string(h.keptCap.gil) + " on " + std::to_string(h.keptCap.walks) + " walks";
    }
    return "bots: gil hour: sold " + std::to_string(h.earned) + " in " + std::to_string(h.sales) + " sales; spent " + std::to_string(spent) +
           (kinds.empty() ? "" : " (" + kinds + ")") + "; deleted " + std::to_string(h.deleted) + " stacks worth " + std::to_string(h.deletedGil) +
           "; purse " + (purses.empty() ? "n/a" : purses) + hops;
}

} // namespace bots::sellloot
