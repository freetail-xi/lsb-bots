//
// S415 R52: quest and errand trips, pure rules. No server types: tests/quest_group_test.cc compiles this on its own.
//
// (1) QUEST_TRIPS (default false; FRESH_START forces it on). Errand trips (mission, bag, hourglass) used the camp
//     head-out's MOVE_HOP_MINUTES twice: the planner refused any road priced over it (PlanResult::Over -> "over the
//     hop cap" -> "no path" -> a 30 min hop deny and the same refusal from the same zone next time), and the wall
//     clock ended any walk older than it, however many zones it had already crossed. A camp head-out has the instant
//     fallback after a refusal; an errand has none (JOB_FINDINGS), so a long errand never ran. With the switch on an
//     errand plans with QUEST_TRIP_MINUTES (default 90) and its wall clock restarts on every zone line crossed
//     (leg by leg: a stall inside one zone still ends the walk after MOVE_HOP_MINUTES).
// (3) QUEST_GROUPS (default false; FRESH_START forces it on). A nation-mission step that is too hard solo (battlefield
//     floor, farm dropper, fight) arms a gate on that step: the bot does not start it again while it is below the
//     step's level and alone; the goal ladder levels it meanwhile (goalLeveling / goalSeek), and the lowest-id gated
//     bot invites the others gated on the same step through the existing invite queue when a group can take it.
//

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string_view>
#include <vector>

