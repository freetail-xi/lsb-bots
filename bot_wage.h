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
    // shopWageIfNeeded refuses a start on these. The hold asks again with the short delays cleared.
    bool engaged{};
    bool dead{};
    bool inEvent{};
    bool noAi{};      // no PAI. isDead cannot be asked, and the start refuses.
    bool stagger{};   // not this bot's second of the window. It only delays the start.
    bool badStatus{}; // status is not Normal, and this is not a zone (Disappear / Shutdown).
    bool bronzeInBag{}; // the priced bronze piece is already owned. Selling will not buy a second.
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
    // withPlayer and a help role stop the wage walk with or without a party. A cached price would
    // hold the bag, and a party-mate's wage stays blocked while this trip sits. A follow, a head-out,
    // and the walk back are a party pause: a new start waits, and an existing trip resumes.
    if (facts.withPlayer || facts.helpRole)
    {
        return false;
    }
    if (facts.inParty && (facts.playerFollow || facts.headingOut || facts.returning))
    {
        return false;
    }
    // A fight, a death, an event, a missing AI, and the stagger block this tick only.
    // A status that is not Normal, and a bronze piece already owned, will not start later either.
    if (facts.engaged || facts.dead || facts.inEvent || facts.noAi || facts.stagger || facts.badStatus || facts.bronzeInBag)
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

// The purge hold. Fight, death, event, a missing AI, and the stagger delay the start. restock
// deletes the pile if the hold follows them. A bad status still blocks: the sell will not start,
// and a party bot has no ordinary sell to fall through to.
// Bronze already owned blocks the start, after shopWageIfNeeded has refreshed the cached price.
// The hold ignores that bit. restock runs before think, so the cache can still name a piece the
// refresh is about to replace, and deleting the pile would throw away the scroll it pays for.
inline auto wageHoldFacts(WageCanStart facts) -> WageCanStart
{
    facts.engaged     = false;
    facts.dead        = false;
    facts.inEvent     = false;
    facts.noAi        = false;
    facts.stagger     = false;
    facts.bronzeInBag = false;
    return facts;
}

// The hold passes false for the fingerprint. Hashing the bag on that path is wasted, and the
// five-second rescan must not be what drops the pile.
struct WageScanFacts
{
    bool useFingerprint{};
    bool backoff{};
    bool haveRoom{};
};

