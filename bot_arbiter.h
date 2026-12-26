//
// PLAN_ARBITER_A. One owner per walk. The pure rules: which label is which owner,
// when an end is allowed, when a relabel must start a fresh walk, when a run of
// fresh restarts keeps the walk, and when a walk is an orphan because that
// owner's state is already gone.
// tests/arbiter_test.cc compiles this header on its own.
//

#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

namespace bots::arbiter
{

// The plan kinds from the ownership inventory. mission and subjob are one owner.
// fish and fishing are one. An empty label is None. Any other label is Other,
// so it does not match a named owner's end.
enum class PlanKind : uint8_t
{
    None = 0,
    Mission,
    Hourglass,
    Bag,
    Party,
    Recruit,
    Camp,
    Pfollow,
    Follow,
    Shop,
    Fish,
    Craft,
    Gather,
    Bazaar,
    Auction,
    Farm,
    Solo,
    Seeking,
    Roam,
    Prey,
    HuntHelp,
    Subhelp,
    Starter,
    Home,
    Shard,
    Citizen,
    Crafter,
    Filler,
    Harem,
    Dynamis,
    Idle,
    Bst,
    Balance,
    Other,
    Count,
};

// kind and walkId. walkId 0 on an asker means "this kind", not one walk.
// A non-zero walkId is the stamp: the walk has an owner.
struct Owner
{
    PlanKind      kind{ PlanKind::None };
    std::uint32_t walkId{};
};

// The flags the orphan check reads. A kind that is not one of these is never an orphan.
struct OwnerLive
{
    bool mission{};
    bool hourglass{};
    bool bag{};
    bool party{};
    bool huntHelp{};
    bool subhelp{};
    bool farm{};
    bool solo{};
    bool seeking{};
    bool gather{};
    bool fish{};
    bool craft{};
    bool bazaar{};
    bool auction{};
};

inline auto kindOf(const std::string_view label) -> PlanKind
{
    if (label.empty())
    {
        return PlanKind::None;
    }
    if (label == "mission" || label == "subjob")
    {
        return PlanKind::Mission;
    }
    if (label == "hourglass")
    {
        return PlanKind::Hourglass;
    }
    if (label == "bag")
    {
        return PlanKind::Bag;
    }
    if (label == "party")
    {
        return PlanKind::Party;
    }
    if (label == "recruit")
    {
        return PlanKind::Recruit;
    }
    if (label == "camp")
    {
        return PlanKind::Camp;
    }
    if (label == "pfollow")
    {
        return PlanKind::Pfollow;
    }
    if (label == "follow")
    {
        return PlanKind::Follow;
    }
    if (label == "shop")
    {
        return PlanKind::Shop;
    }
    if (label == "fish" || label == "fishing")
    {
        return PlanKind::Fish;
    }
    if (label == "craft")
    {
        return PlanKind::Craft;
    }
    if (label == "gather")
    {
        return PlanKind::Gather;
    }
    if (label == "bazaar")
    {
        return PlanKind::Bazaar;
    }
    if (label == "auction")
    {
        return PlanKind::Auction;
    }
    if (label == "farm")
    {
        return PlanKind::Farm;
    }
    if (label == "solo")
    {
        return PlanKind::Solo;
    }
    if (label == "seeking")
    {
        return PlanKind::Seeking;
    }
    if (label == "roam")
    {
        return PlanKind::Roam;
    }
    if (label == "prey")
    {
        return PlanKind::Prey;
    }
    if (label == "hunt help")
    {
        return PlanKind::HuntHelp;
    }
    if (label == "subhelp")
    {
        return PlanKind::Subhelp;
    }
    if (label == "starter")
    {
        return PlanKind::Starter;
    }
    if (label == "home")
    {
        return PlanKind::Home;
    }
    if (label == "shard")
    {
        return PlanKind::Shard;
    }
    if (label == "citizen")
    {
        return PlanKind::Citizen;
    }
    if (label == "crafter")
    {
        return PlanKind::Crafter;
    }
    if (label == "filler")
    {
        return PlanKind::Filler;
    }
    if (label == "harem")
    {
        return PlanKind::Harem;
    }
    if (label == "dynamis")
    {
        return PlanKind::Dynamis;
    }
    if (label == "idle")
    {
        return PlanKind::Idle;
    }
    if (label == "bst")
    {
        return PlanKind::Bst;
    }
    if (label == "balance")
    {
        return PlanKind::Balance;
    }
    return PlanKind::Other;
}

inline auto kindName(const PlanKind kind) -> const char*
{
    switch (kind)
    {
        case PlanKind::None:
            return "none";
        case PlanKind::Mission:
            return "mission";
        case PlanKind::Hourglass:
            return "hourglass";
        case PlanKind::Bag:
            return "bag";
        case PlanKind::Party:
            return "party";
        case PlanKind::Recruit:
            return "recruit";
        case PlanKind::Camp:
            return "camp";
        case PlanKind::Pfollow:
            return "pfollow";
        case PlanKind::Follow:
            return "follow";
        case PlanKind::Shop:
            return "shop";
        case PlanKind::Fish:
            return "fish";
        case PlanKind::Craft:
            return "craft";
        case PlanKind::Gather:
            return "gather";
        case PlanKind::Bazaar:
            return "bazaar";
        case PlanKind::Auction:
            return "auction";
        case PlanKind::Farm:
            return "farm";
        case PlanKind::Solo:
            return "solo";
        case PlanKind::Seeking:
            return "seeking";
        case PlanKind::Roam:
            return "roam";
        case PlanKind::Prey:
            return "prey";
        case PlanKind::HuntHelp:
            return "hunt help";
        case PlanKind::Subhelp:
            return "subhelp";
        case PlanKind::Starter:
            return "starter";
        case PlanKind::Home:
            return "home";
        case PlanKind::Shard:
            return "shard";
        case PlanKind::Citizen:
            return "citizen";
        case PlanKind::Crafter:
            return "crafter";
        case PlanKind::Filler:
            return "filler";
        case PlanKind::Harem:
            return "harem";
        case PlanKind::Dynamis:
            return "dynamis";
        case PlanKind::Idle:
            return "idle";
        case PlanKind::Bst:
            return "bst";
        case PlanKind::Balance:
            return "balance";
        case PlanKind::Other:
            return "other";
        case PlanKind::Count:
            return "none";
    }
    return "none";
}

// The asker holds the walk when the kinds match. An asker walkId of 0 matches any
// walk of that kind. A non-zero asker walkId must be that walk.
inline auto endAllowed(const Owner& holder, const Owner& asker) -> bool
{
    if (holder.kind == PlanKind::None || asker.kind == PlanKind::None)
    {
        return false;
    }
    if (holder.kind != asker.kind)
    {
        return false;
    }
    if (asker.walkId != 0 && holder.walkId != 0 && asker.walkId != holder.walkId)
    {
        return false;
    }
    return true;
}

// pfollow and follow are one activity. mission and subjob are already one kind.
inline auto sameFamily(const PlanKind a, const PlanKind b) -> bool
{
    if (a == PlanKind::None || b == PlanKind::None)
    {
        return false;
    }
    if (a == b)
    {
        return true;
    }
    const auto aFollow = a == PlanKind::Pfollow || a == PlanKind::Follow;
    const auto bFollow = b == PlanKind::Pfollow || b == PlanKind::Follow;
    return aFollow && bFollow;
}

// A different family does not keep the hops. None on either side is not a relabel.
inline auto relabelFresh(const PlanKind holder, const PlanKind incoming) -> bool
{
    if (holder == PlanKind::None || incoming == PlanKind::None)
    {
        return false;
    }
    return !sameFamily(holder, incoming);
}

// Fresh restarts in one minute. More than 3 keeps the walk already in hand.
inline constexpr std::int64_t kFlipWindowMs = 60000;

struct FlipClock
{
    std::int64_t windowStartMs{ -1 };
    int          restarts{ 0 };
};

// True when this restart must keep the existing walk. The first three in the window do not.
// windowStartMs < 0 means the window has not started. 0 is a real clock value.
inline auto noteFlip(FlipClock& clock, const std::int64_t nowMs) -> bool
{
    if (clock.windowStartMs < 0 || nowMs < clock.windowStartMs || nowMs - clock.windowStartMs >= kFlipWindowMs)
    {
        clock.windowStartMs = nowMs;
        clock.restarts      = 0;
    }
    if (clock.restarts >= 3)
    {
        return true;
    }
    ++clock.restarts;
    return false;
}

// A solo homepoint ends the walk whoever holds it. A bot in a party does not take this path.
// The holder does not matter: bag, hourglass, mission, and anyone else all end.
inline auto soloDeathHardEnd(const bool inParty, [[maybe_unused]] const PlanKind holder) -> bool
{
    return !inParty;
}

// A refused end is logged only when another live owner still needs the walk.
// The same family is not a refusal. A holder whose state is already gone is silent.
inline auto refusedClash(const PlanKind asker, const PlanKind holder, const bool holderLive) -> bool
{
    if (!holderLive || asker == PlanKind::None || holder == PlanKind::None)
    {
        return false;
    }
    return !sameFamily(asker, holder);
}

// The owner's state is already cleared and this walk is still theirs.
inline auto orphaned(const PlanKind kind, const OwnerLive& live) -> bool
{
    switch (kind)
    {
        case PlanKind::Mission:
            return !live.mission;
        case PlanKind::Hourglass:
            return !live.hourglass;
        case PlanKind::Bag:
            return !live.bag;
        case PlanKind::Party:
            return !live.party;
        case PlanKind::HuntHelp:
            return !live.huntHelp;
        case PlanKind::Subhelp:
            return !live.subhelp;
        case PlanKind::Farm:
            return !live.farm;
        case PlanKind::Solo:
            return !live.solo;
        case PlanKind::Seeking:
            return !live.seeking;
        case PlanKind::Gather:
            return !live.gather;
        case PlanKind::Fish:
            return !live.fish;
        case PlanKind::Craft:
            return !live.craft;
        case PlanKind::Bazaar:
            return !live.bazaar;
        case PlanKind::Auction:
            return !live.auction;
        default:
            return false;
    }
}

// PLAN_ARBITER_B. A fight may own the bot. The pure rules: when the fight owns it,
// which walkers that skips, when a ride or a zone line does not, and when a stuck
// claim has gone five minutes without a hit. tests/arbiterb_test.cc compiles this.

inline constexpr std::int64_t kFightHoldMs = 5 * 60 * 1000;
// The route crosses a zone line inside this flat distance. Pausing there strands the bot.
inline constexpr float kZoneLineYalms = 40.0f;

struct FightIn
{
    bool underAttack{};
    bool engaged{};
    bool partyFight{};
    bool striking{}; // actually hitting or being hit, not only a stuck engage
    bool crossing{}; // on a ride, or mid zone line
};

struct FightHold
{
    std::int64_t heldSinceMs{ -1 };
    std::int64_t lastStrikeMs{ -1 };
};

inline auto fightWants(const FightIn& in) -> bool
{
    return in.underAttack || in.engaged || in.partyFight;
}

inline auto midZoneLine(const float lineFlat) -> bool
{
    return lineFlat >= 0.0f && lineFlat <= kZoneLineYalms;
}

// True when this tick's fight owns the bot. A crossing never does. Five minutes
// without a strike does not, and that window does not start over while the claim sits.
inline auto advanceFightHold(FightHold& hold, const FightIn& in, const std::int64_t nowMs) -> bool
{
    if (!fightWants(in))
    {
        hold.heldSinceMs  = -1;
        hold.lastStrikeMs = -1;
        return false;
    }
    if (in.striking)
    {
        hold.lastStrikeMs = nowMs;
    }
    if (hold.heldSinceMs < 0)
    {
        hold.heldSinceMs = nowMs;
    }
    std::int64_t quietMs = 0;
    if (!in.striking)
    {
        if (hold.lastStrikeMs >= 0)
        {
            quietMs = nowMs - hold.lastStrikeMs;
        }
        else
        {
            quietMs = nowMs - hold.heldSinceMs;
        }
    }
    if (!in.striking && quietMs >= kFightHoldMs)
    {
        return false;
    }
    if (in.crossing)
    {
        return false;
    }
    return true;
}

// Walkers between the real-player block and the combat block. RaiseErrand only
// walks to a dead real member, so it is an exception, with follow, orders, pull,
// and call for help.
enum class Walker : uint8_t
{
    HuntHelp = 0,
    Subhelp,
    RoleHold,
    WalkHome,
    Hourglass,
    Bags,
    Goals,
    Subjob,
    Chocobo,
    Outpost,
    JobUnlock,
    Artifact,
    LimitBreak,
    CoreSpell,
    TrustWalk,
    Mission,
    HaremSteer,
    HeadOut,
    RaiseErrand,
    RecruitYank,
    PartyMeet,
    PartySwap,
    LeaderCamp,
    MembersHeadOut,
    RealFollow,
    Orders,
    Pull,
    CallForHelp,
    Count,
};

inline auto skippedInFight(const Walker walker) -> bool
{
    switch (walker)
    {
        case Walker::HuntHelp:
        case Walker::Subhelp:
        case Walker::RoleHold:
        case Walker::WalkHome:
        case Walker::Hourglass:
        case Walker::Bags:
        case Walker::Goals:
        case Walker::Subjob:
        case Walker::Chocobo:
        case Walker::Outpost:
        case Walker::JobUnlock:
        case Walker::Artifact:
        case Walker::LimitBreak:
        case Walker::CoreSpell:
        case Walker::TrustWalk:
        case Walker::Mission:
        case Walker::HaremSteer:
        case Walker::HeadOut:
        case Walker::RecruitYank:
        case Walker::PartyMeet:
        case Walker::PartySwap:
        case Walker::LeaderCamp:
        case Walker::MembersHeadOut:
            return true;
        case Walker::RaiseErrand:
        case Walker::RealFollow:
        case Walker::Orders:
        case Walker::Pull:
        case Walker::CallForHelp:
        case Walker::Count:
            return false;
    }
    return false;
}

// Switch off, or the fight does not own the bot: nothing is skipped.
inline auto skippedSet(const bool switchOn, const bool owns) -> std::vector<Walker>
{
    std::vector<Walker> out;
    if (!switchOn || !owns)
    {
        return out;
    }
    for (int i = 0; i < static_cast<int>(Walker::Count); ++i)
    {
        const auto walker = static_cast<Walker>(i);
        if (skippedInFight(walker))
        {
            out.push_back(walker);
        }
    }
    return out;
}

// A live owner other than none or idle. An orphan is not live: its state is already gone.
inline auto idleExempt(const PlanKind kind, const bool orphan) -> bool
{
    if (orphan || kind == PlanKind::None || kind == PlanKind::Idle)
    {
        return false;
    }
    return true;
}

// Distinct (bot, asker, holder) refusals this hour. The same triple increments its count.
// A new triple past the cap is dropped. Cleared with the hourly line, and when A turns off.
inline constexpr int kPairCap = 4096;

// A mob on this bot inside this flat distance is a strike. Enmity alone is not.
inline constexpr float kStrikeYalms = 25.0f;
// walkYield joins a party fight inside the threat scan. A member farther away does not pause this bot.
inline constexpr float kPartyFightYalms = 40.0f;

struct KindTally
{
    PlanKind asker{};
    PlanKind holder{};
    int      count{};
};

class RefusedPairs
{
public:
    void note(const std::uint32_t bot, const PlanKind asker, const PlanKind holder)
    {
        const Key key{ bot, asker, holder };
        const auto found = rows_.find(key);
        if (found != rows_.end())
        {
            ++found->second;
            return;
        }
        if (static_cast<int>(rows_.size()) >= kPairCap)
        {
            return;
        }
        rows_.emplace(key, 1);
    }