namespace bots::questgroup
{

// ---- (1) errand trip caps ----

// The trip labels routeToZone gets from the mission, bag and hourglass runners (bot_mission.cpp goTo, bot_bags.cpp,
// bot_hourglass.cpp). Every other label (party, pfollow, camp, recruit, citizen, shop, free time) keeps the old cap.
inline auto errandTrip(const std::string_view what) -> bool
{
    return what == "mission" || what == "bag" || what == "hourglass";
}

// Minutes the planner may price this trip at. Off, or not an errand, or a quest cap not above the hop cap: the hop cap.
inline auto tripCapMinutes(const bool on, const std::string_view what, const std::uint32_t hopMinutes, const std::uint32_t questMinutes) -> std::uint32_t
{
    if (on && errandTrip(what) && questMinutes > hopMinutes)
    {
        return questMinutes;
    }
    return hopMinutes;
}

// True when this walk's wall clock restarts at each zone line crossed (the leg clock), instead of running from the
// first hop of the trip.
inline auto legClock(const bool on, const std::string_view what) -> bool
{
    return on && errandTrip(what);
}

// ---- (3) quest gates and groups ----

enum class GateKind : std::uint8_t
{
    None = 0,
    Battlefield, // soloBattlefieldFloor: lv < floor, needs a party
    Farm,        // every loaded dropper above Even Match (or risky) for this bot alone
    Fight,       // an Incredibly Tough mission fight
};

inline auto gateWord(const GateKind kind) -> const char*
{
    switch (kind)
    {
        case GateKind::Battlefield:
            return "battlefield";
        case GateKind::Farm:
            return "farm";
        case GateKind::Fight:
            return "fight";
        default:
            return "step";
    }
}

// The level this bot needs to take the step alone. Battlefield: the floor. Farm / fight: the refused mob's level
// (Even Match is the solo line), or one level up when that level is unknown or not above the bot's (a link or an NM's
// beat refused it, not the con). Never below level + 1, never above 99.
inline auto needLevel(const GateKind kind, const int level, const int floorOrMob) -> int
{
    int need = level + 1;
    if (kind == GateKind::Battlefield || kind == GateKind::Farm || kind == GateKind::Fight)
    {
        need = std::max(need, floorOrMob);
    }
    return std::clamp(need, 1, 99);
}

// How many levels under the need a group may still take the step. A battlefield floor is a solo floor (Save the
// Children 15: lv 6-8 orcs); a group of 10s is the intended way (5). A farm or fight dropper may be Tough for each
// member of a group of 2-3 (3 levels); further under, the bot levels first.
inline auto groupSlack(const GateKind kind) -> int
{
    return kind == GateKind::Battlefield ? 5 : 3;
}

// True when a group of `members` gated bots at minimum level `minLevel` may take a step that needs `need`.
inline auto groupCanTake(const GateKind kind, const int members, const int minLevel, const int need) -> bool
{
    const int least = kind == GateKind::Battlefield ? 2 : 3;
    return members >= least && minLevel + groupSlack(kind) >= need;
}

// The step stays held for this bot: alone and still under the level it needs.
inline auto gateHolds(const bool partied, const int level, const int need) -> bool
{
    return !partied && level < need;
}

// One gated bot, as the group search sees it.
struct GateRow
{
    std::uint32_t id{};
    std::uint8_t  nation{};
    std::uint16_t fact{};
    int           level{};
    bool          free{}; // unpartied, no pending invite, no real-player company, not zoning, reachable on foot
};

// The group for `self` from `rows` (self included): free rows on the same nation and step, lowest ids first, at most
// `cap` members. Empty when self is not the lowest id among them (only the lowest id invites, so two bots never invite
// each other in the same tick) or the group can't take the step.
// S415 R52c (agy R52 #2, review 14): only rows within groupSlack of the need are candidates, before the lowest-id test
// and the cap. One under-levelled low-id bot no longer blocks every higher id on the step, and a qualifying group is no
// longer missed because the 3 lowest ids held a low one.
inline auto pickGroup(const GateRow& self, const std::vector<GateRow>& rows, const GateKind kind, const int need, const std::size_t cap) -> std::vector<std::uint32_t>
{
    if (self.level + groupSlack(kind) < need)
    {
        return {};
    }
    std::vector<GateRow> same;
    for (const auto& row : rows)
    {
        if (row.free && row.nation == self.nation && row.fact == self.fact && row.level + groupSlack(kind) >= need)
        {
            same.push_back(row);
        }
    }
    std::ranges::sort(same, [](const GateRow& a, const GateRow& b) { return a.id < b.id; });
    if (same.empty() || same.front().id != self.id)
    {
        return {};
    }
    if (same.size() > cap)
    {
        same.resize(cap);
    }
    int minLevel = 99;
    for (const auto& row : same)
    {
        minLevel = std::min(minLevel, row.level);
    }
    if (!groupCanTake(kind, static_cast<int>(same.size()), minLevel, need))
    {
        return {};
    }
    std::vector<std::uint32_t> ids;
    for (const auto& row : same)
    {
        if (row.id != self.id)
        {
            ids.push_back(row.id);
        }
    }
    return ids;
}

// A gate is dropped after this long even if nothing changed: the step is tried again (and re-arms if still too hard).
inline constexpr std::int64_t kGateMs = 4LL * 60 * 60 * 1000;
// UNBLOCK_GRANTS: a farm gate that has held this long with no group is unblocked with the item (never a battlefield).
inline constexpr std::int64_t kFarmGrantMs = 2LL * 60 * 60 * 1000;
inline auto farmGrantDue(const bool on, const GateKind kind, const std::int64_t gatedMs) -> bool
{
    return on && kind == GateKind::Farm && gatedMs >= kFarmGrantMs;
}
// Errand deaths in one zone inside kDeathWindowMs that keep a warp out of it.
inline constexpr int kDeathZoneLimit = 2;
// S415 R52c (review 5, agy R52 #4): a farm grant that could not be made (a full inventory, a Rare piece held elsewhere)
// is tried again after this long, not on every tick.
inline constexpr std::int64_t kGrantRetryMs = 10LL * 60 * 1000;
// S415 R52c (agy R52 #10): questGroupTick runs at most this often per gated bot (it calls nextFact).
inline constexpr std::int64_t kGateTickMs = 5LL * 1000;
// S415 R52c (review 9): a bot invited for a quest group is not invited again by the same inviter for this long (a refusal,
// a guard that declined, a join that never came), so it is not re-invited every 2 min for the gate's 4 h.
inline constexpr std::int64_t kReinviteMs = 30LL * 60 * 1000;
// S415 R52c (review 2): an NM step refused for a whole party waits this long (a party's levels do not move in 5-40 min).
inline constexpr std::int64_t kPartyBossWaitMs = 60LL * 60 * 1000;
// S415 R52c (review 2, agy R52 #6): an NM step's party members still on the way (zoning, another zone) are waited for this
// long before the fight is judged on the members in the zone.
inline constexpr std::int64_t kBossGatherMs = 2LL * 60 * 1000;

// S415 R52c (agy R52 #1): a party takes the gated step together only when the members on the same step (gated or not)
// can take it as a group: battlefield 2+, farm / fight 3+, the lowest of them within groupSlack of the need. A camp
// party with one same-nation pool bot (or a 3-bot invite with only the first joiner in) does not clear the gate.
inline auto partyTakes(const GateKind kind, const int onStep, const int minLevel, const int need) -> bool
{
    return groupCanTake(kind, onStep, minLevel, need);
}

// S415 R52c (review 3): the time the step may be tried again once a gate opens. The gate's own wait is dropped, a death
// guard's 2 h backoff (heldUntilMs) is kept. 0: now.
inline auto reopenAt(const std::int64_t nowMs, const std::int64_t heldUntilMs) -> std::int64_t
{
    return heldUntilMs > nowMs ? heldUntilMs : 0;
}

// S415 R52c (review 7, agy R52 #3): errand deaths by zone for one bot (any errand: mission, bag, hourglass). Every zone
// keeps its own deaths: a death in a transit zone no longer wipes the record of the zone that killed the bot twice.
struct ZoneDeaths
{
    struct Row
    {
        std::uint16_t zone{};
        std::int64_t  at{};
    };
    std::vector<Row> rows;