inline auto wageScansFingerprint(const WageScanFacts& facts) -> bool
{
    return facts.useFingerprint && facts.backoff && facts.haveRoom;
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
// skip cannot arm itself again inside that window. One further window later the attempt is stale
// (fallExpired): a sell that can start opens a new window, and anything else clears it. Ignore is
// "the wage is not in the way" and the caller clears the timers.
// Bag room and nothing owed are stale even inside the window. The next full bag gets its own window.
struct WageGateFacts
{
    bool wageOn{ true };
    bool owes{ true };
    bool bagRoom{};
    bool ready{};
    bool reuse{};
    bool attempted{};
    bool elapsed{};
    bool fallExpired{}; // one window past `elapsed`. The fall-through does not stick.
};

// Clear the attempt before the ordinary-sell early returns. Those returns never reach the gate,
// so a full bag hours later would otherwise fall through on the first tick.
inline auto wageAttemptReset(const bool owes, const bool bagRoom) -> bool
{
    return !owes || bagRoom;
}

// wageSellReady is the bag scan. Reuse already decided Skip. An attempt inside its fall-through
// window already decided FallThrough. Neither needs the scan. A stale attempt does: ready chooses
// a new window against the ordinary sell.
inline auto wageGateNeedsReady(const WageGateFacts& facts) -> bool
{
    if (!facts.wageOn || !facts.owes || facts.bagRoom)
    {
        return false;
    }
    if (facts.fallExpired)
    {
        return true;
    }
    if (facts.reuse || (facts.attempted && facts.elapsed))
    {
        return false;
    }
    return true;
}

enum class WageSellGate
{
    Skip,
    FallThrough,
    Ignore,
};

inline auto wageSellGate(const WageGateFacts& facts) -> WageSellGate
{
    if (!facts.wageOn || !facts.owes || facts.bagRoom)
    {
        return WageSellGate::Ignore;
    }
    // The fall-through lasted one window and no trip started. A sell that can start now gets a
    // new window. One that cannot is out of the way, and the caller clears the attempt.
    if (facts.fallExpired)
    {
        return facts.ready ? WageSellGate::Skip : WageSellGate::Ignore;
    }
    // Checked before `ready`. A ready answer that never started a trip must not open another
    // window yet. The window above is the one that lets it try again.
    if (facts.attempted && facts.elapsed)
    {
        return WageSellGate::FallThrough;
    }
    if (facts.reuse || facts.ready)
    {
        return WageSellGate::Skip;
    }
    return WageSellGate::Ignore;
}

// A walker already on its wage trip, and already outside the camp zone, pauses for its own fight
// only. A pull back at camp is not its fight. A member still trailing in the previous zone is not
// on the trip yet: the camp fight still pauses, so the trip does not start mid-pull.
struct WagePauseFacts
{
    bool outsideCamp{};
    bool onWageTrip{};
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
    if (facts.outsideCamp && facts.onWageTrip)
    {
        return facts.selfEngaged || facts.ownZoneFight;
    }
    return facts.partyBusy || facts.selfEngaged || facts.ownZoneFight;
}

// End a wage trip in think when the between-pulls walk will not run again. withPlayer and a help
// role are that end, in a party or not: the trip would sit, hold the purge, and block every
// party-mate. A head-out and the walk back are a pause. The trip resumes, so they are not an end.
// A real player's party is the same end. A town buy and the first spell stay. coreLeave is that
// first spell when this bot is not the leader the party would follow.
struct WageEndFacts
{
    bool wage{};
    bool partyErrand{};
    bool partyTown{};
    bool coreLeave{};
    bool inParty{};
    bool realPlayer{};
    bool withPlayer{};
    bool helpRole{};
    bool headingOut{}; // a pause. Not an end. Read so a later edit that ends on it fails the test.
    bool returning{};
    bool dead{};
};

inline auto wageEndRealParty(const WageEndFacts& facts) -> bool
{
    if (!facts.wage || facts.partyErrand || facts.partyTown || facts.coreLeave)
    {
        return false;
    }
    // headingOut and returning are not an end. The trip resumes when that walk finishes.
    return facts.withPlayer || facts.helpRole || (facts.inParty && facts.realPlayer);
}

// The noteShopStop reason. Null: the trip stays. "died" only when a real player's party is why
// the walk stopped and the bot is dead. Otherwise the party, the player, or the help role.
inline auto wageEndReason(const WageEndFacts& facts) -> const char*
{
    if (!wageEndRealParty(facts))
    {
        return nullptr;
    }
    if (facts.dead && facts.inParty && facts.realPlayer)
    {
        return "died";
    }
    if (facts.inParty && facts.realPlayer)
    {
        return "joined a party";
    }
    if (facts.withPlayer)
    {
        return "with a player";
    }
    if (facts.helpRole)
    {
        return "helping";
    }
    return nullptr;
}

// onShopTrip's death test. isDead reads PAI, so a missing AI is not asked. 0 HP and Disappear
// are still dead: with the wage off, that bot used to keep the trip instead of logging "died".
struct WageDeadFacts
{
    bool hasChar{};
    int  hp{ 1 };
    bool disappear{};
    bool hasPai{};
    bool paiDead{};
};

inline auto wageCharDead(const WageDeadFacts& facts) -> bool
{
    if (!facts.hasChar)
    {
        return false;
    }
    return facts.hp <= 0 || facts.disappear || (facts.hasPai && facts.paiDead);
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

// Minutes to wait after a GIL_WAGE sell ends having earned nothing. 0: no wait (not a wage sell,
// the fund is already met, or something sold). A trip that walked waits 5; one that never started
// waits 1. Same as a dry early buy. The buy path reads earlyBuyAt, so this clock does not hold a
// later buy once the purse can pay.
struct WageSellFail
{
    bool          wage{};
    bool          selling{};
    bool          started{};
    std::uint32_t earned{};
    bool          fundMet{};
};

inline auto wageFailedSellWaitMin(const WageSellFail& facts) -> std::uint32_t
{
    if (!facts.wage || !facts.selling || facts.fundMet || facts.earned != 0)
    {
        return 0;
    }
    return facts.started ? 5u : 1u;
}

// A failed GIL_WAGE sell waits on its own clock. shopSellAfter stays the "not worth it" wait
// and keeps its scan stamp. A not-worth scan and a worth scan do not change the wage hold.
// shopSellScan is cleared only when shopSellAfter actually moves. Minutes are time left.
// 0 means unset or already past.
struct WageHoldClocks
{
    std::uint32_t sellAfterMin{};
    bool          scanSet{};
    std::uint32_t holdMin{};
};

// releaseShop arms wageSellHoldUntil from this. It does not move shopSellAfter, so it does
// not clear the scan stamp. A 30 minute wait can still end when a later scan says worth it.
struct ReleaseHoldPlan
{
    std::uint32_t holdMin{};
    bool          clearScan{};
};

inline auto releaseHoldPlan(const WageSellFail& facts) -> ReleaseHoldPlan
{
    ReleaseHoldPlan out;
    out.holdMin   = wageFailedSellWaitMin(facts);
    out.clearScan = false;
    return out;
}

// Every sell path waits while the hold runs. A purchase is not a sell.
inline auto wageHoldBlocksSell(const bool holdActive, const bool purchase) -> bool
{
    return holdActive && !purchase;
}

// abandonStuck's 3 minutes. True only when that is later than the clock already set.
// The scan stamp clears only together with that move. The wage hold is not this clock.
struct AbandonPlan
{
    bool moveSellAfter{};
    bool clearScan{};
};

inline auto abandonPlan(const bool sellAfterBeforeProposed) -> AbandonPlan
{
    AbandonPlan out;
    out.moveSellAfter = sellAfterBeforeProposed;
    out.clearScan     = sellAfterBeforeProposed;
    return out;
}

enum class WageHoldEvent
{
    DryRelease,
    NotWorth,
    Worth,
    Abandon,
};

struct WageHoldEventFacts
{
    WageSellFail  fail{};
    std::uint32_t proposeMin{};
};

inline auto applyWageHoldEvent(WageHoldClocks clocks, const WageHoldEvent event, const WageHoldEventFacts& facts) -> WageHoldClocks
{
    if (event == WageHoldEvent::DryRelease)
    {
        const auto plan = releaseHoldPlan(facts.fail);
        if (plan.holdMin > clocks.holdMin)
        {
            clocks.holdMin = plan.holdMin;
        }
        if (plan.clearScan)
        {
            clocks.scanSet = false;
        }
        return clocks;
    }
    if (event == WageHoldEvent::NotWorth)
    {
        if (clocks.sellAfterMin < facts.proposeMin)
        {
            clocks.sellAfterMin = facts.proposeMin;
        }
        clocks.scanSet = true;
        return clocks;
    }
    if (event == WageHoldEvent::Worth)
    {
        clocks.sellAfterMin = 0;
        clocks.scanSet      = false;
        return clocks;
    }
    if (event == WageHoldEvent::Abandon)
    {
        const auto plan = abandonPlan(clocks.sellAfterMin < facts.proposeMin);
        if (plan.moveSellAfter)
        {
            clocks.sellAfterMin = facts.proposeMin;
        }
        if (plan.clearScan)
        {
            clocks.scanSet = false;
        }
    }
    return clocks;
}

} // namespace bots