    void clear()
    {
        rows_.clear();
    }

    auto distinct() const -> int
    {
        return static_cast<int>(rows_.size());
    }

    auto countOf(const std::uint32_t bot, const PlanKind asker, const PlanKind holder) const -> int
    {
        const auto found = rows_.find(Key{ bot, asker, holder });
        if (found == rows_.end())
        {
            return 0;
        }
        return found->second;
    }

    auto top(const int n) const -> std::vector<KindTally>
    {
        std::vector<KindTally> tallies;
        for (const auto& [key, count] : rows_)
        {
            bool found = false;
            for (auto& tally : tallies)
            {
                if (tally.asker == key.asker && tally.holder == key.holder)
                {
                    tally.count += count;
                    found = true;
                    break;
                }
            }
            if (!found)
            {
                tallies.push_back(KindTally{ key.asker, key.holder, count });
            }
        }
        std::sort(tallies.begin(), tallies.end(), [](const KindTally& a, const KindTally& b)
        {
            if (a.count != b.count)
            {
                return a.count > b.count;
            }
            if (a.asker != b.asker)
            {
                return a.asker < b.asker;
            }
            return a.holder < b.holder;
        });
        if (n >= 0 && static_cast<int>(tallies.size()) > n)
        {
            tallies.resize(static_cast<std::size_t>(n));
        }
        return tallies;
    }