    void note(const std::uint16_t zone, const std::int64_t nowMs, const std::int64_t windowMs)
    {
        std::erase_if(rows, [&](const Row& r) { return nowMs - r.at > windowMs; });
        rows.push_back(Row{ zone, nowMs });
    }

    [[nodiscard]] auto count(const std::uint16_t zone, const std::int64_t nowMs, const std::int64_t windowMs) const -> int
    {
        int n = 0;
        for (const auto& r : rows)
        {
            n += r.zone == zone && nowMs - r.at <= windowMs ? 1 : 0;
        }
        return n;
    }
};
// A gated bot looks for a group at most this often.
inline constexpr std::int64_t kGroupLookMs = 2LL * 60 * 1000;
// Group size cap (the leader included). Three is enough for the early steps and leaves room for a real player.
inline constexpr std::size_t kGroupCap = 3;

// ---- (3b) notorious monsters: level, not con (owner rule, Dec 8) ----

// Any NM (a mission or quest boss included) checks Incredibly Tough even for a party of the right level, so whether a bot
// or a party takes one is judged by the NM's real level and the party, never by con. Ordinary mobs keep the con rules.
// intended: the level the fight is meant for (the NM's own level unless a table says otherwise). Solo: 2 levels over it.
// A party of 2 (or 3+ with no healer): its lowest member within 3 levels under it. 3+ with a healer (WHM/RDM/SCH): within 5.
inline auto bossSlack(const int size, const bool healer) -> int
{
    if (size <= 1)
    {
        return -2;
    }
    return size >= 3 && healer ? 5 : 3;
}

inline auto bossFightRefused(const bool safe, const bool runner, const bool ordered, const int size, const bool healer, const int minLevel,
                             const int intended) -> bool
{
    return safe && !runner && !ordered && minLevel + bossSlack(size, healer) < intended;
}

// ---- (4) Area steps ----

// An Area step (a trigger area the zone script starts an event in) stands flat within kAreaStand of its point, walking
// with kAreaStep as the stop distance. goTo's kStand (4 yalms) left the bot beside Dangruf Wadi's I-8 geyser box
// (x -133.5..-132.7, z 132.6..133.8: 0.8 x 1.2 yalms), so event 10 never started.
inline constexpr float kAreaStand = 0.35f;
inline constexpr float kAreaStep  = 0.2f;

// A cuboid trigger area's flat test (zone.cpp CheckTriggerAreas -> isPointInside), for the tests.
inline auto insideBox(const float x, const float z, const float x0, const float z0, const float x1, const float z1) -> bool
{
    return x >= std::min(x0, x1) && x <= std::max(x0, x1) && z >= std::min(z0, z1) && z <= std::max(z0, z1);
}

// ---- (5) errand death loop ----

// A subjob, job or limit-break runner's farm mob is exempt from the tough-pick check (scriptedFight: tripRunner), and
// the subjob farm takes "any living drop" (farmSpotPrefer) with no con check: a THF18 farmed its subjob item from a
// lv23-26 Ghoul in Outer Horutoto. With SAFE_SOLO_PICKS an unpartied runner does not take a Very Tough or worse mob.
// `con` is CheckMob's EMobDifficulty (VeryTough 6, IncrediblyTough 7).
inline constexpr std::uint8_t kVeryTough = 6;
inline auto runnerFarmRefused(const bool safe, const bool party, const std::uint8_t con) -> bool
{
    return safe && !party && con >= kVeryTough;
}

// Deaths on one errand step: after kDeathLimit inside kDeathWindowMs the trip backs off kDeathBackoffMs (logged once).
inline constexpr int          kDeathLimit      = 3;
inline constexpr std::int64_t kDeathWindowMs   = 60LL * 60 * 1000;
inline constexpr std::int64_t kDeathBackoffMs  = 2LL * 60 * 60 * 1000;

struct DeathBook
{
    std::uint8_t              kind{};   // 0 nation, 1 subjob, 2 job, 3 limit break
    std::uint16_t             step{ 0xFFFF };
    std::vector<std::int64_t> at;       // death times (ms) on that step inside the window
};

// Records a death on (kind, step) at nowMs and returns how many deaths on that step are inside the window. A different
// step starts the book over.
inline auto noteDeath(DeathBook& book, const std::uint8_t kind, const std::uint16_t step, const std::int64_t nowMs) -> int
{
    if (book.kind != kind || book.step != step)
    {
        book      = DeathBook{};
        book.kind = kind;
        book.step = step;
    }
    std::erase_if(book.at, [nowMs](const std::int64_t t) { return nowMs - t > kDeathWindowMs; });
    book.at.push_back(nowMs);
    return static_cast<int>(book.at.size());
}

} // namespace bots::questgroup
