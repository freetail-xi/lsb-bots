#pragma once

// PARTY_SLEEP_FIX (default false). Bots that can learn Sleep buy it, train it and use it well. The Dec 22 study: of 77 black
// mages at 20+ two knew Sleep, because tools/build_shops.py leaves out stock that depends on a nation's conquest place.
// No server types: tests/sleepfix_test.cc compiles this header alone. bot_shop.cpp, bot_ai.cpp and bot_combat.cpp are the callers.

#include <array>
#include <cstdint>
#include <map>
#include <string_view>

namespace bots::sleepfix
{

// ---- Buying ----
inline constexpr std::uint16_t kSleep        = 253; // spell ids; a scroll is the spell + 4608
inline constexpr std::uint16_t kPoison       = 220;
inline constexpr std::uint16_t kSleepScroll  = 4861;
inline constexpr std::uint16_t kPoisonScroll = 4828; // the only enfeebling spell a low black mage can buy: it trains Sleep's skill
inline constexpr std::uint32_t kSleepPrice   = 2500;

struct Ranked
{
    std::uint16_t    zone{};
    std::string_view vendor;
    std::uint16_t    item{};
    std::uint32_t    price{};
    std::uint8_t     place{}; // xi.shop.nation: 1 = that nation first and the buyer its citizen, 2 = first or second, 3 = always
};

inline constexpr std::array kRanked{
    Ranked{ 235, "Zaira", kSleepScroll, 2500, 2 },  Ranked{ 240, "Aroro", kSleepScroll, 2500, 2 },  Ranked{ 232, "Regine", kSleepScroll, 2500, 2 },
    Ranked{ 235, "Zaira", kPoisonScroll, 91, 2 },   Ranked{ 240, "Aroro", kPoisonScroll, 92, 2 },   Ranked{ 232, "Regine", kPoisonScroll, 92, 2 },
};

inline constexpr auto rankedItem(const std::uint16_t item) -> bool
{
    return item == kSleepScroll || item == kPoisonScroll;
}

inline constexpr auto rankedAt(const std::uint16_t zone, const std::string_view vendor, const std::uint16_t item) -> const Ranked*
{
    for (const auto& row : kRanked)
    {
        if (row.item == item && row.zone == zone && row.vendor == vendor)
        {
            return &row;
        }
    }
    return nullptr;
}

// scripts/globals/shop.lua, xi.shop.nation. rank: GetNationRank of the vendor's nation (0: unknown).
inline constexpr auto onShelf(const std::uint8_t place, const std::uint8_t rank, const bool citizen) -> bool
{
    return place == 3 || (place == 2 && rank >= 1 && rank <= 2) || (place == 1 && rank == 1 && citizen);
}

// The low party wants Sleep from these levels.
inline constexpr auto sleepLevel(const std::uint8_t job) -> int
{
    switch (job)
    {
        case 4: return 20;  // BLM
        case 5: return 25;  // RDM
        case 10: return 16; // BRD (Foe Lullaby)
        default: return 0;
    }
}

// About 170 bots want the scroll the day this goes on. One walk to a vendor's zone starts every kBuyGapMs, per map process.
inline constexpr std::int64_t kBuyGapMs = 3LL * 60 * 1000;

struct BuyBook
{
    std::map<std::uint16_t, std::int64_t> last; // zone -> the last start
};

inline auto buyTurn(const BuyBook& book, const std::uint16_t zone, const std::int64_t now) -> bool
{
    const auto it = book.last.find(zone);
    return it == book.last.end() || now - it->second >= kBuyGapMs;
}

inline void noteBuy(BuyBook& book, const std::uint16_t zone, const std::int64_t now)
{
    book.last[zone] = now;
}

// Left in the purse after buying Sleep: food, a ferry or an outpost fare. The module's own minimum (SHOP_GIL_RESERVE) is 0 under
// SMALL_PURSE, which this purchase needs, and SHOP_GIL_FLOOR is only 10.
inline constexpr std::uint32_t kKeepGil = 500;

inline constexpr auto sleepNeed(const std::uint32_t price) -> std::uint32_t
{
    return price + kKeepGil;
}

inline constexpr auto covers(const std::uint32_t gil, const std::uint32_t price) -> bool
{
    return price != 0 && gil >= sleepNeed(price);
}

// Gear waits for the scroll only from half its price: 2,500 gil is a long time in old armour. A purse that covers it is
// only waiting for its turn, which can take hours, and holds nothing.
inline constexpr auto holdsGear(const std::uint32_t gil, const std::uint32_t price) -> bool
{
    return gil < price && static_cast<std::uint64_t>(gil) * 2 >= price;
}

// The purse covers the scroll, and the town's turn is taken or the bag is full: no earmark and no walk yet.
inline constexpr auto queueing(const bool sleepBuy, const bool covered, const bool turn, const int freeSlots) -> bool
{
    return sleepBuy && covered && (!turn || freeSlots <= 0);
}

// Gil set aside for one scroll or piece blocks other gear. Set aside for Sleep it does not.
inline constexpr auto fundHolds(const bool fixOn, const std::uint16_t fundItem) -> bool
{
    return fundItem != 0 && !(fixOn && fundItem == kSleepScroll);
}

// While saving for Sleep, another scroll is bought only when it costs a tenth of it or less.
inline constexpr auto buyWhileSaving(const std::uint32_t price, const std::uint32_t sleepPrice) -> bool
{
    return static_cast<std::uint64_t>(price) * 10 <= sleepPrice;
}

// ---- Casting ----
inline constexpr int kResistsAll = 11; // calculateResistRate: a status effect never lands at this rank

struct AddFacts
{
    bool immune{};       // an immunity to this kind of sleep
    int  rank{};         // its resistance rank to this kind of sleep
    bool dot{};          // Dia, Bio or Poison on it: the next tick wakes it
    bool playerFights{}; // a real player is on it
    bool claimed{};      // another member's sleep is on its way
};

inline constexpr auto sleepable(const AddFacts& f) -> bool
{
    return !f.immune && f.rank < kResistsAll && !f.dot && !f.playerFights && !f.claimed;
}

struct PlayerFacts
{
    bool engagedOnIt{};
    bool engagedElsewhere{};
    bool castingAtIt{};
    bool ownsClaim{};
};

// A mage never engages: a claim held by a player who is fighting nothing else counts.
inline constexpr auto playerFights(const PlayerFacts& f) -> bool
{
    return f.engagedOnIt || f.castingAtIt || (f.ownsClaim && !f.engagedElsewhere);
}

// Sleeps on one monster, shared by every bot. Ids live on through a respawn, so an old count is dropped.
inline constexpr int          kTries      = 3;
inline constexpr int          kBrokenIsTry = 3; // interrupted casts in a row that count as one try
inline constexpr std::int64_t kForgetMs   = 2LL * 60 * 1000;

struct Tries
{
    int          casts{};
    int          broken{};
    std::int64_t last{};
};

inline constexpr void forgetOld(Tries& t, const std::int64_t now)
{
    if (now - t.last > kForgetMs)
    {
        t = {};
    }
}

inline constexpr auto mayTry(Tries& t, const std::int64_t now) -> bool
{
    forgetOld(t, now);
    return t.casts < kTries;
}

inline constexpr void noteFinished(Tries& t, const std::int64_t now)
{
    ++t.casts;
    t.broken = 0;
    t.last   = now;
}

inline constexpr void noteBroken(Tries& t, const std::int64_t now)
{
    t.last = now;
    if (++t.broken >= kBrokenIsTry)
    {
        noteFinished(t, now);
    }
}

enum class CastEnd : std::uint8_t
{
    Casting,
    Finished,
    Interrupted,
};

// The server starts a spell's recast when the cast finishes, and never on an interrupted one.
inline constexpr auto castEnd(const bool stillCasting, const bool onRecast) -> CastEnd
{
    return stillCasting ? CastEnd::Casting : onRecast ? CastEnd::Finished : CastEnd::Interrupted;
}

struct SealFacts
{
    bool blackMage{}; // main job
    int  level{};
    bool active{};     // the seal is already up
    bool song{};       // the sleep is a song
    bool forbidden{};  // told to stop using abilities
};

inline constexpr auto sealFirst(const SealFacts& f) -> bool
{
    return f.blackMage && f.level >= 15 && !f.active && !f.song && !f.forbidden;
}

// ---- Training ----
struct TrainFacts
{
    bool blackMage{};
    bool inParty{};
    bool tankHolds{};
    bool holdBack{};   // the mage is close to taking the monster
    bool cureOwed{};
    int  awake{};      // monsters awake on the party
    int  mpp{};
    int  mobHpp{};
    int  skill{};
    int  cap{};        // at the lower of the mage's and the monster's level: the server gives nothing past it
};

inline constexpr int kTrainMpp    = 60;
inline constexpr int kTrainMobHpp = 40; // below this it is about to die: nukes only

inline constexpr auto trains(const TrainFacts& f) -> bool
{
    return f.blackMage && f.inParty && f.tankHolds && !f.holdBack && !f.cureOwed && f.awake <= 1 && f.mpp >= kTrainMpp && f.mobHpp >= kTrainMobHpp &&
           f.mobHpp <= 95 && f.skill < f.cap;
}

} // namespace bots::sleepfix
