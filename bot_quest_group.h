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

// The trip's own zone move. travel() lets these through while a mission is set. "subjob" is the
// item walk goTo used to label "mission". One list: errandTrip, tripLiteral and travel() all use it.
inline auto ownTripLiteral(const std::string_view what) -> const char*
{
    if (what == "mission")
    {
        return "mission";
    }
    if (what == "subjob")
    {
        return "subjob";
    }
    if (what == "hourglass")
    {
        return "hourglass";
    }
    if (what == "bag")
    {
        return "bag";
    }
    return nullptr;
}

inline auto isOwnTripLabel(const std::string_view what) -> bool
{
    return ownTripLiteral(what) != nullptr;
}

inline auto isOwnTripLabel(const char* const what) -> bool
{
    if (what == nullptr)
    {
        return false;
    }
    return isOwnTripLabel(std::string_view(what));
}

// Every other label (party, pfollow, camp, recruit, citizen, shop, free time) keeps the old cap.
inline auto errandTrip(const std::string_view what) -> bool
{
    return isOwnTripLabel(what);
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
    std::uint32_t fight{}; // QUEST_GROUPS_FIX: fightKey. 0 is never a match
    int           entry{}; // entry level. 0: none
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

// QUEST_GROUPS_FIX. A live gate holds on every mission tick. Off, only the unthrottled tick holds: a throttled
// tick after the 5/10/20 backoff has expired falls through and the solo retry starts.
inline auto gateTickHolds(const bool gateLive, const bool throttled, const bool fixOn) -> bool
{
    if (!gateLive)
    {
        return false;
    }
    if (fixOn)
    {
        return true;
    }
    return !throttled;
}

// Mission battlefields this module floors have no required level (the script levelCap is the server cap).
// 0: the bot can enter. A positive value is an entry gate: below it, level first, do not group.
inline auto battlefieldEntryLevel(const std::uint16_t bcnmId, const std::uint16_t zone) -> int
{
    (void)bcnmId;
    (void)zone;
    return 0;
}

inline auto belowEntry(const int level, const int entryLevel) -> bool
{
    return entryLevel > 0 && level < entryLevel;
}

// Same physical fight across nations. Bastok and Windurst Vatgit share the npc and the zone; their fact ids do not.
// A gate whose zone was never stored (0) is not a fight: every such gate would otherwise share one key.
inline auto fightKey(const std::uint8_t kind, const std::uint16_t zone, const std::uint32_t target) -> std::uint32_t
{
    if (zone == 0)
    {
        return 0;
    }
    return (static_cast<std::uint32_t>(kind) << 28) ^ (static_cast<std::uint32_t>(zone) << 16) ^ (target * 0x9E3779B1u);
}

// A party the server marked formed-by-trusts is this character plus trusts. The gate and the party wait
// treat that as solo. Switch off: any party is a party.
inline auto partyCountsAsSolo(const bool trustsOn, const bool inParty, const bool formedByTrusts) -> bool
{
    if (!inParty)
    {
        return true;
    }
    return trustsOn && formedByTrusts;
}

// Inside the group slack and not under a real entry level. The level ladder and the camp-leave use the same test.
inline auto withinGroupSlack(const GateKind kind, const int level, const int entry, const int need) -> bool
{
    return !belowEntry(level, entry) && level + groupSlack(kind) >= need;
}

// Skip levelling only when another bot is already on this fight. A lone bot levels. Artifact gates do not call this.
inline auto groupSkipsLevel(const bool fixOn, const bool fight, const bool withinSlack, const int peers) -> bool
{
    return fixOn && fight && withinSlack && peers > 0;
}

// QUEST_GROUPS_FIX group. `fight` is fightKey. Rows under an entry level are left out. Size and slack are groupCanTake.
// Nation is not compared. The caller marks a stuck bot free even while it is still on the retry trip.
inline auto pickStuck(const GateRow& self, const std::vector<GateRow>& rows, const GateKind kind, const int need, const std::size_t cap) -> std::vector<std::uint32_t>
{
    if (self.fight == 0 || belowEntry(self.level, self.entry) || self.level + groupSlack(kind) < need)
    {
        return {};
    }
    std::vector<GateRow> same;
    for (const auto& row : rows)
    {
        if (!row.free || row.fight != self.fight || belowEntry(row.level, row.entry) || row.level + groupSlack(kind) < need)
        {
            continue;
        }
        same.push_back(row);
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

// Seats still open in a party that is already on this fight. No lowest-id test: the caller is that party's leader.
inline auto pickFill(const GateRow& self, const std::vector<GateRow>& rows, const GateKind kind, const int need, const std::size_t seats) -> std::vector<std::uint32_t>
{
    if (seats == 0 || self.fight == 0)
    {
        return {};
    }
    std::vector<GateRow> same;
    for (const auto& row : rows)
    {
        if (!row.free || row.id == self.id || row.fight != self.fight || belowEntry(row.level, row.entry) || row.level + groupSlack(kind) < need)
        {
            continue;
        }
        same.push_back(row);
    }
    std::ranges::sort(same, [](const GateRow& a, const GateRow& b) { return a.id < b.id; });
    if (same.size() > seats)
    {
        same.resize(seats);
    }
    std::vector<std::uint32_t> ids;
    for (const auto& row : same)
    {
        ids.push_back(row.id);
    }
    return ids;
}

enum class GroupEnd : std::uint8_t
{
    None = 0,
    Won,
    Lost,
    GaveUp,
};

inline auto groupEndWord(const GroupEnd end) -> const char*
{
    switch (end)
    {
        case GroupEnd::Won:
            return "won";
        case GroupEnd::Lost:
            return "lost";
        case GroupEnd::GaveUp:
            return "gave up";
        default:
            return "open";
    }
}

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

inline auto bossFightRefused(const bool runner, const bool ordered, const int size, const bool healer, const int minLevel,
                             const int intended) -> bool
{
    return !runner && !ordered && minLevel + bossSlack(size, healer) < intended;
}

// ---- (4) Area steps ----

// An Area step (a trigger area the zone script starts an event in) stands flat within kAreaStand of its point, walking
// with kAreaStep as the stop distance. goTo's kStand (4 yalms) left the bot beside Dangruf Wadi's I-8 geyser box
// (x -133.5..-132.7, z 132.6..133.8: 0.8 x 1.2 yalms), so event 10 never started.
inline constexpr float kAreaStand = 0.35f;
inline constexpr float kAreaStep  = 0.2f;

// GEYSER_STEP_FIX. The step is entered from a point kAreaBack north of the area, moved onto the mesh when it is within
// kAreaSnap of it (the geyser's is in rock, 4.49 away: past the 4 yalms goTo has to come to). From kAreaWalk of the area's
// point the bot walks to that point itself: guardWalk would swap it for a ring slot 1.5 or more from the unnamed NPC on the geyser.
inline constexpr float kAreaBack = 12.0f;
inline constexpr float kAreaSnap = 5.0f;
inline constexpr float kAreaWalk = 16.0f;

inline constexpr auto areaWalksIn(const bool fix, const bool inZone, const float away) -> bool
{
    return fix && inZone && away <= kAreaWalk;
}

// A cuboid trigger area's flat test (zone.cpp CheckTriggerAreas -> isPointInside), for the tests.
inline auto insideBox(const float x, const float z, const float x0, const float z0, const float x1, const float z1) -> bool
{
    return x >= std::min(x0, x1) && x <= std::max(x0, x1) && z >= std::min(z0, z1) && z <= std::max(z0, z1);
}

// ---- (5) errand death loop ----

// A subjob, job or limit-break runner's farm mob is exempt from the tough-pick check (scriptedFight: tripRunner), and
// the subjob farm takes "any living drop" (farmSpotPrefer) with no con check: a THF18 farmed its subjob item from a
// lv23-26 Ghoul in Outer Horutoto. An unpartied runner does not take a Very Tough or worse mob.
// `con` is CheckMob's EMobDifficulty (EvenMatch 4, Tough 5, VeryTough 6, IncrediblyTough 7).
// An unpartied runner refuses Tough and worse. allowTough (SUBJOB_LEVEL_FIRST at SUBJOB_SOLO_LEVEL)
// keeps Tough. Very Tough and worse stay refused. A party is never refused.
inline constexpr std::uint8_t kEvenMatch = 4;
inline constexpr std::uint8_t kTough     = 5;
inline constexpr std::uint8_t kVeryTough = 6;
inline auto runnerFarmRefused(const bool party, const std::uint8_t con, const bool allowTough = false) -> bool
{
    if (party)
    {
        return false;
    }
    if (allowTough && con <= kTough)
    {
        return false;
    }
    if (con >= kTough)
    {
        return true;
    }
    return con >= kVeryTough;
}

// Activity::Farm's pick window for a subjob runner. Not a subjob trip: the old window (always kept).
// Otherwise the mob stays in the window only when runnerFarmRefused would keep it.
inline auto subjobFarmWindowKeeps(const bool subjob, const bool party, const std::uint8_t con, const bool allowTough = false) -> bool
{
    if (!subjob)
    {
        return true;
    }
    return !runnerFarmRefused(party, con, allowTough);
}

// farmSpotPrefer's candidates. Rank is the old one (preferred zone and up, then here, then any up, then a down spawn
// in the preferred zone). evenOnly skips a spawn whose con is known and above Even Match, so an Even Match drop in
// the same zone wins over a Tough one. allowTough keeps a Tough spawn in that skip. None left: -1, and the step waits.
struct FarmCandidate
{
    bool         up{};
    bool         prefer{};
    bool         here{};
    bool         conKnown{};
    std::uint8_t con{};
};

inline auto farmCandidateRank(const FarmCandidate& c) -> int
{
    if (c.up && c.prefer)
    {
        return 0;
    }
    if (c.up && c.here)
    {
        return 1;
    }
    if (c.up)
    {
        return 2;
    }
    if (c.prefer)
    {
        return 3;
    }
    return 99;
}

inline auto farmSpotIndex(const std::vector<FarmCandidate>& rows, const bool evenOnly, const bool allowTough = false) -> int
{
    int best = -1;
    int rank = 99;
    for (std::size_t i = 0; i < rows.size(); ++i)
    {
        const auto& c = rows[i];
        if (evenOnly && c.conKnown && c.con > kEvenMatch)
        {
            // allowTough keeps Tough. Very Tough and worse still wait.
            if (!(allowTough && c.con <= kTough))
            {
                continue;
            }
        }
        const int r = farmCandidateRank(c);
        if (r >= 99)
        {
            continue;
        }
        if (best < 0 || r < rank)
        {
            best = static_cast<int>(i);
            rank = r;
            if (r == 0)
            {
                break;
            }
        }
    }
    return best;
}

// After the death guard fires, a solo hold stays until the bot's main level is above
// levelThen, or the bot is in a party. In a party the caller keeps the 2 h clock.
// waitLevel false: a limit-break step, or a bot already at its level cap. That wait is for a party only.
// armedMs: when the gate started. Every gate lifts 24 h later, party and level aside. armedMs 0: no wall.
inline constexpr std::int64_t kLevelGateMaxMs = 24LL * 60 * 60 * 1000;

inline auto deathGateWaitLevel(const int kind, const int levelNow, const int reachable) -> bool
{
    if (kind == 3)
    {
        return false;
    }
    if (reachable > 0 && levelNow >= reachable)
    {
        return false;
    }
    return true;
}

inline auto deathLevelHolds(const int levelThen, const int levelNow, const bool party, const bool waitLevel = true,
                            const std::int64_t armedMs = 0, const std::int64_t nowMs = 0) -> bool
{
    if (party)
    {
        return false;
    }
    if (armedMs > 0 && nowMs >= armedMs + kLevelGateMaxMs)
    {
        return false;
    }
    if (!waitLevel)
    {
        return true;
    }
    return levelNow <= levelThen;
}

// Deaths on one errand step: after kDeathLimit inside kDeathWindowMs the trip backs off kDeathBackoffMs (logged once).
inline constexpr int          kDeathLimit      = 3;
inline constexpr std::int64_t kDeathWindowMs   = 60LL * 60 * 1000;
inline constexpr std::int64_t kDeathBackoffMs  = 2LL * 60 * 60 * 1000;

// Solo: the 24 h wall. In a party: the 2 h backoff.
inline auto errandBackoffMs(const bool inParty) -> std::int64_t
{
    if (!inParty)
    {
        return kLevelGateMaxMs;
    }
    return kDeathBackoffMs;
}

// A second gate on a different errand must lift the one already held, or that clock is never cleared.
inline auto gateReplaces(const std::uint8_t heldKind, const bool held, const std::uint8_t newKind) -> bool
{
    return held && heldKind != newKind;
}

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
