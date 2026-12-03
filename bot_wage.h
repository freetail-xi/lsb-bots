//
// GIL_WAGE decisions with no server types. tests/wage_test.cc compiles this header on its own.
// bot_shop.cpp and bot_ai.cpp are the callers. Each function is the rule a review item names.
//

#pragma once

#include <cstdint>
#include <string>

namespace bots
{

// Same zone: at least a tenth of the figure. Another zone: at least a quarter, or the whole figure.
inline constexpr std::uint32_t kWageNearShare = 10;
inline constexpr std::uint32_t kWageFarShare  = 4;

// `price` is the figure the pile is measured against (a shortfall, or the full price).
inline auto wageSaleWorth(const std::uint32_t value, const std::uint32_t price, const bool cross) -> bool
{
    if (value == 0 || price == 0)
    {
        return false;
    }
    if (value >= price)
    {
        return true;
    }
    const auto share = cross ? kWageFarShare : kWageNearShare;
    return static_cast<std::uint64_t>(value) * share >= price;
}

// The share applies to what is still missing (price minus gil above the floor). A purse that
// already covers the price keeps the full-price share, so a bot who is not short does not
// walk off to sell one junk stack.
inline auto wageSaleCovers(const std::uint32_t value, const std::uint32_t price, const std::uint32_t gilAbove, const bool cross) -> bool
{
    if (price == 0)
    {
        return false;
    }
    const auto gap = gilAbove >= price ? price : price - gilAbove;
    return wageSaleWorth(value, gap, cross);
}

// A wage sell can start on this tick. The one-second stagger is not here: it only delays the start.
// A party bot also has to be allowed into the between-pulls walk. A solo is not.
struct WageCanStart
{
    bool wageOn{};
    bool shopping{};
    bool hasChar{};
    bool citizen{};
    bool onTrip{};
    bool priced{};  // an unpaid scroll or bronze piece is cached
    bool afford{};  // the purse can already pay it
    bool realParty{};
    bool partyWageTaken{}; // another member of this party is already out
    bool busy{};           // fish, craft, gather, bazaar, auction, mission, hourglass
    bool inParty{};
    bool withPlayer{};
    bool playerFollow{};
    bool helpRole{};
    bool headingOut{};
    bool returning{};
    bool fingerprintBackoff{}; // the short rescan of an unchanged "not worth it" bag
    bool sellable{};
    bool worthNear{};
    bool vendor{};
    bool blockedLeader{}; // a field leader, and the vendor is in another zone
    bool crossBackoff{};
    bool worthCross{};
};

inline auto wageCanStartNow(const WageCanStart& facts) -> bool
{
    if (!facts.wageOn || !facts.shopping || !facts.hasChar || facts.citizen || facts.onTrip)
    {
        return false;
    }
    if (!facts.priced || facts.afford)
    {
        return false;
    }
    if (facts.realParty || facts.partyWageTaken || facts.busy)
    {
        return false;
    }
    // These keep wageBetween false for the whole trip, so refresh never runs and a cached price
    // would hold the bag forever. A fight does not: the sell starts again between pulls.
    if (facts.inParty && (facts.withPlayer || facts.playerFollow || facts.helpRole || facts.headingOut || facts.returning))
    {
        return false;
    }
    if (facts.fingerprintBackoff || !facts.sellable || !facts.worthNear)
    {
        return false;
    }
    if (!facts.vendor || facts.blockedLeader || facts.crossBackoff || !facts.worthCross)
    {
        return false;
    }
    return true;
}

// The bag purge waits for a wage sell only when one can start now, or a wage trip is already walking.
// Anything else uses the pre-GIL1 hold.
struct WageHoldFacts
{
    bool wageOn{};
    bool shopping{};
    bool citizen{};
    bool wageTrip{};
    bool nearlyFull{};
    bool bagBlocked{}; // shop gave up, or fish / craft / gather / auction is using the bag
    bool canStart{};
};

inline auto wageHoldsPurge(const WageHoldFacts& facts) -> bool
{
    if (!facts.wageOn || !facts.shopping || facts.citizen)
    {
        return false;
    }
    if (facts.wageTrip)
    {
        return true;
    }
    return facts.nearlyFull && !facts.bagBlocked && facts.canStart;
}

// The ordinary full-bag sell. Skip reuses one ready answer for a single window. FallThrough is that
// window already spent with no trip started: the ordinary sell runs, and the attempt is kept so the
// skip cannot arm itself again. Ignore is "the wage is not in the way".
enum class WageSellGate
{
    Skip,
    FallThrough,
    Ignore,
};

inline auto wageSellGate(const bool wageOn, const bool owes, const bool ready, const bool reuse, const bool attempted, const bool elapsed) -> WageSellGate
{
    if (!wageOn || !owes)
    {
        return WageSellGate::Ignore;
    }
    // Checked before `ready`. A ready answer that never started a trip must not open another window.
    if (attempted && elapsed)
    {
        return WageSellGate::FallThrough;
    }
    if (reuse || ready)
    {
        return WageSellGate::Skip;
    }
    return WageSellGate::Ignore;
}

// A walker already outside the camp zone pauses for its own fight only. A pull back at camp is not
// its fight, and must not stop the walk or hand it back to follow.
struct WagePauseFacts
{
    bool outsideCamp{};
    bool selfEngaged{};
    bool ownZoneFight{};
    bool partyBusy{};
    bool dead{};
    bool inEvent{};
};

inline auto wageWalkPaused(const WagePauseFacts& facts) -> bool
{
    if (facts.dead || facts.inEvent)
    {
        return true;
    }
    if (facts.outsideCamp)
    {
        return facts.selfEngaged || facts.ownZoneFight;
    }
    return facts.partyBusy || facts.selfEngaged || facts.ownZoneFight;
}

// End a wage trip in think, even when the between-pulls walk is not running. A town buy and the
// first spell stay. coreLeave is that first spell when this bot is not the leader the party would follow.
struct WageEndFacts
{
    bool wage{};
    bool partyErrand{};
    bool partyTown{};
    bool coreLeave{};
    bool inParty{};
    bool realPlayer{};
};

inline auto wageEndRealParty(const WageEndFacts& facts) -> bool
{
    return facts.wage && facts.inParty && facts.realPlayer && !facts.partyErrand && !facts.partyTown && !facts.coreLeave;
}

// The pending zone change. A wage trip that must stop does not keep the bazaar prices up.
// withPlayer is the same end as a real player's party: the walk never runs, so the hold must drop.
struct WageZoneFacts
{
    bool wage{};
    bool partyErrand{};
    bool coreLeave{};
    bool partyTownSame{};
    bool withPlayer{};
    bool inParty{};
    bool realPlayer{};
};

inline auto wageZoneHold(const WageZoneFacts& facts) -> bool
{
    const bool party = facts.withPlayer || facts.inParty;
    if (facts.wage && !facts.partyErrand && !facts.coreLeave && (facts.withPlayer || (facts.inParty && facts.realPlayer)))
    {
        return false;
    }
    return !party || facts.wage || facts.partyTownSame;
}

// The stop line. Off is the pre-GIL1 text: noteShopStop logs the reason, releaseShop logs
// bought / sold / didn't buy, and a finished sell also logs "sells N items to V for Ng" from sellOne.
// On, a sale is one sells line. A buy and an early reason go in the parenthetical.
enum class ShopLogSource
{
    Release,
    NoteStop,
};

struct ShopLogFacts
{
    bool          wageOn{};
    bool          sold{};      // sold or earned. releaseShop's "sold" word.
    bool          soldItems{}; // sold > 0. The pre-GIL1 sells line.
    bool          spent{};
    bool          buyAttempted{};
    ShopLogSource source{ ShopLogSource::Release };
    const char*   reason{};
};

struct ShopLogChoice
{
    bool        sells{};    // "sells N items for G gil at V". Only with the wage on, and only after a sale.
    bool        oldSells{}; // "sells N items to V for Ng", from sellOne, before "stops shopping: sold".
    std::string word{};     // the stop word, or the parenthetical. Empty: the sells line has no parenthetical.
};

inline auto shopLogChoice(const ShopLogFacts& facts) -> ShopLogChoice
{
    ShopLogChoice out;
    const bool    hasReason = facts.reason != nullptr && facts.reason[0] != '\0';
    const char*   buy       = nullptr;
    if (facts.spent)
    {
        buy = "bought";
    }
    else if (facts.buyAttempted)
    {
        buy = "didn't buy";
    }

    if (!facts.wageOn)
    {
        if (facts.source == ShopLogSource::NoteStop)
        {
            // A null reason is "stopped". An empty one stays empty, as the old line did.
            out.word = facts.reason != nullptr ? facts.reason : "stopped";
            return out;
        }
        // releaseShop. A reason passed by a caller is the wage-on line only.
        out.oldSells = facts.soldItems;
        if (facts.spent)
        {
            out.word = "bought";
        }
        else if (facts.sold)
        {
            out.word = "sold";
        }
        else
        {
            out.word = "didn't buy";
        }
        return out;
    }

    std::string tail;
    if (hasReason && buy != nullptr)
    {
        tail = std::string(facts.reason) + ", " + buy;
    }
    else if (hasReason)
    {
        tail = facts.reason;
    }
    else if (buy != nullptr)
    {
        tail = buy;
    }
    if (facts.sold)
    {
        out.sells = true;
        out.word  = std::move(tail);
        return out;
    }
    out.word = tail.empty() ? std::string("didn't buy") : std::move(tail);
    return out;
}

} // namespace bots