    auto formatTop(const int n) const -> std::string
    {
        const auto tallies = top(n);
        if (tallies.empty())
        {
            return "none";
        }
        std::string out;
        for (const auto& tally : tallies)
        {
            if (!out.empty())
            {
                out += ", ";
            }
            out += kindName(tally.asker);
            out += "->";
            out += kindName(tally.holder);
            out += " x";
            out += std::to_string(tally.count);
        }
        return out;
    }

private:
    struct Key
    {
        std::uint32_t bot{};
        PlanKind      asker{};
        PlanKind      holder{};

        auto operator==(const Key& other) const -> bool
        {
            return bot == other.bot && asker == other.asker && holder == other.holder;
        }
    };

    struct KeyHash
    {
        auto operator()(const Key& key) const noexcept -> std::size_t
        {
            auto h = static_cast<std::size_t>(key.bot);
            h ^= static_cast<std::size_t>(key.asker) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            h ^= static_cast<std::size_t>(key.holder) + 0x9e3779b97f4a7c15ULL + (h << 6) + (h >> 2);
            return h;
        }
    };

    std::unordered_map<Key, int, KeyHash> rows_;
};

// A off drops the hour. The next hour must not count the pairs gathered before the switch went off.
inline auto clearRefusedHour(std::uint32_t& refused, RefusedPairs& pairs) -> void
{
    refused = 0;
    pairs.clear();
}

// Recruit, camp, follow, and starter records are not a live owner by themselves.
inline auto partyRecordKind(const PlanKind kind) -> bool
{
    switch (kind)
    {
        case PlanKind::Recruit:
        case PlanKind::Camp:
        case PlanKind::Pfollow:
        case PlanKind::Follow:
        case PlanKind::Starter:
            return true;
        default:
            return false;
    }
}

// A used walk exempts the idle stand. Those five kinds exempt only while their owning state is still live.
inline auto tokenExempt(const PlanKind kind, const bool orphan, const bool recordLive) -> bool
{
    if (!idleExempt(kind, orphan))
    {
        return false;
    }
    if (partyRecordKind(kind) && !recordLive)
    {
        return false;
    }
    return true;
}

// Flags the walker has not turned into a walk yet, or a walk the token already accepts.
// True means the idle stand must not fire.
struct IdleBusy
{
    bool recruitHold{};
    bool activity{};
    bool mission{};
    bool hourglass{};
    bool bag{};
    bool bagSeek{};
    bool trustQuest{};
    bool returning{};
    bool toStarter{};
    bool partyMeet{};
    bool partyRoute{};
    bool citizen{};
    bool presence{};
    bool subjobAsk{};
    bool subhelp{};
    bool token{};
};

inline auto standExempt(const IdleBusy& busy) -> bool
{
    if (busy.recruitHold || busy.activity || busy.mission || busy.hourglass || busy.bag || busy.bagSeek || busy.trustQuest ||
        busy.returning || busy.toStarter || busy.partyMeet || busy.partyRoute || busy.citizen || busy.presence || busy.subjobAsk ||
        busy.subhelp)
    {
        return true;
    }
    return busy.token;
}

// Enmity alone is not a strike. A nearby mob on this bot, an attack swing at a live target, or HP lost this tick is.
struct StrikeIn
{
    bool enmity{};
    bool mobOnBotNear{};
    bool attackAnim{};
    bool targetLive{};
    bool lostHp{};
};

inline auto isStrike(const StrikeIn& in) -> bool
{
    if (in.lostHp)
    {
        return true;
    }
    if (in.attackAnim && in.targetLive)
    {
        return true;
    }
    if (in.mobOnBotNear)
    {
        return true;
    }
    return false;
}

inline auto strikeInRange(const float away) -> bool
{
    return away >= 0.0f && away < kStrikeYalms;
}

inline auto memberInFightRange(const float away) -> bool
{
    return away >= 0.0f && away < kPartyFightYalms;
}

// Add the paused milliseconds to a deadline. An unset deadline (0) stays unset.
inline auto addPaused(const std::int64_t deadlineMs, const std::int64_t pausedMs) -> std::int64_t
{
    if (deadlineMs <= 0 || pausedMs <= 0)
    {
        return deadlineMs;
    }
    return deadlineMs + pausedMs;
}

// Labels whose walker the fight pause already skips. The route yield must not grab them again
// after the five-minute release. Follow and camp are not in this list: they still stop and fight.
inline auto pauseSkipsRoute(const std::string_view what) -> bool
{
    return what == "home" || what == "party" || what == "recruit" || what == "mission" || what == "trust" || what == "hourglass" ||
           what == "bag" || what == "subhelp" || what == "hunt help" || what == "starter";
}

// B off: the old yield. B on: yield unless this step is a crossing, or the pause already owns the walker.
inline auto routeYieldStops(const bool arbiterB, const bool midCross, const std::string_view what) -> bool
{
    if (!arbiterB)
    {
        return true;
    }
    if (midCross)
    {
        return false;
    }
    return !pauseSkipsRoute(what);
}

// Logout, or B turned off, drops the fight row. Clocks release only when the row was holding the walk.
struct FightClose
{
    bool eraseRow{};
    bool releaseClocks{};
};

inline auto closeFightRow(const bool rowOpen, const bool holding) -> FightClose
{
    FightClose out;
    out.eraseRow      = rowOpen;
    out.releaseClocks = rowOpen && holding;
    return out;
}

} // namespace bots::arbiter
