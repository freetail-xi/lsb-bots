//
// SUBJOB_HELPERS. After a subjob ask's 3 minute window closes with no yes, a reserved
// high-level bot farms the item with up to five needy bots. No server types.
// tests/subhelp_test.cc compiles this header alone.
//

#pragma once

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::subhelp
{

inline constexpr int           kOnlineMin     = 1;
inline constexpr int           kOnlineMax     = 8;
inline constexpr int           kBatchCap      = 5;
inline constexpr int           kAskSec        = 180;
inline constexpr int           kNoKillMin     = 30;
inline constexpr int           kRetakeMin     = 30;
inline constexpr int           kJoinMin       = 10;
inline constexpr int           kJobMin        = 120;
inline constexpr int           kStuckSec      = 120;
inline constexpr std::uint16_t kMagickedSkull = 538;

inline auto onlineWant(const std::uint32_t setting) -> std::uint32_t
{
    if (setting < static_cast<std::uint32_t>(kOnlineMin))
    {
        return static_cast<std::uint32_t>(kOnlineMin);
    }
    if (setting > static_cast<std::uint32_t>(kOnlineMax))
    {
        return static_cast<std::uint32_t>(kOnlineMax);
    }
    return setting;
}

struct Card
{
    std::uint32_t id{};
    std::string   name;
    int           level{};
    bool          sage{};
    bool          crafter{};
    bool          key{};
    std::uint8_t  cohort{};
    bool          filler{};
    bool          citizen{};
    bool          flagged{};
};

inline auto cardEligible(const Card& card) -> bool
{
    if (card.id == 0 || card.sage || card.crafter || card.key || card.cohort != 0 || card.filler || card.citizen)
    {
        return false;
    }
    return card.level > 0;
}

struct Flagged
{
    std::vector<std::uint32_t> stamp;
    std::vector<std::uint32_t> release;
    std::size_t                kept{};
};

// Keep eligible flagged rows, highest level then lowest name, up to want. Fill the rest the same way.
// Release a flag that is no longer eligible, and any flagged row past want.
inline auto flagCards(const std::vector<Card>& cards, const std::size_t want) -> Flagged
{
    Flagged                  out;
    std::vector<const Card*> keep;
    std::vector<const Card*> open;
    for (const auto& card : cards)
    {
        if (card.flagged && !cardEligible(card))
        {
            out.release.push_back(card.id);
            continue;
        }
        if (!cardEligible(card))
        {
            continue;
        }
        if (card.flagged)
        {
            keep.push_back(&card);
        }
        else
        {
            open.push_back(&card);
        }
    }
    const auto byRank = [](const Card* a, const Card* b)
    {
        if (a->level != b->level)
        {
            return a->level > b->level;
        }
        return a->name < b->name;
    };
    std::ranges::sort(keep, byRank);
    std::ranges::sort(open, byRank);
    if (keep.size() > want)
    {
        for (std::size_t i = want; i < keep.size(); ++i)
        {
            out.release.push_back(keep[i]->id);
        }
        keep.resize(want);
    }
    out.kept = keep.size();
    for (const auto* card : open)
    {
        if (keep.size() + out.stamp.size() >= want)
        {
            break;
        }
        out.stamp.push_back(card->id);
    }
    return out;
}

// A free helper: ready, not on a job, not dead, and not standing in a party that has a real player.
struct Choice
{
    std::uint32_t id{};
    std::string   name;
    bool          free{};
    bool          ready{};
    bool          realParty{};
    bool          dead{};
};

inline auto pickHelper(const std::vector<Choice>& choices) -> std::optional<std::uint32_t>
{
    const Choice* best = nullptr;
    for (const auto& choice : choices)
    {
        if (!choice.free || !choice.ready || choice.realParty || choice.dead || choice.id == 0)
        {
            continue;
        }
        if (best == nullptr || choice.name < best->name)
        {
            best = &choice;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return best->id;
}

// One bot whose 3 minute window has closed. campParty and realParty are never taken.
struct Needy
{
    std::uint32_t id{};
    std::string   name;
    std::uint16_t item{};
    std::uint16_t zone{};
    bool          campParty{};
    bool          realParty{};
    bool          windowClosed{};
    bool          playerYes{};
};

inline auto mayTake(const Needy& row) -> bool
{
    if (row.id == 0 || row.item == 0 || row.campParty || row.realParty || row.playerYes || !row.windowClosed)
    {
        return false;
    }
    return true;
}

// Same item, same farm zone, up to 5 including the ones already in the party. Lowest name first.
inline auto batchOf(const std::vector<Needy>& rows, const std::uint16_t item, const std::uint16_t zone, const std::size_t already) -> std::vector<std::uint32_t>
{
    std::vector<const Needy*> fit;
    for (const auto& row : rows)
    {
        if (row.item != item || row.zone != zone || !mayTake(row))
        {
            continue;
        }
        fit.push_back(&row);
    }
    std::ranges::sort(fit, [](const Needy* a, const Needy* b)
                      {
                          return a->name < b->name;
                      });
    std::vector<std::uint32_t> out;
    const auto                 room = already >= static_cast<std::size_t>(kBatchCap) ? std::size_t{ 0 } : static_cast<std::size_t>(kBatchCap) - already;
    for (std::size_t i = 0; i < fit.size() && out.size() < room; ++i)
    {
        out.push_back(fit[i]->id);
    }
    return out;
}

enum class Window : std::uint8_t
{
    Open = 0,
    Yes,
    ClosedNo,
};

// playerYes wins. Otherwise the window closes at 3 minutes.
inline auto windowOf(const bool playerYes, const std::int64_t elapsedSec) -> Window
{
    if (playerYes)
    {
        return Window::Yes;
    }
    if (elapsedSec >= kAskSec)
    {
        return Window::ClosedNo;
    }
    return Window::Open;
}

// Helpers answer only after the window closes with no yes, and only while the switch is on.
inline auto helpersMayAnswer(const Window window, const bool on) -> bool
{
    return on && window == Window::ClosedNo;
}

// The level-first path. A player yes is not this. Switch off, or no free helper, is.
inline auto levelFirstInstead(const bool on, const bool helperFree, const Window window) -> bool
{
    if (window != Window::ClosedNo)
    {
        return false;
    }
    if (!on || !helperFree)
    {
        return true;
    }
    return false;
}

inline auto mayShout(const bool on, const bool shoutedStep, const bool zoneOpen) -> bool
{
    return on && !shoutedStep && !zoneOpen;
}

inline auto shoutLine(const std::uint32_t charId, const std::uint16_t item, const std::string_view name) -> std::string
{
    const auto pick  = static_cast<int>((charId + item) % 4u);
    const auto label = std::string(name);
    if (pick == 1)
    {
        return "Anyone able to help me get a " + label + "?";
    }
    if (pick == 2)
    {
        return "Could someone help me get a " + label + "?";
    }
    if (pick == 3)
    {
        return "I need a " + label + " for my subjob. Can anyone help?";
    }
    return "Looking for help getting a " + label + ".";
}

inline auto answerLine() -> std::string_view
{
    return "I can help, sending an invite.";
}

enum class Clock : std::uint8_t
{
    Run = 0,
    NoKill,
    TwoHours,
};

// 2 hours always ends the job. 30 minutes with nothing to kill does too, except while the
// party is waiting on a night (or other) spawn window, or on a respawn. A Vana day is longer
// than 30 minutes. A pending respawn does not count toward the 30 minutes.
inline auto clockOf(const std::int64_t jobMin, const std::int64_t idleMin, const bool waitingWindow, const bool respawnPending = false) -> Clock
{
    if (jobMin >= kJobMin)
    {
        return Clock::TwoHours;
    }
    if (!waitingWindow && !respawnPending && idleMin >= kNoKillMin)
    {
        return Clock::NoKill;
    }
    return Clock::Run;
}

// After a give-up, the same helper does not take the same item and zone until 30 minutes
// have passed. A different job is not this. A real player asking is not this.
inline auto retakeBlocked(const std::int64_t elapsedMin, const bool sameJob, const bool playerAsked) -> bool
{
    if (!sameJob || playerAsked)
    {
        return false;
    }
    return elapsedMin < kRetakeMin;
}

enum class GiveUp : std::uint8_t
{
    None = 0,
    NoKill,
    TwoHours,
    RealPlayer,
    NoSource,
    Left,
    SwitchOff,
    NoJoin,
    NoItems,  // SUBHELP_FIX: 20 min with no item
    LowYield, // SUBHELP_FIX: 30 min with under 1 item per 10 kills
};

// SUBHELP_FIX (41.5.77: Grak's Bloody Robe job ran 48 min for 4 kills and 0 items; Yvette's ran the whole hour).
inline constexpr int kDryItemMin   = 20;
inline constexpr int kYieldMin     = 30;
inline constexpr int kKillsPerItem = 10;

// Farm minutes: time in the farm zone with the spawn up. Counted from the first arrival in the farm zone, paused while
// the spawn window is closed or a respawn is pending (clockOf's pauses). One step never adds more than kFarmStepCapMs.
inline constexpr std::int64_t kFarmStepCapMs = 60'000;

inline auto farmStep(const std::int64_t farmMs, const std::int64_t deltaMs, const bool inFarmZone, const bool waiting, const bool respawnPending) -> std::int64_t
{
    if (!inFarmZone || waiting || respawnPending || deltaMs <= 0)
    {
        return farmMs;
    }
    return farmMs + std::min(deltaMs, kFarmStepCapMs);
}

// A job that drops nothing ends: 20 farm minutes with 0 items, or 30 farm minutes with under 1 item per 10 kills.
// farmMin is farmStep's clock (spawns up, in the farm zone), not the job's wall clock. Off: never.
inline auto yieldEnd(const bool on, const std::int64_t farmMin, const int kills, const int items) -> GiveUp
{
    if (!on)
    {
        return GiveUp::None;
    }
    if (items <= 0 && farmMin >= kDryItemMin)
    {
        return GiveUp::NoItems;
    }
    if (farmMin >= kYieldMin && items * kKillsPerItem < kills)
    {
        return GiveUp::LowYield;
    }
    return GiveUp::None;
}

// SUBHELP_FIX: a party with a subjob helper on a live job in it never takes a party camp: no Pull, no table or wiki row.
// A needy bot in some other bot party does not make it one. A real player's party is never refused.
inline auto campRefused(const bool on, const bool helperOnJob, const bool realPlayer) -> bool
{
    return on && helperOnJob && !realPlayer;
}

inline auto giveUpText(const GiveUp why) -> const char*
{
    switch (why)
    {
        case GiveUp::NoKill:
            return "nothing to kill for 30 min";
        case GiveUp::TwoHours:
            return "2 hours";
        case GiveUp::RealPlayer:
            return "a real player";
        case GiveUp::NoSource:
            return "no source";
        case GiveUp::Left:
            return "left";
        case GiveUp::SwitchOff:
            return "switch off";
        case GiveUp::NoJoin:
            return "nobody joined in 10 min";
        case GiveUp::NoItems:
            return "no item in 20 min";
        case GiveUp::LowYield:
            return "under 1 item per 10 kills in 30 min";
        case GiveUp::None:
            return "";
    }
    return "";
}

// Vana hour. A window that wraps past midnight (20 through 4) includes both ends' span.
inline auto hourInWindow(const int hour, const int spawn, const int despawn) -> bool
{
    auto at = hour % 24;
    if (at < 0)
    {
        at += 24;
    }
    if (spawn == despawn)
    {
        return true;
    }
    if (spawn < despawn)
    {
        return at >= spawn && at < despawn;
    }
    return at >= spawn || at < despawn;
}

struct SpawnFacts
{
    bool known{};
    bool window{};
    int  spawn{};
    int  despawn{};
    bool night{};
    bool evening{};
};

struct Hours
{
    int spawn{ 20 };
    int despawn{ 4 };
};

// A loaded spawn window, a night or evening flag, or an unloaded Magicked Skull (ghouls).
inline auto waitsWindow(const std::uint16_t item, const SpawnFacts& facts) -> bool
{
    if (facts.window || facts.night || facts.evening)
    {
        return true;
    }
    return !facts.known && item == kMagickedSkull;
}

inline auto waitHours(const std::uint16_t item, const SpawnFacts& facts) -> Hours
{
    if (facts.window)
    {
        return Hours{ facts.spawn, facts.despawn };
    }
    if (facts.evening && !facts.night)
    {
        return Hours{ 18, 6 };
    }
    (void)item;
    return Hours{ 20, 4 };
}

// True when the mob is allowed to be up. No window means any hour.
inline auto spawnUp(const std::uint16_t item, const SpawnFacts& facts, const int hour) -> bool
{
    if (!waitsWindow(item, facts))
    {
        return true;
    }
    const auto hours = waitHours(item, facts);
    return hourInWindow(hour, hours.spawn, hours.despawn);
}

// A seat on a helper. onJob is an open farm for this item and zone. A full seat is skipped.
// free + ready is a helper who can start one.
struct Seat
{
    std::uint32_t id{};
    std::string   name;
    std::size_t   needy{};
    bool          onJob{};
    bool          free{};
    bool          ready{};
};

struct Batch
{
    std::uint32_t              helper{};
    std::vector<std::uint32_t> ids;
};

// Fill partial jobs first (lowest helper name), then free ready helpers. Full jobs are skipped.
// Ids left in `rows` are not placed.
inline auto assignBatches(const std::vector<Needy>& rows, const std::uint16_t item, const std::uint16_t zone, const std::vector<Seat>& seats) -> std::vector<Batch>
{
    std::vector<const Needy*> fit;
    for (const auto& row : rows)
    {
        if (row.item != item || row.zone != zone || !mayTake(row))
        {
            continue;
        }
        fit.push_back(&row);
    }
    std::ranges::sort(fit, [](const Needy* a, const Needy* b)
                      {
                          return a->name < b->name;
                      });

    std::vector<const Seat*> open;
    std::vector<const Seat*> fresh;
    for (const auto& seat : seats)
    {
        if (seat.id == 0)
        {
            continue;
        }
        if (seat.onJob)
        {
            if (seat.needy >= static_cast<std::size_t>(kBatchCap))
            {
                continue;
            }
            open.push_back(&seat);
            continue;
        }
        if (seat.free && seat.ready)
        {
            fresh.push_back(&seat);
        }
    }
    const auto byName = [](const Seat* a, const Seat* b)
    {
        return a->name < b->name;
    };
    std::ranges::sort(open, byName);
    std::ranges::sort(fresh, byName);

    std::vector<Batch> out;
    std::size_t        at = 0;
    const auto         fill = [&](const Seat& seat)
    {
        auto room = std::size_t{ 0 };
        if (seat.needy < static_cast<std::size_t>(kBatchCap))
        {
            room = static_cast<std::size_t>(kBatchCap) - seat.needy;
        }
        Batch batch;
        batch.helper = seat.id;
        while (at < fit.size() && batch.ids.size() < room)
        {
            batch.ids.push_back(fit[at]->id);
            ++at;
        }
        if (!batch.ids.empty())
        {
            out.push_back(std::move(batch));
        }
    };
    for (const auto* seat : open)
    {
        fill(*seat);
    }
    for (const auto* seat : fresh)
    {
        if (at >= fit.size())
        {
            break;
        }
        fill(*seat);
    }
    return out;
}

// A kill (alive, then dead) or a closed spawn window resets the 30 min clock.
// A mob that is merely alive does not. A dead helper is not a reset by itself.
inline auto resetIdle(const bool wasAlive, const bool alive, const bool waiting) -> bool
{
    if (waiting)
    {
        return true;
    }
    return wasAlive && !alive;
}

// The id we are watching. Sample it before anything replaces that id.
// `killed` is one alive-to-dead transition, and it is what restarts the idle clock.
struct MobTrack
{
    std::uint32_t id{};
    bool          up{};
    int           kills{};
    bool          killed{};
};

// One kill when this id was alive and is now dead. A second sample while it stays dead does not count.
// A spawn is not a kill. Clearing `up` before this sample drops the transition.
inline auto sampleMob(MobTrack track, const bool alive) -> MobTrack
{
    track.killed = track.up && !alive;
    if (track.killed)
    {
        ++track.kills;
    }
    track.up = alive;
    return track;
}

// Watch a different id as it is now. The switch is not a kill, and a kill just sampled stays set.
// `up` follows the new mob, so a death before the next sample still counts.
inline auto replaceMob(MobTrack track, const std::uint32_t id, const bool alive) -> MobTrack
{
    if (id == track.id)
    {
        return track;
    }
    track.id = id;
    track.up = alive;
    return track;
}

// The sampled kill restarts the idle clock. A spawn window or a pending respawn does too.
inline auto idleFrom(const bool killed, const bool waiting, const bool respawnPending) -> bool
{
    if (killed || waiting || respawnPending)
    {
        return true;
    }
    return false;
}

// No needy bot has joined the party within 10 minutes of the job starting.
inline auto joinDue(const std::int64_t jobMin, const bool hadCompany) -> bool
{
    return !hadCompany && jobMin >= kJoinMin;
}

// Keep the current spawn. Engaged, the mob still up and unclaimed, or the drop still in the pool.
inline auto keepSpot(const bool engaged, const bool mobAlive, const bool reserved, const bool itemInPool) -> bool
{
    if (engaged || itemInPool)
    {
        return true;
    }
    if (mobAlive && !reserved)
    {
        return true;
    }
    return false;
}

enum class Approach : std::uint8_t
{
    Stay = 0,
    Walk,
    Warp,
    Retarget, // walk has not arrived, a live mob of this drop is free: walk to that mob
    Wait,     // walk has not arrived, nothing live: wait for the respawn, do not warp
};

// Already in the farm zone the helper never warps. Warp is only the cross-zone arrival.
// Stuck with a live drop walks to that mob. Stuck with nothing up waits.
inline auto approachOf(const bool inZone, const bool close, const bool engaged, const bool itemInPool, const bool stuck, const bool liveNear = false) -> Approach
{
    if (inZone && close)
    {
        return Approach::Stay;
    }
    if (!inZone)
    {
        return Approach::Warp;
    }
    if (engaged || itemInPool)
    {
        return Approach::Stay;
    }
    if (stuck && liveNear)
    {
        return Approach::Retarget;
    }
    if (stuck)
    {
        return Approach::Wait;
    }
    return Approach::Walk;
}

// The only warp reason. An in-zone helper does not warp.
inline auto warpWhy(const bool inZone) -> const char*
{
    if (inZone)
    {
        return "";
    }
    return "not in zone";
}

inline auto walkStuck(const std::int64_t walkSec) -> bool
{
    return walkSec >= kStuckSec;
}

enum class CachedMob : std::uint8_t
{
    Commit = 0, // still alive and not held: write the id, the spot, and the walk clock
    Drop,       // claimed or dead: keep the old spot and the old walk clock, and look again
};

// The mob from the last look is written onto the job only while it is still alive and nobody else holds it.
inline auto cachedMob(const bool alive, const bool held) -> CachedMob
{
    if (alive && !held)
    {
        return CachedMob::Commit;
    }
    return CachedMob::Drop;
}

enum class YesKind : std::uint8_t
{
    None = 0,
    Asked,
    Shout,
};

// A tell yes is only the player this bot asked. A shout yes is only in the zone of this bot's shout.
inline auto yesFrom(const bool tell, const bool shout, const bool asked, const bool ownsShout, const bool inShoutZone) -> YesKind
{
    if (tell && asked)
    {
        return YesKind::Asked;
    }
    if (shout && ownsShout && inShoutZone)
    {
        return YesKind::Shout;
    }
    return YesKind::None;
}

// Helpers stay on: a player who already said yes is not wiped when the ask switch is off.
inline auto keepPlayerYes(const bool helpersOn, const bool saidYes) -> bool
{
    return helpersOn && saidYes;
}

// Once they said yes, another region is not "left". Offline or missing still is. Zoning is not.
inline auto playerLeft(const bool saidYes, const bool missing, const bool zoning, const bool otherRegion) -> bool
{
    if (zoning)
    {
        return false;
    }
    if (missing)
    {
        return true;
    }
    if (saidYes)
    {
        return false;
    }
    return otherRegion;
}

} // namespace bots::subhelp
