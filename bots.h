//
// Bots: pooled characters that log in while real players are online.
//
//   Each bot is a real character with a session that never touches the network.
//   It acts by sending client packets through the normal handlers, so the server
//   treats it like any other player.
//

#pragma once

#include "bot_sell_loot.h"
#include "bot_healer_loot.h"
#include "bot_ask_skip.h"
#include "bot_band_camps.h"
#include "bot_camp_claims.h"
#include "bot_camp_danger.h"
#include "bot_camps_data.h"
#include "bot_camps_wiki.h"
#include "bot_hunthelp_fix.h"
#include "bot_join_words.h"
#include "bot_party_local.h"
#include "bot_party_comp.h"
#include "bot_filler.h"
#include "bot_subhelp.h"
#include "bot_death_log.h"
#include "bot_raise_known.h"
#include "bot_party_ready.h"
#include "bot_party_trip.h"

#include "common/cbasetypes.h"
#include "common/database.h"
#include "common/mmo.h"
#include "common/settings.h"
#include "common/timer.h"
#include "data/enums/emote.h"
#include "data/enums/skill_type.h"
#include "data/enums/zone.h"

#include "map/entities/entity_id.h"
#include "map/enums/chat_message_type.h"
#include "map/map_session.h"
#include "map/lua/luautils.h"
#include "map/packets/basic.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cstddef>
#include <iterator>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

class CBaseEntity;
class CBattleEntity;
class CCharEntity;
class CParty;
class CItem;
class CMobEntity;
class CSpell;
class CPathFind;
class CZone;
class NavMesh;
class PacketSystem;
class XiMesh;
struct Vector3;
namespace xi
{
enum class Job : uint8_t;
enum class Spell : uint16_t; // S415 LSBUP: was the global enum class SpellID : uint16
}

namespace bots::preywin
{
struct Fit; // bot_prey_window.h (S415 R35)
} // namespace bots::preywin

namespace bots
{

// A real player who drops off the member list while zoning. The same wait the follow code uses.
inline constexpr auto kPlayerGoneGrace = std::chrono::seconds(20);

// 0: each read goes to settings. beginSettingTick() publishes a generation for this module tick, on this thread.
// The counter only increases. endSettingTick() clears the published number, and the next begin copies the next count,
// so a reload between ticks is read again on the next tick. Within the tick the value is the one from the first read of a key that is present.
inline thread_local uint32 gSettingTick = 0;

inline void beginSettingTick()
{
    static thread_local uint32 next = 0;
    if (++next == 0)
    {
        next = 1;
    }
    gSettingTick = next;
}

inline void endSettingTick()
{
    gSettingTick = 0;
}

template <typename T>
struct SettingSlot
{
    uint32 tick{};
    T      value{};
};

template <typename T>
auto settingTickMap() -> HashMap<std::string, SettingSlot<T>>&
{
    static thread_local HashMap<std::string, SettingSlot<T>> held;
    return held;
}

// A bots.* setting, or def when the key is missing from settings/bots.lua. settings::get returns 0 for a
// missing key, which for a wait or a range silently means "no wait". def is the value in settings/bots.lua.example.
// During the module tick a present key is kept, so a thousand bots do not hash the same key again.
// A missing key is not stored: the caller that asked gets its own def, and a later caller with another def does too.
template <typename T>
auto settingOr(const std::string_view key, const T def) -> T
{
    if (gSettingTick != 0)
    {
        auto& memo = settingTickMap<T>();
        if (const auto it = memo.find(key); it != memo.end() && it->second.tick == gSettingTick)
        {
            return it->second.value;
        }
        if (settings::settingsMap.find(key) == settings::settingsMap.end())
        {
            return def;
        }
        T value = settings::get<T>(key);
        if (const auto it = memo.find(key); it != memo.end())
        {
            it->second.tick  = gSettingTick;
            it->second.value = std::move(value);
            return it->second.value;
        }
        const auto placed = memo.emplace(std::string(key), SettingSlot<T>{ gSettingTick, value });
        return placed.first->second.value;
    }
    if (settings::settingsMap.find(key) == settings::settingsMap.end())
    {
        return def;
    }
    return settings::get<T>(key);
}

// Fix switches folded to always-on. A settings/bots.lua that still names one is logged once at
// startup and ignored. Later fold parts append a key here.
inline constexpr std::array<std::string_view, 13> kRetiredKeys{
    "PATH_GUARD", "MEET_FIX", "PULL_CLOCK_V2", "WIPE_GUARD", "PULL_WITHOUT_FAR",
    "APART_HOLD_CAP", "CAMP_STALL_GUARD", "ARRIVED_CAMP_CAP", "CAMP_POINT_SHARED_BAN",
    "SUBJOB_ROUTE_FIX", "RUNNER_FARM_EVEN_ONLY", "ERRAND_DEATH_LEVEL_GATE", "SAFE_SOLO_PICKS",
};

void noteRetiredSettings();

// One value per tag per thread. A hit compares the tick generation. The first read of the tick still calls compute.
template <typename Tag, typename T, typename F>
auto tickMemo(F&& compute) -> T
{
    static thread_local uint32 seen = 0;
    static thread_local T      value{};
    if (gSettingTick != 0 && seen == gSettingTick)
    {
        return value;
    }
    value = compute();
    if (gSettingTick != 0)
    {
        seen = gSettingTick;
    }
    return value;
}

// A per-tag slot of its own, returned by reference. It stays valid for this tick. A later tick may replace it.
template <typename Tag, typename T, typename F>
auto tickMemoRef(F&& compute) -> const T&
{
    static thread_local uint32 seen = 0;
    static thread_local T      value{};
    if (gSettingTick != 0 && seen == gSettingTick)
    {
        return value;
    }
    value = compute();
    if (gSettingTick != 0)
    {
        seen = gSettingTick;
    }
    return value;
}

// QUIET_ZONES (default false). A zone with no real player does not keep position packets between bots.
inline auto quietZonesOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.QUIET_ZONES", false); });
}

// FAST_WALK (default false; owner 2026-12-17). A bot on its own route walk in a zone with no real player runs at up to
// 2x player speed (bot_move.cpp BotPathOwner, rule in bot_move_rules.h). Off: the old speeds exactly.
inline auto fastWalkOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAST_WALK", false); });
}

// How close a real player has to stand before a bot leaves a mob or a spot. Read once a tick.
inline auto playerLeeway() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] { return settingOr<uint32>("bots.PLAYER_LEEWAY", 40); });
}

// Bots under this level hunt and travel as solos. 0 leaves that rule off. Read once a tick.
inline auto soloBelowLevel() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] { return settingOr<uint32>("bots.SOLO_BELOW", 10); });
}

// The solo floor parties already use: SOLO_BELOW, and never under 10. 0 leaves the rule off.
inline auto soloBandLevel() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] {
        const auto below = settingOr<uint32>("bots.SOLO_BELOW", 10);
        if (below == 0)
        {
            return 0u;
        }
        return std::max(below, 10u);
    });
}

inline auto underSoloBand(const uint32 level) -> bool
{
    const auto band = soloBandLevel();
    return band > 0 && level < band;
}

// Default false. On: under the solo band, skip supply runs, sells, and the
// farm, gather, fish, craft, bazaar, and auction rolls so the bot stays on the
// starter hunt. A missing weapon is still bought. A missing core spell is still
// bought, one scroll at a time, and a sell of loot or crystals is allowed when
// that is what pays for it. The Gobbiebag defer is not this switch.
inline auto soloFocusOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SOLO_FOCUS", false); });
}

// SOLO_LOG (default false). One line for a solo engage, a cast under level 20, an add, a death, and a disengage.
// Off, the tick reads this bool and does nothing else.
inline auto soloLogOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SOLO_LOG", false); });
}

// SUBJOB_FARM_SAFE (default false). On: an unpartied subjob farm skips a same-family mob within link range now,
// a Scripted or Farm keep does not hold Tough, and a dry healer bails once. Off: those picks and keeps are unchanged.
inline auto subjobFarmSafeOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SUBJOB_FARM_SAFE", false); });
}

// PARTY_GATHER (default false). On: a bot party leader does not pull until min(3, party size)
// members stand within 40 yalms of the camp in the camp zone, or 4 minutes have passed since
// "heading to camp" (or a wipe's "heading back"). A party leaving its band's meet town also
// prefers a present-day camp over a [S] one. Off: the pull and the camp choice of 54082621.
inline auto partyGatherOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_GATHER", false); });
}

// Milliseconds of navmesh query shared by every bot on one think. 0 is off: queries run as before.
inline auto pathBudgetMs() -> uint32
{
    return settingOr<uint32>("bots.PATH_BUDGET_MS", 0);
}

// AWAY_THINK_EVERY (default 1, off). A bot in a zone with no real player calls think() every N logic ticks.
// 0 is treated as 1, so a blank value cannot stall the pool. Read once a tick.
inline auto awayThinkEvery() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] {
        const auto n = settingOr<uint32>("bots.AWAY_THINK_EVERY", 1);
        return n == 0 ? 1u : n;
    });
}

// TICK_PROFILE (default false). One bool checked per span, and a steady-clock read only while the
// switch is on, so a profiled tick stays under 1% and an unprofiled tick does not take the clock.
namespace tickprof
{

enum class Part : uint8_t
{
    Idle,
    Mob,
    Path,
    Route,
    Settle,
    Party,
    Db,
    Rest,   // rest rule: sit, stand, and the shared mob-target lookup
    Harem,  // harem tick, hunt pick, and zone sight
    Gear,   // vendor and bag scans. wearOwned is Wear, so this bucket does not include it
    Body,   // think time no other span took
    Upkeep, // per-bot work in the module tick before think
    Meet,   // formParties
    // Pieces of Upkeep. The minute line lists each one, and Upkeep still includes that time.
    // A span nested in another of the same part is counted once. Gear does not include Wear:
    // wearOwned is Wear, and a Gear span is a vendor or bag scan.
    Review,   // reviewJob
    Prepare,  // prepare, on a level change or a regear
    Wear,     // wearOwned after a fight, a party change, or a purchase
    Starter,  // the toStarter check
    Sort,     // sortBags
    Restock,  // restock
    LsUpkeep, // linkshellUpkeep
    Navq,     // navmesh queries (PathTo, FindPath, findClosestValidPoint, raycast). ms; the count is beside it
    // Sub-spans of a think. They do not enter the cover, so when the gap is kept Body still
    // includes them and the old body figure stays comparable. An idle think claims the gap,
    // so these spans can record while Body does not. Chat also includes handleChat, which
    // runs after the think loop and was never in Body. They can add up to more than Body.
    // A nested Mob or Path span is also in its own bucket.
    Packets,  // the packet list at the top of think
    Lead,     // party, leader, and invite logic in think
    Activity, // activity choice at the end of think
    Combat,   // picking the fight target in think
    Checks,   // the idle-stand checks in think
    Chat,     // chat packets inside think, and handleChat after the think loop
    Cohort,   // cohort home walks and the harem steer in think
    // Pieces of Activity. The minute line lists each one, and Activity still includes that time.
    // They do not enter the cover, so Body still includes them the way it includes Activity.
    // Camp and Spot also record picks made outside that span (a party camp, a hunt look).
    Roll,   // adjustedWeights and rollActivity
    Camp,   // solo and party camp picks
    Spot,   // fish, craft, farm, and helm place picks
    Errand, // want, bazaar, and sell checks inside the activity span
    // First-login work only. Later prepares, sorts, and wears stay in their own buckets.
    // The minute line prints the milliseconds, then how many of these steps ran per tick.
    Login,
    // Pieces of Checks. The minute line lists them in parentheses after checks. Checks still
    // includes that time. They do not take the cover, so body still includes them when the gap is kept.
    ChkGate,   // recruit, activity, trip, and route predicates
    ChkStruck, // underAttack, including the zone's one mob walk when this bot is first
    ChkStand,  // the idle stand, and the endgame switches that can refuse it
    ChkLate, // the second idle stand, after the walks
    Presence, // ZONE_PRESENCE check. Off, the tick does not open this span
    Count,    // not a bucket. One past the last part, so an array indexed by Part has this many slots
};

inline constexpr auto kParts = static_cast<std::size_t>(Part::Count);

// Part buckets live in v[], indexed by Part. navqN and loginN are counts per tick, not milliseconds.
// near and away are think time and are not Parts, so they stay out of v[] and out of the cover.
struct Ms
{
    std::array<double, kParts> v{};
    double                     navqN{};
    double                     loginN{};
    double                     near{};
    double                     away{};
};

struct Totals
{
    std::array<int64, kParts> v{};
    int64                     navqN{};
    int64                     loginN{};
    int64                     near{};
    int64                     away{};
};

inline bool    on = false;
inline Totals& totals()
{
    static Totals held;
    return held;
}

inline void setOn(const bool enabled)
{
    on = enabled;
}

inline void add(const Part part, const int64 ns)
{
    totals().v[static_cast<std::size_t>(part)] += ns;
}

// One first-login step (the login itself, or its first prepare, sort, or wear). The minute line
// prints this beside the login milliseconds. No work while profiling is off.
inline void noteLogin()
{
    if (on)
    {
        ++totals().loginN;
    }
}

inline void reset()
{
    totals() = {};
}

// Milliseconds per tick over the minute that was just logged. Clears the counters.
// navqN and loginN stay counts per tick. Every Part bucket is milliseconds per tick.
inline auto takeMs(const int64 ticks) -> Ms
{
    const auto scale  = 1.0e6 * static_cast<double>(std::max<int64>(1, ticks));
    const auto msOf   = [&](const int64 ns) { return static_cast<double>(ns) / scale; };
    const auto held   = totals();
    const auto ticksD = static_cast<double>(std::max<int64>(1, ticks));
    reset();
    Ms out;
    for (std::size_t i = 0; i < kParts; ++i)
    {
        out.v[i] = msOf(held.v[i]);
    }
    out.navqN  = static_cast<double>(held.navqN) / ticksD;
    out.loginN = static_cast<double>(held.loginN) / ticksD;
    out.near   = msOf(held.near);
    out.away   = msOf(held.away);
    return out;
}

// How one field is printed on the minute line. None is " <name> {:.1f}". The other tails are the
// only extra words the historical line inserts, and they are not in enum order.
enum class MinuteTail : uint8_t
{
    None,
    OpenParen,  // " (<name> {:.1f}"
    CloseParen, // " <name> {:.1f})"
    Queries,    // " <name> {:.1f} ms ({:.1f} queries)" using navqN
    Steps,      // " <name> {:.1f} ms ({:.1f} steps)" using loginN
};

enum class MinuteSrc : uint8_t
{
    Part,
    Near,
    Away,
};

struct MinuteField
{
    const char* name;
    MinuteSrc   src;
    Part        part; // only read when src is Part
    MinuteTail  tail;
};

// Print order. Names that are not the lowercased enumerator are the historical words
// (lsupkeep, pkt, gate, struck, stand, late).
inline constexpr MinuteField kMinute[] = {
    { "idle", MinuteSrc::Part, Part::Idle, MinuteTail::None },
    { "mob", MinuteSrc::Part, Part::Mob, MinuteTail::None },
    { "path", MinuteSrc::Part, Part::Path, MinuteTail::None },
    { "route", MinuteSrc::Part, Part::Route, MinuteTail::None },
    { "settle", MinuteSrc::Part, Part::Settle, MinuteTail::None },
    { "party", MinuteSrc::Part, Part::Party, MinuteTail::None },
    { "db", MinuteSrc::Part, Part::Db, MinuteTail::None },
    { "rest", MinuteSrc::Part, Part::Rest, MinuteTail::None },
    { "harem", MinuteSrc::Part, Part::Harem, MinuteTail::None },
    { "gear", MinuteSrc::Part, Part::Gear, MinuteTail::None },
    { "body", MinuteSrc::Part, Part::Body, MinuteTail::None },
    { "upkeep", MinuteSrc::Part, Part::Upkeep, MinuteTail::None },
    { "meet", MinuteSrc::Part, Part::Meet, MinuteTail::None },
    { "presence", MinuteSrc::Part, Part::Presence, MinuteTail::None },
    { "review", MinuteSrc::Part, Part::Review, MinuteTail::None },
    { "prepare", MinuteSrc::Part, Part::Prepare, MinuteTail::None },
    { "wear", MinuteSrc::Part, Part::Wear, MinuteTail::None },
    { "starter", MinuteSrc::Part, Part::Starter, MinuteTail::None },
    { "sort", MinuteSrc::Part, Part::Sort, MinuteTail::None },
    { "restock", MinuteSrc::Part, Part::Restock, MinuteTail::None },
    { "lsupkeep", MinuteSrc::Part, Part::LsUpkeep, MinuteTail::None },
    { "navq", MinuteSrc::Part, Part::Navq, MinuteTail::Queries },
    { "pkt", MinuteSrc::Part, Part::Packets, MinuteTail::None },
    { "lead", MinuteSrc::Part, Part::Lead, MinuteTail::None },
    { "activity", MinuteSrc::Part, Part::Activity, MinuteTail::None },
    { "roll", MinuteSrc::Part, Part::Roll, MinuteTail::OpenParen },
    { "camp", MinuteSrc::Part, Part::Camp, MinuteTail::None },
    { "spot", MinuteSrc::Part, Part::Spot, MinuteTail::None },
    { "errand", MinuteSrc::Part, Part::Errand, MinuteTail::CloseParen },
    { "combat", MinuteSrc::Part, Part::Combat, MinuteTail::None },
    { "checks", MinuteSrc::Part, Part::Checks, MinuteTail::None },
    { "gate", MinuteSrc::Part, Part::ChkGate, MinuteTail::OpenParen },
    { "struck", MinuteSrc::Part, Part::ChkStruck, MinuteTail::None },
    { "stand", MinuteSrc::Part, Part::ChkStand, MinuteTail::None },
    { "late", MinuteSrc::Part, Part::ChkLate, MinuteTail::CloseParen },
    { "chat", MinuteSrc::Part, Part::Chat, MinuteTail::None },
    { "cohort", MinuteSrc::Part, Part::Cohort, MinuteTail::None },
    { "login", MinuteSrc::Part, Part::Login, MinuteTail::Steps },
    { "near", MinuteSrc::Near, Part::Idle, MinuteTail::None },
    { "away", MinuteSrc::Away, Part::Idle, MinuteTail::None },
};

constexpr auto minuteCoversParts() -> bool
{
    bool seen[kParts]{};
    for (const auto& field : kMinute)
    {
        if (field.src != MinuteSrc::Part)
        {
            continue;
        }
        const auto index = static_cast<std::size_t>(field.part);
        if (index >= kParts || seen[index])
        {
            return false;
        }
        seen[index] = true;
    }
    for (const bool bit : seen)
    {
        if (!bit)
        {
            return false;
        }
    }
    return true;
}

static_assert(minuteCoversParts());

// The profile clause of the minute line, starting with " idle" and ending at the away figure.
// The wording matches the historical ShowInfoFmt text, including the parenthetical groups.
inline auto minuteClause(const Ms& ms) -> std::string
{
    fmt::memory_buffer out;
    const auto         value = [&](const MinuteField& field) -> double
    {
        if (field.src == MinuteSrc::Near)
        {
            return ms.near;
        }
        if (field.src == MinuteSrc::Away)
        {
            return ms.away;
        }
        return ms.v[static_cast<std::size_t>(field.part)];
    };
    for (const auto& field : kMinute)
    {
        const auto n = value(field);
        // ZONE_PRESENCE off never opens this span. A zero is left out, so the line reads as it did before.
        if (field.src == MinuteSrc::Part && field.part == Part::Presence && n <= 0.0)
        {
            continue;
        }
        switch (field.tail)
        {
            case MinuteTail::None:
                fmt::format_to(std::back_inserter(out), " {} {:.1f}", field.name, n);
                break;
            case MinuteTail::OpenParen:
                fmt::format_to(std::back_inserter(out), " ({} {:.1f}", field.name, n);
                break;
            case MinuteTail::CloseParen:
                fmt::format_to(std::back_inserter(out), " {} {:.1f})", field.name, n);
                break;
            case MinuteTail::Queries:
                fmt::format_to(std::back_inserter(out), " {} {:.1f} ms ({:.1f} queries)", field.name, n, ms.navqN);
                break;
            case MinuteTail::Steps:
                fmt::format_to(std::back_inserter(out), " {} {:.1f} ms ({:.1f} steps)", field.name, n, ms.loginN);
                break;
        }
    }
    return std::string(out.data(), out.size());
}

inline auto clock() -> std::chrono::steady_clock::time_point
{
    if (!on)
    {
        return {};
    }
    return std::chrono::steady_clock::now();
}

inline void addSince(const Part part, const std::chrono::steady_clock::time_point start)
{
    if (!on || start == std::chrono::steady_clock::time_point{})
    {
        return;
    }
    add(part, std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count());
}

// think() time for a bot in a real player's zone, or for one that is not. No clock read while profiling is off:
// pass clock() as start. Not a Part, so it does not enter the cover or the body gap.
inline void addNearAway(const bool near, const std::chrono::steady_clock::time_point start)
{
    if (!on || start == std::chrono::steady_clock::time_point{})
    {
        return;
    }
    const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    if (near)
    {
        totals().near += ns;
    }
    else
    {
        totals().away += ns;
    }
}

// Wall time already inside some other section. An idle think subtracts this so a party span
// that itself contains a path span is not counted again as idle. No clock read while off.
struct Cover
{
    int                                   depth = 0;
    std::chrono::steady_clock::time_point start{};
    int64                                 ns = 0;
};

inline auto cover() -> Cover&
{
    static Cover held;
    return held;
}

inline void coverEnter()
{
    if (!on)
    {
        return;
    }
    auto& held = cover();
    if (held.depth++ == 0)
    {
        held.start = std::chrono::steady_clock::now();
    }
}

inline void coverLeave()
{
    auto& held = cover();
    if (held.depth == 0)
    {
        return;
    }
    if (--held.depth == 0 && held.start != std::chrono::steady_clock::time_point{})
    {
        held.ns += std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - held.start).count();
    }
}

inline auto coverNs() -> int64
{
    return cover().ns;
}

// Wall time since `start` that is not already inside another span. `coveredAt` is coverNs() at the start.
inline void addUncovered(const Part part, const std::chrono::steady_clock::time_point start, const int64 coveredAt)
{
    if (!on || start == std::chrono::steady_clock::time_point{})
    {
        return;
    }
    const auto wall   = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
    const auto nested = cover().ns - coveredAt;
    add(part, wall > nested ? wall - nested : 0);
}

// Idle think time that is not already in another section. `coveredAt` is coverNs() at the start.
inline void addIdleSince(const std::chrono::steady_clock::time_point start, const int64 coveredAt)
{
    addUncovered(Part::Idle, start, coveredAt);
}

// The part of one think that no other span took. claimIdle() when that stretch is recorded as idle instead.
struct Gap
{
    std::chrono::steady_clock::time_point began{};
    int64                                 covered{};
    bool                                  skip{ false };

    Gap()
    : began(clock())
    , covered(coverNs())
    {
    }

    void claimIdle()
    {
        skip = true;
    }

    ~Gap()
    {
        if (!skip)
        {
            addUncovered(Part::Body, began, covered);
        }
    }

    Gap(const Gap&)            = delete;
    auto operator=(const Gap&) = delete;
};

// These spans do not take the cover. Body includes them when the think gap is kept.
// An idle think claims that gap, and handleChat records Chat with no gap around it,
// so the sub-spans can add up to more than body.
inline auto covers(const Part which) -> bool
{
    switch (which)
    {
        case Part::Idle:
        case Part::Packets:
        case Part::Lead:
        case Part::Activity:
        case Part::Combat:
        case Part::Checks:
        case Part::ChkGate:
        case Part::ChkStruck:
        case Part::ChkStand:
        case Part::ChkLate:
        case Part::Chat:
        case Part::Cohort:
        case Part::Roll:
        case Part::Camp:
        case Part::Spot:
        case Part::Errand:
            return false;
        default:
            return true;
    }
}

// No clock read while profiling is off. A span inside another of the same part does not add again:
// the outer one already covers that time (a mob walk that itself walks the zone).
struct Span
{
    Part                                  part{};
    std::chrono::steady_clock::time_point start{};
    bool                                  live{};
    bool                                  entered{};
    bool                                  closed{};

    explicit Span(const Part which)
    : part(which)
    {
        if (!on)
        {
            return;
        }
        entered = true;
        if (covers(part))
        {
            coverEnter();
        }
        if (depth(part)++ == 0)
        {
            live  = true;
            start = std::chrono::steady_clock::now();
        }
    }

    void drop()
    {
        live = false;
    }

    // End the span before the object goes out of scope. think() uses this so a block that
    // declares locals the rest of the function still needs can stop the clock in the middle.
    void finish()
    {
        if (closed)
        {
            return;
        }
        closed = true;
        if (live)
        {
            addSince(part, start);
        }
        if (entered)
        {
            --depth(part);
            if (covers(part))
            {
                coverLeave();
            }
        }
        live    = false;
        entered = false;
    }

    ~Span()
    {
        finish();
    }

    Span(const Span&)            = delete;
    auto operator=(const Span&) = delete;

    static auto depth(const Part which) -> int&
    {
        // One slot per Part. Count is not a bucket and must not be passed in.
        static int held[kParts]{};
        return held[static_cast<std::size_t>(which)];
    }
};

} // namespace tickprof

// PATH_BUDGET_MS, one wall-clock budget per module tick for every bot navmesh query.
// 0 is off: allow() is true, Charge does not read the clock, and nothing is deferred.
// While it is on, the module tick runs bots standing in a real player's zone before the rest,
// so those queries spend the budget first. A deferred query waits until a later tick.
// The route-search cap (MOVE_PLANS_PER_TICK, MOVE_PLAN_MS) is unchanged. While this is on,
// that search's time counts toward the same budget and does not increment the query count.
namespace pathbudget
{

inline bool                                       on = false;
inline int64                                      limitNs = 0;
inline int64                                      spentNs = 0;
inline std::chrono::steady_clock::time_point      openAt{};
inline int64                                      minuteQueries = 0;
inline int64                                      minuteDeferred = 0;
inline uint32                                     currentBot = 0;
inline std::set<uint32>                           deferredBots;
// Line-of-sight rays a close straight step may still cast after the shared budget is spent.
inline constexpr int                              kStraightRays = 8;
inline int                                        straightLeft = 0;
// S415 R5: set while a far zone-line search granted by its own slice runs (bot_path_share.h FarSlice).
// Its time goes to farNs, not to spentNs: the far plans can never use the planner's or the meet's share.
inline int                                        farDepth = 0;
inline int64                                      farNs    = 0;
// S415 R10: far search time this tick (reset in begin). The adaptive far slice grants extra searches only while
// spentNs + farTickNs is under the budget (bot_path_share.h farExtraRoom).
inline int64                                      farTickNs = 0;
// S415 R8: where the budget went this minute (the "path budget spent" minute line). playerZone is set while a bot in
// a real player's zone thinks (BotScope). Navmesh queries count as player-zone or away; route search (RouteCharge)
// as planner; far searches (FarScope) as far. tickOver: ticks that ended with the budget spent.
inline bool                                       playerZone = false;
inline int64                                      minutePlayerNs  = 0;
inline int64                                      minuteAwayNs    = 0;
inline int64                                      minutePlannerNs = 0;
inline int64                                      minuteFarNs     = 0;
inline int64                                      minuteTicks     = 0;
inline int64                                      minuteTickOver  = 0;

inline void begin()
{
    // S415 R8: the tick that just ended.
    if (on)
    {
        ++minuteTicks;
        if (spentNs >= limitNs)
        {
            ++minuteTickOver;
        }
    }
    const auto ms = pathBudgetMs();
    on            = ms > 0;
    limitNs       = static_cast<int64>(ms) * 1000000;
    spentNs       = 0;
    farTickNs     = 0;
    openAt        = {};
    straightLeft  = kStraightRays;
    deferredBots.clear();
    currentBot    = 0;
}

inline auto openElapsed() -> int64
{
    if (openAt == std::chrono::steady_clock::time_point{})
    {
        return 0;
    }
    return std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - openAt).count();
}

// True once this tick has spent the budget, including a route search still in progress.
inline auto over() -> bool
{
    if (!on || farDepth > 0)
    {
        return false;
    }
    return spentNs + openElapsed() >= limitNs;
}

// S415 R9: the shared path time this tick (including a route search in progress) has reached the budget plus extraNs.
// The planner's reserved share stops here (extraNs = MOVE_PLAN_MS), so the tick never spends more than
// PATH_BUDGET_MS + MOVE_PLAN_MS on paths because of it. False while the budget is off.
inline auto overBy(const int64 extraNs) -> bool
{
    if (!on || farDepth > 0)
    {
        return false;
    }
    return spentNs + openElapsed() >= limitNs + extraNs;
}

// One refusal per bot per tick. A query with no current bot still counts each gate.
inline void noteDefer()
{
    if (currentBot != 0 && !deferredBots.insert(currentBot).second)
    {
        return;
    }
    ++minuteDeferred;
}

// Set for the bot whose think and settle are running, so its gates share one deferral.
struct BotScope
{
    uint32 previous{ 0 };
    bool   previousPlayer{ false };

    // S415 R8: player: the bot is in a real player's zone (its queries count as player-zone on the minute line).
    explicit BotScope(const uint32 id, const bool player = false)
    : previous(currentBot)
    , previousPlayer(playerZone)
    {
        currentBot = id;
        playerZone = player;
    }

    ~BotScope()
    {
        currentBot = previous;
        playerZone = previousPlayer;
    }

    BotScope(const BotScope&)            = delete;
    auto operator=(const BotScope&) = delete;
};

// False only when the budget is on and already spent. That refusal counts as one deferred query for this bot.
inline auto allow() -> bool
{
    if (!over())
    {
        return true;
    }
    noteDefer();
    return false;
}

// A close straight step's line of sight. After the budget is spent, only kStraightRays of these run.
inline auto allowStraight() -> bool
{
    if (!over())
    {
        return true;
    }
    if (straightLeft <= 0)
    {
        noteDefer();
        return false;
    }
    --straightLeft;
    return true;
}

// Times one query. No clock read while the budget is off and the profile is off, except for a far search:
// its time feeds farTickNs, which caps extra far searches per tick even with the budget off (S415 R10 audit).
struct Charge
{
    std::chrono::steady_clock::time_point start{};
    bool                                  live{ false };

    Charge()
    {
        if (!on && !tickprof::on && farDepth == 0)
        {
            return;
        }
        live  = true;
        start = std::chrono::steady_clock::now();
    }

    ~Charge()
    {
        if (!live)
        {
            return;
        }
        const auto ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now() - start).count();
        if (farDepth > 0)
        {
            farNs += ns;
            farTickNs += ns;
            minuteFarNs += ns;
        }
        else
        {
            (playerZone ? minutePlayerNs : minuteAwayNs) += ns;
            if (on)
            {
                spentNs += ns;
                ++minuteQueries;
            }
        }
        if (tickprof::on)
        {
            tickprof::add(tickprof::Part::Navq, ns);
            ++tickprof::totals().navqN;
        }
    }

    Charge(const Charge&)         = delete;
    auto operator=(const Charge&) = delete;
};

// Route-search wall time. Counts toward the budget, not as a navmesh query.
struct RouteCharge
{
    bool live{ false };

    RouteCharge()
    {
        if (!on)
        {
            return;
        }
        live   = true;
        openAt = std::chrono::steady_clock::now();
    }

    ~RouteCharge()
    {
        if (!live)
        {
            return;
        }
        const auto ns = openElapsed();
        spentNs += ns;
        minutePlannerNs += ns;
        openAt = {};
    }

    RouteCharge(const RouteCharge&)         = delete;
    auto operator=(const RouteCharge&) = delete;
};

// S415 R5: one far search the far slice granted. Inside it allow() is true and Charge goes to farNs.
struct FarScope
{
    FarScope()
    {
        ++farDepth;
    }
    ~FarScope()
    {
        --farDepth;
    }
    FarScope(const FarScope&)         = delete;
    auto operator=(const FarScope&) = delete;
};

struct Minute
{
    int64 queries{};
    int64 deferred{};
    // S415 R8: budget time by category this minute, and ticks that ended with the budget spent.
    int64 playerNs{};
    int64 awayNs{};
    int64 plannerNs{};
    int64 farNs{};
    int64 ticks{};
    int64 ticksOver{};
};

inline auto takeMinute() -> Minute
{
    const Minute held{ minuteQueries, minuteDeferred, minutePlayerNs, minuteAwayNs, minutePlannerNs, minuteFarNs, minuteTicks, minuteTickOver };
    minuteQueries   = 0;
    minuteDeferred  = 0;
    minutePlayerNs  = 0;
    minuteAwayNs    = 0;
    minutePlannerNs = 0;
    minuteFarNs     = 0;
    minuteTicks     = 0;
    minuteTickOver  = 0;
    return held;
}

} // namespace pathbudget

// findClosestValidPoint under the shared budget. later: the query waits until next tick.
// required still runs when the budget is spent (a bad position has to be repaired) and the time counts.
struct NavClosest
{
    bool                      later{ false };
    std::optional<position_t> point{};
};
auto navClosest(NavMesh* mesh, const position_t& pos, bool required = false) -> NavClosest;

// A point pulled onto the navmesh. Later: the query waited. None: nothing close enough.
enum class MeshSnapTake : uint8
{
    Point = 0,
    None,
    Later,
};

struct MeshSnap
{
    MeshSnapTake take{ MeshSnapTake::None };
    position_t   point{};
};

// How a snap differs from the others. maxFlat is the reject distance. maxY is the floor gap.
// flat: XZ only (a zone line or a guide). limitY false: no floor check (a town point).
// keepRotation copies the source facing onto the mesh point.
// acceptValid returns a point the mesh already accepts, without a query. Town still queries.
// checkIn / checkOut run charsPosOk on the source and on the mesh point.
struct MeshSnapOpt
{
    float maxFlat{};
    float maxY{};
    bool  flat{};
    bool  limitY{ true };
    bool  keepRotation{ true };
    bool  acceptValid{ true };
    bool  checkIn{ true };
    bool  checkOut{ true };
};

auto snapToMesh(CZone* zone, const position_t& pos, const MeshSnapOpt& opt) -> MeshSnap;

enum class NavRay : uint8_t
{
    Clear,   // the segment does not hit the mesh
    Blocked, // the segment hits the mesh
    Later,   // the ray waited; the caller keeps its current step
};
// xiMesh raycast. required still runs when the budget is spent (a repair). A straight step does not use that:
// it asks allowStraight() first, so only a few of those rays run past the budget.
auto navRay(const XiMesh* mesh, const Vector3& from, const Vector3& to, bool required = false) -> NavRay;

// Over the path budget, within 12 yalms, and the ray above is clear: StepTo. No call while the budget is off.
// The ray is capped by allowStraight(); once that allowance is used the bot waits until next tick.
void stepStraightIfClose(CCharEntity* PChar, const position_t& pos);

// Times the block it is declared in. preparedStmt checks the query text at the call, so this is a
// local there, not a wrapper: BotDbTimer t; auto rset = db::preparedStmt("...", ...);
struct BotDbTimer
{
    tickprof::Span span{ tickprof::Part::Db };
};

// Ids of characters a living mob in the zone currently has as its battle target.
// One walk per zone per module tick, shared. clearMobTargets() runs at the start of the tick.
// That walk also keeps the mob pointers. Later bots read the list instead of ForEachMob.
void clearMobTargets();
void finishMobTargets(const void* zone);
auto mobTargetsReady(const void* zone) -> bool;
auto zoneMobList(const void* zone) -> const std::vector<CMobEntity*>&;
auto zoneHotList(const void* zone) -> const std::vector<CMobEntity*>&;
auto zoneLiveList(const void* zone) -> const std::vector<CMobEntity*>&;
auto mobListEpoch() -> uint64;

// Pointers into this tick's maps. openZoneFill creates the slots; absorbZoneMob fills them.
// The vectors stay put across ticks so a zone does not allocate its mob list again.
struct ZoneFill
{
    std::unordered_map<uint32, position_t>* ids{};
    std::unordered_set<uint32>*             engaged{};
    std::vector<CMobEntity*>*               listed{};
    std::vector<CMobEntity*>*               hot{};
    std::vector<CMobEntity*>*               live{};
};

auto openZoneFill(const void* zone) -> ZoneFill;
void absorbZoneMob(ZoneFill& fill, CMobEntity* PMob);

// Every mob in the zone. Timed as one walk, not once per mob. The first walk of the tick
// also records who those mobs are targeting and stores the pointers, so a later bot does not walk again.
template <typename Zone, typename Fn>
void profiledMobs(Zone* zone, Fn&& fn)
{
    if (zone == nullptr)
    {
        return;
    }
    tickprof::Span span(tickprof::Part::Mob);
    const bool     fill = !mobTargetsReady(zone);
    if (fill)
    {
        auto slot = openZoneFill(zone);
        zone->ForEachMob([&](CMobEntity* PMob)
                         {
                             absorbZoneMob(slot, PMob);
                             fn(PMob);
                         });
        finishMobTargets(zone);
        return;
    }
    zone->ForEachMob(std::forward<Fn>(fn));
}

// The stored list from this tick's one walk. Fills it first. A reference is enough:
// unordered_map rehash keeps references to elements valid, and a zone's vector is not
// appended to once that zone is marked ready. snapshotHot is the same.
template <typename Zone, typename Fn>
void snapshotMobs(Zone* zone, Fn&& fn)
{
    if (zone == nullptr)
    {
        return;
    }
    if (!mobTargetsReady(zone))
    {
        profiledMobs(zone, [](CMobEntity*) {});
    }
    const auto& mobs = zoneMobList(zone);
    for (auto* PMob : mobs)
    {
        fn(PMob);
    }
}

// Mobs that already have a battle target, are engaged, are claimed, or called for help.
// Aggro and add scans read this. An empty fight is an empty list after the one walk.
template <typename Zone, typename Fn>
void snapshotHot(Zone* zone, Fn&& fn)
{
    if (zone == nullptr)
    {
        return;
    }
    if (!mobTargetsReady(zone))
    {
        profiledMobs(zone, [](CMobEntity*) {});
    }
    const auto& mobs = zoneHotList(zone);
    for (auto* PMob : mobs)
    {
        fn(PMob);
    }
}

// Mobs that had HP and were not disappeared when the zone was walked. A hunt or a camp
// pick that rejects the dead reads this instead of every definition. A mob that spawns
// after the walk is on the list next tick, the same delay the hot list already has.
template <typename Zone, typename Fn>
void snapshotLive(Zone* zone, Fn&& fn)
{
    if (zone == nullptr)
    {
        return;
    }
    if (!mobTargetsReady(zone))
    {
        profiledMobs(zone, [](CMobEntity*) {});
    }
    const auto& mobs = zoneLiveList(zone);
    for (auto* PMob : mobs)
    {
        fn(PMob);
    }
}

// The first mob of that list the test accepts, or nullptr. It walks the zone itself when nothing did yet this tick:
// zoneLiveList alone is empty until then.
template <typename Zone, typename Test>
auto findLive(Zone* zone, Test&& test) -> CMobEntity*
{
    snapshotLive(zone, [](CMobEntity*) {});
    for (auto* PMob : zoneLiveList(zone))
    {
        if (test(PMob))
        {
            return PMob;
        }
    }
    return nullptr;
}

// A real player dealing with a bot. false leaves trades, emotes, claims, and spots as they were.
inline auto interactionsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.INTERACTIONS", false); });
}

// A bot party may join a real player's alliance. false rewrites that invite into a party invite.
inline auto allianceOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.ALLIANCE", false); });
}

// Follow a real player's alliance into Sky. Does nothing unless ALLIANCE is also on.
inline auto skyOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return allianceOn() && settingOr<bool>("bots.SKY", false); });
}

// Follow a real player's alliance into Sea. Independent of SKY. Does nothing unless ALLIANCE is also on.
inline auto seaOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return allianceOn() && settingOr<bool>("bots.SEA", false); });
}

// Enter classic Dynamis with that alliance. Independent of SKY and SEA. Does nothing unless ALLIANCE is also on.
inline auto dynamisOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return allianceOn() && settingOr<bool>("bots.DYNAMIS", false); });
}

// Keystone group. false leaves alliance, follow, parties, and the online cap as they are.
inline auto keyBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.KEY_BOTS", false); });
}

// Key bots earn a Prismatic Hourglass in game. Does nothing unless KEY_BOTS and DYNAMIS are also on.
inline auto hourglassOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return keyBotsOn() && dynamisOn() && settingOr<bool>("bots.DYNA_HOURGLASS", false); });
}

inline auto hourglassAtOnce() -> uint32
{
    return settingOr<uint32>("bots.DYNA_HOURGLASS_AT_ONCE", 2);
}

// main.PRISMATIC_HOURGLASS_COST when that setting is loaded, otherwise DYNA_HOURGLASS_COST.
inline auto hourglassCost() -> uint32
{
    if (settings::settingsMap.find("main.PRISMATIC_HOURGLASS_COST") != settings::settingsMap.end())
    {
        const auto cost = settings::get<uint32>("main.PRISMATIC_HOURGLASS_COST");
        if (cost != 0)
        {
            return cost;
        }
    }
    return settingOr<uint32>("bots.DYNA_HOURGLASS_COST", 50000);
}

inline auto keyBotsPool() -> uint32
{
    return settingOr<uint32>("bots.KEY_BOTS_POOL", 50);
}

inline auto keyBotsOnline() -> uint32
{
    return settingOr<uint32>("bots.KEY_BOTS_ONLINE", 25);
}

inline auto keyLinkshell() -> std::string
{
    return settingOr<std::string>("bots.KEY_LINKSHELL", std::string("Keystone"));
}

// Idle Keystone bots gather in this city's zones. bastok, sandoria, or windurst.
inline auto keyHome() -> std::string
{
    return settingOr<std::string>("bots.KEY_HOME", std::string("bastok"));
}

// Japanese endgame group. false leaves Keystone and the pool as they are.
inline auto jpBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.JP_BOTS", false); });
}

inline auto jpBotsOnline() -> uint32
{
    return settingOr<uint32>("bots.JP_BOTS_ONLINE", 18);
}

inline auto jpLinkshell() -> std::string
{
    return settingOr<std::string>("bots.JP_LINKSHELL", std::string("Yamato"));
}

// Idle Yamato bots gather in this city's zones. bastok, sandoria, or windurst.
inline auto jpHome() -> std::string
{
    return settingOr<std::string>("bots.JP_HOME", std::string("sandoria"));
}

// How often one real player hears "jp only". Other lines from them are ignored until this passes.
inline auto jpOnlyMinutes() -> uint32
{
    return settingOr<uint32>("bots.JP_ONLY_MINUTES", 10);
}

// A named bot asks the chat model what to do next. Off, every bot is unchanged.
inline auto orbPilotOn() -> bool
{
    return settingOr<bool>("bots.ORB_PILOT", false);
}

// Comma-separated names. Empty means nobody.
inline auto orbPilotNames() -> std::string
{
    return settingOr<std::string>("bots.ORB_PILOTS", std::string{});
}

// How often a piloted bot asks. 0 means the default, 60 seconds.
inline auto orbPilotSeconds() -> uint32
{
    const auto seconds = settingOr<uint32>("bots.ORB_PILOT_SECONDS", 60);
    return seconds == 0 ? 60 : seconds;
}

// Model name on the chat router. Empty uses LLM_MODEL.
inline auto orbPilotModel() -> std::string
{
    return settingOr<std::string>("bots.ORB_PILOT_MODEL", std::string{});
}

// Pilot requests per bot in an hour. 0 means the default, 90.
// A rescue shard uses this same per-bot cap for its own model calls.
inline auto orbPilotMaxPerHour() -> uint32
{
    const auto cap = settingOr<uint32>("bots.ORB_PILOT_MAX_PER_HOUR", 90);
    return cap == 0 ? 90 : cap;
}

// SHARDS (default false). Off: no shard attaches, and the orb pilot is unchanged.
inline auto shardsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SHARDS", false); });
}

// RESCUE_SHARDS (default false). Needs SHARDS. A stuck quest or mission step may get a rescue shard.
inline auto rescueShardsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return shardsOn() && settingOr<bool>("bots.RESCUE_SHARDS", false); });
}

// Directory of a Chronicle checkout. Empty: the rescue shard has no walkthrough text.
// Only progress/next/*.lua is read, and it is parsed as data, never run.
inline auto shardChronicleDir() -> std::string
{
    return settingOr<std::string>("bots.SHARD_CHRONICLE_DIR", std::string{});
}

// How many shards may be attached on the server at once. 0 means 2.
inline auto shardMaxAttached() -> int
{
    struct Tag;
    return tickMemo<Tag, int>([] {
        const auto n = settingOr<uint32>("bots.SHARD_MAX_ATTACHED", 2);
        return static_cast<int>(n == 0 ? 2 : n);
    });
}

// Rescue attaches in an hour, across the server. 0 means 6.
inline auto rescueShardsPerHour() -> int
{
    struct Tag;
    return tickMemo<Tag, int>([] {
        const auto n = settingOr<uint32>("bots.RESCUE_SHARDS_PER_HOUR", 6);
        return static_cast<int>(n == 0 ? 6 : n);
    });
}

// SHARD_SMALL_MODEL (default true). A rescue think offers at most three tools, chosen for the step.
// Off: the full tool list, in the same order as before.
inline auto shardSmallModel() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SHARD_SMALL_MODEL", true); });
}

// SHARD_TOOL_FIT (default false). A rescue think leaves off a tool whose check would fail right now,
// and does not offer a refused or useless tool again in that session. Off: the list from before this switch.
inline auto shardToolFit() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SHARD_TOOL_FIT", false); });
}

// SHARD_STEP_WINDOW (default false). The walkthrough is a window around the step the bot is on,
// and the chronicle file is re-read when it changes. Off: the text from the first step, cached for the process.
inline auto shardStepWindow() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SHARD_STEP_WINDOW", false); });
}

// SHARD_FREE_ON_DECISION (default false). A tool that hands the plan to the bot frees the slot on that call.
// A trip, an ask, or a group keeps the slot only for that work. Off: the 60 minute lease.
inline auto shardFreeOnDecision() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SHARD_FREE_ON_DECISION", false); });
}

// JP bots' chat model on the router. Empty uses LLM_MODEL, and the request is unchanged.
inline auto jpLlmModel() -> std::string
{
    return settingOr<std::string>("bots.JP_LLM_MODEL", std::string{});
}

// Windurst group, Famiglia. false leaves Keystone, Yamato, and the pool as they are.
inline auto windyBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.WINDY_BOTS", false); });
}

inline auto windyBotsOnline() -> uint32
{
    return settingOr<uint32>("bots.WINDY_BOTS_ONLINE", 18);
}

inline auto windyLinkshell() -> std::string
{
    return settingOr<std::string>("bots.WINDY_LINKSHELL", std::string("Famiglia"));
}

// Idle Famiglia bots gather in this city's zones. bastok, sandoria, windurst, or jeuno.
inline auto windyHome() -> std::string
{
    return settingOr<std::string>("bots.WINDY_HOME", std::string("windurst"));
}

// Jeuno hunt group, Vanadiel's Harem. false leaves the other cohorts and the pool as they are.
inline auto haremOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.HAREM", false); });
}

inline auto haremOnline() -> uint32
{
    return settingOr<uint32>("bots.HAREM_ONLINE", 18);
}

// Roster and linkshell size. Online stays HAREM_ONLINE.
inline auto haremSize() -> uint32
{
    return settingOr<uint32>("bots.HAREM_SIZE", 25);
}

inline auto haremLinkshell() -> std::string
{
    return settingOr<std::string>("bots.HAREM_LINKSHELL", std::string("VanadielsHarem"));
}

// Idle Harem bots gather in this city's zones. jeuno, bastok, sandoria, or windurst.
inline auto haremHome() -> std::string
{
    return settingOr<std::string>("bots.HAREM_HOME", std::string("jeuno"));
}

// Field NMs, long-respawn NMs, and era kings. false keeps ordinary camps.
inline auto haremNmOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return haremOn() && settingOr<bool>("bots.HAREM_NM", false); });
}

// A real player's say, shout, yell, or tell asking for help on a notorious monster.
// false leaves that line as chat. The NM drop index does not read this.
inline auto huntHelpOn() -> bool
{
    return settingOr<bool>("bots.HUNT_HELP", false);
}

// Mistyped NM names, and a follow helper who was told to camp or pull actually does.
// false: the old exact name match, and follow mode only walks with the player.
inline auto huntHelpFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.HUNTHELP_FIX", false); });
}

// Minutes a help row waits while GetChar cannot see the player (a zone change, or another map).
// 0 ends on the next look. The row also ends if accounts_sessions is gone: logout deletes it, a zone keeps it.
inline auto huntZoneGraceMin() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] { return huntGraceMinutes(settingOr<uint32>("bots.HUNT_ZONE_GRACE_MIN", 10)); });
}

// SAGE_BOTS (job SG): a few mentor bots in the players' linkshell. false: no row is flagged,
// none is logged in apart from the pool, and nobody answers in that shell.
inline auto sageBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SAGE_BOTS", false); });
}

// Sages online at once, always up. 4 to 6.
inline auto sageBotsOnline() -> uint32
{
    return std::clamp<uint32>(settingOr<uint32>("bots.SAGE_BOTS_ONLINE", 5), 4, 6);
}

// CRAFTER_BOTS: one master crafter per craft in Lower Jeuno. false: no row is flagged and nobody answers a shout.
// FRESH_START does not force this on.
inline auto crafterBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CRAFTER_BOTS", false); });
}

// While the crafters are on, materials for a shouted request are granted. false: the player trades them.
// Default true. FRESH_START does not change it.
inline auto crafterFree() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return crafterBotsOn() && settingOr<bool>("bots.CRAFTER_FREE", true); });
}

// FILLER_BOTS: a few WHM reserves in Lower Jeuno who fill a party that is short a healer.
// false: no row is flagged and no party is offered one. FRESH_START does not force this on. Freetail leaves it off.
inline auto fillerBotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FILLER_BOTS", false); });
}

// FILLER_HEAL_FIX: a synced filler is filled up on its first sync and when its synced level rises, a cure held by the
// in-fight reserve logs "(MP reserve)", and an hourly heal census. false: old behaviour.
inline auto fillerHealFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FILLER_HEAL_FIX", false); });
}

// How many fillers stay online. 1 to 8, default 4. They do not count toward MAX_ONLINE or MAP_CAP.
inline auto fillerBotsOnline() -> uint32
{
    return filler::onlineWant(settingOr<uint32>("bots.FILLER_BOTS_ONLINE", 4));
}

// The placeholder linkshell every real player is given (server module player_linkshell.lua). Letters only.
inline auto playerLsName() -> std::string
{
    return settingOr<std::string>("bots.PLAYER_LS_NAME", std::string("Waypoint"));
}

// How many of the CITIZENS live in Lower Jeuno instead of CITIZEN_ZONE. 0 leaves every citizen where they are.
inline auto citizenJeuno() -> uint32
{
    return settingOr<uint32>("bots.CITIZEN_JEUNO", 0);
}

// Citizens visit other cities. false leaves every citizen in their home zone.
inline auto citizenTravelOn() -> bool
{
    return settingOr<bool>("bots.CITIZEN_TRAVEL", false);
}

// Real hours between one citizen's trips. 0 keeps the default of 4.
inline auto citizenTravelHours() -> uint32
{
    const auto hours = settingOr<uint32>("bots.CITIZEN_TRAVEL_HOURS", 4);
    return hours == 0 ? 4 : hours;
}

// How many citizens of one home city may be away at once. 0 lets none leave.
inline auto citizenTravelMax() -> uint32
{
    return settingOr<uint32>("bots.CITIZEN_TRAVEL_MAX", 3);
}

inline auto anyCohortOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return keyBotsOn() || jpBotsOn() || windyBotsOn() || haremOn(); });
}

inline auto cohortOn(const uint8 id) -> bool
{
    switch (id)
    {
        case 1:
            return keyBotsOn();
        case 2:
            return jpBotsOn();
        case 3:
            return windyBotsOn();
        case 4:
            return haremOn();
        default:
            return false;
    }
}

// Keystone, Yamato, or Famiglia parties ally on their own. false leaves alliances as they were.
// Needs ALLIANCE, and that cohort's switch.
inline auto keyAllianceOn() -> bool
{
    return allianceOn() && settingOr<bool>("bots.KEY_ALLIANCE", false) && anyCohortOn();
}

// How often the entry-item holder's party looks for other parties of the same cohort.
inline auto keyAllianceMinutes() -> uint32
{
    return settingOr<uint32>("bots.KEY_ALLIANCE_MINUTES", 5);
}

// Break a bot alliance that has not entered an event zone. 0 does not break on the clock.
inline auto keyAllianceIdleMinutes() -> uint32
{
    return settingOr<uint32>("bots.KEY_ALLIANCE_IDLE_MINUTES", 30);
}

// Key bots do nation missions 1-1 through 1-3 by talking, trading, and fighting. false does nothing.
inline auto missionsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.MISSIONS", false); });
}

// Seconds. A pool bot's first errand waits charId % this, so the pool does not start together.
inline constexpr uint32 kPoolStartSpread = 120;

// Pool bots already walking one mission fact. Another one waits and tries again later.
inline constexpr int kPoolStepCap = 6;

// Beastmaster's unlock is Job BS. The pool jobWant path does not start it.
// A pool errand bot whose card is BST does, and that is the only pool path.
inline constexpr uint8 kBstJob = 9;

// Bots begin as new players. false leaves every path below as the individual keys set it.
// On, it forces the player way: no creation at the pool level, no catch-up, no skill cap,
// no granted spells or Corsair rolls, and the player-items, player-jobs, player-bags, subjob-quest,
// pool-errands, limit-break, job-unlocks-ex, small-purse, quest-trips, quest-groups and move switches below. It also forces NATURAL_MAGIC,
// ENDGAME_WAKE and CROWD on. The card is bot_pool.card_*, copied once by fresh-start-reset.sql.
inline auto freshStartOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FRESH_START", false); });
}

// Spread level-1 logins across the three nations and both starter zones of each.
// false: login choice, solo placement, and solo hunting are unchanged.
// FRESH_START forces this on. It does not change party bands.
inline auto crowdOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.CROWD", false); });
}

// ZONE_PRESENCE (default false). Keep a floor of hunters in the low field zones.
// Off, the check does not run and login, seeking, and party meets stay as they were.
inline auto zonePresenceOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.ZONE_PRESENCE", false); });
}

// Pool bots (key_bot 0) walk nation missions, the card's job unlocks, and Gobbiebag.
// false leaves those walks to cohort bots. FRESH_START forces this on.
// How far a mission goes is still MISSIONS and the rank switches. Beastmaster is not this walk.
inline auto poolErrandsOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.POOL_ERRANDS", false);
}

// S415 R52c HAREM_ERRANDS (default false; FRESH_START forces it on; needs POOL_ERRANDS and HAREM): a Vanadiel's Harem bot
// (cohort 4) runs the pool errands (nation missions, job unlocks, Gobbiebag, the goal ladder's errands) while it is not
// on a Harem hunt (haremHuntBusy), and drops the errand when one starts (haremErrandRecall). Off: Harem bots have no
// errand runner, as before.
inline auto haremErrandsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return poolErrandsOn() && haremOn() && (freshStartOn() || settingOr<bool>("bots.HAREM_ERRANDS", false)); });
}

// Six members of a cohort, at the duty's level, before that duty runs.
constexpr uint8 kEndgameLevel = 75;
constexpr int   kEndgameNeed  = 6;

// Cohort endgame stays asleep until kEndgameNeed members are at the duty's level.
// false: Sky, Sea, Dynamis, the hourglass, a cohort alliance, and Harem HNM and king hunts
// run exactly as those switches set them. FRESH_START forces this on. A duty switch that is
// false stays off.
inline auto endgameWakeOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.ENDGAME_WAKE", false);
}

// Weekly event nights. false: alliances, entries, hunts, hourglass errands, and farm parties
// start exactly as those switches set them. The clock is the map host's local time.
inline auto eventScheduleOn() -> bool
{
    return settingOr<bool>("bots.EVENT_SCHEDULE", false);
}

inline auto eventSkipChance() -> uint32
{
    auto chance = settingOr<uint32>("bots.EVENT_SKIP_CHANCE", 10);
    if (chance > 100)
    {
        chance = 100;
    }
    return chance;
}

// Minutes the group meets in its home city before the slot. 0 meets at the start.
inline auto eventGatherMinutes() -> uint32
{
    return settingOr<uint32>("bots.EVENT_GATHER_MINUTES", 30);
}

// A king window may be camped at any hour by one small party. false leaves kings on the Harem nights only.
inline auto hnmCampOn() -> bool
{
    return settingOr<bool>("bots.HNM_CAMP", false);
}

// Gil the small-purse early buy leaves behind: bait, or a few gil toward a home point warp when MOVE_WARPS is on.
// Ignored while SMALL_PURSE is off. A lugworm is 9, so 10 still lets an 80 gil purse buy a 67 gil scroll.
inline auto shopGilFloor() -> uint32
{
    return settingOr<uint32>("bots.SHOP_GIL_FLOOR", 10);
}

// SHOP_GIL_RESERVE is 0. A purse under the old reserve (1000) may be spent down to SHOP_GIL_FLOOR
// on one early buy, so SHOP_GIL_SHARE does not make that buy impossible. FRESH_START forces this on.
inline auto smallPurseOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.SMALL_PURSE", false); });
}

// Player-like gil: sell surplus crystals and junk to an NPC when the purse cannot pay the next
// core scroll or bronze piece. false on Freetail. The test server turns it on, with SHOPPING.
// Not forced by FRESH_START. The auction house stays off.
inline auto gilWageOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.GIL_WAGE", false); });
}

// The card's goal list. false: think does not plan, and the job plan is unchanged.
// On without FRESH_START it can still print GOALS_LOG_BOT. The card steers play only when both are on.
inline auto goalsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.GOALS", false); });
}

// Skills rise only from use, and a spell the job can cast is learned from its scroll.
// false leaves prepare's skill cap, spell grant, blue magic, and Corsair rolls as they are.
// FRESH_START forces this on. Blue magic is not a scroll: BLUE_LEARN (default true) hunts a mob for it.
inline auto naturalMagicOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.NATURAL_MAGIC", false);
}

// A Blue Mage learns a spell by defeating a mob that used it, the same roll the server already makes.
// No effect unless NATURAL_MAGIC is on. Default true, so a missing key still hunts. false keeps the
// "waits on a mob" line and does not set spells.
inline auto blueLearnOn() -> bool
{
    return naturalMagicOn() && settingOr<bool>("bots.BLUE_LEARN", true);
}

// What a Blue Mage sets next, once it has learned the spell. The level is the BLU job level.
enum class BlueRole : uint8
{
    Cure = 0,
    Damage,
    Buff,
};

struct BluePlan
{
    uint16   spell;
    uint8    level;
    BlueRole role;
};

inline constexpr std::array<BluePlan, 19> kBluePlan{ {
    { 549, 1, BlueRole::Cure },    // Pollen
    { 551, 4, BlueRole::Damage },  // Power Attack
    { 547, 8, BlueRole::Buff },    // Cocoon
    { 517, 8, BlueRole::Buff },    // Metallic Body
    { 623, 12, BlueRole::Damage }, // Head Butt
    { 581, 16, BlueRole::Cure },   // Healing Breeze
    { 584, 16, BlueRole::Buff },   // Sheep Song
    { 529, 18, BlueRole::Damage }, // Bludgeon
    { 587, 20, BlueRole::Damage }, // Claw Cyclone
    { 519, 26, BlueRole::Damage }, // Screwdriver
    { 578, 30, BlueRole::Cure },   // Wild Carrot
    { 572, 32, BlueRole::Damage }, // Sound Blast
    { 522, 34, BlueRole::Damage }, // Death Ray
    { 569, 38, BlueRole::Damage }, // Jet Stream
    { 545, 48, BlueRole::Damage }, // Sickle Slash
    { 530, 48, BlueRole::Buff },   // Refueling
    { 593, 58, BlueRole::Cure },   // Magic Fruit
    { 641, 69, BlueRole::Damage }, // Hysteric Barrage
    { 611, 72, BlueRole::Damage }, // Disseverment
} };

// Maat's quests, LB1 through LB5, and LB6 through LB10 when LEVEL_CAP is above the cap that
// break lifts. false: no break is walked, and the planner still marks those goals not built yet.
// FRESH_START forces this on. It does not change main.MAX_LEVEL.
inline auto limitBreaksOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.LIMIT_BREAKS", false);
}

// Highest level a bot works toward. Retail steps 75, 80, 85, 90, 95, and 99. Anything else
// rounds down to a step (below 75 stays 75). Never above main.MAX_LEVEL. The round and the
// clip are each logged once. Defined in bot_goals.cpp.
auto levelCap() -> uint8;

// After the card is finished, the home job keeps levelling toward LEVEL_CAP. false: the bot
// stops at the stored card, as before. FRESH_START does not force this on.
inline auto cardBeyondOn() -> bool
{
    return settingOr<bool>("bots.CARD_BEYOND", false);
}

// Offline exp on the next login. FRESH_START forces this off, whatever bots.CATCH_UP says.
inline auto catchUpOn() -> bool
{
    if (freshStartOn())
    {
        return false;
    }
    return settingOr<bool>("bots.CATCH_UP", false);
}

// Mission trips and the hourglass crossing walk zone lines. false keeps travel(). Needs MISSIONS.
// FRESH_START walks zone lines even when MISSIONS is off, so a trip that does run does not teleport.
inline auto moveMissionsOn() -> bool
{
    if (freshStartOn())
    {
        return true;
    }
    return missionsOn() && settingOr<bool>("bots.MOVE_MISSIONS", false);
}

// Register one Home Point or Survival Guide while a mission walk is already moving. Needs MOVE_MISSIONS.
inline auto moveTouchOn() -> bool
{
    if (!moveMissionsOn())
    {
        return false;
    }
    return freshStartOn() || settingOr<bool>("bots.MOVE_TOUCH", false);
}

// One paid Home Point, Survival Guide, or Warp on a mission walk. Needs MOVE_MISSIONS.
inline auto moveWarpsOn() -> bool
{
    if (!moveMissionsOn())
    {
        return false;
    }
    return freshStartOn() || settingOr<bool>("bots.MOVE_WARPS", false);
}

// Ferries, airships, and the dungeon exits that are not zone lines. Needs MOVE_MISSIONS.
// An airship leg is offered only when the bot already holds that pass. FRESH_START forces this on.
inline auto moveShipsOn() -> bool
{
    if (!moveMissionsOn())
    {
        return false;
    }
    return freshStartOn() || settingOr<bool>("bots.MOVE_SHIPS", false);
}

// Chocobo rental and outpost teleporters on a walk that is already using the planner.
// FRESH_START forces this on. Off, those edges are not offered and the licence quest does not start.
inline auto moveServicesOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.MOVE_SERVICES", false);
}

// GUIDE_MISS_SHARED (default false). On: a Survival Guide a bot could not walk to is skipped by that bot for 10
// minutes, and by everyone only after 3 different bots missed it inside 10 minutes; that closing ends after 10
// minutes (bot_travel_plan.h GuideMisses). A hop that could register either prefers the guide when the bot already
// holds a home point of the zone. Off: one miss switches the zone's guide off for every bot until restart.
inline auto guideMissSharedOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.GUIDE_MISS_SHARED", false); });
}

// OUTPOST_AFTER_HOME (default false). Needs MOVE_WARPS and MOVE_SERVICES. On: a route may take the outpost
// teleporter right after one Home Point warp into the bot's own nation's porter zone (both fees paid, level and
// unlock gates unchanged). Those two are its paid hops: no chocobo or ferry after them. Off: a route holds one
// paid shortcut, so that pair is never planned.
inline auto outpostAfterHomeOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.OUTPOST_AFTER_HOME", false); });
}

// RIDE_KEEP (default false). Needs MOVE_SHIPS. On: a goal change while the bot is buying the ticket, walking to the
// dock or waiting for a ferry or airship keeps that ride when the new goal lies across it, and plans again on
// landing. Off: every goal change starts a new walk (ticket and dock state included).
inline auto rideKeepOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.RIDE_KEEP", false); });
}

// FERRY_RIDE_FIX (default false). Needs MOVE_SHIPS. On: on a ferry or airship voyage zone the party meet keeps its
// walk (the ride hop boards, the deck wait holds until the landing, the walk goes on from the far dock), and a walk
// with a ride trip that ends on the voyage zone counts as boarded; a session end on the ship waits until the bot has
// walked off the far dock, at most 30 min past the planned end (SMALLFIX, bot_module.cpp sessionShipHeld). Off: the meet ends the walk on the zone change into
// the ship (no zone line there) and the ride funnel counts boarded 0.
inline auto ferryRideFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FERRY_RIDE_FIX", false); });
}

// Hunting, roaming, fishing, crafting, a shop, a bazaar, the auction house, and the Dynamis
// entry zone walk zone lines. false keeps travel(). It does not need MISSIONS.
// FRESH_START forces this on. balance and placeAt stay instant. The Dynamis interior stays refused.
inline auto moveFreeOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.MOVE_FREE", false);
}

// Those errands. A walk with one of these labels does not take the instant hop.
inline auto moveFreeLabel(const std::string_view what) -> bool
{
    return what == "prey" || what == "roam" || what == "solo" || what == "seeking" || what == "farm" || what == "gather" ||
           what == "fish" || what == "craft" || what == "shop" || what == "bazaar" || what == "auction" || what == "dynamis" ||
           what == "idle";
}

// Party follow, the recruit yank, a camp head-out, the wipe return, and the starter yank walk zone lines.
// Sky, Sea, Dynamis, and a Wings of the Goddess [S] zone still travel. A pair with no zone line does too.
// Dynamis and the 50-yalm regroup stay as they are.
// FRESH_START forces this on. It does not need MISSIONS.
inline auto movePartyOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.MOVE_PARTY", false); });
}

// MEET_KEEPS_TRIP (default false). A party-meet walk already going is not replaced by a bag, shop,
// bazaar, farm, gather, fish, or craft errand. The bag errand also waits until its next step can
// be finished, and while a level goal under 18 still has a meet town. Off: those plans replace the walk.
inline auto meetKeepsTripOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.MEET_KEEPS_TRIP", false); });
}

// MEET_WALK_FIX (default false). A party-meet hop's clock scales with that hop's length, and the
// trip budget is the sum of those clocks from the first start. A re-plan of the same hop does not
// restart it. A ferry or airship does not spend it. The walk to the dock does. Inner Horutoto's
// two Sarutabaruta doors are not a crossing. Off: one MOVE_HOP_MINUTES clock for the whole trip,
// and the ruins stay joined.
inline auto meetWalkFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.MEET_WALK_FIX", false); });
}

// MEET_TRIP_MAX_MINUTES (default 75). A party meet whose walking estimate is over this is not
// started, and the route search stops at the same ceiling. 0 is treated as 75.
inline auto meetTripMaxMinutes() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] {
        const auto minutes = settingOr<uint32>("bots.MEET_TRIP_MAX_MINUTES", 75);
        if (minutes == 0)
        {
            return static_cast<uint32>(75);
        }
        return minutes;
    });
}

// FARM_WALK_FIX (default false). A farm walk uses the party-meet per-hop clock (bot_meet_walk.h).
// Each hop is its length at walking speed, times 1.5, and never under MOVE_HOP_MINUTES. A far
// route can only raise the hop being walked. A re-plan of the same hop does not start it over.
// A fight, a rest, a ride wait and a dungeon exit do not spend it. The one trip clock does not run.
// A drop that is not this zone and not a neighbor loses to a nearer drop of the same item when the
// on-foot hop count says so. A farm stopped for stuck bans that item, zone and route line for this
// bot for 2 hours. A fight pauses the walk and the same hops resume, unless the bot died, changed
// zone or the farm was stopped. A farm walk also takes the party no-progress clock: still within 40
// of where a joined far route started, and not closing on the line, fails after MOVE_FALLBACK_SECONDS
// (one other line, then "no progress", which also bans that line like a stuck). Off: one MOVE_HOP_MINUTES
// clock for the whole trip, and the lowest zone id wins that tie. The no-progress clock stays the old one.
inline auto farmWalkFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FARM_WALK_FIX", false); });
}

// PLAN_ARBITER_A (default false). A walk has one owner. endRoute from that owner ends it;
// another owner's end does not. A different family starts a fresh walk. pfollow and follow
// are one family and keep the hops. More than 3 fresh restarts in a minute keep the walk.
// Off is today.
inline auto planArbiterA() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PLAN_ARBITER_A", false); });
}

// PLAN_ARBITER_B (default false). Needs PLAN_ARBITER_A. While a fight owns the bot, the
// walkers above combat are paused for this tick. A ride or a zone line is not paused.
// A claim that is not hitting or being hit drops the pause after five minutes. Off, or
// with A off, is today.
inline auto planArbiterB() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return planArbiterA() && settingOr<bool>("bots.PLAN_ARBITER_B", false); });
}

// LVL18_FIX (default false). An unpartied level-18 bot hunts Even Match or easier, and only
// a mob at or below its own level, on the meet walk while a hop list is in hand, HUNT is on,
// and no party is in its zone. Tough is not kept.
// It kneels under 70% HP, and under 50% MP when the job has an MP pool, and the pick uses
// that same bar. It does not kneel while engaged. A death while that hunt is in hand keeps
// the zone off that bot's meet route for 60 minutes, up to four zones. If no walk remains,
// it waits out the soonest cooldown instead of travelling. A fight holds the no-hop clock.
// Off: the walk owns the tick.
inline auto lvl18FixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.LVL18_FIX", false); });
}

// SOLO_PREY_SAFE (bot_solo_prey.h): an unpartied bot's solo pick, and the solo spot/camp liveness, skip the
// per-zone avoid list (LINKSAFE: Buburimu's Bogy only). LINKSAFE: a lone pick (solo, farm, seeking, road hunt) of a
// linking family needs no same-family mate in link range of the target or the walk to it (farm: a bounded 2-min wait);
// with UNBLOCK grants, two farm deaths on one item in 2 h grant it. A party, an attack order and a named farm are not the
// solo pick. Off: the old behaviour exactly.
inline auto soloPreySafeOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SOLO_PREY_SAFE", false); });
}

// Fill seats from the camp zone, then one zone line, then two. A route over
// MOVE_HOP_MINUTES, or no route, is not invited. false keeps the meet-zone yank.
inline auto recruitNearOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.RECRUIT_NEAR", false); });
}

// S415 R15 (default false). On: a party fills from its leader's zone, its camp zone and its band's meet zones
// first, takes at most two members from anywhere else, and never a far bot whose walk stalled in the last
// 10 minutes or whose road to the party only crosses a penalised zone line (North Gustaberg lowland toward
// Konschtat too). Three members together head out (full at once, short after two minutes) and the apart ones
// follow to the camp. An apart member with two stuck walks, or no zone change in five minutes, is dropped
// ("can't reach"). Off: the recruit, head-out and kick rules of 1bb8d68.
inline auto partyLocalFirstOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_LOCAL_FIRST", false); });
}

// PULL_SAFE (default false; needs PARTY_LOCAL_FIRST). On: an Incredibly Tough party pull needs no linking mob on its path
// and no aggressive mob within link range of the target (the Full window's link rule off does not skip it); the con
// window is sized from min(level, main healer + 2), at most 2 under the level (highest WHM at camp, else highest
// RDM/SCH; held 10 s after it leaves the count); exempt parties are judged as before; at a table camp a
// non-row mob is pulled only at Very Tough or lower; one hourly "bots: pullsafe hour:" line. LINKSAFE: a linking family
// is link-scanned at Tough and VT too; the Full window line carries the healer note. Off: the old pull path.
inline auto pullSafeOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PULL_SAFE", false); });
}

// CAMP_DANGER (default false; bot_camp_danger.h). On, for parties with no real player: a party pull target whose family
// links, or with an aggressive mob within link range of it, must stand within 45 yalms of camp; a camp spot with 2+
// links/adds or 1 wipe in 30 min is hot for 60 min (the pick skips it, a party on it moves to the next spot of the row);
// the Full window average counts a member 10+ levels above the next-highest as that level + 3; one hourly
// "bots: campdanger hour:" line. The wipe count needs PARTY_LOCAL_FIRST on (wipes are only marked with it). Off: unchanged.
inline auto campDangerOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_DANGER", false); });
}

// CAMP_HOT_BINDING (default false; bot_camp_danger.h section 5; needs CAMP_DANGER and PARTY_LOCAL_FIRST). On, for parties
// with no real player: the table pick takes a free cool camp, then a free one hot only from links, then a full one, and a spot
// that wiped a party last; two wipes on one spot within 8 h keep it hot 6 h (table bot_camp_wipes, read by every map process
// each minute); a party on a spot that wiped a party, with no cool one in its row, leaves for a free cool camp; a camp given
// as coordinates is remembered by zone and 40-yalm cell; and an aggressive mob 10+ levels over the party within 30 yalms
// of a camp it arrives at is logged (nothing is refused for it). Off: unchanged, no table.
inline auto campHotBindingOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_HOT_BINDING", false); });
}

// CAMP_HOT_WIDER (default false; bot_camp_danger.h section 6; needs CAMP_HOT_BINDING, CAMP_DANGER and PARTY_LOCAL_FIRST). On,
// for parties with no real player: a slow wipe counts for the camp with its dead within 50 yalms (30 before); every camp
// within 40 yalms of a wipe's dead, on that floor, is hot from it, and wipes that close together count as two on one spot
// (table bot_camp_wipe_ground); a party walking to such a camp, arriving at it or camped on it asks once for a cool one; and
// a cool camp up to 4 zone lines off is taken before one that wiped a party. Off: unchanged, no table.
inline auto campHotWiderOn() -> bool
{
    struct Tag;
    return campHotBindingOn() && campDangerOn() && tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_HOT_WIDER", false); });
}

// DEATH_LOG (default false; bot_death_log.h). On: one "bots: death:" line per bot death, a tail on the wipe lines (camp
// spot or cell, hot or not, killer family and whether it was capped, who could sleep an extra monster and what came of it)
// and one hourly "bots: death hour:" line. Logging only.
inline auto deathLogOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.DEATH_LOG", false); });
}

// PARTY_SLEEP_FIX (default false; bot_sleep_fix.h). On: black mages at 20+ and red mages at 25+ buy Sleep where the server
// sells it by conquest place, a party's black mage trains enfeebling magic on the camp's monster, and an extra monster is
// slept by one member who knows the spell, with Elemental Seal first.
inline auto partySleepFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_SLEEP_FIX", false); });
}

// RAISE_KNOWN_FIX (default false; bot_raise_known.h). On: a bot can raise only when it has learned Raise and has the MP for it
// or a short rest away. Offers, party chat, the brain and dead bots waiting for one all ask that. Asked and nobody can: one
// line says so.
inline auto raiseKnownFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.RAISE_KNOWN_FIX", false); });
}

// HEALER_SPELL_GOALS (default false; bot_healer_goal.h). On: a white mage at 11+ and a red mage at 14+ save for Cure II before
// gear, and may spend all their gil above SHOP_GIL_FLOOR on it. Sold in Selbina, and in the three cities by conquest place.
inline auto healerSpellGoalsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.HEALER_SPELL_GOALS", false); });
}

// SPELL_FUND_KEEP (default false; bot_spell_fund.h; acts with PARTY_SLEEP_FIX or HEALER_SPELL_GOALS). On: a mage that saves
// for Sleep or Cure II takes a free road instead of paying a hop from its savings, when its real time is inside spellfund::roadLimit.
inline auto spellFundOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SPELL_FUND_KEEP", false) && (partySleepFixOn() || healerSpellGoalsOn()); });
}

// HOP_PURSE_CAP (default false; bot_spell_fund.h). On: every bot leaves out a paid hop dearer than half its purse when a road
// without it is inside spellfund::roadLimit. Not for ferries, trips with a real player, and rescues.
inline auto hopPurseCapOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.HOP_PURSE_CAP", false); });
}

// LINK_SCAN_ALL (default false; bot_pull_safe.h; needs PULL_SAFE). On: a bot-only party with nobody able to sleep a second
// monster now pulls no linking monster with a mate near it or its path, whatever its con; lifted for a camp after 3 dry minutes.
inline auto linkScanAllOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.LINK_SCAN_ALL", false); });
}

// SELL_LOOT (default false; bot_sell_loot.h; needs SHOPPING). On: a bot sells its surplus and spare gear before it buys, and
// whenever it is alone or in an idle bot party in a town with a vendor; the purge spares what a vendor would buy until the
// bag is full; one "bots: gil hour:" line an hour.
inline auto sellLootOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SELL_LOOT", false); });
}

// HEALER_LOOT_FIRST (default false; bot_healer_loot.h; needs HEALER_SPELL_GOALS and SELL_LOOT, and what those need). On: in a party of bots only, the
// healer lots what the bots would sell and the others pass, until it can pay for Cure II.
inline auto healerLootOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] {
        return settingOr<bool>("bots.HEALER_LOOT_FIRST", false) && healerSpellGoalsOn() && sellLootOn() && smallPurseOn() && naturalMagicOn() &&
               settingOr<bool>("bots.SHOPPING", false);
    });
}

// FAMILY_DANGER (default false; bot_family_danger.h). On: a mob family (m_Family) that wipes 2 full bot parties within
// 8 h, server-wide (table bot_family_wipes, read by every map process each minute), may be pulled by a bot party at
// most Very Tough for 6 h; an IT target of it is refused as an unsafe skip (the camp clock runs). Parties with a real
// player, "pull anyway" and asked-for mobs keep today's rules. Wipes are only marked with PARTY_LOCAL_FIRST on.
// One hourly "bots: familydanger hour:" line (first hour from the process start), and a cap already in the table is
// logged once at the first read ("from the table"). Off: unchanged (no table read or write).
inline auto familyDangerOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAMILY_DANGER", false); });
}

// NO_JUGNER_PARTY_CAMPS (default false; bot_no_jugner.h; owner card Dec 21: "Let's kill Jugner as a party leveling
// spot."). On: a bot party's camp pick (table, wiki, legacy findCamps, remote, pilot) leaves Jugner Forest out, and the
// zone presence plan seeds no party there. NOJUGNER2: no new bot-only camp opens there by any path (autoCamp too), and a
// party left standing there re-forms and heads out or disbands. A camp that ran before the switch went on finishes. A
// party with a real player, a farm and a trip may still camp there. Solo, farm, gathering, missions and travel are
// untouched. Logs "bots: party camps skip Jugner Forest (owner rule)" once per process at the first skipped pick and
// "bots: <leader>'s party does not camp in Jugner Forest (owner rule): looks for another camp". Off: unchanged.
inline auto noJugnerPartyCampsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.NO_JUGNER_PARTY_CAMPS", false); });
}

// QUFIM_BAND_CAMPS / DELKFUTT_BAND_CAMPS (default false; bot_band_camps.h; need CAMP_TABLE_WIKI). On at startup: Qufim
// Island gets a party row for 27-29 (Acrophies), Lower Delkfutt's Tower one for 26-27 (Bogy). At most two
// bot parties per Qufim row and one in Delkfutt, and no fresh pick while a real player is in the zone. Two switches: the
// Delkfutt camp is one small group beside linking Gigas, so it is judged by itself. Off: unchanged.
inline auto qufimBandCampsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.QUFIM_BAND_CAMPS", false); });
}

inline auto delkfuttBandCampsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.DELKFUTT_BAND_CAMPS", false); });
}

// DELKFUTT_TOUGH_26 (default false; bot_band_camps.h; needs CAMP_TABLE_WIKI, not DELKFUTT_BAND_CAMPS). On at startup:
// Lower Delkfutt's Tower gets a party row for level 26 only, on the Gigas and Goblins (27-30), which check Tough there.
// A full bot party on it prefers 29 and up, not Very Tough and up. Bot-only parties, at most two. Off: unchanged.
inline auto delkfuttTough26On() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.DELKFUTT_TOUGH_26", false); });
}

// QUFIM_NM_GUARD (default false; bot_band_camps.h; needs QUFIM_BAND_CAMPS). On, for the Qufim 27-29 row only: while
// Trickster Kinetix or a Light Elemental is up within 45 yalms of a spot, the spot is not picked, a pull near one is
// refused or broken off, and a bot-only party camped there leaves the spot once. Off: unchanged.
inline auto qufimNmGuardOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.QUFIM_NM_GUARD", false); }) && qufimBandCampsOn();
}

// KAZHAM_RIDE (default false; bot_kazham_ride.h; needs MOVE_SHIPS). On: one bot at a time (level 53+) gets the Kazham
// airship pass and makes a logged round trip Port Jeuno -> Kazham -> Yuhtunga G-6 -> home by the ship, and a holder of the
// pass is not moved over the sea by an instant travel because of it. A bot this gave the pass to keeps that guard and its
// way home with the switch off. Off, and no such bot: unchanged.
inline auto kazhamRideOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.KAZHAM_RIDE", false); });
}
struct Bot;
auto kazhamRideBusy(uint32 charId) -> bool; // on a trip or on its way home: nobody else may take or move it
// True: an instant move between these zones is refused (the rule only, no log).
auto seaRefused(const CCharEntity* PChar, xi::ZoneId from, xi::ZoneId to, std::string_view source) -> bool;
// The same from where the character stands, logged once per bot per 10 minutes.
auto seaJumpStopped(const CCharEntity* PChar, xi::ZoneId to, std::string_view source) -> bool;
auto seaPlaceStopped(uint32 charId, xi::ZoneId to) -> bool; // a login placement of an offline marked bot
void kazhamRideSchedule(std::vector<Bot>& online, timer::time_point now);
auto kazhamRideOwns(const Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
auto kazhamGateHold(const Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool; // Port Jeuno's paid door: its event stays open while the bot walks through
auto kazhamBerths(const CCharEntity* PChar) -> bool; // this rider waits on the pier and boards on the deck (bot_kazham_ride.h berthOf)
auto kazhamRideRests(uint32 charId) -> bool; // on foot: it may kneel and heal. Not at a berth or aboard
auto kazhamRideScroll(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool; // the last way home is being read
auto kazhamRideFights(const Bot& bot, bool foe, timer::time_point tick) -> bool; // this tick is the fight's. Never for more than 3 min in a row
void kazhamRideDrive(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);

// PARTY_CAMP_ROAD_FIX (default false; bot_road_pen.h). On: the party camp pick's road test ("only road crosses a
// penalised zone line") counts only stalls of party-type walks (party, pfollow, follow, camp, recruit) at a line, not
// farm, solo, mission or citizen stalls; round 2: the recruit/invite gate's same road test does too. The planner's line
// order still reads every walk's stalls. Logs "bots: <leader>'s party camp road kept: <zone> (...)" and "bots:
// <candidate> invite road kept: <zone> (...)" once per bot and zone per 30 min when the old rule would have closed that
// road. Off: unchanged.
inline auto partyCampRoadFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_CAMP_ROAD_FIX", false); });
}

// PARTY_ZONE_INVITE_FIX (default false; bot_join_guard.h inviterOffMap). On: a bot does not accept another bot's party
// invite while that leader is mid zone change and off the zone lists; it accepts once the leader's party is loaded in the
// new zone. Such an accept came back through the world server just after the zone-in and inserted the leader's
// accounts_parties row twice. A real player's invite or accept is never held by it. Logs the join guard's "bots: <leader>
// between zones, join held (inviter zoning; ...)". Off: unchanged.
inline auto partyZoneInviteFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_ZONE_INVITE_FIX", false); });
}

// PARTY_CAMP_WALK_FIX (default false; bot_camp_walk.h). On: a party head-out counts 12 min a zone line (was 15), so a
// 2-line camp fits its 25 min; when no camp fits or none is in reach, camps rank by prey tier, then foot hops, and the
// random top two is only between equal hops; a camp whose spots are all taken is passed over while another has a free one.
// With the limit on, the nearer camp wins at equal prey tier and crowding. The idle line of a party walking to a camp with members in other zones says
// "on the way, party split over zones (<n> hops left)", the hourly idle census counts minutes per state and reason, and
// "bots: camp pick:" / "bots: camp arrival:" lines are logged. Off: unchanged, the idle lines too.
inline auto partyCampWalkFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_CAMP_WALK_FIX", false); });
}

// PARTY_COHESION (default false). On: a bot party whose leader is on another map than its camp hands
// the lead to a member at camp (3+ there), and a camped member does not start a solo errand
// (wage shop trip, farm, citizen trip, outpost supply or chocobo licence walk). Off: unchanged.
inline auto partyCohesionOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_COHESION", false); });
}

// PARTY_HOLDS_TRIPS (default false). On: a bot in a bot-only party whose recruit row has a camp
// or a head-out does not start a solo mission, subjob-item, or errand trip, and drops one it is
// already on. A subjob-helper party and a real player's party are not held. Off: those walks run.
inline auto partyHoldsTripsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_HOLDS_TRIPS", false); });
}

// PARTY_HOLDS_FORMING (default false). Read only while PARTY_HOLDS_TRIPS is on. A forming recruit
// row (no camp, no head-out) holds the same solo trips. Off, or with PARTY_HOLDS_TRIPS off: a
// forming row holds nothing.
inline auto partyHoldsFormingOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_HOLDS_FORMING", false); });
}

// Minutes a forming row may sit with no camp. Then one camp pick, and a disband if it finds none.
// 0 never. Read only while both hold switches are on.
inline auto formCampMin() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] { return settingOr<uint32>("bots.FORM_CAMP_MIN", 10); });
}

// CAMPS_GUSGEN_OUTPOST (default false). Gusgen's low floors and a Valkurm camp near the outpost
// join the camp list for that level band. Off: those rows are not camps. Not forced by FRESH_START.
inline auto campsGusgenOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMPS_GUSGEN_OUTPOST", false); });
}

// CAMP_WALK_FROM_TOWN_FIX (default false). On: two failures of the head-out walk itself, started in the same
// city and still inside that head-out's cap, break the party up through the zone-loop path and hold far camps
// from that town for 30 minutes. A later head-out there takes only a camp inside the 25-minute head-out, or
// waits. A zone line inside 40 yalms with no stand is walked, and Jugner z2w2 keeps a stand on the line's
// floor. Off: a failed zone is avoided for 30 minutes and the next far zone is picked at once.
inline auto campWalkFromTownFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_WALK_FROM_TOWN_FIX", false); });
}

// FAR_ROUTE_FIX (default false). On, and only in Northern San d'Oria: of the two West Ronfaure gates, the one
// more than 8 yalms further from the walker's height than the closer gate is not a road. The lower gate (z6f8,
// y -9.4) is 13 under Home Point #1 (y 4); the street gate (z6f2, y 1.7) is 2. A closer gate this walk
// will not take does not count, so the remaining gate stays. Off: the closer gate in x/z wins.
inline auto farRouteFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_ROUTE_FIX", false); });
}

// LINE_CROSS_FIX (default false). On: no walk, except one behind a real player, takes a zone line whose landing is cut off on the navmesh
// (bot_party_local.h kIslandLandings: Carpenters' Landing z022 -> Jugner Forest). Read when a zone's lines load, once
// per map process, so a change needs a restart. Off: the line is a road.
inline auto lineCrossFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.LINE_CROSS_FIX", false); });
}

// HOMEPOINT_FIX (default false). On: a long walk drops its own via point when that point is on a piece of navmesh cut off from
// the goal, and a bot whose saved spot in a city is on such a piece logs in on the floor beside it. Off: both as before.
inline auto homepointFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.HOMEPOINT_FIX", false); });
}

// FAR_DEEP_SEARCH (default false). On: a far plan's forward search that the server's query (2048 nodes) leaves short is asked
// again on the same navmesh with the module's own query and more nodes (bot_far_deep.h), in the same far-slice turn and on
// the same clock. A whole path is walked. A partial one replaces the server's only when it ends 20 yalms nearer. A walk that
// starts over 200 yalms from its line goes to the far planner even when the line's stand is known; when that plan fails it goes
// back to the stand. Off: one search, as before.
//
// BUILD OPT-OUT: bot_far_deep.cpp reads DetourNavMesh's private member navMesh_. If a server update renames it and that file no
// longer compiles, define BOTS_NO_DEEP_SEARCH: take the comment marks off the next line, or build with
// -DCMAKE_CXX_FLAGS=-DBOTS_NO_DEEP_SEARCH. The module then has the server's search only, and FAR_DEEP_SEARCH does nothing.
// #define BOTS_NO_DEEP_SEARCH
inline auto farDeepOn() -> bool
{
#ifdef BOTS_NO_DEEP_SEARCH
    return false;
#else
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_DEEP_SEARCH", false); });
#endif
}

// The deep search from `from` to `to` (bot_far_deep.cpp). Empty: the zone has no Detour mesh. No points: nothing found.
struct DeepFarPath
{
    std::vector<position_t> points;
    bool                    partial{};
    bool                    outOfNodes{};
};
auto deepFarPath(NavMesh* mesh, const position_t& from, const position_t& to) -> std::optional<DeepFarPath>;

// NPC_REACH_FIX (default false). On: a walk to an NPC goes on until the bot is as close to the NPC as its caller asked, not to
// the ring slot beside it, and a slot that cannot give that is a stuck walk, not an arrival. Bazaar rows, three Jeuno crafter
// places and Arnau's stand move to real ground, and the two Jeuno stables are not chosen (bot_npc_reach.h). Off: as before.
inline auto npcReachFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.NPC_REACH_FIX", false); });
}

// GEYSER_STEP_FIX (default false). On: a mission step that is a trigger area (walkArea) starts from a point on the navmesh, and
// its last yalms are walked to the area's own point, never to a ring slot beside an NPC that stands there. Dangruf Wadi's
// geyser (Bastok 1-2) needs both. Off: as before.
inline auto geyserStepFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.GEYSER_STEP_FIX", false); });
}

// FAR_PROBE (default false). Logging only. On: a partial-final far plan logs once an hour per zone, line and
// end (rounded to 10 yalms) where the forward search stopped, where the reverse search stopped, and the gap
// between them. Once an hour, on each map that has the zone, the fixed navmesh searches in bot_stall.h (the
// same findPath the far planner uses, one a tick through the far slice) log full, partial or none. Meriphataud
// Mountains is four searches around z3b2. Jugner Forest is the z020, z2u2 and z022 arrivals and the high ground,
// each to the z2w2 stand. Each guardWalk give-up also logs "stuckat": the bot's own position ("stuck going to"
// names the target), with one search each way between the two and its speed, animation and event. Off: none of these run.
inline auto farProbeOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_PROBE", false); });
}

// FAR_ROAD_BRIDGES (default false). On: a far plan that ends partial within 40 yalms and 3 yalms
// of height of a known road gap walks that gap once the collision mesh has accepted the ground,
// then plans again from the other side. The gap is Meriphataud z3b2, from the logged dead end
// (-276.9, -13.5, 171.0) to the lowland (-262.6, -14.1, 266.8). A refused row is not walked.
// FAR_ROAD_BRIDGES_DRYRUN (default true) logs the samples and does not walk. 60 seconds, or the
// switch turned off, walks back along the same samples. Off: a partial final stays final.
inline auto farRoadBridgesOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_ROAD_BRIDGES", false); });
}

// FAR_ROAD_BRIDGES_DRYRUN (default true). With FAR_ROAD_BRIDGES on: one ground line per row per
// hour, and no bot walks the gap. Meriphataud is left out of that scan while FAR_VIAS is on, and
// logged while FAR_VIAS is off. false: a row the collision mesh accepted is walked.
inline auto farRoadBridgesDryRun() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_ROAD_BRIDGES_DRYRUN", true); });
}

// FAR_VIAS (default false). On: Meriphataud z3b2 and z3b0 join the road east of the canyon once
// per hop. The join is the nearest via whose straight line does not cross the canyon barrier,
// when that via is within 200 yalms. A bot already past the last via aims at the zone line.
// The cursor only moves forward. Passed means within 15 yalms, or across the segment to the
// next via and within 60 yalms of it. Farther than 200 yalms keeps today's zone line; one
// partial-final plan to that line joins once with the same pick and no distance cap, and that
// join starts a fresh chain. No path, or two partial-final plans, skips that via. Two skips
// in a row, or more aim changes than the via count plus 2, is today's walk, including the
// road bridge. While a row is steering, that bridge is not consulted. Off: the far walk is
// unchanged, and the Meriphataud dry-run line is logged as before.
inline auto farViasOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_VIAS", false); });
}

// FAR_VIAS_ROLANBERRY (default false, needs FAR_VIAS). On: Rolanberry Fields z326, z324 and z320 take the
// same via walk, on the road west of the central high ground. A trip that starts on the zone line's own side
// of that ground keeps today's walk, unless its plan ends in a partial final. Off: no Rolanberry row is read.
inline auto farViasRolanberryOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_VIAS_ROLANBERRY", false); });
}

// FAR_VIAS_JUGNER (default false, needs FAR_VIAS). On: Jugner Forest z2w2 (Batallia), z2w8 (Carpenters' Landing) and z2w0
// (La Theine) take the same via walk, on the road west of the raised ground. A hop that starts at the King Ranperre's Tomb
// landing, or on the zone line's own side of the ridge, keeps today's walk. Off: no Jugner row is read.
inline auto farViasJugnerOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_VIAS_JUGNER", false); });
}

// FAR_VIAS_CARPENTERS (default false, needs FAR_VIAS). On: Carpenters' Landing z020 (the southern line to Jugner Forest) takes
// the same via walk, from the Northern San d'Oria side down to the landing below the cliff. Off: no Carpenters row is read.
inline auto farViasCarpentersOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.FAR_VIAS_CARPENTERS", false); });
}

// S415 R16 PARTY_LOCAL_FIRST: prune startHeadOut's apart tables and the drop holds / invite origins (once a minute).
void prunePartyLocal(timer::time_point tick);
// S415 R51e: drop expired farm route holds (R51d B), once a minute.
void pruneFarmRouteHolds(timer::time_point now);

// The clock bot_party_local.h's walk-trouble table and fight counter use.
inline auto partyLocalMs(const timer::time_point tick) -> std::int64_t
{
    return static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count());
}

// A walk stuck, failed or stalled: one row in partylocal::walkTroubles (recorded with the switch on or off).
inline void noteWalkTrouble(const uint32 charId, const timer::time_point tick)
{
    partylocal::noteWalkTrouble(charId, partyLocalMs(tick));
}

// Two routes this close, in seconds, are the same trip: take the one that spends less gil.
inline auto moveTieSeconds() -> uint32
{
    return settingOr<uint32>("bots.MOVE_TIE_SECONDS", 60);
}

// Extra minutes a registration may add to the current hop. A missing key stays at 2.
inline auto moveDetourMinutes() -> uint32
{
    return settingOr<uint32>("bots.MOVE_DETOUR_MINUTES", 2);
}

// A mission walk longer than this is not started. 30 so a 1-1 that crosses a nation still finishes.
inline auto moveHopMinutes() -> uint32
{
    const auto minutes = settingOr<uint32>("bots.MOVE_HOP_MINUTES", 30);
    return minutes == 0 ? 1 : minutes;
}

// S415 R52 (1) QUEST_TRIPS (default false; FRESH_START forces it on): mission, bag and hourglass walks plan with
// QUEST_TRIP_MINUTES (default 90) instead of MOVE_HOP_MINUTES, and their wall clock runs per zone leg (bot_quest_group.h).
inline auto questTripsOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.QUEST_TRIPS", false);
}
inline auto questTripMinutes() -> uint32
{
    return settingOr<uint32>("bots.QUEST_TRIP_MINUTES", 90);
}
// S415 R52 (3) QUEST_GROUPS (default false; FRESH_START forces it on): a nation step too hard solo holds until the bot
// levels or groups with bots gated on the same step (bot_quest_group.h, bot_mission.cpp questGroupTick).
inline auto questGroupsOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.QUEST_GROUPS", false);
}
// QUEST_GROUPS_FIX (default false; FRESH_START does not force it). A fight or battlefield that is too hard solo
// stays held through the gate's 5 s throttle, and groups bots stuck on that same fight (any nation, field or
// battlefield). A level that cannot enter is not grouped.
inline auto questGroupsFixOn() -> bool
{
    return settingOr<bool>("bots.QUEST_GROUPS_FIX", false);
}
// QUEST_TRUSTS (default false; FRESH_START does not force it). That same fight calls the trusts the bot knows
// before it waits on a group, or walks the nation trust quest when it knows none.
inline auto questTrustsOn() -> bool
{
    return settingOr<bool>("bots.QUEST_TRUSTS", false);
}
// QUEST_FIGHT_FIX (default false). A mission NM fight is judged with every trust the bot can call before it calls any
// (skipped with a named reason if that still loses), a battlefield is entered freely with a real player in the party,
// at floor - 3 in a bot-only party, else at the floor (trusts never lower it), a 1-PC party counts as solo, and the same fight giving up 3 times with no change parks it
// until the bot levels or groups. Hourly census line. bot_quest_fight.h.
inline auto questFightFixOn() -> bool
{
    return settingOr<bool>("bots.QUEST_FIGHT_FIX", false);
}
// SAND1_FARM_FIX (default false). The farm index keeps region droppers that have not spawned yet and adds them once
// they have a point (King Ranperre's Tomb Ding Bats, San d'Oria 1-2 scales 1112), and a mission farm leg with no source
// stops after 40 minutes ("mission farm source missing") instead of waiting forever. bot_farm_unplaced.h.
inline auto sand1FarmFixOn() -> bool
{
    return settingOr<bool>("bots.SAND1_FARM_FIX", false);
}
// MISSION_TURNIN_FIRST (default false; bot_turnin_first.h). A bot whose current nation step is a turn-in it already
// holds (San d'Oria 1-2 scales 1112 and the like) starts no chocobo licence or job-unlock walk or farm, so the nation
// trip takes the turn-in, only while that trip is set or the mission wait is over or a short start delay, at most 20 min
// of yielding per bot and step (longer while the trip keeps moving). A party, camp or real-player hold is no yield.
// A licence or job trip already running is left alone. Off: unchanged.
inline auto missionTurninFirstOn() -> bool
{
    return settingOr<bool>("bots.MISSION_TURNIN_FIRST", false);
}
// JOBQUEST_NOPATH_FIX (default false; bot_job_nopath.h). A job-quest step that stops "no path" backs off 30 s, 5 min,
// 20 min, 1 h, then 6 h per (bot, step); a route fail that names a missing pass, permit or ticket parks that unlock 6 h
// (ferry ticket 1 h) for the bot so the goal picker takes the next goal. FAMCAP: a "cutscene N unknown" job stop uses the same ladder, and
// Morjean's default greeting 601 gets one more talk instead of a stop. Off: unchanged.
inline auto jobquestNopathFixOn() -> bool
{
    return settingOr<bool>("bots.JOBQUEST_NOPATH_FIX", false);
}
// TRUST_UNLOCK (default false; owner 2026-12-17). Where QUEST_TRUSTS would arm the nation trust walk, the starter
// spell is learned and the quest completed directly; 1 in 4 bots (charId % 4 == 0) walk the quest as cover and learn the
// spell however that walk ends. Each calendar month the bot gets the login-campaign ciphers and trades them at a registrar.
inline auto trustUnlockOn() -> bool
{
    return settingOr<bool>("bots.TRUST_UNLOCK", false);
}
struct Bot;
// True when questGroupTick would send at least one invite now. loadFoot false does not load a cold foot cache.
auto questGroupWouldInvite(const Bot& bot, const CCharEntity* PChar, timer::time_point tick, bool loadFoot) -> bool;
// Owner rule (Dec 8) UNBLOCK_GRANTS (default false; FRESH_START forces it on): a stuck errand may be warped or granted
// what unblocks it, logged "bots: <name> warped to <zone> (unblock: <why>)" / "bots: <name> granted <thing> (unblock: <why>)".
// S415 R52: an errand road over the cap travels; a farm step gated too hard solo for 2 h gets its item.
inline auto unblockGrantsOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.UNBLOCK_GRANTS", false);
}
// S415 R51d GATHER_INTENT (default false): a bot whose gathering tool was queued free or is being bought goes gathering
// on its next activity pick (bot_unblock.h intentStep) instead of rolling seeking or farm.
inline auto gatherIntentOn() -> bool
{
    return settingOr<bool>("bots.GATHER_INTENT", false);
}

// How many route searches may start on one think. Sized for about 550 bots, and cut off by the time wall.
inline auto movePlansPerTick() -> uint32
{
    const auto plans = settingOr<uint32>("bots.MOVE_PLANS_PER_TICK", 8);
    return plans == 0 ? 1 : plans;
}

// Milliseconds of route search per think. The 400 ms think already runs every bot, so this stays small at 550.
// While PATH_BUDGET_MS is set, this search's time also counts toward that shared budget. 0 leaves this cap alone.
inline auto movePlanMs() -> uint32
{
    const auto ms = settingOr<uint32>("bots.MOVE_PLAN_MS", 2);
    return ms == 0 ? 1 : ms;
}

// S415 R8: route-search slices per tick that do not depend on PATH_BUDGET_MS. Bots in a real player's zone think first
// and could spend the whole shared budget, leaving the planner about one slice per tick. MOVE_PLAN_MS still bounds
// them. 0: no reserved slices (the R7 rule).
inline auto movePlanMinSlices() -> uint32
{
    return settingOr<uint32>("bots.MOVE_PLAN_MIN_SLICES", 2);
}

// Seconds a mission, hourglass, or bag walk may go without getting closer before it warps or takes one instant hop.
// 0 leaves a failed walk as a stop, which is the behaviour without this switch.
inline auto moveFallbackSeconds() -> uint32
{
    return settingOr<uint32>("bots.MOVE_FALLBACK_SECONDS", 60);
}

// After rank 2, key bots trade crystals until the next mission's rank bar. false skips that. Needs MISSIONS.
inline auto missionRankOn() -> bool
{
    return missionsOn() && settingOr<bool>("bots.MISSION_RANK", false);
}

// How long a crystal hunt may run before the bot goes back to normal play for an hour.
inline auto missionRankFarmMinutes() -> uint32
{
    return settingOr<uint32>("bots.MISSION_RANK_FARM_MINUTES", 60);
}

// 2-1 and Journey Abroad, through the talks and trades, and not into the BCNM. Needs MISSIONS and MISSION_RANK.
inline auto missionAbroadOn() -> bool
{
    return missionRankOn() && settingOr<bool>("bots.MISSION_ABROAD", false);
}

// How often a key bot looks up its next mission step, a farm spawn, or the party around that step.
// A trip that is already walking still moves every tick. 0 is treated as 30.
inline auto missionCheckSeconds() -> uint32
{
    const auto seconds = settingOr<uint32>("bots.MISSION_CHECK_SECONDS", 30);
    return seconds == 0 ? 30 : seconds;
}

// Gear, ammo, and supplies come from a vendor, a synth, gathering, or a drop. false keeps the grants.
// FRESH_START forces this on: prepare and restock do not create items.
inline auto playerItemsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.PLAYER_ITEMS", false); });
}

// A job the bot does not have is unlocked by that job's quest, not by the job change. false keeps the level-1 unlock.
// FRESH_START forces this on, so a locked job is not granted.
inline auto playerJobsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.PLAYER_JOBS", false); });
}

// Beastmasters who solo. false leaves parties, camps, and Call Beast as they are.
inline auto bstSoloOn() -> bool
{
    return settingOr<bool>("bots.BST_SOLO", false);
}

// BLU, COR, PUP, DNC, SCH, GEO, and RUN. false leaves those seven with no unlock quest.
// FRESH_START forces this on. ENABLE_TOAU, ENABLE_WOTG, and ENABLE_SOA are not changed here.
inline auto jobUnlocksExOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.JOB_UNLOCKS_EX", false);
}

// The expansion flag that gates that job. Jobs other than the seven are always open.
inline auto expansionOpen(const uint8 job) -> bool
{
    if (job >= 16 && job <= 18)
    {
        return settings::get<uint8>("main.ENABLE_TOAU") != 0;
    }
    if (job == 19 || job == 20)
    {
        return settings::get<uint8>("main.ENABLE_WOTG") != 0;
    }
    if (job == 21 || job == 22)
    {
        return settings::get<uint8>("main.ENABLE_SOA") != 0;
    }
    return true;
}

inline auto expansionBlockReason(const uint8 job) -> const char*
{
    if (job >= 16 && job <= 18)
    {
        return "ENABLE_TOAU is off";
    }
    if (job == 19 || job == 20)
    {
        return "ENABLE_WOTG is off";
    }
    if (job == 21 || job == 22)
    {
        return "ENABLE_SOA is off";
    }
    return "expansion is off";
}

// Inventory stays the size the character already has. A key bot earns the rest from Gobbiebag.
// A pool bot does too while POOL_ERRANDS is on. false keeps the grant to 80.
// FRESH_START forces this on. Size stays 30 until Gobbiebag.
inline auto playerBagsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return freshStartOn() || settingOr<bool>("bots.PLAYER_BAGS", false); });
}

// Support jobs come from The Old Lady or Elder Memories. false leaves the old unlockJob(0) grant.
// FRESH_START forces this on, so a fresh bot does not receive a subjob.
inline auto subjobQuestOn() -> bool
{
    return freshStartOn() || settingOr<bool>("bots.SUBJOB_QUEST", false);
}

// SUBJOB_LEVEL_FIRST (default false). A solo bot under SUBJOB_SOLO_LEVEL drops a subjob step it cannot take
// now and levels. At that level a Tough drop is farmed solo. Off: the hourly retry.
inline auto subjobLevelFirstOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SUBJOB_LEVEL_FIRST", false); });
}

// SUBJOB_ASK_HELP (default false). Before SUBJOB_LEVEL_FIRST sends a solo bot off to level, one tell
// asks a real player in the same zone or region. Off: no tell, and the level-first path is unchanged.
inline auto subjobAskHelpOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SUBJOB_ASK_HELP", false); });
}

// ASK_SKIP_CHARS (default empty). Names the subjob ask treats as offline. Comma-separated,
// spaces and line breaks trimmed, case ignored. Empty is the old pick. Parsed once a tick; the reference is that slot.
inline auto askSkipChars() -> const std::vector<std::string>&
{
    struct Tag;
    return tickMemoRef<Tag, std::vector<std::string>>([] {
        return askskip::parseNames(settingOr<std::string>("bots.ASK_SKIP_CHARS", std::string{}));
    });
}

// True when this character is listed in ASK_SKIP_CHARS. An empty list is always false.
inline auto askSkip(const std::string& name) -> bool
{
    return askskip::nameListed(askSkipChars(), name);
}

// SUBJOB_HELPERS (default false). After the 3 minute ask window closes with no yes, a reserved
// high-level bot farms the item with up to five needy bots. Off: the level-first path is unchanged.
inline auto subjobHelpersOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SUBJOB_HELPERS", false); });
}

// SUBHELP_FIX (default false). A subjob-help job ends after 20 min with no item, or 30 min with under 1 item per 10
// kills (needy bots granted the item when grants are on), and a subjob-help party never takes a party camp. Off: unchanged.
inline auto subhelpFixOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.SUBHELP_FIX", false); });
}

// NO_HEALER_NEAR (default false). A forming bot party with no healer and a free seat does not head out to a camp more
// than 2 zone lines from any member; it keeps recruiting (the recruit clocks bound it). Off: unchanged.
inline auto noHealerNearOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.NO_HEALER_NEAR", false); });
}

// How many subjob helpers stay online. 1 to 8, default 2. They do not count toward MAX_ONLINE or MAP_CAP.
inline auto subjobHelpersOnline() -> uint32
{
    struct Tag;
    return tickMemo<Tag, uint32>([] { return subhelp::onlineWant(settingOr<uint32>("bots.SUBJOB_HELPERS_ONLINE", 2)); });
}

// Level at which a yielded subjob step is tried again. Missing key is 30.
inline auto subjobSoloLevel() -> uint8
{
    struct Tag;
    return tickMemo<Tag, uint8>([] {
        const auto n = settingOr<uint32>("bots.SUBJOB_SOLO_LEVEL", 30);
        if (n == 0 || n > 99)
        {
            return static_cast<uint8>(30);
        }
        return static_cast<uint8>(n);
    });
}

// Battlefield registration and the fight. false sends no Ghelsba or burning-circle talk; Sandy 1-3 waits at the door. Needs MISSIONS.
inline auto missionBcnmOn() -> bool
{
    return missionsOn() && settingOr<bool>("bots.MISSION_BCNM", false);
}

// 3-1 through 5-2, ending at rank 6. The Qu'Bia and Shadow Lord fights use the BCNM runner.
inline auto missionToRank6On() -> bool
{
    return missionAbroadOn() && missionBcnmOn() && settingOr<bool>("bots.MISSION_TO_RANK6", false);
}

// Mysteries of Beadeaux, before the Aurastone, when a Qulun key item is missing. Needs MISSIONS.
// The steps are only in the rank-6 chains, so MISSION_TO_RANK6 must be on or none of them run.
// Off, the Aurastone step still logs the Qulun door line and waits.
inline auto missionBeadeauxOn() -> bool
{
    return missionsOn() && settingOr<bool>("bots.MISSION_BEADEAUX", false);
}

// MP percent at or below which a bot sits to /heal. No switch: missing key is 30, and the old "rest after any cast" does not return.
inline auto restMpPct() -> uint8
{
    const auto pct = settingOr<uint32>("bots.REST_MP_PCT", 30);
    return pct > 100 ? static_cast<uint8>(100) : static_cast<uint8>(pct);
}

// A party's healer stands while resting once a member's HP is below this. Missing key is 50.
inline auto restHealerWakePct() -> uint8
{
    const auto pct = settingOr<uint32>("bots.REST_HEALER_WAKE_PCT", 50);
    return pct > 100 ? static_cast<uint8>(100) : static_cast<uint8>(pct);
}

// During a fight, a magic user sits once MP is below this. Missing key is 20. Out of a fight, REST_MP_PCT still applies.
inline auto restFightMpPct() -> uint8
{
    const auto pct = settingOr<uint32>("bots.REST_FIGHT_MP_PCT", 20);
    return pct > 100 ? static_cast<uint8>(100) : static_cast<uint8>(pct);
}

// During a fight, that sit ends once MP reaches this. Missing key is 50. The healer wake and a mob on the bot end it sooner.
inline auto restFightStandPct() -> uint8
{
    const auto pct = settingOr<uint32>("bots.REST_FIGHT_STAND_PCT", 50);
    return pct > 100 ? static_cast<uint8>(100) : static_cast<uint8>(pct);
}

// 0 tank (WAR/PLD/NIN), 1 healer (WHM), 2 support (RDM/BRD/COR), 3 damage. The Keystone mix.
inline auto keyRole(const uint8 job) -> uint8
{
    switch (job)
    {
        case 1:  // WAR
        case 7:  // PLD
        case 13: // NIN
            return 0;
        case 3: // WHM
            return 1;
        case 5:  // RDM
        case 10: // BRD
        case 17: // COR
            return 2;
        default:
            return 3;
    }
}

// Tanks, healers, and support in a group of `cap`, at the 4/5/5 per 25 mix. Damage is whatever is left.
inline auto keyQuota(const uint32 cap, const uint8 role) -> uint32
{
    switch (role)
    {
        case 0: return (cap * 4 + 12) / 25;
        case 1: return (cap * 5 + 12) / 25;
        case 2: return (cap * 5 + 12) / 25;
        default: return 0;
    }
}

// The ten classic Dynamis zones. Divergence (294 and up) is not one of them.
inline auto dynamisZone(const xi::ZoneId zone) -> bool
{
    switch (zone)
    {
        case xi::ZoneId::DynamisValkurm: // 39
        case xi::ZoneId::DynamisBuburimu: // 40
        case xi::ZoneId::DynamisQufim: // 41
        case xi::ZoneId::DynamisTavnazia: // 42
        case xi::ZoneId::DynamisBeaucedine: // 134
        case xi::ZoneId::DynamisXarcabard: // 135
        case xi::ZoneId::DynamisSanDoria: // 185
        case xi::ZoneId::DynamisBastok: // 186
        case xi::ZoneId::DynamisWindurst: // 187
        case xi::ZoneId::DynamisJeuno: // 188
            return true;
        default:
            return false;
    }
}

struct PoolEntry
{
    std::string name;
    uint32      charId{};
    uint32      accId{};
    uint8       job{};
    uint8       level{};
    bool        keyBot{}; // key_bot == 1. Keystone. Ignored while KEY_BOTS is off
    uint8       cohort{}; // key_bot column: 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia
    uint8       nation{ 255 }; // chars.nation. 0 San d'Oria, 1 Bastok, 2 Windurst. 255 unknown
    bool        sage{};        // bot_pool.sage, read by flagSages only while SAGE_BOTS is on
    uint8       crafter{};     // bot_pool.crafter, 1..8 woodworking..cooking. 0 is not a crafter. Read only while CRAFTER_BOTS is on
    bool        filler{};      // bot_pool.filler, read by flagFillers only while FILLER_BOTS is on
    bool        subhelp{};     // bot_pool.subhelp, read by flagSubhelpers only while SUBJOB_HELPERS is on
};

// One true thing that happened to a bot. Newest last in the diary, at most 8.
struct DiaryLine
{
    int64       at{}; // unix seconds; the prompt turns this into "earlier today" or "yesterday"
    std::string text;
};

// A zone and a spot in it.
struct Place
{
    xi::ZoneId zone{};
    position_t pos{};
};

// One step on the card. The list is the ladder in FS_DESIGN section 3. Woven work (party, fish, missions)
// is not a step. blockedUntil is the hour a step that cannot run waits before the planner looks again.
enum class GoalKind : uint8
{
    None = 0,
    Level,
    Subjob,
    Unlock,
    Limit,
    Maat,
};

struct GoalStep
{
    GoalKind          kind{ GoalKind::None };
    uint8             job{};
    uint8             level{}; // level to reach, or the limit-break number (1-4, or 6-10)
    bool              blockNoted{};
    timer::time_point blockedUntil{};
    timer::time_point stalledSince{}; // unlock: when it became current without the runner moving
};

// Home job, the support job it uses as a sub, and up to two other jobs it will level.
// Built from the name, race and home job. JOB_NEVER_CHANGE_SHARE is read again when it changes.
// card: FRESH_START and GOALS. Home and support are the card. count stays 0.
struct JobPlan
{
    uint8 home{};
    uint8 support{};
    uint8 start{}; // card: the ladder's starting job, allowed with home and support
    uint8 extra[2]{};
    uint8 count{};
    bool  neverChange{};
    bool  ready{};
    bool  card{};
    uint8 share{};
};

// A chat line a bot received.
struct Heard
{
    uint8       kind{}; // CHAT_MESSAGE_TYPE
    std::string from;
    std::string text;
};

// A request from a party member in chat, being carried out.
enum class OrderKind : uint8
{
    Cast,    // spells, highest tier first, on targets (players) or the speaker's monster
    Provoke, // the speaker's monster
    Attack,
    Stop,
    Rest,
    Stay,
    Follow,
    Pull,     // become the party's puller
    StopPull, // nobody pulls
    Camp,     // camp is where the leader stands now
    Assist,   // fight whatever the subject fights, from now on
    Ability,  // a job ability once: on the speaker's monster or on itself
    HeadOut,  // a real player told the party to leave for a camp
    Charm,    // a real player told a beastmaster to charm
};

struct Order
{
    OrderKind            kind{};
    std::vector<xi::Spell> spells;
    std::vector<uint32>  targets; // players to cast on; empty for the speaker's monster
    uint32               speakerId{};
    uint32               subject{}; // Follow and Assist: whom; 0 for the speaker
    timer::time_point    expires{};
    uint16               ability{};
};

struct PlayerZone
{
    uint8      level{}; // highest real player level in the zone
    position_t pos{};   // where that player is
};

// Whom a standing instruction is for.
enum class KeepFor : uint8
{
    Self,
    Member, // memberId
    Melee,
    Mages,
    Everyone,
    Monster, // whatever the party is fighting
};

// "Keep Haste on me", "keep Slow on it", "Madrigal for the melee", "use Chaos Roll", "keep Garuda out", until told otherwise.
struct KeepUp
{
    std::vector<xi::Spell> ladder;    // the spell asked for, then its lower tiers; empty for an ability
    uint16               ability{}; // a job ability instead: a Corsair roll
    KeepFor              who{};
    uint32               memberId{};
    std::string          name; // as the party says it, for the roster and replies
};

// What a bot was told to stop doing, until told it can again.
enum Restraint : uint16
{
    kNoNukes        = 1 << 0,
    kNoWeaponSkills = 1 << 1,
    kNoEnfeebles    = 1 << 2,
    kNoSleeps       = 1 << 3,
    kNoSongs        = 1 << 4,
    kNoPets         = 1 << 5,
    kNoProvoke      = 1 << 6,
    kNoRanged       = 1 << 7,
    kNoAbilities    = 1 << 8,
    kNoTwoHours     = 1 << 9,
    kNoBuffs        = 1 << 10,
};

// Standing instructions from the party, through the brain. A bot in a new party starts without any.
struct Directives
{
    uint32                   partyId{};
    std::vector<KeepUp>      keep; // newest first
    uint16                   restraints{};
    std::vector<std::string> avoid; // spells and abilities by family: "dia", "provoke", "chaos_roll"
};

// A nuke a bot cast, kept until its next turn to see how much enmity it really added.
struct NukeWatch
{
    EntityId          target;
    xi::Spell           spell{};
    int64             before{};   // the bot's enmity on the target when it cast
    int64             beforeVE{}; // the volatile part, which decays while the spell is cast
    int64             estimate{}; // what the spell's base and multiplier said it would add, unscaled
    timer::time_point castAt{};
};

// What a free bot is doing until it ends. None is idle, between picks.
enum class Activity : uint8
{
    None,
    Solo,
    Farm,
    Gather,
    Fish,
    Craft,
    Seeking,
    Bazaar, // a Jeuno sit after fish, craft, or gather output. BAZAAR false never rolls it
    Auction, // deposit surplus when the storehouse table is loaded; otherwise list, collect, and bid. AH_ENABLED false never rolls it
};

// A gathering trip at one HELM point. Empty on the bot when it is not on one.
struct Gather
{
    uint32            pointId{};
    uint16            targid{};
    std::string       pointName;
    uint16            tool{};
    const char*       toolName{}; // "sickle", "hatchet", or "pickaxe"
    int32             tools{};    // how many it held when the trade went out, to see a break
    uint8             done{};     // events ended, out of 8
    uint16            giveTool{}; // restock adds kGatherTools of this once; 0 when it already has one
    timer::time_point until{};
    timer::time_point nextTrade{};
    timer::time_point tradedAt{};
    bool              waiting{}; // a trade is out; the next event is this gather
};

// A fishing trip. Empty on the bot when it is not on one.
// phase: 0 walking to the water, 1 waiting on the bite, 2 the minigame, 3 between casts.
struct FishTrip
{
    xi::ZoneId        zone{};
    std::string       zoneName;
    std::string       area;
    position_t        spot{};
    position_t        look{}; // the water, when the area has a real center
    bool              lookAt{};
    uint8             casts{};
    uint8             castLimit{};
    uint8             phase{};
    int32             reelPara{};  // the minigame stamina the client would report
    int32             reelPara2{}; // the fish's special, and only on a success
    bool              broke{};
    timer::time_point until{};
    timer::time_point restockAt{}; // a vendor trip started here; until moves forward by that wait
    timer::time_point next{};
    bool              guide{};      // this trip came from FISH_GUIDE
    uint16            guideFish{};  // the guide's fish, for the log
    uint16            guideBait{};  // equip this bait when the bag has it
    uint16            guideRod{};   // equip this rod when a rod has to be put on
    uint16            rodId{};      // the rod this trip last cast with; a break buys this one, or the next the level can use
    uint8             guideArea{};  // fishing_area.areaid, for the crowd cap
    uint8             guideNudges{}; // times the stand point moved off a real fisher
    bool              arrived{};     // S415 R51c: reached the water once; until is then 15 min from there
};

// A crafting trip. phase: 0 walking to the guild, 1 a synth in flight, 2 between synths.
struct CraftTrip
{
    uint8             craft{}; // xi::SkillType of the craft this trip is working
    xi::ZoneId        zone{};
    position_t        anchor{}; // the guild NPC; the stand point waits until that zone is loaded
    position_t        spot{};
    bool              placed{};
    uint8             done{};
    uint8             limit{};
    uint8             phase{};
    uint16            skillBefore{}; // tenths, so a skill-up is visible when the synth ends
    timer::time_point until{};
    timer::time_point next{};
    bool              arrived{}; // S415 R51c: reached the stand point once; until is then 15 min from there
};

// One purchase on a shop trip. qty is how many to ask for, already capped to a stack.
struct ShopBuy
{
    uint16 item{};
    uint16 qty{};
};

// A shop buy whose gil row matched memory, kept until the next zone settles it.
struct PaidCharge
{
    uint16            item{};
    uint16            qty{};
    uint32            gil{}; // memory gil after the buy
    uint32            cost{};
    timer::time_point at{};
};

inline constexpr uint8 kPaidCharges = 9;

// A vendor weapon this job and level can wear. reason is set when item is 0: "no gil", "no vendor", or "vendor closed".
struct WeaponOffer
{
    uint16      item{};
    const char* reason{};
};

// A walk to one NPC to buy a short list, or to sell until the bag has room.
// phase: 0 walking, 1 the shop is in front of them.
struct ShopTrip
{
    bool              selling{};
    uint8             phase{};
    uint16            vendor{}; // index into the generated shop table
    xi::ZoneId        zone{};
    position_t        spot{};
    std::string       npcName;
    bool              guild{};
    uint32            npcId{};
    uint16            npcTargid{};
    uint8             count{};
    uint8             next{};
    ShopBuy           line[9]{};
    uint8             sellFrom{ 1 };
    uint16            sold{};
    uint32            earned{};
    uint32            budget{};
    uint32            spent{};
    bool              opened{};
    bool              started{};    // the walk, the zone change, or the talk actually began. A decision alone is not a trip
    bool              stopLogged{}; // noteShopStop already wrote the stop line
    timer::time_point until{};
    timer::time_point begun{};     // S415 R32: when beginTrip made it (a trip from before the leader's recruit row is dropped)
    bool              partyTown{}; // a weapon buy that may finish while a party is idle in this town
    bool              loot{};       // SELL_LOOT: sell the whole surplus, whatever room or price it started for
    bool              presold{};    // SELL_LOOT: a buy that already sold what it could at this counter
    bool              smallPurse{}; // log "(small purse)": the purse was under the old 1000 reserve
    bool              earlyBuy{};   // SMALL_PURSE trip. One that spends nothing waits before another ask
    uint32            fundGil{};    // a sell that stops once the purse can pay this, even when the bag has room
    bool              wage{};       // GIL_WAGE: sell the surplus pile, and the trip may leave a bot party between pulls
    bool              fundNoted{};  // this trip already refreshed the earmark once the purse covered fundGil
    bool              partyErrand{}; // first spell only, and only while this job can cast nothing: may leave a real player's party to buy it
    uint16            fundItem{};   // the scroll that sell is paying for
    uint8             fundJob{};    // main job when the sell started. A change before it finishes drops the fund
    uint8             fundLevel{};
    timer::time_point menuTalked{}; // Regine: when the talk that should open event 510 was sent
    timer::time_point regineMissing{}; // Regine could not be resolved. Not menuTalked: that clock is the talk retry
    timer::time_point regineMissSeen{}; // the last tick she was missing. A gap means a new run of misses
    bool              menuRetried{}; // the one repeat of that talk has been sent
    uint8             regineLog{};   // last SOLO_LOG Regine step, so a wait is one line and not one per tick
};

// A Jeuno bazaar sit. Empty when the bot is not on one. Prices for the sit live in Bot::bazaarQuote.
// phase: 0 walking, 1 the comment, 2 the price menu, 3 one slot, 4 leave the menu, 5 sitting.
struct BazaarTrip
{
    uint8             phase{};
    uint8             spot{ 0xFF };
    uint8             slot{ 1 };
    uint8             listed{};
    uint8             tried{}; // bits of row indexes already rejected
    bool              scanned{};
    bool              spotLogged{};
    bool              fixed{}; // a town-life sit: the spot is already chosen, so the Jeuno row is not used
    timer::time_point until{};
    struct Stack
    {
        uint16 item{};
        uint32 qty{};
        uint32 price{};
    };
    std::map<uint8, Stack> watched;
    uint32                 gil{};
};

// CRAFT_SUPPLY. 0 is no plan. A give-up keeps the recipe on skip for 30 minutes.
constexpr uint8 kSupplyNpc    = 1;
constexpr uint8 kSupplyCraft  = 2;
constexpr uint8 kSupplyGather = 3;
constexpr uint8 kSupplyFarm   = 4;
constexpr uint8 kSupplyAh     = 5;
constexpr uint8 kSupplyNone   = 6;

struct SupplySkip
{
    uint32            id{};
    timer::time_point until{};
};

// One missing ingredient, worked out once when a craft fails. Empty while CRAFT_SUPPLY is off.
struct Supply
{
    uint8             source{};
    uint16            item{};
    uint32            recipe{}; // the synth that was short
    uint32            via{};    // the intermediate recipe, when source is craft
    uint16            zone{};   // the gather zone
    uint8             kind{};   // helmdata kind
    uint16            tool{};
    uint32            hold{};   // how many it held when the plan was made
    timer::time_point until{};
    SupplySkip        skip[4]{};
};

// A loaded HELM point that yields the item. kind is helmdata's harvest, excavate, logging, or mining.
struct SupplySpot
{
    xi::ZoneId zone{};
    uint8      kind{};
    uint16     tool{};
};

// A walk to an auction counter, then the delivery box, one listing, and any bids. Empty when the bot is not on one.
// phase 0 is the walk. The packets run on the tick the bot is standing at the counter.
struct AuctionTrip
{
    uint8      phase{};
    xi::ZoneId zone{};
    position_t counter{};
};

// One hourglass errand. Unlock is the Xarcabard zone-in. Vial is a city Trail Markings cutscene. Buy is the goblin trade.
enum class HourglassPhase : uint8
{
    Unlock = 1,
    Vial   = 2,
    Buy    = 3,
};

// One nation-mission step. Walk is a talk, a trade, a trigger, or a zone-in. Farm and Bcnm yield the tick
// once a target is set so the existing combat runs. Follow is a party member who is not the one talking.
enum class MissionAct : uint8
{
    Walk   = 1,
    Farm   = 2,
    Bcnm   = 3,
    Follow = 4,
};

struct MissionTrip
{
    MissionAct        act{ MissionAct::Walk };
    uint8             nation{};
    uint8             mission{};
    uint16            fact{ 0xFFFF };
    uint16            guard{ 0xFFFF }; // index into the generated guard table; 0xFFFF until one is chosen
    xi::ZoneId        zone{};
    position_t        at{};
    uint32            npcId{};
    uint16            targid{};
    uint16            expectCsid{};
    uint32            option{};
    uint16            farmItem{};
    uint32            mobId{};
    uint16            seenCurrent{ 65535 };
    bool              seenInit{};
    bool              acted{};
    bool              looked{};
    bool              registered{}; // 0x05C has been sent for this entrance menu
    bool              beadeauxIn{}; // S415 R52c: Bastok 3-1, this try has been in Beadeaux (a stale prevzone does not count)
    bool              bcnmLogged{}; // the win or loss line for this entry has been printed
    bool              farmNoted{};
    bool              rank{};          // crystal donation, not a mission step
    bool              yieldLogged{};   // the paused line for this trip has been printed
    bool              job{};           // a job-unlock quest, not a nation mission
    bool              subjob{};        // The Old Lady or Elder Memories, not a nation mission and not a job unlock
    bool              lb{};            // a limit break, not a nation mission and not a job unlock
    bool              af{};            // an artifact quest, not a nation mission and not a job unlock
    bool              afGather{};      // at a grouped pop: walk there, do not click or trade until the party is close
    bool              jobUpdate{};     // send 0x05B update before the event end
    bool              jobUpdated{};    // that update has been sent for the open event
    uint32            jobWin{};        // battlefield win option, when the script reads it
    uint8             jobSeq{};        // BLU quiz: how many correct updates have been sent
    bool              jobQuiz{};       // the open event is that quiz
    timer::time_point rankFarm{};      // when this crystal hunt started; unset while walking to the guard
    timer::time_point rankPause{};     // a real player joined during the hunt; the clock waits
    timer::time_point farmScan{};      // last missionFarmSpot lookup; the spawn is reused until this ages out
    timer::time_point farmWaitSince{}; // SAND1_FARM_FIX: when this leg's "no source" wait started; unset while a source is known
    bool              farmLeg{};       // runFact: the current fact is a Kind::Farm drop leg (not an NM, slay, or battlefield)
    uint8             hops{};
    uint8             talkTries{}; // talks sent that did not open the event; two retries, then the trip stops
    uint8             defaultRetalks{}; // FAMCAP: talks sent again after an NPC's default greeting (jobnopath::defaultGreetingRetalk)
    bool              talkWaitLogged{}; // the zone or range wait for this talk has been logged
    const char*       hopLeg{};    // ferry, maw, or waypoint leg under this step's index; a new name clears the talk
    timer::time_point leftAt{};
    timer::time_point actedAt{};
    timer::time_point playerAt{};
    xi::ZoneId        lookedZone{};
    timer::time_point walkAt{};    // in the goal zone: when the walk toward the NPC last gained ground
    timer::time_point walkCheck{}; // last once-a-second look at that distance
    float             walkDist{};
    xi::ZoneId        walkZone{};
    position_t        walkGoal{}; // the stand walkAt is measuring; a new NPC in this zone starts the clock over
    bool              walkHop{}; // already took the in-zone hop to the NPC this arrival
    bool              queueLogged{}; // the NPC queue line has been printed for this wait
    uint8             queueAt{};     // the place that line named
    timer::time_point queueSince{};  // when this wait for a lower ticket started; unset while not waiting
};

// A loaded field mob that drops a mission item. The solo level window is not applied: a level-75 key bot
// still has to kill the low-level orcs and quadav that drop the 1-1 and 1-3 items.
struct MissionFarmSpot
{
    xi::ZoneId zone{};
    position_t pos{};
    uint32     mobId{};
    uint8      minLevel{}; // the spawn's range, so a down mob can still be judged
    uint8      maxLevel{};
};

struct HourglassTrip
{
    HourglassPhase    phase{ HourglassPhase::Vial };
    xi::ZoneId        zone{};
    uint32            npc{};
    position_t        at{};
    timer::time_point leftAt{};   // travel was requested; the zone should change within 30s
    timer::time_point actedAt{};  // talk, trade, or Xarcabard arrival; the event should open within 30s
    timer::time_point playerAt{}; // a real player has been standing on the NPC since this
    bool              acted{};
    bool              looked{};   // the target NPC was resolved once for lookedZone
    bool              entered{};  // Unlock has called travel(), so Xarcabard onZoneIn can play cutscene 13
    uint8             hops{};     // zone-change retries before "no path" (a homepoint lands somewhere else)
    xi::ZoneId        lookedZone{};
    uint32            npcId{};
    uint16            targid{};
};

// One Gobbiebag step. Accept is the talk that starts the quest. Trade is the turn-in.
enum class BagPhase : uint8
{
    Accept = 1,
    Trade  = 2,
    Fetch  = 3, // leave a bot party, then buy, craft, gather, or hunt the turn-in
};

struct BagTrip
{
    BagPhase          phase{ BagPhase::Accept };
    uint8             index{}; // row in the Gobbiebag table
    bool              stew{};  // the bowl, instead of the four pieces
    xi::ZoneId        zone{};
    position_t        at{};
    uint32            npc{};
    timer::time_point leftAt{};
    timer::time_point actedAt{};
    timer::time_point playerAt{};
    bool              acted{};
    bool              looked{};
    uint8             hops{};
    xi::ZoneId        lookedZone{};
    uint32            npcId{};
    uint16            targid{};
    bool              queueLogged{}; // the Bluffnix queue line has been printed for this wait
    uint8             queueAt{};
    timer::time_point queueSince{}; // when this wait for a lower ticket started; unset while not waiting
};

// How many "no player source" lines one bot remembers. A newer line does not replace one from the last hour.
inline constexpr std::size_t kWantNoted = 32;

// How many refused scrolls one bot remembers. A newer refusal does not replace one that is still in its wait.
inline constexpr std::size_t kScrollSkip = 8;

// How many equips that did not land one bot remembers. Each one waits on a timer, then that piece can be tried again.
inline constexpr std::size_t kWearNoted = 16;

struct Bot
{
    uint32                      charId{};
    uint32                      accId{};
    std::string                 name;
    uint8                       job{};
    std::unique_ptr<MapSession> session;
    bool                        leaving{}; // deferred logout is waiting on the zone pass; other passes skip this bot
    timer::time_point           diedAt{};
    bool                        deathNoted{};    // this death is already a diary line
    uint32                      soloMob{};       // SOLO_LOG: the mob this solo fight engaged. 0 when it is not logging one
    std::string                 soloMobName;     // a copy. The mob can despawn before the death line
    uint8                       soloMobLv{};
    uint8                       soloHp{};        // HP percent at the engage
    uint8                       soloMp{};        // MP percent at the engage
    uint8                       soloCasts{};
    uint32                      soloAdd{};       // one add already logged for this fight
    timer::time_point           soloAt{};
    uint32                      partyFightMob{}; // the mob this partied bot is fighting (the party fight counter's kill check)
    bool                        loginNoted{};    // this login is already a diary line
    bool                        loginPrepare{};  // the first gear prepare is still owed. A tick runs only a few of these
    bool                        loginSort{};     // the first inventory sort is still owed. Same budget, separate from later sorts
    bool                        loginWear{};     // the first wear is still owed. It follows the first prepare
    timer::time_point           loginWorkAt{};   // first prepare, sort, and job review wait until this, off the login tick
    bool                        homeNoted{};     // the homepoint for this death is already a diary line
    std::optional<Place>        returnCamp{};    // copy of the party's camp (zone and position) to walk back to after a wipe
    timer::time_point           returnUntil{};   // heading back until this; unset means not regrouping
    bool                        headingOut{};    // this trip ends near the camp spot, not merely in its zone
    timer::time_point           nextHeadOut{};   // don't look for a camp to leave town again before this
    std::optional<Place>        partyMeet{};     // walking to this town to form a party; empty when it is not
    uint32                      meetTripGen{};   // MEET_KEEPS_TRIP: bumps on each new meet assignment. The keep log is once per errand per this.
    uint16                      roadZone{};      // LVL18_FIX: zone of the road hunt in hand; 0 when that hunt is not
    bool                        roadCooled{};    // LVL18_FIX: this bot has cooled zones; skips the book lookup otherwise
    bool                        withPlayer{};    // its party has had a real player in it
    bool                        playTold{};      // the no-hunt, no-camp line was said once for this stay with a player
    timer::time_point           followCaughtAt{}; // a follow order to a real member: when the bot caught up and stopped; 30 s of that ends the order
    uint32                      playerFollowParty{}; // that real player's party; own trips dropped, walking to them until it leaves
    uint32                      playerFollowDrop{};  // mob it was already fighting at that join; dropped once, then fights again
    timer::time_point           followStallAt{};     // cross-zone follow with no zone-line hop yet; the 60s walk fallback
    bool                        followFellBack{};    // that fallback already logged once for this join
    uint8                       preparedLevel{}; // level its spells and gear were set for. GetMLevel, so a level sync moves it
    uint8                       preparedJob{};   // last jobs.job[main] prepare saw. 0 until then. A level sync does not move it
    uint8                       preparedJobId{}; // the main job preparedJob belongs to. A job change is not a level-up
    bool                        levelSeenSet{};  // the main job's level has been read on a tick; that first read is not a level-up
    uint8                       levelSeen{};     // last jobs.job level for levelJob, read on a tick
    uint8                       levelJob{};      // main job levelSeen belongs to
    timer::time_point           leveledAt{};     // when that job level last rose; unset until a level-up
    bool                        jobSeenLogin{};  // this login has been considered for a job change
    bool                        jobRolledTown{}; // this stay in a town has been considered
    timer::time_point           nextSort{};      // a failed inventory sort waits until this. The wait grows, then the stamp is kept
    uint32                      sortStamp{};     // inventory stamp once nothing is left to merge
    bool                        sortStampSet{};  // sortStamp is meaningful. A pass that stopped early leaves this clear
    uint8                       sortFails{};     // consecutive failed sort writes. Cleared when one commits or the bag is given up
    timer::time_point           routineAt{};     // next review, sort, restock, linkshell, and starter check. charId spreads these across ticks
    bool                        regear{};        // one prepare for a real change, even when the level did not. Stays set until that prepare runs
    const char*                 regearWhy{};     // literal for the change already asked. "weapon" stays until the main hand is ready
    uint16                      regearKey{};     // item or job that ask was for
    const char*                 regearHeld{};    // a non-weapon ask that "weapon" replaced; restored when that weapon is on
    uint16                      regearHeldKey{};
    bool                        toStarter{};     // the job it is on is under SOLO_BELOW and it is not in a starting area
    JobPlan                     plan{};          // empty until JOB_CHANGE builds it
    std::vector<GoalStep>       goals;           // GOALS. Empty until the first think that plans
    bool                        goalReady{};     // the card has been read. Cleared when settings reload, so LEVEL_CAP is read again
    uint64_t                    goalGen{};       // settings::detail::generation the ladder was built from
    bool                        goalListed{};    // GOALS_LOG_BOT already printed the full list this login
    bool                        goalSteer{};     // FRESH_START and GOALS: this tick's goal may change play
    bool                        goalLeveling{};  // the current goal is a level goal. Activity weights read this
    bool                        goalSeek{};      // that level goal is at or past SOLO_BELOW: find a party
    bool                        goalMission{};   // appetite and level say the nation runner may take this tick
    bool                        goalMissionNoted{};
    bool                        goalBagNoted{};
    // S415 R52 (3) QUEST_GROUPS: a nation step too hard solo (bot_quest_group.h). gateNeed 0: no gate.
    uint8                       gateNeed{};      // level the step needs alone
    uint8                       gateKind{};      // questgroup::GateKind
    uint8                       gateNation{};
    uint16                      gateFact{ 0xFFFF }; // factIndex of the gated step
    timer::time_point           gateSince{};
    timer::time_point           gateLookAt{};    // last group search
    uint16                      gateZone{};      // QUEST_GROUPS_FIX: zone of the fight
    uint32                      gateTarget{};    // battlefield id, or the NM's npc id
    uint8                       questAttempt{};  // 0 none, 1 a quest group is trying, 2 trusts were called, 3 both
    uint8                       questAttemptNation{};
    uint16                      questAttemptMission{};
    uint16                      questAttemptFact{ 0xFFFF };
    uint8                       trustQuest{}; // 0 off, 1 walking the nation trust quest
    timer::time_point           trustQuestSince{}; // when that walk started. 30 minutes, then it backs off
    timer::time_point           trustZoneAt{};     // that walk last entered a zone (trustwalk::questExpired)
    uint16                      trustZone{};       // the zone it was in then
    uint8                       trustRc{};            // last trustrc log state; a repeat of the same state is not logged
    uint8                       trustStopNation{ 0xFF }; // mission last stopped so this bot could learn a trust
    uint8                       trustStopMission{ 0xFF };
    timer::time_point           trustStopAt{};
    uint8                       trustTalks{};
    uint8                       trustRouteFails{}; // route failures on this trust walk. 3 gives up and does not grant
    timer::time_point           trustPriceAt{};    // last cold on-foot price. A new zone waits 10 min unless it is already cached
    uint16                      trustFarZone{ 0xFFFF }; // zone the "too far" line named. Another zone logs again
    timer::time_point           trustWait{};
    uint16                      trustList[5]{};
    uint8                       trustListN{};
    uint8                       trustListAt{};
    uint16                      trustFact{ 0xFFFF };
    bool                        trustTried{};
    bool                        trustRelease{};
    bool                        trustSaid{};
    // TRUST_UNLOCK monthly ciphers. The granted month itself is the char var "[bots]cipherMonth".
    std::int32_t                cipherMonthSeen{};    // month this login already settled; 0 not yet
    timer::time_point           cipherCheckAt{};      // next cheap look (month, held cipher). Not every tick
    uint16                      cipherItem{};         // cipher being traded; 0 none
    uint16                      cipherSpellId{};      // the spell it teaches
    uint8                       cipherFails{};        // failed trades this attempt. 3 drop it for 24 h
    timer::time_point           cipherSince{};        // attempt start (trustwalk::kCipherWalkMin)
    timer::time_point           cipherWait{};         // next trade send / route retry
    timer::time_point           cipherSent{};         // last trade sent; no cutscene by +10 s is a failure
    std::map<uint16, timer::time_point> cipherDropUntil; // per cipher: no attempt before this
    GoalKind                    goalKind{ GoalKind::None };
    uint8                       goalJob{};       // level or unlock job the current goal names
    uint8                       goalAt{ 0xFF };  // index in goals. 0xFF when there is no current goal
    uint8                       goalLoggedAt{ 0xFF };
    uint8                       goalSeenAt{ 0xFE }; // last index the goal-change line named. 0xFE has not been named
    uint8                       goalStyle{ 1 };  // play_style 0 casual, 1 regular, 2 hardcore. NULL reads as regular
    uint8                       goalAppetite{ 2 }; // 0 none, 1 some (1-1 through 1-3), 2 all
    position_t                  home{};          // where it logged in, for idle wandering
    bool                        citizen{};       // townsfolk: one city, no parties, hunts, or camps
    uint8                       cohort{};        // key_bot column: 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia, 4 Harem. Kept when that switch is off
    bool                        keyBot{};        // Keystone group (cohort 1). Ignored while KEY_BOTS is off
    bool                        jpBot{};         // Yamato group (cohort 2). Ignored while JP_BOTS is off
    bool                        windyBot{};      // Famiglia (cohort 3). Ignored while WINDY_BOTS is off
    bool                        haremBot{};      // Vanadiel's Harem (cohort 4). Ignored while HAREM is off
    bool                        keyDeclineNoted{}; // an alliance decline for not being a key bot is already logged this login
    timer::time_point           nextWander{};
    bool                        strollWait{};    // a town stroll was chosen; a budget defer retries it without another sit or emote roll
    position_t                  leaderLast{};    // leader position last tick, to tell when they stop
    bool                        seeking{};        // the /sea seeking-party flag is on
    bool                        seekingApplied{}; // this login has sent that flag since the character was loaded
    std::vector<Heard>          heard;           // chat received this tick, for bot_chat.cpp
    position_t                  settledAt{};     // where it was last put on the ground
    std::vector<std::string>    invites;         // people to invite, one per tick: players who asked, or bots it's grouping with
    // S415 R26: /prcmd join requests that came in while this leader held its invites (zoning, or within 3 s of a zone-in):
    // asker char id and when it asked. Replayed one per tick through the join-request handling once the hold ends.
    // Cleared when the asker stops, when this bot leaves or stops leading, and when the party is gone.
    std::vector<std::pair<uint32, timer::time_point>> heldJoins;
    uint32 heldJoinParty{}; // party id at the last held-join look; 0 when that look was solo
    bool   heldJoinLed{};   // leading at that look
    std::vector<std::string>    pearlFor;        // players who asked it for a linkpearl
    uint32                      entranceId{};    // the battlefield entrance the leader last opened, to follow them in by
    uint16                      entranceTargid{};
    uint8                       entryTries{};    // entrance clicks since the leader went in; a full battlefield stops it
    bool                        entryAnswered{}; // the entry menu has its choice; next the event is ended
    timer::time_point           leaderMovedAt{};
    std::optional<Order>        order;           // a request from chat being carried out
    std::deque<Order>           queued;          // more requests from the same line, one after another
    bool                        stay{};          // asked to stay put: fights, but doesn't follow
    bool                        restNow{};       // asked to rest
    bool                        restNoted{};     // the "rests" line for this sit was logged; cleared when they stand
    bool                        fightRest{};     // this sit is the in-fight one: stay down until REST_FIGHT_STAND_PCT, not until full
    uint32                      holdTarget{};    // asked to stop attacking this monster
    uint32                      focusTarget{};   // asked to attack this monster
    uint32                      orderedFocus{};  // the monster a player's Attack order named (the order itself is cleared at once)
    uint32                      helpMob{};       // mob this bot answered a call for help on; 0 when it is not helping
    uint16                      helpTargid{};    // that mob's index, so the next tick can resolve it
    uint32                      helpCaller{};    // the real player who called; kept through the pass window
    timer::time_point           helpLootUntil{}; // pass that kill's drops until this, then lot again
    uint32                      followId{};      // told to follow this party member instead of the leader
    uint32                      assistId{};      // told to fight this party member's target instead of the leader's
    timer::time_point           foughtAt{};      // last tick it was in a fight
    timer::time_point           playerGoneAt{};  // when its party last had no real player in it
    timer::time_point           playerWithAt{};  // when it joined a party that has a real player; no AFK lines for 10 minutes
    timer::time_point           allianceTrustsAt{}; // alliance invite: first tick trusts were asked to leave; unset when none are out
    bool                        eventHold{};        // homepointed in Sky, Sea, or Dynamis; do not travel back into an event zone whose switch is on until the follow target shares this zone
    uint16                      eventFollowZone{};  // event zone already logged for this entry
    uint16                      eventWaitZone{};    // event zone already logged as a wait (that switch off)
    uint32                      eventNotedMob{};    // mob already logged as an engage
    uint16                      dynamisEntered{};   // Dynamis zone already logged for this visit
    uint16                      dynamisNoGlass{};   // Dynamis zone already logged as a wait with no hourglass
    uint32                      dynamisLeft{};      // time-extension or mega-boss mob already logged as a backoff
    std::optional<HourglassTrip> hourglass;       // empty when this bot is not on the vial or the purchase
    timer::time_point           hourglassNext{};  // next eligibility check, or the end of a failure cooldown
    std::optional<BagTrip>      bag;              // empty when this bot is not walking to Bluffnix
    timer::time_point           bagNext{};        // next Gobbiebag check, or the end of a failure cooldown
    uint16                      bagSeek{};        // turn-in the player-item trip is after. 0 means none
    uint16                      bagNotedItem{};   // the wait line already logged
    timer::time_point           bagNotedAt{};
    std::optional<MissionTrip>  mission;          // empty when this bot is not walking a nation mission
    bool                        beadeauxLogged{}; // the Beadeaux start line has been printed for this character
    uint8                       jobWant{};       // the locked job this bot is earning by its quest
    uint8                       jobNoted{};      // the locked job already logged as having no quest, or as blocked
    timer::time_point           jobNext{};       // no new unlock check before this
    uint8                       jobDoor{};       // access chain already logged: 1 ToAU, 2 WotG, 4 SoA
    uint8                       subjobQuest{};   // SUBJOB_QUEST: 1 The Old Lady, 2 Elder Memories, while this character is on it
    bool                        subjobStarted{}; // the starts line has been printed
    bool                        subjobNoted{};   // the unlock line has been printed
    timer::time_point           subjobNext{};    // no new subjob check before this
    uint16                      subjobItem{};    // the step's item while a subjob row is current. 0 on the accept
    uint16                      subjobYieldItem{}; // SUBJOB_LEVEL_FIRST: item this bot is leveling for. 0 when it is not
    uint32                      subjobAskPlayer{}; // SUBJOB_ASK_HELP: the real player this step asked. 0 when none
    std::string                 subjobAskName;     // that player's name, so a tell still matches while they zone
    std::string                 subjobAskHeard;    // their latest tell, kept until pollSubjobAsk reads it
    timer::time_point           subjobAskUntil{};  // no reply by then, and the bot levels
    uint16                      subjobAskedItem{}; // this step was already asked. One ask per step
    bool                        subjobAskYes{};    // they agreed; waiting for the party
    bool                        subjobAskInvited{};
    bool                        subjobHelp{};      // they joined. The solo refusal does not apply
    uint8                       subjobPackWaits{}; // linking-pack waits already logged. Two, then ask or level
    bool                        subhelpHand{};     // in a helper party. Cleared when that job ends. Not an agreed ask
    timer::time_point           subjobHelpGoneAt{}; // helper left the member list; kPlayerGoneGrace, then "left"
    uint8                       errandGateLevel{}; // main level when the death guard fired. 0: no hold
    uint8                       errandGateKind{ 0xFF }; // which errand clock that hold owns (noteErrandDeath's kind)
    timer::time_point           errandGateUntil{}; // the clock value this hold wrote; cleared only when it still matches
    timer::time_point           errandGateArmed{}; // when this hold started. It lifts 24 h later, level and party aside
    timer::time_point           afNext{};        // no new artifact check before this, or the 5/10/20/40 backoff
    uint8                       afJob{};         // the job whose start line was printed. 0 after the complete line
    uint8                       afHoldJob{};     // the job afNext is waiting on. A different main job does not wait
    uint8                       afParkJob{};     // Grok merge fix round (agy #12): another job's wait, kept while afNext serves this one
    timer::time_point           afParkUntil{};   // that parked wait's end
    bool                        afLadder{};      // the live clock is a 5/10/20/40 ladder wait. An hour or a death guard is not
    bool                        afParkLadder{};  // the parked clock is a ladder wait
    timer::time_point           afDeathUntil{};  // quest death guard for afDeathJob. A gate opening does not clear it
    uint8                       afDeathJob{};    // the job that guard belongs to. 0: none
    bool                        afGrouped{};     // this bot took a group artifact step in a quest party. A broken party then leaves
    bool                        questGrouped{};  // this party took a gated nation step together. Stays set across a pause
    uint16                      questGroupFact{ 0xFFFF }; // that step. Cleared when the party or the fact no longer matches
    uint32                      questGroupParty{}; // party id the mark was taken in. A lead handover updates it; another party clears it
    uint8                       afGateNeed{};    // artifact QUEST_GROUPS gate. Separate from gateNeed, so a nation walk is not held
    uint16                      afGateFact{ 0xFFFF };
    timer::time_point           afGateSince{};
    timer::time_point           afGateLookAt{};
    uint8                       afFails{};       // failed attempts on this artifact step, capped at 4
    uint8                       afNote{};        // 1 real player, 2 party, 3 inventory full, 4 not free for errands. 0 once the walk resumes
    uint16                      afStep{ 0xFFFF }; // step already logged
    uint16                      afFailFact{};    // fact index the fail count belongs to
    uint8                       lbActive{};      // 1-10 while that limit break is the one being walked. 0 when none is
    uint8                       lbJob{};         // main job that break started on. A continued Maat trip uses this, not the job worn now
    uint8                       lbBlockLogged{}; // the break whose blocked line was printed for lbReason
    std::string                 lbReason;        // why the current break is waiting; the planner repeats it
    std::string                 lbStop;          // stopTrip's reason, when the trip was a limit break
    timer::time_point           lbBlockUntil{};  // the other card job levels until this
    uint32                      lbMob{};         // a seal mob already chosen; 0 when the break is not hunting one
    uint16                      lbMobItem{};     // the item that mob was chosen for; a different item does not reuse it
    timer::time_point           lbMobAt{};       // when that mob was chosen
    timer::time_point           lbDoorAt{};      // Beyond Infinity: when this bot started waiting at the Horlais door
    timer::time_point           lbFollowUntil{}; // a follow to that door gave up. Not lbBlockUntil: this bot may be on another break
    uint8                       lbMeritJob{};    // job the merits wait belongs to. Camping applies only for that break and job
    mutable uint8               cardJob{};       // bot_pool.card_job, 0 until read. The BST unlock reads this
    mutable bool                cardJobRead{};   // cardJobOf fills this from a const caller (craft, a vendor sell)
    uint32                      bstCharm{};      // mob a Charm was just sent at
    int                         bstChance{};     // that attempt's chance, for the log once the result is known
    uint8                       bstRefuse{};     // server refused before the roll: 1 far, 2 sight, 3 claimed, 4 has pet, 5 someone's pet, 6 recast, 7 unable
    timer::time_point           bstCharmAt{};
    uint8                       bstFails{};      // charms in a row that did not stick
    timer::time_point           bstJugUntil{};   // Call Beast until this, after charm stays unsafe
    timer::time_point           bstAskedUntil{}; // a real player asked this beastmaster to charm
    uint16                      bstZone{};       // zone already logged as a BST solo
    uint16                      bstAmmo{};       // ammo worn before Reward swapped in pet food; equipped back after
    bool                        bstFoodOn{};     // pet food was equipped for Reward; the jug goes back on after
    uint8                       bstCharmHold{};  // wearOwned skips this many passes so a charm piece stays on for the attempt
    timer::time_point           missionNext{};    // next eligibility check when no trip is active
    timer::time_point           missionFailUntil{}; // MISSION_TURNIN_FIRST: the end of a stopped nation trip's backoff; a start delay does not set it
    bool                        poolSpread{};    // this login already applied the pool errand start delay
    bool                        cohortGrace{};   // this login already waited one party pass before a nation trip
    uint8                       poolMission{ 255 }; // last mission id this pool bot logged; 255 has not been logged
    uint8                       poolMissionNation{ 255 }; // nation that id belongs to. 0 San d'Oria, 1 Bastok, 2 Windurst
    uint8                       missionFails{};   // failures of missionFailFact: wait 5, 10, 20, then 40 minutes
    uint8                       missionFailNation{ 0xFF };
    uint8                       missionFailStep{ 0xFF };
    uint16                      missionFailFact{ 0xFFFF };
    bool                        zoneLoopDrop{};   // second loop in 30 minutes, no real player; think drops party, recruiter, and camp
    timer::time_point           zoneAvoidUntil{}; // do not pick zoneAvoidId or zoneAvoidCamp again until this
    uint32                      zoneAvoidId{};    // party leader or recruiter the loop was chasing
    xi::ZoneId                  zoneAvoidCamp{};  // camp zone the loop was heading to
    uint16                      bcnmLossId{};     // battlefield id the loss window belongs to
    uint8                       bcnmLosses{};     // losses of that battlefield inside the hour, including the first
    timer::time_point           bcnmLossAt{};     // the first of those losses; two retries, then not until an hour later
    timer::time_point           bcnmRestUntil{};  // camp until this after a loss
    uint16                      rankSeenHave{ 0xFFFF }; // last logged rank points; 0xFFFF has not been logged
    uint16                      rankSeenNeed{ 0xFFFF };
    bool                        rankHold{};       // inventory has crystals this bot can still donate
    bool                        rankSignet{};     // this login has asked the home guard for Signet
    timer::time_point           hourglassSaveAt{}; // last "saving for hourglass" log
    timer::time_point           leaderAwayAt{};  // party leader not on this map since; leave after a wait
    timer::time_point           leaderReachAt{}; // first real failure to reach a pool leader; leave after kLeaderAway
    timer::time_point           leaderHopUntil{}; // hop-deny expiry for that pair; the member leaves when this passes
    timer::time_point           arrivedAt{};     // logged in from a handoff; the cap waits before dropping them
    timer::time_point           nextChatter{};   // when it may next start a conversation
    timer::time_point           nextHunt{};      // when a bot on its own next looks for something to fight
    timer::time_point           preyDrySince{};  // solo under SOLO_BELOW: nothing in hunt range since this; unset starts the clock
    timer::time_point           nextPreyMove{};  // solo under SOLO_BELOW: earliest time it may head to another spot
    std::optional<Place>        preySpot{};      // that spot, until it arrives
    bool                        sitting{};       // /sit in town
    uint16                      ammoId{};        // ammunition its gear plan picked, restocked when it runs out
    bool                        bareRanged{};    // PLAYER_ITEMS: the ranged weapon must not need ammunition
    std::vector<uint16>         skipIds;         // PLAYER_ITEMS: pieces the plan must not choose, no player source
    timer::time_point           nextWant{};      // PLAYER_ITEMS: the next want-list check
    uint16                      wantItem{};      // PLAYER_ITEMS: the item the current trip is after
    uint32                      wantRecipe{};    // PLAYER_ITEMS: the synth to run once its materials are held
    uint16                      wantTool{};      // PLAYER_ITEMS: a gathering tool to buy instead of granting
    uint16                      freeTool{};      // S415 R51b: a gathering tool restock adds once (gil short or no vendor), then 0. R51c: the 6-h stamp is per charId (gFreeTools, bot_ai.cpp)
    timer::time_point           gatherIntentUntil{}; // S415 R51d GATHER_INTENT: a tool was queued or is being bought; the next pick gathers
    timer::time_point           gatherIntentArmed{}; // S415 R51e: when a vendor-trip intent was last armed (one per kGatherIntentFor)
    uint16                      wantNoted[kWantNoted]{}; // items already logged as having no source
    timer::time_point           wantNotedAt[kWantNoted]{};
    uint8                       prevFightJob{};  // main job before the last change, so a bot with no weapon can go back
    bool                        armGear{};       // PLAYER_ITEMS: buy a weapon and cheap armour before leaving town
    bool                        armourTried{};   // that cheap-armour pass already ran for this change
    bool                        gearRevert{};    // a weapon fallback may change job inside the usual wait
    bool                        weaponFellBack{}; // already tried the previous job, or MNK or PUP, for this gap
    timer::time_point           weaponNotedAt{}; // the hourly "has no weapon" line
    timer::time_point           weaponJoinBy{};  // a real player's invite is taken at this time even with no weapon
    uint32                      weaponJoinFrom{}; // whose invite that deadline belongs to; a new inviter starts it over
    timer::time_point           weaponTryAt{};   // don't ask a vendor for a weapon again before this
    bool                        wearCheck{};     // PLAYER_ITEMS: equip the best piece already in the bags
    timer::time_point           wearAt{};        // fight or party: within a second, charId spreads it. Cleared while busy. A calm prepare wears now
    uint16                      wearNoted[kWearNoted]{}; // equips that did not land, skipped until wearNotedAt
    timer::time_point           wearNotedAt[kWearNoted]{};
    uint8                       wearNotedJob{};  // main job those notes belong to
    uint16                      wearNotedMain{}; // main-hand item those notes belong to. A job or weapon change tries again
    bool                        wasInParty{};    // last tick this bot had a party; leaving one re-checks gear
    bool                        wasEngaged{};    // last tick this bot was fighting; a free bot re-checks gear
    PaidCharge                  paid[kPaidCharges]{}; // recent shop buys a zone reload may still undo
    uint8                       paidN{};
    uint16                      learnSpell{};    // NATURAL_MAGIC: the spell the scroll just used should teach
    uint16                      learnItem{};     // that scroll. Read when the spell lands (drop a farm of it) and when the use is refused
    timer::time_point           learnSent{};     // when the use was sent, or the next time a read may be tried after the bot could not act
    uint16                      scrollOwedItem{}; // a core scroll just bought. Read it before the next hunt
    timer::time_point           scrollOwedUntil{}; // that read is retried until this, instead of a five-minute skip
    uint32                      scrollOwedNpc{}; // the vendor that sold it. readScroll may close only that NPC's menu
    uint16                      scrollSkip[kScrollSkip]{}; // a scroll the server refused to read, ignored until scrollSkipAt
    timer::time_point           scrollSkipAt[kScrollSkip]{};
    uint16                      scrollNoted{};   // spell already logged as a scroll want
    timer::time_point           scrollNotedAt{};
    bool                        blueMagicNoted{}; // the blue-magic wait line has been logged for this job
    uint16                      blueSpell{};      // the spell this hunt is for. 0 when the bot is not hunting one
    uint16                      blueSkill{};      // that spell's mob skill, so a live mob can be recognised
    uint16                      blueFamily{};     // family the hunt is standing on
    uint16                      blueNoted{};      // spell already logged as a blue want
    uint16                      blueNotedZone{};
    uint16                      blueNotedFamily{};
    uint8                       blueSetLevel{};   // main level the set was last planned at. 0 plans again
    bool                        blueDirty{};      // a blue spell was just learned; the set is planned again
    bool                        blueSeeded{};     // spells already known were recorded, so they are not logged as learns
    timer::time_point           blueCheck{};      // next look at which blue spells are known
    timer::time_point           blueRest{};       // after a blue hunt stops without learning, no new one before this
    timer::time_point           bluePlanAt{};     // party camp look, and the retry when activities are off
    std::array<uint64_t, 16>    blueKnown{};      // spell ids already known. 1024 bits
    uint8                       emoteBack{};     // an emote to answer a player's with, once emoteAt comes
    uint32                      emoteTo{};
    timer::time_point           emoteAt{};
    bool                        emotePolite{};   // INTERACTIONS: same emote back, once per player per 5 minutes
    std::map<uint64, timer::time_point> attempts; // per action and target, the earliest retry
    std::optional<NukeWatch>    nukeWatch;       // the last nuke, until the enmity it added is known
    std::deque<float>           nukeRatios;      // enmity added over estimated, for the last few nukes
    xi::Spell                     songWalk{};      // the song a bard is walking over to sing, and since when
    timer::time_point           songWalkSince{};
    timer::time_point           songWalkUntil{}; // while walking to sing, it isn't held at casting distance
    Directives                  directives;      // what the party told it to keep doing or stop doing
    bool                        directed{};      // carrying out one of them: what it was told to stop doesn't apply
    timer::time_point           sessionEnds{};   // log out after this, once the bot is free; unset means no session limit
    std::deque<DiaryLine>       diary;           // oldest first, capped at 8; the bot_pool.diary column
    std::optional<Gather>       gather;          // a HELM trip; empty when not gathering
    timer::time_point           nextGather{};    // no new trip before this
    std::optional<FishTrip>     fishing;         // a fishing trip; empty when not fishing
    timer::time_point           nextFish{};      // no new trip before this
    std::optional<CraftTrip>    crafting;        // a crafting trip; empty when not crafting
    timer::time_point           nextCraft{};     // no new trip before this
    std::optional<ShopTrip>     shop;            // buying supplies or selling loot; empty when not shopping
    bool                        shopGilNoted{};  // "no gil" has already been logged for this bot
    timer::time_point           earlyBuyAt{};    // SMALL_PURSE: do not ask for the early buy again before this
    uint32                      coreFund{};      // gil earmarked for coreFundItem. That scroll's buy may spend down to the floor
    uint16                      coreFundItem{};  // the scroll the gil was raised for. Cleared when that spell is known, no longer castable, no longer wanted, or after 30 minutes. A different cheaper pick does not
    uint8                       coreFundJob{};   // main job when the fund was raised. A job change clears it
    uint8                       coreFundLevel{}; // main level when the fund was raised. A level change clears it
    bool                        coreFundWatch{}; // the next shop trip must buy coreFundItem. Ending without that buy clears the fund
    timer::time_point           coreFundAt{};    // when the earmark was set. It does not outlive 30 minutes
    bool                        scrollHold{};    // cheap armour waits: a small-purse scroll is still the buy
    uint8                       scrollHoldJob{};
    uint8                       scrollHoldLevel{};
    timer::time_point           scrollHoldUntil{}; // that answer, cached so the spell table is not scanned every tick
    bool                        coreReadWait{};    // a core scroll is in the bag and still owed. Cached with the job, level, and bag
    uint8                       coreReadJob{};
    uint8                       coreReadLevel{};
    uint32                      coreReadStamp{};   // unlearned scrolls in the bag when coreReadWait was cached
    timer::time_point           coreReadUntil{};
    timer::time_point           coreShelfUntil{};  // party core trip found nothing owed, or no open counter. Not earlyBuyAt
    uint16                      coreSpellId{};   // owed core spell (a price and a zone, or unread in the bag). 0 is none, including an unshelved scroll
    uint8                       coreSpellJob{};
    uint8                       coreSpellLevel{};
    timer::time_point           coreSpellUntil{};
    bool                        shopNoSell{};    // the last sell could not free the bag; the purge may run
    timer::time_point           shopSellAfter{}; // a trip that would free too little waits until this
    uint64                      shopSellSeen{};  // bag fingerprint at the last "not worth it" scan (bot_shop sellFingerprint)
    timer::time_point           shopSellScan{};  // when that scan ran; unset once a scan says worth it or the bag has room
    timer::time_point           shopCrossAfter{}; // a cross-zone sell cancelled while a field spot or starter trip is set
    uint16                      wageItem{};      // next core scroll or bronze piece the wage is saving for. 0 is none
    uint32                      wagePrice{};
    uint32                      wageGil{};       // purse when wageItem was cached. A gil change recomputes
    uint8                       wageJob{};       // main job then. A job change recomputes
    uint8                       wageLevel{};     // main level then. A level change recomputes
    bool                        wageAfford{};    // the purse can already pay wagePrice
    timer::time_point           wageUntil{};     // that answer, cached so the shop table is not walked every tick. Cleared when the earmark is
    timer::time_point           wageReadyUntil{}; // a full bag already passed wageSellReady. The vendor walk waits out one stagger
    timer::time_point           wageAttemptAt{};  // when that ready answer asked the wage to start. One window, then one window of the ordinary sell, then it resets
    sellloot::CraftPlans        craftPlans{};    // SELL_LOOT: the synths it is collecting for. Their ingredients are not sold
    timer::time_point           bazaarClaimUntil{}; // SELL_LOOT: goods wait for a bazaar sit until this
    timer::time_point           goalRestUntil{}; // HEALER_SPELL_GOALS: a walk to Cure II failed; nothing waits for it until this
    timer::time_point           sleepRestUntil{}; // SPELL_FUND_KEEP: a walk to Sleep failed; not tried again before this
    timer::time_point           goalCounterUntil{}; // whether a counter sells it, cached a minute for this zone and party
    bool                        goalCounter{};
    uint16                      goalZone{};
    bool                        goalParty{};
    uint32                      lootHeld{};      // HEALER_LOOT_FIRST: what its loot sells for, as of lootHeldAt
    uint64                      lootHeldBag{};   // the bag then
    timer::time_point           lootHeldAt{};
    timer::time_point           lootRetryAt{};  // SELL_LOOT: a full-bag sale that failed is not tried again before this
    timer::time_point           lootSellAt{};   // SELL_LOOT: no look at the bag before this
    timer::time_point           brokeUntil{};   // SELL_LOOT: a purchase failed for lack of gil; until then a sell may leave the zone
    timer::time_point           wageSellHoldUntil{}; // a GIL_WAGE sell that earned nothing. Sells wait. A buy does not. A not-worth or worth scan does not clear it
    std::optional<BazaarTrip>   bazaar;          // a Jeuno sit, or a town-life sit; empty when not on one
    bool                        townBazaar{};    // this sit is a town-life mood, not the Jeuno trip
    bool                        bazaarOffer{};   // the last fish, craft, or gather trip left something a bazaar can list
    bool                        bazaarRicher{};  // that output prices above what an NPC pays
    bool                        bazaarSat{};     // this stock already had a timed sit; the picker may choose another, the bag will not force one
    uint8                       bazaarKind{};    // 1 Port Jeuno (fish), 2 Upper Jeuno (craft), 3 Upper Jeuno (gather), 4 Lower Jeuno (farm)
    timer::time_point           bazaarRest{};    // after a timed sit, do not open another one before this
    std::map<uint16, uint32>    bazaarQuote;     // item -> price before a same-zone undercut, filled once per offer
    std::optional<AuctionTrip>  auction;         // an auction-house visit; empty when not on one
    timer::time_point           ahRest{};        // no new auction trip before this
    bool                        ahFeeNoted{};    // "fee" has already been logged for this bot
    bool                        ahZoneNoted{};   // "zone" has already been logged for this bot
    uint16                      ahMissGear{};    // this piece was bid and missed; prepare grants it. 0 means no miss
    bool                        ahAmmoMiss{};    // the ammo bid missed; restock grants a stack
    timer::time_point           ahGearBy{};      // grant the held piece after this if no bid has landed
    timer::time_point           ahAmmoBy{};      // grant ammo after this if no bid has landed
    std::string                 tripReason;      // why the fish or craft trip last stopped; the activity log uses the same words
    Activity                    activity{};      // the free-bot activity, kept until it ends
    timer::time_point           activityUntil{}; // solo, farm, and seeking end by this time
    bool                        farmClockPending{}; // subjob runner: the farm clock starts on arrival in the farm zone
    timer::time_point           nextActivity{};  // no new pick before this; unset until the first stagger
    timer::time_point           activityMove{};  // solo and farm: earliest walk to another spot
    std::optional<Place>        activitySpot{};  // where the current activity is going
    uint16                      activityCamp{ 0xFFFF }; // kCamps index while soloing a table camp; 0xFFFF otherwise
    uint16                      presenceZone{};  // ZONE_PRESENCE fill. 0 unless that switch sent this bot. Cleared when the activity stops
    bool                        presenceParty{}; // on arrival in presenceZone, seed a bot party if one is still wanted
    uint16                      presenceHoldZone{};  // S415 R1: the zone the last ZONE_PRESENCE send aimed at. Kept after the solo ends
    timer::time_point           presenceHoldUntil{}; // ...arrival + presence::kStayMinutes. Zero until the fill reaches that zone
    uint32                      campSpotId{ 0 };        // camps::Spot this solo is standing; 0 keeps the old wander
    uint32                      campSpotNext{ 0 };      // the next spot, claimed only once the bot is standing on it
    uint32                      campSpotLogged{ 0 };    // that id, once the arrival line has been logged
    uint16                      wantedItem{};    // a material to farm. While CRAFT_SUPPLY is off, a failed craft stores its cheapest gap here. A farm or AH plan sets it. 0 picks one
    Supply                      supply{};        // CRAFT_SUPPLY. Not read or written while that switch is off
    uint16                      farmItem{};      // the item this farm is collecting
    uint16                      farmApproachItem{}; // FARM_WALK_FIX. Entry line of the farm walk. Not a ban. Cleared when a new walk starts.
    uint16                      farmApproachZone{};
    uint32                      farmApproachLine{};
    uint32                      farmStallLine{}; // FARM_WALK_FIX: the line a farm walk stalled on ("no progress"), banned when the farm stops
    uint8                       farmGoal{};      // stop the farm once the bot holds this many (6-12)
    bool                        woundsFarm{};    // this session's Chocobo's Wounds grass hunt. A craft farm of 534 does not set it.
    bool                        egFarm{};        // claimed by an endgame farm party. EG_FARM off never sets this
    bool                        egSit{};         // walking to or sitting the Lower Jeuno row for that party
    xi::ZoneId                  joinedFrom{};    // zone it accepted a party invite in, for the join log
    uint32                      notedParty{};    // party id already logged as a join; 0 when it has no party
    uint32                      doorWait{};      // npc id of a door this walk clicked and is waiting on; 0 when it is not
    uint16                      doorWaitTarg{};  // that door's targid
    timer::time_point           doorWaitFrom{};  // when the trigger packet went out

    auto entity() const -> CCharEntity*;
};

// One prepare per real change. The same why and key do not ask again: "weapon" stays until the
// main hand is ready, and every other reason stays until prepare runs. A weapon ask keeps the
// reason it replaced, so that job, shop, or auction prepare still runs.
inline void askRegear(Bot& bot, const char* why, const uint16 key = 0)
{
    if (why == nullptr)
    {
        return;
    }
    if (bot.regearWhy != nullptr && bot.regearKey == key && std::string_view(bot.regearWhy) == why)
    {
        return;
    }
    if (std::string_view(why) == "weapon" && bot.regearWhy != nullptr && std::string_view(bot.regearWhy) != "weapon")
    {
        bot.regearHeld    = bot.regearWhy;
        bot.regearHeldKey = bot.regearKey;
    }
    bot.regear    = true;
    bot.regearWhy = why;
    bot.regearKey = key;
}

// The owned weapon is on, so the next time it is not is a new ask. A reason the weapon ask
// replaced is still pending, and that prepare is not cancelled.
inline void clearWeaponRegear(Bot& bot)
{
    if (bot.regearWhy == nullptr || std::string_view(bot.regearWhy) != "weapon")
    {
        return;
    }
    bot.regearWhy     = bot.regearHeld;
    bot.regearKey     = bot.regearHeldKey;
    bot.regearHeld    = nullptr;
    bot.regearHeldKey = 0;
    bot.regear        = bot.regearWhy != nullptr;
}

// Crane Fly in Meriphataud Mountains. very_common (24%). The wounds feeds trade one clump each.
constexpr uint16 kGausebitWildgrass = 534;

// Hourglass, a gobbiebag, a job or nation trip. A cohort party waits these out; they used to block the invite.
// The wounds grass farm clears its trip so it can zone. The marker is that same errand. A craft farm of 534 is not.
inline auto cohortErrand(const Bot& bot) -> bool
{
    // QUEST_TRUSTS: the trust walk replaces a dropped mission and is the same errand. Without it cohortMeetFirst
    // turned true the moment the mission dropped, and the walk and the cohort home walk took turns (41.5.59).
    return bot.mission || bot.hourglass || bot.bag || bot.bagSeek != 0 || bot.woundsFarm || (questTrustsOn() && bot.trustQuest != 0);
}

// Keystone, Yamato, or Famiglia, and only while that group's switch is on.
inline auto endgameBot(const Bot& bot) -> bool
{
    return (keyBotsOn() && bot.keyBot) || (jpBotsOn() && bot.jpBot) || (windyBotsOn() && bot.windyBot);
}

// key_bot 0. A cohort row keeps its cohort when that switch is off, so it is not a pool bot.
inline auto poolBot(const Bot& bot) -> bool
{
    return bot.cohort == 0;
}

// S415 R52c (bot_harem.cpp): this Harem bot is on a Harem hunt, or due at one: its cohort's scheduled meet or run
// (EVENT_SCHEDULE) that it attends, or a party led by a Harem bot (hunts, king camps and the meet's party all run there).
auto haremHuntBusy(const Bot& bot) -> bool;

// S415 R52c HAREM_ERRANDS: a Harem bot that has the pool's errand runners (busy or not). Its goal ladder does not note
// "goal blocked" for them.
inline auto haremErrandCohort(const Bot& bot) -> bool
{
    return haremErrandsOn() && bot.haremBot && !bot.citizen;
}

// S415 R52c HAREM_ERRANDS: a Harem bot free for errands now (no hunt on or due for it). formParties treats its errand like
// a pool bot's (not seeded or invited into a Harem party while on it); a hunt makes it busy and the party takes it.
inline auto haremErrandFree(const Bot& bot) -> bool
{
    return haremErrandCohort(bot) && !haremHuntBusy(bot);
}

auto crafterBot(const Bot& bot) -> bool; // CRAFTER_BOTS on and this bot is a crafter. Declared here so errands can see it.
auto fillerBot(const Bot& bot) -> bool;   // FILLER_BOTS on and this bot is a filler. Declared here so errands can see it.

// A pool bot who may walk missions, job unlocks, and Gobbiebag. Citizens and crafters stay in town.
// S415 R52c HAREM_ERRANDS: a Harem bot too, while it is not on a Harem hunt.
inline auto poolErrandBot(const Bot& bot) -> bool
{
    return poolErrandsOn() && !bot.citizen && !crafterBot(bot) && !fillerBot(bot) && (poolBot(bot) || haremErrandFree(bot));
}

// The first errand this login waits, once. Later checks use the normal gap. False when there is nothing to wait.
inline auto poolStagger(Bot& bot, const timer::time_point tick) -> bool
{
    if (!poolErrandBot(bot) || bot.poolSpread)
    {
        return false;
    }
    bot.poolSpread = true;
    const auto wait = std::chrono::seconds(bot.charId % kPoolStartSpread);
    if (wait.count() == 0)
    {
        return false;
    }
    const auto until = tick + wait;
    if (bot.missionNext < until)
    {
        bot.missionNext = until;
    }
    if (bot.jobNext < until)
    {
        bot.jobNext = until;
    }
    if (bot.bagNext < until)
    {
        bot.bagNext = until;
    }
    return true;
}

// formParties: one invite, or one new party. A cohort login waits this long before a nation trip.
inline constexpr auto kGroupingInterval = std::chrono::seconds(4);

// The first nation check this login waits one party pass. formParties runs before think on that
// pass, so a session recruit row is open before the trip can be armed. Later checks use the normal gap.
inline auto cohortLoginGrace(Bot& bot, const timer::time_point tick) -> bool
{
    if (!endgameBot(bot) || bot.cohortGrace)
    {
        return false;
    }
    bot.cohortGrace = true;
    const auto until = tick + kGroupingInterval;
    if (bot.missionNext < until)
    {
        bot.missionNext = until;
    }
    return true;
}

// Who may walk an expansion unlock. Endgame bots, and a pool bot while POOL_ERRANDS is on.
// FRESH_START forces that switch.
inline auto exJobGate(const Bot& bot) -> bool
{
    return endgameBot(bot) || poolErrandBot(bot);
}

// Same as endgameBot (Keystone or JP while that switch is on). Kept for bot_hourglass.cpp.
inline auto isEndgameBot(const Bot& bot) -> bool
{
    return endgameBot(bot);
}

// A bot party filling to six, then the camp it left for. Keyed by the leader's character id.
// The band is centred on `center` (the leader's level when recruiting started).
struct PartyRecruit
{
    uint32            leaderId{};
    uint32            partyId{};
    uint8             center{};
    uint8             campAvg{}; // average level when the camp was picked; 0 until then
    xi::ZoneId        zone{};
    xi::ZoneId        meetTown{};  // where this band forms: the town
    xi::ZoneId        meetDoor{};  // and the camp entrance, when there is one
    xi::ZoneId        meetDoor2{}; // a second entrance for the same band (Crawlers' Nest and Garlaige)
    position_t        spot{};
    bool              atCamp{};
    bool              depart{}; // a player said to leave, or the average has outgrown the camp
    bool              farm{};   // an endgame farm party: formParties does not fill or disband it
    bool              onTrip{}; // opened while a trip was set. The camp hold still applies. clearTripMarks clears it
    timer::time_point since{};
    timer::time_point formingSince{}; // forming phase only. Not `since`. Empty unless the row is forming
    bool              formPick{};     // the forming clock asked startHeadOut for one camp pick
    bool              formTried{};    // that pick ran. Still forming on the next pass: disband
    timer::time_point nextInvite{};
    uint32            dryHolder{}; // leader id the party's bound-dry rows are stored under; 0 until one is noted
};

// Medicines every bot carries, restocked like ammunition.
constexpr uint16 kEchoDrops   = 4151;
constexpr uint16 kPrismPowder = 4164;
constexpr uint16 kSilentOil   = 4165;

// One stack of a HELM tool (sickle, hatchet, or pickaxe), given when a gathering trip starts and the bot has none.
constexpr int32 kGatherTools = 12;

// Bots rest below this HP. Sitting for MP is REST_MP_PCT. That line decides who kneels; a pull does not use it as the MP it waits on.
constexpr uint8 kRestHPP = 70;

// A new hunt starts at this HP. A spell-less mage (HP is its only bar) uses kRestHPP instead: it hunts down
// to that line and rests under it, and under it an unengaged hunt focus is dropped.
constexpr uint8 kHuntHPP = 80;

// A member this hurt is an emergency cure. A healer who is not the one the party leans on stands for it.
constexpr uint8 kEmergencyHPP = 40;

// Lowercase, for matching names.
inline auto lowerCase(std::string text) -> std::string
{
    for (auto& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

// Any of the phrases as whole words in lower-case text: "pull" in "pull bats", not in "pulled".
inline auto saysPhrase(const std::string& text, const std::initializer_list<std::string_view> phrases) -> bool
{
    for (const auto phrase : phrases)
    {
        for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
        {
            const auto end = at + phrase.size();
            if ((at == 0 || !std::isalpha(static_cast<unsigned char>(text[at - 1]))) && (end >= text.size() || !std::isalpha(static_cast<unsigned char>(text[end]))))
            {
                return true;
            }
        }
    }
    return false;
}

// "don't follow me", "come on, seriously?", "not coming". A follow phrase in one of these is not an order.
inline auto followLineNegated(const std::string& text) -> bool
{
    return saysPhrase(text, { "don't", "dont", "do not", "stop", "not" });
}

// "where are you from" asks where someone is from. "where are you" is a place question (bot_chat answerPlace), not a follow.
inline auto whereAreYouFrom(const std::string& text) -> bool
{
    constexpr std::string_view phrase = "where are you";
    for (auto at = text.find(phrase); at != std::string::npos; at = text.find(phrase, at + 1))
    {
        const auto end = at + phrase.size();
        if ((at != 0 && std::isalpha(static_cast<unsigned char>(text[at - 1]))) ||
            (end < text.size() && std::isalpha(static_cast<unsigned char>(text[end]))))
        {
            continue;
        }
        auto i = end;
        while (i < text.size() && !std::isalpha(static_cast<unsigned char>(text[i])))
        {
            ++i;
        }
        if (text.compare(i, 4, "from") == 0 && (i + 4 >= text.size() || !std::isalpha(static_cast<unsigned char>(text[i + 4]))))
        {
            return true;
        }
    }
    return false;
}

// One row this process still has to log out and hand to the map that runs `zone`.
struct Handoff
{
    uint32     charId{};
    xi::ZoneId zone{};
    position_t pos{};
};

// A bot whose handoff zone is one this process runs. `fromPort` is the map that sent them.
struct Arrival
{
    uint32      charId{};
    uint32      accId{};
    std::string name;
    uint8       job{};
    uint8       level{};
    xi::ZoneId  zone{};
    uint16      fromPort{};
};

// What prepareSplit decided. `port` is this process's zone port (the log line). `split` is false on one map.
struct MapSplit
{
    bool   split{};
    uint16 port{};
    uint32 zones{};
    uint32 botZones{}; // local zones that currently have a pool bot saved in them
    uint32 processes{};
};

// bot_pool.cpp
void ensureSchema();
auto loadPool() -> std::vector<PoolEntry>;
auto prepareSplit() -> MapSplit;                 // call once at startup, before clearStaleState
void clearStaleState(uint16 port, bool split);   // split: only this port's sessions, parties and claims
auto splitMode() -> bool;
auto mapPort() -> uint16;
auto zoneLocal(xi::ZoneId zone) -> bool;         // true for every zone when this process is not split
auto zonePort(xi::ZoneId zone) -> uint16;        // zone_settings.zoneport, 0 when the zone is unknown
void noteEmptyHold(bool holding);                // KEEP_ONLINE, a real player was seen, and LOGOUT_GRACE has since passed
auto localOnlineCap() -> uint32;                 // pool cap: a non-zero MAP_CAP, else MAX_ONLINE (or EMPTY_MAX_ONLINE while noteEmptyHold) or the zone share
auto writtenMapCap() -> uint32;                  // split: MAP_CAP_<zoneport> if set, else MAP_CAP. One map: MAP_CAP only. 0 keeps today's rule
auto mapCensusOn() -> bool;                      // hourly map-cap line: split, or a non-zero written cap
void noteMapBeat();                              // split: stamp this port. A port that stops is treated as down
void warnUnknownHome(uint8 id, const std::string& name); // once: HOME is not a city name; the default is used
void warnNoCohortCity(uint8 id);                 // once: no city for this cohort
auto cohortFallbackHost(uint8 id) -> bool;       // meeting zone is on no live map; true on the lowest live port that serves the city
auto cohortSessionCount(uint8 cohort) -> std::optional<uint32>; // sessions for that key_bot on other live maps; empty if no count has succeeded
auto homeZone(uint32 charId) -> xi::ZoneId;      // bot_pool.zone
auto charZone(uint32 charId) -> xi::ZoneId;      // chars.pos_zone
auto claimBot(uint32 charId) -> bool;            // owner_port, only when nobody (or we) hold it and no handoff is open
void releaseBot(uint32 charId);                  // owner_port back to 0; no-op when not split
auto noteHandoff(uint32 charId, xi::ZoneId zone, uint16 toPort) -> bool;
void queueHandoff(uint32 charId, xi::ZoneId zone, const position_t& pos);
// The zone pass may still hold this character: a warp or a zone change in the last two ticks, or a deferred logout.
auto zonePassHolds(uint32 charId) -> bool;
auto takeHandoffs() -> std::vector<Handoff>;
void expireHandoffs();                           // 60s with nobody picking the row up: session deleted, back to the pool
auto listArrivals() -> std::vector<Arrival>;
auto claimArrival(uint32 charId, xi::ZoneId zone) -> bool;
auto countRealPlayers() -> uint32;
void registerPoolChar(uint32 charId);
auto isPoolChar(uint32 charId) -> bool;
void registerKeyChar(uint32 charId);
auto isKeyChar(uint32 charId) -> bool;
void registerJpChar(uint32 charId);
auto isJpChar(uint32 charId) -> bool;
void registerWindyChar(uint32 charId);
auto isWindyChar(uint32 charId) -> bool;
void registerHaremChar(uint32 charId);
auto isHaremChar(uint32 charId) -> bool;
void flagKeyBots(std::vector<PoolEntry>& pool); // KEY_BOTS: flag rows up to KEY_BOTS_POOL. Never clears a flag
void flagHarem(std::vector<PoolEntry>& pool);   // HAREM: flag women who can hunt, up to HAREM_SIZE. Never clears a flag

// bot_sage.cpp (SAGE_BOTS). Sages are pool rows (key_bot 0) with bot_pool.sage = 1.
void flagSages(std::vector<PoolEntry>& pool);    // reads the flags, then fills up to SAGE_BOTS_ONLINE from level-75 helper cards
void registerSageChar(uint32 charId);
auto isSageChar(uint32 charId) -> bool;          // flagged this start; true even while SAGE_BOTS is off
auto sageBot(const Bot& bot) -> bool;            // SAGE_BOTS on and this bot is a Sage
auto sageCity(xi::ZoneId zone) -> bool;          // one of the Sage login cities
void noteShellLeaders(const std::vector<PoolEntry>& pool); // each endgame shell's leader, who also wears the players' shell
auto shellLeader(uint32 charId) -> bool;
auto shellLeaderName(uint8 group) -> std::string; // 1 Keystone, 2 Yamato, 3 Famiglia, 4 Harem; empty when none
auto sageFull(const Bot& bot) -> bool;           // a Sage at 75: a helper, kept out of pool parties and the party meet
auto sageLoginPlace(const std::vector<Bot>& online, uint8 level) -> std::optional<Place>; // a city no other Sage stands in; empty below 75
void noteSageChat(std::vector<Bot>& online, const std::set<std::string>& botNames); // linkshell, tells, and a hunt shout. Taken lines leave bot.heard

// One synth a crafter can run. Filled from synth_recipes (ResultName) when trade data loads.
struct CraftMake
{
    uint32      id{};
    uint16      result{};
    uint16      crystal{};
    uint16      ingredient[8]{};
    uint8       need[8]{}; // Wood..Cook, the recipe's skill columns
    uint8       main{};    // 0..7, the craft that owns the recipe
    uint8       mainNeed{};
    uint32      keyItem{};
    std::string name; // ResultName, as the table stores it
};

// bot_crafter.cpp (CRAFTER_BOTS). Pool rows (key_bot 0) with bot_pool.crafter = 1..8.
void flagCrafters(std::vector<PoolEntry>& pool);
auto isCrafterChar(uint32 charId) -> bool;
auto crafterLoginPlace(uint8 craft) -> std::optional<Place>; // craft is 1..8. Empty when Lower Jeuno is not on this map
auto crafterKeepsTrade(const Bot& bot) -> bool;              // a hand-over is in the trade window; do not cancel it
void crafterForget(Bot& bot);                                // logout: tell the waiting players and drop the queue
void crafterSupply(Bot& bot, sol::state& lua, timer::time_point tick); // kit once, then materials for the active request
void noteCrafterChat(std::vector<Bot>& online);              // shouts. A handled line leaves bot.heard
void noteCrafterTrade(CCharEntity* PChar, CBasicPacket* packet); // the other side's trade slots, from the packets pushed to the crafter
void crafterHold(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);

// bot_filler.cpp (FILLER_BOTS). Pool rows (key_bot 0) with bot_pool.filler = 1. WHM at the level cap, Lower Jeuno.
void flagFillers(std::vector<PoolEntry>& pool);
auto isFillerChar(uint32 charId) -> bool;
auto fillerLoginPlace(const std::vector<Bot>& online) -> std::optional<Place>;
auto fillerInviteFrom(uint32 fillerId, uint32 fromId) -> bool; // the pending invite is the party this filler was called for
auto fillerOnCall(uint32 fillerId) -> bool;                     // a party has already taken this filler
auto fillerServing(uint32 leaderId) -> bool;                   // this leader's current party has a filler (not a mark left on an old leader)
auto fillerUnsynced(const CBattleEntity* member) -> bool;     // a filler with no Level Sync effect: left out of level math
auto memberBandLevel(const CBattleEntity* member) -> std::optional<int>; // nullopt for an unsynced filler
auto fillerHeadingHome(uint32 charId) -> bool;                 // walking back to Lower Jeuno after a call
auto fillerSyncedCall(const Bot& bot) -> bool;                 // on a call and Level Sync is on. Uses the bot's entity, not a zone scan
auto fillerAnnounced(uint32 fillerId) -> bool;                 // the fills line was said: follow the leader, do not warp again
void fillerRelease(std::vector<Bot>& online, Bot& bot, PacketSystem& packets, timer::time_point now); // end the call before a hand-off, while the party is still here
// true when a filler is assigned, or one was just taken. false: none, or this party cannot take one.
auto fillerConsider(Bot& leader, PacketSystem& packets, timer::time_point now, bool lowHealer, bool disbandingShort) -> bool;
void fillerSupply(Bot& bot, sol::state& lua, timer::time_point tick); // WHM and level cap, once
void fillerMaintain(std::vector<Bot>& online, PacketSystem& packets, timer::time_point now);
void fillerHold(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);
void fillerForget(uint32 charId);
void fillerHour(timer::time_point now, const std::vector<Bot>& online);
void fillerNoteCureSkip(uint32 charId, bool reserveHeld); // FILLER_HEAL_FIX census: one logged "skips Cure" MP line
void soloPreyHour(timer::time_point now); // SOLO_PREY_SAFE: `bots: soloprey hour: ...` once an hour while on

// bot_subhelp.cpp (SUBJOB_HELPERS). Pool rows with bot_pool.subhelp = 1. High level, Lower Jeuno.
void flagSubhelpers(std::vector<PoolEntry>& pool);
auto subhelpBot(const Bot& bot) -> bool;
auto subhelpOnJob(uint32 charId) -> bool; // a live helper job with a needy bot. A flagged helper with no job is not this.
auto subhelpJobKey(uint32 charId) -> std::int64_t; // SMALLFIX: the live job's start stamp, 0 with no live job (idle line minutes)
auto subhelpLoginPlace(const std::vector<Bot>& online) -> std::optional<Place>;
void subhelpSupply(Bot& bot, sol::state& lua, timer::time_point tick);
void subhelpMaintain(std::vector<Bot>& online, PacketSystem& packets, timer::time_point now);
void subhelpForget(uint32 charId);
void subhelpOpenWindow(uint32 charId, uint16 item, uint16 farmZone, uint16 shoutZone, timer::time_point until);
void subhelpTryShout(Bot& bot, CCharEntity* PChar, uint16 item, const std::string& label, timer::time_point tick);
auto subhelpWindowOpen(uint32 charId) -> bool;
auto subhelpTaken(uint32 charId) -> bool;
auto subhelpParty(const CCharEntity* PChar) -> bool; // a subjob helper on a live job is in the party
auto subhelpFailed(uint32 charId) -> bool;
void subhelpClearWindow(uint32 charId);
void subhelpNoteHeard(Bot& bot, uint8 kind, const std::string& from, const std::string& text);
auto subhelpYesId(uint32 charId) -> uint32;
void subhelpClearYes(uint32 charId);
void subhelpDropFromJob(uint32 charId);
auto subhelpOwns(const Bot& bot) -> bool;
auto subhelpInviteFrom(uint32 charId, uint32 fromId) -> bool;
void subhelpLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar);
// True when this bot is holding still, so the caller may heal and rest. False while it walks or fights.
auto subhelpAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;

// Recipes whose result name matches this folded phrase (articles already removed, plural stems allowed).
auto craftMakesNamed(std::string_view phrase) -> std::vector<CraftMake>;
// The same synth packet a craft trip sends, for this recipe id, when the materials are in the bag.
auto crafterBeginSynth(Bot& bot, PacketSystem& packets, CCharEntity* PChar, uint32 recipeId) -> bool;
// Quantity of this item the crafter is holding for players. A synth must not consume it.
// The active paid job's own materials are not included: that synth is what they were traded for.
auto crafterOwedQty(CCharEntity* PChar, uint16 itemId) -> uint32;

// 0 pool, 1 Keystone, 2 Yamato, 3 Famiglia. A switch that is off makes that group look like the pool.
inline auto poolCohort(const uint32 charId) -> uint8
{
    if (jpBotsOn() && isJpChar(charId))
    {
        return 2;
    }
    if (keyBotsOn() && isKeyChar(charId))
    {
        return 1;
    }
    if (windyBotsOn() && isWindyChar(charId))
    {
        return 3;
    }
    if (haremOn() && isHaremChar(charId))
    {
        return 4;
    }
    return 0;
}

inline auto botCohort(const Bot& bot) -> uint8
{
    if (jpBotsOn() && bot.jpBot)
    {
        return 2;
    }
    if (keyBotsOn() && bot.keyBot)
    {
        return 1;
    }
    if (windyBotsOn() && bot.windyBot)
    {
        return 3;
    }
    if (haremOn() && bot.haremBot)
    {
        return 4;
    }
    return 0;
}

// One city a cohort can call home. gather is where idle members meet so a party can form.
struct CityAreas
{
    const char* name{};
    uint16      gather{};
    uint16      zones[5]{};
    uint8       count{};
};

inline auto cityAreas() -> const std::array<CityAreas, 4>&
{
    static constexpr std::array<CityAreas, 4> cities{ {
        { "bastok", 235, { 235, 234, 236, 237, 0 }, 4 },       // Markets, Mines, Port, Metalworks
        { "sandoria", 230, { 230, 231, 232, 233, 0 }, 4 },     // Southern, Northern, Port, Chateau
        { "windurst", 241, { 241, 238, 239, 240, 242 }, 5 },   // Woods, Waters, Walls, Port, Heavens Tower
        { "jeuno", 245, { 245, 243, 244, 246, 0 }, 4 },        // Lower, Ru'Lude, Upper, Port
    } };
    return cities;
}

inline auto lowerCity(std::string name) -> std::string
{
    for (auto& c : name)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return name;
}

inline auto cityByName(const std::string& name) -> const CityAreas*
{
    const auto key = lowerCity(name);
    for (const auto& city : cityAreas())
    {
        if (key == city.name)
        {
            return &city;
        }
    }
    return nullptr;
}

// The cohort's home setting, or its default when the setting is empty or not a city name.
inline auto cohortHomeName(const uint8 id) -> std::string
{
    std::string name;
    const char* fallback = "bastok";
    switch (id)
    {
        case 1:
            name     = keyHome();
            fallback = "bastok";
            break;
        case 2:
            name     = jpHome();
            fallback = "sandoria";
            break;
        case 3:
            name     = windyHome();
            fallback = "windurst";
            break;
        case 4:
            name     = haremHome();
            fallback = "jeuno";
            break;
        default:
            return {};
    }
    if (cityByName(name) == nullptr)
    {
        // Empty means "use the default". A typo still falls back, and the log says so once.
        if (!name.empty())
        {
            warnUnknownHome(id, name);
        }
        name = fallback;
    }
    return name;
}

inline auto cohortCity(const uint8 id) -> const CityAreas*
{
    return cityByName(cohortHomeName(id));
}

// One map: every cohort logs in here. Split: the process that has that cohort's meeting zone
// (CityAreas::gather). If no running process has it, the lowest live port that serves any zone
// of the city recruits, so the cohort is not stuck at 0. Other processes do not recruit a second copy.
inline auto cohortServedHere(const uint8 id) -> bool
{
    if (!splitMode())
    {
        return true;
    }
    const auto* city = cohortCity(id);
    if (city == nullptr)
    {
        warnNoCohortCity(id);
        return false;
    }
    if (zoneLocal(static_cast<xi::ZoneId>(city->gather)))
    {
        return true;
    }
    return cohortFallbackHost(id);
}

inline auto inCohortCity(const uint8 id, const xi::ZoneId zone) -> bool
{
    const auto* city = cohortCity(id);
    if (city == nullptr)
    {
        return false;
    }
    const auto id16 = static_cast<uint16>(zone);
    for (uint8 i = 0; i < city->count; ++i)
    {
        if (city->zones[i] == id16)
        {
            return true;
        }
    }
    return false;
}

// Log word. keystone, yamato, famiglia. Null for the pool.
inline auto cohortWord(const uint8 id) -> const char*
{
    switch (id)
    {
        case 1:
            return "keystone";
        case 2:
            return "yamato";
        case 3:
            return "famiglia";
        case 4:
            return "harem";
        default:
            return nullptr;
    }
}

// Display name, also the default linkshell.
inline auto cohortTitle(const uint8 id) -> const char*
{
    switch (id)
    {
        case 1:
            return "Keystone";
        case 2:
            return "Yamato";
        case 3:
            return "Famiglia";
        case 4:
            return "Vanadiel's Harem";
        default:
            return nullptr;
    }
}

inline auto cohortShell(const uint8 id) -> std::string
{
    switch (id)
    {
        case 1:
            return keyLinkshell();
        case 2:
            return jpLinkshell();
        case 3:
            return windyLinkshell();
        case 4:
            return haremLinkshell();
        default:
            return {};
    }
}

inline auto cohortOnlineCap(const uint8 id) -> uint32
{
    switch (id)
    {
        case 1:
            return keyBotsOnline();
        case 2:
            return jpBotsOnline();
        case 3:
            return windyBotsOnline();
        case 4:
            return haremOnline();
        default:
            return 0;
    }
}

inline auto cohortColor(const uint8 id) -> uint16
{
    switch (id)
    {
        case 1:
            return 0x3A7E; // Keystone
        case 2:
            return 0xC218; // Yamato
        case 3:
            return 0x6008; // Famiglia
        case 4:
            return 0xD14A; // Harem
        default:
            return 0;
    }
}

// Census prefix. The wearing word is cohortWord.
inline auto cohortCensus(const uint8 id) -> const char*
{
    switch (id)
    {
        case 1:
            return "key bots";
        case 2:
            return "jp bots";
        case 3:
            return "famiglia bots";
        case 4:
            return "harem bots";
        default:
            return nullptr;
    }
}

// Yamato stays up: there is no spare roster. Famiglia is the same 18 of 18. Keystone rotates.
inline auto cohortStaysUp(const uint8 id) -> bool
{
    return id == 2 || id == 3;
}

// Sent with that cohort's chat requests. Empty for Keystone, so its prompt is unchanged.
// Yamato's text is the Japanese-only instruction it already sent.
inline constexpr const char* kJpVoice =
    "You write only in Japanese from here on, including linkshell chatter: natural, casual FFXI player Japanese "
    "(hiragana, katakana, and kanji), the way people actually type. Never English, never romaji. "
    "The English style notes above do not apply. If you would stay quiet, reply PASS.";

inline constexpr const char* kWindyVoice =
    "You are a Tarutaru who grew up on too many mob-family dramas. Talk about the family, loyalty, respect, sit-downs and favours. "
    "Give rivals a nickname. You are dramatically touchy when someone disrespects you, and you are three feet tall and very polite to Windurst's guards.";

inline constexpr const char* kHaremVoice =
    "You are in Vanadiel's Harem, a close all-woman crew that lives for notorious monsters. "
    "Trade spawn rumours with the shell, boast when the claim was yours, and leave a mob a real hunter already claimed.";

inline auto cohortVoice(const Bot& bot) -> const char*
{
    switch (botCohort(bot))
    {
        case 2:
            return kJpVoice;
        case 3:
            return kWindyVoice;
        case 4:
            return kHaremVoice;
        default:
            return nullptr;
    }
}

// One cohort row. The settings are read again on each call.
struct CohortRow
{
    uint8       id{};
    const char* word{};
    const char* title{};
    const char* census{};
    bool        on{};
    std::string shell;
    uint16      color{};
};

inline auto cohortRows() -> std::array<CohortRow, 4>
{
    return { {
        { 1, "keystone", "Keystone", "key bots", keyBotsOn(), keyLinkshell(), cohortColor(1) },
        { 2, "yamato", "Yamato", "jp bots", jpBotsOn(), jpLinkshell(), cohortColor(2) },
        { 3, "famiglia", "Famiglia", "famiglia bots", windyBotsOn(), windyLinkshell(), cohortColor(3) },
        { 4, "harem", "Vanadiel's Harem", "harem bots", haremOn(), haremLinkshell(), cohortColor(4) },
    } };
}

// bot_world.cpp. A spot in a home-city zone this process runs. Empty when another map owns the city.
auto cohortLoginPlace(uint8 cohort) -> std::optional<Place>;
auto cohortGathered(uint8 cohort, xi::ZoneId zone) -> bool; // standing where idle members of this cohort meet
auto cohortMeetFirst(const Bot& bot, const CCharEntity* PChar) -> bool; // solo, outside, and no errand yet: the home walk runs
void noteCohortReturn(const Bot& bot, CCharEntity* PChar);  // a party zoned back into its home city
auto cityGroupLine(xi::ZoneId zone) -> std::string;         // one line for a citizen of that city, or empty
void bindCitizenHomes(const std::vector<PoolEntry>& pool);  // which citizens live in Jeuno
auto citizenHomeZone(uint32 charId) -> xi::ZoneId;

// bot_harem.cpp. HAREM_NM off: none of this runs.
void haremTick(sol::state& lua, timer::time_point tick); // era kings, window deaths, hunts whose leader is gone
// Miss: not a reply to an open hunt ask. Taken: a yes or a no, the line is done.
// Queued: an unclear reply was sent to the hunt judge. It is not also a party invite.
enum class HaremHear : uint8
{
    Miss,
    Taken,
    Queued,
};
auto haremHear(std::vector<Bot>& online, uint32 hearer, const std::string& from, const std::string& text) -> HaremHear;
void haremJudge(const std::string& from, bool yes);      // the party brain's hunt_yes / hunt_no
auto haremAccepted(uint32 leader, const std::string& name) -> bool; // yes to this leader, so her invite skips the level band
auto haremExpects(uint32 charId) -> bool;                // a join request during the ask is a yes
void haremMarkYes(uint32 leader, uint32 charId);         // that join counts as yes on this leader's ask
void haremHoldRoom(uint32 charId, const std::string& name); // kick sent; the invite waits for 5 members
auto haremRoomWaiting(uint32 charId, const std::string& name) -> bool;
auto haremRoomWaitOver(uint32 charId) -> bool;           // that wait has reached 10 seconds
void haremClearRoom(uint32 charId);
auto haremSteer(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick, bool attacked) -> bool;
auto haremLeading(uint32 charId) -> bool; // this leader still has a field, HNM, or king hunt
// S415 R52c HAREM_ERRANDS: a Harem bot whose hunt started drops its errand (mission, job, subjob, limit break, Gobbiebag),
// logged once per hunt. Called each tick before the errand runners; cheap when the switch is off.
void haremErrandRecall(Bot& bot, CCharEntity* PChar);
auto haremFocus(uint32 charId) -> uint32;  // the NM this leader's hunt is aimed at, or 0. Does not change the hunt.

// An active Harem HNM or king walk into `zone` that this character is on: their party or alliance
// leader owns it, the trip is that hunt (`source` "harem"), or the trip follows that leader.
// Empty when HAREM_NM is off, ENDGAME_WAKE is off, no such hunt is walking there, or the hunt
// belongs to another party. `level` is the lowest party level that hunt accepts. `name` is the log word.
struct HaremHuntGate
{
    uint8       level{};
    std::string name;
};

auto haremHuntGate(CCharEntity* PChar, xi::ZoneId zone, const char* source) -> std::optional<HaremHuntGate>;
void askHuntReply(const std::string& from, const std::string& text); // party brain: does this tell mean yes
// Columns loadPool already read. A login refreshes that one row, so another map's writes are seen.
// A null pointer means this id was not in the last load and has not logged in since. Callers then query.
struct PoolRow
{
    bool        subjobNull{ true };
    uint8       subjob{};
    uint8       startJob{};
    bool        lastSeenNull{ true };
    uint32      lastSeen{};
    bool        playStyleNull{ true };
    uint8       playStyle{};
    uint8       cardJob{};
    uint8       cardLevel{};
    bool        cardSubNull{ true };
    uint8       cardSub{};
    bool        cardSubLevelNull{ true };
    uint8       cardSubLevel{};
    uint8       poolJob{};
    uint8       poolLevel{};
    bool        personalityNull{ true };
    std::string personality;
    bool        chattinessNull{ true };
    uint8       chattiness{};
};

auto poolRowOf(uint32 charId) -> const PoolRow*; // valid until the next loadPool or this id's refresh. Not kept on a bot
void notePoolPlayStyle(uint32 charId, uint8 style);
void notePoolLastSeen(uint32 charId, uint32 seen);
void notePoolCard(uint32 charId, uint8 job); // a harem rewrite of job and card_job
void refreshPoolRow(uint32 charId);          // one SELECT on login or arrival. Replaces the cached row

// The first gear prepare has run, and the login job review has run when JOB_CHANGE is on.
// Until then a bot does not start an activity, join or seed a party, or start a fight.
inline auto loginSettled(const Bot& bot) -> bool
{
    if (bot.loginPrepare)
    {
        return false;
    }
    if (settingOr<bool>("bots.JOB_CHANGE", false) && !bot.jobSeenLogin)
    {
        return false;
    }
    return true;
}

void loadDiary(Bot& bot);                  // the column loadPool read, onto this bot
void noteEvent(Bot& bot, std::string fact); // one short line, newest last, saved to bot_pool.diary
auto recentEvents(const Bot& bot) -> std::string; // newest 2-3 lines for the prompt; empty when there are none
void noteLastSeen(const Bot& bot);                // unix seconds into bot_pool.last_seen
auto catchUp(Bot& bot) -> uint8;                  // levels gained while away; 0 when none were granted

// bot_ai.cpp
void think(Bot& bot, PacketSystem& packets, const std::set<uint32>& botIds, bool active, timer::time_point tick);

// bot_goals.cpp. GOALS false: prepareGoals is not called, and the two gates stay open.
void prepareGoals(Bot& bot, CCharEntity* PChar, timer::time_point tick);
void pursueGoalJob(Bot& bot); // takeJob onto the level goal's job, once the bot can change
auto goalUnlockRuns(const Bot& bot) -> bool; // false while a steered bot's current goal is not an unlock
auto goalLimitRuns(const Bot& bot) -> bool;   // false while a steered bot's current goal is not a limit break
auto goalMissionRuns(const Bot& bot) -> bool; // false while appetite or level says to skip nation missions

// bot_hourglass.cpp. True while the errand owns this tick (the bot is walking, talking, or trading).
auto onHourglass(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick) -> bool;
auto hourglassFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
auto hourglassWantsVial(const CCharEntity* PChar) -> bool;

// bot_bags.cpp. True while the walk to Bluffnix owns this tick. PLAYER_BAGS false leaves it dormant.
auto onBags(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick) -> bool;
auto bagFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
// 1: a vendor, synth, gather, or hunt started. 0: that source exists but not this tick. -1: none of them.
auto seekPlayerItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, uint16 itemId, uint16 qty, timer::time_point tick) -> int;
// A vendor, a craft, a gather, a fish, or a loaded drop. False is what seekPlayerItem reports as no source.
auto itemHasPlayerSource(CCharEntity* PChar, uint16 itemId) -> bool;

// bot_mission.cpp. True while the trip owns this tick. missionFinish claims a mission cutscene before finishEvent.
// nationRuns: the appetite gate (goalMissionRuns). A camp hold still drops a personal trip; it does not start one.
// hold: this tick's leader-hold decision, computed once in think.
auto onMission(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool nationRuns,
               const partyready::LeaderHoldView& hold) -> bool;
// QUEST_TRUSTS. The walk owns the tick after the mission is dropped. True when this tick is that walk.
// A copied onMission gate returns false: this tick waits and falls through. hold is think's one leader-hold read.
auto onTrustWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick, bool realPlayer,
                 const partyready::LeaderHoldView& hold) -> bool;
// TRUST_UNLOCK. The monthly login-point ciphers, then an idle bot in a registrar's city trades one. True: this tick is that walk.
auto onCipherTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
// Registrar accept cutscenes are option 2. think() closes every other open event with option 0 first.
auto finishTrustCutscene(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool;
// One line per bot per state. state is trustwalk::Rc. A repeat of the same state does not log.
void noteTrustrc(Bot& bot, uint8 state, const char* what);
// A leader of a forming or formed camp party holds a personal trip. realParty: a real player is in the party.
// A cohort endgame event, a quest group, or a shared battlefield does not hold. A cohort camp does.
// A pool party keeps the pool rules in a battlefield. This is the only writer of the hold memory, once per tick.
auto leaderHoldView(const Bot& bot, CCharEntity* PChar, bool realParty, timer::time_point tick) -> partyready::LeaderHoldView;
// PARTY_HOLDS_TRIPS. True when this trip must not start or continue. The caller drops it.
// A forming row counts when PARTY_HOLDS_FORMING is also on. A quest group, the leader's trip or
// circle, a shared fight, and cohort business are not this hold.
// An open subjob ask is closed when the trip is blocked, so the bot can walk to camp.
// tick: the remote-member cache, and the short-party mate count once a camp is set.
auto partyCampBlocksTrip(Bot& bot, CCharEntity* PChar, bool realPlayer, partytrip::Kind kind, timer::time_point tick) -> bool;
// Split mode: the party has more members than this process lists. Cached 30 s. The missing one may be a real player.
auto missionRemoteUnseen(const CCharEntity* PChar, timer::time_point tick) -> bool;
void logPartyCampDrop(const Bot& bot, const char* kind);
// Drop a questGrouped mark whose party or fact no longer matches, before the hold is computed.
void settleQuestGroup(Bot& bot, CCharEntity* PChar, timer::time_point tick);
// Another member is still on this party: listed here, or still on the party id while they zone.
auto partyMateAccounted(const CCharEntity* PChar, timer::time_point tick) -> bool;
// The typed-trip drop line is once per bot per hold. Cleared when the hold is off.
void clearLeaderDropLog(uint32 charId);
// A new login. The previous session's hold must not stick when think did not see the logout.
void forgetLeaderHold(uint32 charId);
void dropMissionTrip(Bot& bot);   // a real player's party: end the nation or job trip and its walk
void noteErrandDeath(Bot& bot, CCharEntity* PChar, timer::time_point tick); // S415 R52 (5): homepointing on an errand trip
void holdErrandForZone(Bot& bot, CCharEntity* PChar, timer::time_point tick); // SUBJOB_FARM_SAFE: the death-guard hold, for this zone, without three deaths
void tendErrandLevelGate(Bot& bot, CCharEntity* PChar, timer::time_point tick); // lift or keep the death hold
auto errandDeathZone(uint32 charId, xi::ZoneId zone, timer::time_point tick) -> bool; // S415 R52: 2+ errand deaths there in the last hour: no warp into it
void dropHourglassErrand(Bot& bot); // same, for the vial or the hourglass purchase
void dropBagErrand(Bot& bot);     // same, for the Gobbiebag walk
auto onJobUnlock(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool campLeaderHold) -> bool;
namespace ms
{
struct Fact;
}
// AF_QUESTS. Messenger from Beyond, Ghosts of the Past, Sin Hunting, and the AF2 four
// (Painful Memory, Dark Legacy, The Tenshodo Showdown, The Doorman). False drops a leftover trip.
auto onArtifact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool campLeaderHold) -> bool;
// A dead afGrouped mark is cleared before the camp-trip gate. Does not leave the party: onArtifact still does that.
void settleAfGroup(Bot& bot, CCharEntity* PChar, timer::time_point tick);
auto afFactIndex(const ms::Fact* fact) -> uint16;
// The other NM of a two-NM artifact fight (Gavotvut / Barakbok). 0 when this mob is not one of those.
auto afAlly(uint32 npc) -> uint32;
// QUEST_GROUPS: a solo artifact fight that is too hard arms the artifact gate (afGate*), not the nation gate.
void noteAfFightGate(Bot& bot, CCharEntity* PChar, uint16 fact, int nmLevel, timer::time_point tick);
// Invites for an artifact gate. Called from onArtifact, so MISSIONS off still forms the party. It does not hold a nation walk.
void artifactGroupTick(Bot& bot, CCharEntity* PChar, timer::time_point tick);
auto walkMissionFact(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick, const ms::Fact& fact) -> bool;
// Chocobo's Wounds, once, when a route wanted a rental and this bot is level 20 or more. The quest script grants the licence.
auto onChocoboLicence(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool campLeaderHold) -> bool;
// Supply run for an outpost a route wanted and this nation owns. The overseer script sets the teleport bit.
auto onOutpostSupply(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick) -> bool;
// The Old Lady or Elder Memories. True while the walk owns this tick. Job GB's planner calls this for goal step 2
// from the start of think (bot_ai.cpp, the same arguments as onJobUnlock) and returns when this returns true.
// think already calls it while SUBJOB_QUEST is on, so the quest runs without the planner.
auto subjobQuestStep(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool campLeaderHold) -> bool;
void yieldSubjob(Bot& bot, uint16 item, int soloLevel);
// True when this bot takes the shout yes. False when another bot's ask is still open: that player's slot stays theirs.
auto noteSubjobShoutYes(uint32 playerId, uint32 botId, timer::time_point tick) -> bool;
// The latest tell from the asked player, kept when think returns before the ask is polled.
void noteSubjobTell(Bot& bot, uint8 kind, const std::string& from, const std::string& text);
// Logout closes this bot's open ask so the player's slot is not pinned until the wait ends.
void subjobOnLogout(Bot& bot);
// JOBQUEST_NOPATH_FIX: the end of this bot's 6 h park of that unlock (a route needed a pass it lacks), or a
// default time_point when it is not parked. *what gets the missing thing. Off: always the default.
auto jobUnlockParked(const Bot& bot, uint8 job, timer::time_point tick, std::string* what) -> timer::time_point;
auto onLimitBreak(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool withRealPlayer, timer::time_point tick, bool campLeaderHold) -> bool;
// Once a minute per bot: log a quest or mission step, a finish, or a rank change. The hourly census is in here too.
void noteQuestProgress(Bot& bot, CCharEntity* PChar, timer::time_point tick);
// Grok merge fix round (Claude #9): logout drops the bot's quest snapshot and last goal label; the next login re-baselines.
void forgetQuestLog(uint32 charId);
void forgetGoalSeen(uint32 charId); // bot_goals.cpp

// bot_bst.cpp. BST_SOLO false: bstSoloer is false and the fight hooks do nothing.
auto bstSoloer(const CCharEntity* PChar) -> bool; // BST main, level 30+, job unlocked, switch on
auto bstCharmBand(int level) -> std::pair<int, int>; // Decent Challenge through Even Match, level gaps
auto bstCook(const Bot& bot) -> bool;        // BST_SOLO: Cooking replaces this bot's craft
auto bstCookReady(const Bot& bot, CCharEntity* PChar) -> bool; // an in-band Cooking recipe is in the bag
auto cardJobOf(const Bot& bot) -> uint8;          // bot_pool.card_job, read once
auto bstClaimTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PTarget, timer::time_point tick) -> bool;
auto bstUpkeep(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
void noteBstCensus(const Bot& bot, const CCharEntity* PChar, timer::time_point tick, bool countSolo = true);
auto bstJugName(const CItem* PAmmo) -> std::string;
auto missionFinish(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
// True when this character must not talk their way into the party's battlefield. followIn stays put.
auto missionHoldsEntry(CCharEntity* PChar) -> bool;
// The farm leg's cap. capped (missionFarmCapped) keeps only droppers at
// Even Match or easier for this bot; tooHard names the first dropper the cap left out. nullptr or
// capped false: the pick from before the cap. S415 R2: also no dropper with a linking camp member, an NM
// booked within 50 yalms, or a higher aggressive mob beside it; tooHard then ends in " (links)" and the like.
struct MissionFarmLook
{
    bool        capped{};
    std::string tooHard;
    int         hardLevel{}; // S415 R52: the lowest level among the refused droppers (0: none)
    uint32      hardId{};    // the dropper the too-hard line names (0: none was loaded)
};
auto missionFarmSpot(CCharEntity* PChar, uint16 itemId, MissionFarmLook* look = nullptr) -> std::optional<MissionFarmSpot>;
auto farmSourceKnown(uint16 itemId) -> bool; // SAND1_FARM_FIX: a dropper is known, up or not
// The capped leg's check on the mob it is about to focus (the same checks as the pick). Not capped: true.
auto missionFarmMobOk(CCharEntity* PChar, CBattleEntity* PMob, bool capped) -> bool;
// Same index as missionFarmSpot. A living mob in preferZone wins, then any living drop, then a spawn in that zone.
auto farmSpotPrefer(CCharEntity* PChar, uint16 itemId, uint16 preferZone, bool allowTough = false, bool skipPacks = false, bool* linksOnly = nullptr, bool* evenMiss = nullptr) -> std::optional<MissionFarmSpot>;
auto sameFamilyBeside(CBattleEntity* PTarget, uint32 charId = 0, timer::time_point now = {}, timer::time_point scan = {}) -> bool; // same-family linker within link range now. One look per farm scan, or every 5 s per bot.
auto missionBot(uint32 charId) -> Bot*; // this tick's online bot, or null. Valid only while setLootBots is in effect.
auto countPoolMissionStep(uint8 nation, uint16 fact) -> int; // pool bots already walking this fact. 0 when the tick list is unset
// Parties already waiting on this NPC whose ticket is ahead of ours. 0 means this party may talk.
// Only a Normal, non-citizen bot whose mission or bag trip is aimed here. Same 6 yalms as the mission wait.
auto npcQueuePlace(CCharEntity* self, const position_t& at) -> int;
void setLootBots(std::vector<Bot>& online); // this tick's online bots, so one of them can lot a passed drop
void clearLootBots();                       // drop that pointer when the tick's think loop ends
auto tickBots() -> std::vector<Bot>*;       // the same list. Valid only while setLootBots is in effect. Not kept.
void noteInvitesChanged();                  // a leader's invite list changed during this tick
void noteRecruitChanged();                  // a recruit row was added, dropped, or retargeted
auto recruitLeadersIn(xi::ZoneId zone) -> const std::vector<uint32>&; // leaders whose camp zone is this one
// Real players standing in the zone, built once per tick. Ids only: look the character up in that zone.
auto realPlayerIds(xi::ZoneId zone) -> const std::vector<uint32>&;
void clearRealPlayers();
auto canFarmItem(CCharEntity* PChar, uint16 itemId) -> bool; // a loaded mob, NM, or lottery NM this bot can camp drops it
// Ends the free-bot activity. A wounds grass farm goes through endWoundsFarm first.
void stopActivity(Bot& bot, timer::time_point tick, const char* reason);
void noteFarmStopped(uint32 charId, uint16 itemId, timer::time_point tick); // the same item is not taken up again for 60 s
auto farmRetakeCooling(uint32 charId, uint16 itemId, timer::time_point now) -> bool;
// The one end of a wounds grass farm. Clears the 534 want, the session marker, and a job trip the farm was holding.
// No clump, and not a party stop: an hour on jobNext and on the licence clock. Logout and a map handoff do not arm that hour.
void endWoundsFarm(Bot& bot, timer::time_point tick, const char* reason);
// That grass hour. The unlock runner reads jobNext. The licence walk reads its own clock, so both are set.
void noteGrassHour(Bot& bot, timer::time_point tick);
// The party-ask clock is per session. Logout and a map handoff drop it.
void clearGrassAsk(uint32 charId);
// Fewer than 5 free inventory slots, the same line a farm uses to stop. False when the bag is not there yet.
auto bagNearlyFull(CCharEntity* PChar) -> bool;
// 1: a loaded fly is at or under this bot's solo high side. 0: the flies are loaded and above it. -1: none loaded.
auto gausebitFlies(CCharEntity* PChar) -> int;
// The farm runner, stood on those flies, stopping once the inventory holds goal. False when none fit or the bag is full.
auto startGausebitFarm(Bot& bot, CCharEntity* PChar, uint8 goal, timer::time_point tick) -> bool;
auto farmSupplyZone(CCharEntity* PChar, uint16 itemId, timer::time_point tick) -> std::optional<xi::ZoneId>; // where that farm would stand
auto gatherSupply(CCharEntity* PChar, uint16 itemId) -> std::optional<SupplySpot>;   // a loaded, safe HELM point that yields it
void send(Bot& bot, PacketSystem& packets, CBasicPacket& packet);
void leaveParty(Bot& bot, PacketSystem& packets);
void handPartyLead(Bot& leader, PacketSystem& packets, const std::string& name); // 0x077 SetPartyLeader
// party invite by char id (hunt help, party swap). S415 R26: false when it was not sent (the inviter's zoning hold among
// others); a caller that kicks or marks something for the invite checks invitesHeld first and retries later.
auto inviteChar(Bot& bot, PacketSystem& packets, uint32 charId, uint16 targId) -> bool;
// Accepts the invite already pending on this bot. The same packet acceptInvite sends.
void acceptPendingInvite(Bot& bot, PacketSystem& packets);
// S415 R25/R26: this leader is zoning or within 3 s of a zone-in: no party invite goes out (bot_join_guard.h inviterHolds).
auto invitesHeld(const Bot& bot) -> bool;
// Drops a free-time trip so a hunt-help walk can start. A real player's party is left in place.
void pauseForHunt(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);
// True when this bot is in a party with another member of the same cohort. Solo errands do not pull them out.
// A pool errand bot is held the same way by another pool errand bot in the party.
auto holdsCohortParty(const Bot& bot, const CCharEntity* PChar) -> bool;
void leaveAlliance(Bot& bot, PacketSystem& packets); // party leader only: 0x06F Kind Alliance, the party stays
void disbandParty(Bot& bot, PacketSystem& packets); // leader breaks the party up; anyone else just leaves
// A real player is in this party or its alliance. A bot does not leave that party on its own.
auto partyHasRealPlayer(const CParty* PParty) -> bool;
// Once per party: "bots: <leader>'s party keeps <player> (<why>)".
void notePartyKeeps(CParty* PParty, const char* why);
// A new login. An invite clock, a deferred lead handoff, or a mission-trip hold from the previous session does not carry over.
void forgetPartyHolds(uint32 charId);
void sendAllianceInvite(Bot& bot, PacketSystem& packets, uint32 charId, uint16 targId); // 0x06E Kind Alliance, the same solicit as a party invite
auto inspect(const Bot& bot) -> std::vector<std::string>;
auto pathDebug(uint32 charId) -> std::string;  // !bot: stuck state and the last path result
auto routeDebug(uint32 charId) -> std::string; // !bot: the walk, a crystal detour, and how long it has stalled
auto preyDebug(uint32 charId) -> std::string;  // !bot: the prey being closed on, or the last one given up
void notePathResult(uint32 charId, std::string_view what);
void clearPathResult(uint32 charId); // dropRoute: the query text only. A give-up keeps its reason.
void castSpell(Bot& bot, PacketSystem& packets, xi::Spell spellId, const CBaseEntity* PTarget);
void useAbility(Bot& bot, PacketSystem& packets, uint16 abilityId, const CBaseEntity* PTarget);
void weaponSkill(Bot& bot, PacketSystem& packets, uint16 skillId, const CBaseEntity* PTarget);
void rangedAttack(Bot& bot, PacketSystem& packets, const CBaseEntity* PTarget);
auto useItem(Bot& bot, PacketSystem& packets, uint16 itemId, const CBaseEntity* PTarget) -> bool;
void engage(Bot& bot, PacketSystem& packets, const CBaseEntity* PTarget);
void disengage(Bot& bot, PacketSystem& packets);
void emote(Bot& bot, PacketSystem& packets, xi::Emote emote, const CBaseEntity* PTarget = nullptr);
auto lootHeldForPlayer(CCharEntity* PChar, uint8 slot) -> bool; // a real player in the pool has not answered this young slot
void declineTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar); // client's cancel. Never agrees to a player trade
auto poolPlayer(CCharEntity* PChar) -> const CCharEntity*;               // a real player in this treasure pool, or null
auto passDrop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, uint8 slot) -> bool; // one pass, logged the way passLoot logs
void markLootAnswered(uint32 charId);                                  // this bot sent a lot or a pass this think
auto answeredLoot(uint32 charId) -> bool;                                // this bot already sent a lot or a pass this think
void noteInteraction(std::string_view which);                          // trade, invite, emote, claim, spot, pass. The census counts these
void setSitting(Bot& bot, PacketSystem& packets, bool sitting);
void kneel(Bot& bot, PacketSystem& packets, bool down); // /heal, on and off
void followStep(CCharEntity* PChar, timer::time_point tick); // walk the path already on the bot. No navmesh query
// route and packets are set for a guild, shop, bazaar, or auction walk. DOORS false ignores them.
void walkTo(CCharEntity* PChar, const position_t& pos, float within, timer::time_point tick, std::string_view what = {}, Bot* route = nullptr, PacketSystem* packets = nullptr);
void stand(CCharEntity* PChar); // drop the current path. Defined in bot_route.cpp. Do not name a local stand.
// queried: a path query actually ran. deferred: the query waited. A follow memo is stamped only when queried.
struct MoveTry
{
    bool deferred{ false };
    bool queried{ false };
};
auto moveToward(CCharEntity* PChar, const position_t& pos, float within, timer::time_point tick) -> MoveTry;
auto routeActive(uint32 charId) -> bool; // a zone-line or warp walk is in progress (MOVE_MISSIONS / TOUCH / WARPS / FREE / PARTY)
auto roadGapHolds(uint32 charId) -> bool; // on a bridge gap: no WarpTo, no navClosest snap, no StepTo through the ground
auto leaderBridgeOpen(uint32 leaderId) -> bool; // the leader is crossing; a follower walks those same steps
void followLeaderBridge(CCharEntity* PChar, uint32 leaderId, timer::time_point tick);
auto routeWalking(uint32 charId) -> bool; // hops or a search, not the 60s stand after a failed party route
auto routeStepping(uint32 charId) -> bool; // a hop list is in hand (or a ship-blocked stand), not only a search waiting on the path budget
auto routeShipHeld(uint32 charId) -> bool; // standing on a continent trip the search found no crossing for (missing pass)
auto routeDeckWait(uint32 charId) -> bool; // on a ferry, airship, or pirate deck, waiting out the voyage
auto onVoyageZone(uint16 zone) -> bool;    // a ferry, airship, or pirate voyage zone (kRides voyage / voyageAlt)
auto routeClosedHeld(uint32 charId, timer::time_point tick) -> bool; // the 60s stand after a failed closed trip is still running
auto routeGoal(uint32 charId) -> std::optional<xi::ZoneId>; // that walk's destination, when one is in progress
auto routeNamed(uint32 charId, std::string_view what) -> bool; // that walk's caller name, when one is in progress
auto routeDropsParty(uint32 charId) -> bool;                   // that walk is a party route an instant hop should end (dropsPartyRoute)
auto routeSearching(uint32 charId) -> bool;                     // a route search is still running for that walk
auto routeMeetServed(uint32 charId) -> bool;                    // that search has had a plan slot at least once
// S415 R5: the minute's route-plan share (bot_route.cpp). plannerWaited: route searches refused a plan slot (one per
// bot per tick). farRun / farDeferred: far zone-line searches the far slice ran / asks it refused (one per bot per tick).
// meetQueue: party walks right now whose search never had a slot (the meet's "search queue").
struct PathShareMinute
{
    int64 plannerWaited{};
    int64 farRun{};
    int64 farDeferred{};
    int64 farWaiting{};
    int64 meetQueue{};
    // S415 R7: plans started (first slice) / finished this minute, slices run this minute; right now: plans in
    // progress, searches still waiting for their first slice, and the oldest live wait (seconds).
    int64 plansStarted{};
    int64 plansFinished{};
    int64 planSlices{};
    int64 plansInProgress{};
    int64 plansQueued{};
    int64 oldestWaitSec{};
    // S415 R8: searches dropped before they finished (goal change, walk erased, voyage deck, replan), slices granted
    // from the reserved share (MOVE_PLAN_MIN_SLICES, no shared budget asked), and what a slice cost.
    int64 plansAbandoned{};
    int64 reservedSlices{};
    int64 sliceAvgUs{};
    int64 sliceMaxUs{};
    int64 sliceNodes{}; // zone nodes settled this minute
    int64 sliceFiles{}; // zone files read this minute (first loads)
    // S415 R9: slice time per settled node (us), split by phase (bot_path_share.h SlicePhase), and the zone files
    // read for the mount flag (first use of a zone; zoneutils::CanZoneUseMisc read one on every call before R9).
    double usPerNode{};
    double pickUs{};
    double loadUs{};
    double warpsUs{};
    double ridesUs{};
    double servicesUs{};
    double linesUs{};
    int64  miscFiles{};
    // S415 R10: the adaptive far slice and the far route cache (bot_route.cpp gFarCache) this minute.
    int64  farExtra{};      // far searches above one a tick (budget room)
    int64  farBehind{};     // far searches by a bot behind the queue head (inside the window)
    int64  farWindow{};     // the window right now (queue places that may run)
    int64  farCacheHits{};  // far plans built from a cached route (no search)
    int64  farCacheMisses{}; // first plans on a hop with no cached route for the line and start cell
    int64  farCacheRefused{}; // a cached route whose start the bot could not reach along the mesh
    int64  farCacheStores{};
    int64  farCacheSize{};
    // S415 R11
    int64  farCacheEvicted{}; // live entries dropped (oldest first) to store a new route in a full cache
    int64  farHeld{};         // window asks turned away because the head had waited past the head-wait bound
    int64  farHeadWaitMs{};   // the longest a granted head had been the head
    // S415 R8: who the oldest live waiter is: "name (trip, goal X, in Y, search yes/no, slices n, hops h, gate)".
    std::string oldestWho;
};
auto takePathShareMinute() -> PathShareMinute;
// S415 R7: bots whose route search waits for a plan slot or is not finished, with when it first asked (ms since the
// clock's epoch). bot_module.cpp lets them think first, oldest first (bot_path_share.h planFirstOrder).
auto routePlanWaiters(timer::time_point now) -> std::vector<std::pair<uint32, int64>>;

// bot_trade.cpp — fishing and crafting trips. FISH_CHANCE and CRAFT_CHANCE are percent; 0 is off.
void loadTradeData();
// asked skips the random chance. Rod, bait, bag, and a free bot are still required.
auto startFishing(Bot& bot, CCharEntity* PChar, timer::time_point tick, bool asked = false) -> bool;
auto onFishingTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>& botIds, timer::time_point tick) -> bool;
void stopFishing(Bot& bot, PacketSystem& packets, timer::time_point tick, std::string_view reason);
void releaseRod(Bot& bot, PacketSystem& packets, CCharEntity* PChar); // the client's end, then release, while a line is out
// asked skips the random chance. A free bot and a synth it can attempt are still required.
auto startCrafting(Bot& bot, CCharEntity* PChar, timer::time_point tick, bool asked = false) -> bool;
// The craft startCrafting would pick for this bot: "cooking", "alchemy", and so on.
auto pilotCraftName(const Bot& bot) -> const char*;
auto onCraftingTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>& botIds, timer::time_point tick) -> bool;
void stopCrafting(Bot& bot, timer::time_point tick, std::string_view reason);
auto tradeKept(uint16 itemId) -> bool; // a rod, bait, or fish the bag purge should not throw away
auto bstFishToVendor(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool; // BST_SOLO: this extra fish stack can be sold
auto knownFishingRod(uint16 itemId) -> bool;
auto knownFishingBait(uint16 itemId) -> bool;
auto knownFish(uint16 itemId) -> bool;

// A synth this bot can attempt. ready means the materials are already in the bag.
struct PlayerCraft
{
    bool   ready{};
    bool   matsElsewhere{}; // the skill is high enough, and each missing material has a player source
    uint32 recipe{};
    uint16 gap{}; // the first missing material, when matsElsewhere
};

auto playerCraft(CCharEntity* PChar, uint16 itemId) -> PlayerCraft;
auto ownsCraftMaterial(const Bot& bot, uint16 itemId) -> bool; // an ingredient or crystal of this bot's own craft
// GIL_WAGE off: the same as ownsCraftMaterial. On: one stack of each crystal a soon recipe uses,
// and a non-crystal ingredient only when a recipe within 10 skill of this bot uses it.
auto wageKeepsCraft(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool;
auto keepsCrystalStack(CCharEntity* PChar, const CItem* PItem) -> bool; // the first slots of this id, up to one stack
void settleSupply(Bot& bot, CCharEntity* PChar, timer::time_point tick); // count a finished CRAFT_SUPPLY plan. No-op while the switch is off
void supplyCensus(timer::time_point tick);                               // the craft-supply line, and only while the switch is on

// bot_shop.cpp — buy supplies before a fish or craft, and sell loot when the bag is nearly full.
void loadShopData();
auto shopForFishing(Bot& bot, CCharEntity* PChar, uint16 preferRod = 0, uint16 preferBait = 0) -> bool; // true when a buy trip started
// S415 R51d (UNBLOCK_GRANTS): a usable rod and/or one stack of bait when the bot holds none and could not buy them,
// once per 6 h per charId. True when the kit landed. Logs "bots: <name> granted <thing> (unblock: <why>)".
// S415 R51e: a non-zero preferBait means the bot holds none of that bait and the trip needs exactly it (the guide):
// that bait is granted or nothing is.
auto grantFishingKit(Bot& bot, CCharEntity* PChar, uint16 preferRod, uint16 preferBait, const char* why) -> bool;
// spendAtLeast, when not 0 and larger than the share, is the budget for this call (a bait buy may use the floor).
auto shopForSupplies(Bot& bot, CCharEntity* PChar, const std::vector<ShopBuy>& wants, uint16& unsold, bool playerWant = false, bool ownGil = false, bool hereOnly = false, bool early = false, uint32 spendAtLeast = 0) -> bool;
auto shopSells(uint16 itemId) -> bool; // an NPC in the shop table stocks it
// BOT_FOOD, default off. Freetail leaves it off. Each entry returns before any food work while the switch is off.
auto foodOn() -> bool;
auto foodKept(CCharEntity* PChar, const CItem* PItem) -> bool; // about one stack of the food this job eats; false while the switch is off
auto foodReserve(CCharEntity* PChar, uint16 id) -> uint32;      // how many of this id to leave; 0 when it is not that food
auto holdsTableFood(CCharEntity* PChar) -> bool;
auto eatBeforeFight(Bot& bot, PacketSystem& packets, CCharEntity* PChar, bool partyFight, bool huntPull, CBattleEntity* PThreat, timer::time_point tick) -> bool;
void considerFoodGrant(Bot& bot, CCharEntity* PChar, timer::time_point tick);
void noteFoodCensus(timer::time_point tick);
void noteFoodBought(uint16 qty);
void noteFoodSkipped();
void noteFoodGrant();
// Best vendor weapon for this job and level. prefer is the job's weapon skills, best first.
// ownGil on shopForSupplies spends the bot's gil, not the shop reserve, for this urgent buy.
// cap 0 uses the gil they may spend. A non-zero cap is the ceiling itself, so a caller can ask above the purse.
// hereOnly keeps the choice in the zone they are standing in.
auto shopCheapWeapon(CCharEntity* PChar, uint8 job, uint8 level, const xi::SkillType* prefer, uint8 preferCount, uint32 cap = 0, bool hereOnly = false) -> WeaponOffer;
// True while cheap armour must wait for a small-purse scroll, including one this purse cannot pay for yet.
// Cached on the bot for a minute.
auto coreFundHolds(const Bot& bot) -> bool; // gil set aside for one purchase blocks other gear (not for PARTY_SLEEP_FIX's Sleep)
auto scrollHoldsArmour(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// A core scroll is in the bag and still owed, including a temporary read refusal. A weapon or armour buy waits.
// Cached on the bot for a minute. An empty bag does not scan the spell table.
auto coreReadWaiting(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// Drops a core-scroll earmark that has expired, whose spell is already known, or that is no longer owed.
void clearStaleCoreFund(Bot& bot, CCharEntity* PChar, timer::time_point tick);
// The cheap weapon shopCheapWeapon would pick for this job, inside budget. 0 when none.
// hereOnly keeps that pick in the zone they are standing in.
auto smallPurseWeapon(CCharEntity* PChar, uint32 budget, bool hereOnly = false) -> uint16;
// A weapon this job can wear is sold at some price. hereOnly: this zone only. A closed counter still counts.
auto smallPurseWeaponAny(CCharEntity* PChar, bool hereOnly) -> bool;
// An unlearned spell scroll. While SMALL_PURSE is on, a sell, a bazaar, and the bag purge leave it until it is used.
auto keptScroll(CCharEntity* PChar, const CItem* PItem) -> bool;
// One early buy while SMALL_PURSE is on. True when a trip started.
auto shopSmallPurse(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// A core scroll already on this trip (or the sell that pays for one). A weapon buy is not one.
// A Sage, a hunt helper, a harem bot, or a bot already on an order or a mission. An exp invite does not apply.
auto playerHelpRole(const Bot& bot) -> bool;
auto coreShopTrip(const Bot& bot) -> bool;
auto leadsFieldParty(const CCharEntity* PChar) -> bool;
// Start that scroll trip for a mage who just joined a real player's party. here is not applied.
auto startCorePartyTrip(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// One party line once the trip is running and the party exists.
void sayCorePartyErrand(Bot& bot, CCharEntity* PChar, timer::time_point tick);
void releaseShop(Bot& bot, const char* why = nullptr); // drop the trip. why is the wage-on stop line. Off ignores it. An early buy that spent nothing waits five minutes
auto shopCheapArmour(CCharEntity* PChar) -> std::vector<ShopBuy>; // cheapest piece for each empty armour slot, if gil allows
void settleCharge(Bot& bot, CCharEntity* PChar);                  // a zone reload that undid a shop charge does not keep the item
auto shopGilBudget(CCharEntity* PChar) -> uint32; // gil one buy may spend, after SHOP_GIL_RESERVE and SHOP_GIL_SHARE
// Cheapest vendor that stocks itemId at this bot's rank. False when none do. open is false when every one is shut.
auto cheapestShelf(CCharEntity* PChar, uint16 itemId, uint32& price, uint16& zone, bool& open) -> bool;
// The open vendor shopForSupplies would walk to for this one item: nearest, then cheaper. False when none are open.
// hereOnly keeps that vendor in the zone the bot is standing in. The price is what the counter charges.
auto supplyShelf(CCharEntity* PChar, uint16 itemId, uint32& price, uint16& zone, bool hereOnly = false) -> bool;
// True when this job is missing a core spell a vendor sells. Cached on the bot for a minute.
auto coreSpellMissing(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// "wants scroll", once per bot per spell per hour.
void noteScroll(Bot& bot, CSpell* PSpell, uint16 zone, timer::time_point tick);
// charCreate's exclusive starter scroll. 0 when this spell is not one of the three.
// Cure EX is 4608, Dia EX is 4606, Stone EX is 4607. The shop scroll is the spell id plus 4608.
inline auto starterScrollItem(const uint16 spellId) -> uint16
{
    switch (spellId)
    {
        case 1:   return 4608;
        case 23:  return 4606;
        case 159: return 4607;
        default:  return 0;
    }
}
auto onShopTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
// Drops Regine's csid 603 without onEventFinish. Every option of that cutscene completes Flyers for Regine.
void abortOpenEvent(CCharEntity* PChar);
// csid 510 or 603 is Regine's only when the event target is Regine, or the zone is Port San d'Oria and the
// target is missing. A shop trip named Regine is not enough: that name stays set while the bot is elsewhere,
// and the same numbers are other cutscenes (a chocobo fail, a porter moogle, a waters NPC).
auto regineCutscene(const CCharEntity* PChar) -> bool;
// The open event is the menu of the vendor that just sold the scroll (that NPC, not a mission cutscene).
// Regine's 510 and 603 are not: option 0 reopens 510, and 603 is aborted instead.
auto shopMenuToClose(const CCharEntity* PChar, uint32 shopNpc) -> bool;
// Logs the stop only after the walk started, then drops the trip.
void noteShopStop(Bot& bot, const char* why);
// S415 R32 (PARTY_LOCAL_FIRST): a bot that leads a party (recruit row, or leader of 2+) keeps no shop trip that began
// before the lead, or while its party holds a camp / heads out / walks back, or to a vendor in another zone
// (bot_idle_party.h leadDropsShop). leadHoldsShop: that rule for a trip to vendorZone begun at `begun` (beginTrip refuses
// a new one); dropLeadShop: ends the trip it holds ("stops shopping: leads a party"). False / nothing with the switch off.
// S415 R33: errand: the first-spell party errand (startCorePartyTrip, partyErrand): never held. The row is recruitFor's.
auto leadHoldsShop(const Bot& bot, const CCharEntity* PChar, xi::ZoneId vendorZone, timer::time_point begun, bool errand = false) -> bool;
void dropLeadShop(Bot& bot, const CCharEntity* PChar);
void stopShopTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const char* reason); // close the menu and drop the walk
auto shopSellIfNeeded(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// SELL_LOOT: a trip to sell the surplus. Solo: a vendor in this zone, or the nearest one after a purchase failed for lack of
// gil. In a bot party: only a vendor in this town. True when a trip started.
auto shopLootIfNeeded(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// SELL_LOOT: the purge leaves this stack. value 0: a quest or wanted item, never deleted. useful: it goes after what is for sale.
auto lootForSale(const Bot& bot, CCharEntity* PChar) -> int;                                // stacks and pieces a vendor may have
auto lootDropSpare(const Bot& bot, CCharEntity* PChar, uint16 itemId) -> bool;               // HEALER_LOOT_FIRST: it would sell one more of this
auto lootHeldValue(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> uint32;         // HEALER_LOOT_FIRST: what a vendor pays for its loot
auto bazaarClaimed(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool;          // bazaarProtects; with SELL_LOOT only while the claim lasts
auto planKeeps(const Bot& bot, CCharEntity* PChar, const CItem* PItem, timer::time_point tick) -> bool; // an ingredient of a synth it is collecting for
auto keepsFirst(CCharEntity* PChar, const CItem* PItem, uint32 need, uint32 stack) -> bool;  // this slot is part of that reserve
auto lootSpared(const Bot& bot, CCharEntity* PChar, const CItem* PItem, uint32& value, bool& useful) -> bool;
void noteLootDeleted(uint32 value);
void noteTravelGil(sellloot::Hop kind, uint32 gil, bool partyTrip);
// SPELL_FUND_KEEP, HOP_PURSE_CAP: how long this bot's party goes on without it, by the drop, head-out, return and too-few
// clocks. No value: a part of the party is on another map process, or this bot is lent to one. trip: the camp walk, for a log.
struct PartyClock
{
    std::optional<std::int64_t> leftMs;
    const char*                 trip{};
    bool                        needed{}; // the leader, and nobody pulls at the camp until it is back
};
auto partyClock(const Bot& bot, CCharEntity* PChar, timer::time_point tick) -> PartyClock;
auto tooFewSinceMs(const CCharEntity* PLeader) -> std::int64_t; // bot_pull.cpp: when the camp went under its minimum. 0: it has not
void noteKeptGil(uint32 gil, bool forSpell); // a free road kept this much: SPELL_FUND_KEEP, else HOP_PURSE_CAP
// SPELL_FUND_KEEP: the gil this bot saves for the spells it still wants. need 0: it saves for none.
struct SpellSavings
{
    uint32           need{};
    std::string_view goal;
    uint32           buying{}; // the same for the scrolls on its shop trip's list. 0: it buys none of them
};
auto spellSavings(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> SpellSavings;
void noteGilHour(const Bot& bot, CCharEntity* PChar, timer::time_point tick); // the hourly line, and this bot's purse for it
auto healerGoalOwed(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool; // HEALER_SPELL_GOALS: Cure II is castable and not yet owned
// GIL_WAGE: sell surplus, or buy the next scroll or bronze piece, when the purse cannot pay.
// A bot party may do this between pulls. One member of a party at a time. The leader does not
// leave the camp zone (the party would follow). True when a trip started.
auto shopWageIfNeeded(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
auto wageSeller(uint32 charId) -> bool; // this bot is on a GIL_WAGE shop trip
void dropWageSeller(uint32 charId);     // logout. releaseShop already erases a trip that ends
auto shopHoldsLoot(const Bot& bot, CCharEntity* PChar) -> bool; // the bag purge waits while a sell can still happen

// Jeuno bazaar. BAZAAR false leaves every one of these dormant.
auto bazaarOn() -> bool;
auto bazaarStuckFixOn() -> bool;                                                   // BAZAAR_STUCK_FIX (bot_bazaar_stuck.h)
void noteBazaarStuck(const Bot& bot, bool offMesh, timer::time_point tick);         // a bazaar walk gave up: ban the spot, maybe cool down
void forgetBazaarStuck(uint32 charId);                                             // logout: drop the bot's BAZAAR_STUCK_FIX row
void forgetQuestFight(uint32 charId);                                              // logout: drop the bot's QUEST_FIGHT_FIX row
void bazaarStuckCensus(timer::time_point tick);                                    // hourly stucks/bans/cooldowns line, switch on only
void noteBazaarStock(Bot& bot, Activity which, const char* reason); // a fish, craft, or gather trip just ended
auto bazaarProtects(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool; // priced, or waiting to be priced
auto bazaarPreferSell(const Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool; // full bag, and a bazaar pays more than an NPC
auto startBazaar(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
auto onBazaarSit(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
void bazaarRelease(uint32 charId);
auto bazaarSitting(const Bot& bot, const CCharEntity* PChar) -> bool; // on the row, with a price set
void bazaarCloseMenu(Bot& bot, PacketSystem& packets, CCharEntity* PChar); // 0x109, so a party invite can land
void bazaarShut(Bot& bot, PacketSystem& packets, CCharEntity* PChar);      // zero prices and leave the menu, the packets a client sends to close
auto bazaarHoldZone(CCharEntity* PChar, xi::ZoneId zone, const position_t& pos, const char* source = "travel") -> bool; // true: travel waits while prices are cleared
auto bazaarHeldZone(const CCharEntity* PChar) -> std::optional<Place>;
auto bazaarHeldSource(uint32 charId) -> std::string; // a copy of the source; "travel" when none was stored
void bazaarDropHold(uint32 charId);
auto bazaarClearForTravel(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool;
auto beginFarmSit(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool; // Lower Jeuno row. EG farm parties only
auto townHasSellable(Bot& bot, CCharEntity* PChar) -> bool;                       // a bag item the bazaar pricer would list
void townBazaarBegin(Bot& bot, CCharEntity* PChar);                               // open that pricer here, not on the Jeuno row

// Idle city life. TOWN_LIFE false: every one of these returns without changing the bot.
auto townLifeOn() -> bool;
auto townAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool; // true: this tick is the mood
void townAdvance(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);    // empty zone: the clock only
void townRelease(Bot& bot, PacketSystem* packets, CCharEntity* PChar);                            // drop the mood, the sit, and /away
void townDropIfBusy(Bot& bot, PacketSystem& packets, CCharEntity* PChar);                         // a trip or a fight owns the tick: end the mood first
void townForget(uint32 charId);                                                                   // logout or handoff: the entry goes, held or not
auto townBazaarYield(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool;                // close a town sit before a real one; false: still closing
auto townAfk(const Bot& bot) -> bool;                                                              // the AFK mood is up; chat stays quiet
void noteTownWatch(const std::set<xi::ZoneId>& zones);                                            // zones a real player is in, once per tick
void townMinuteLine();                                                                            // moods per city, once a minute

// Cohort endgame gate. ENDGAME_WAKE off: endgameDutyReady is true and endgameWakeTick does nothing.
// The count is char_stats and char_jobs, never bot_pool.level or the card. Logs once per change:
// "bots: <cohort> <duty> asleep (<n>/6 at <level>)" and "bots: <cohort> <duty> wakes".
auto endgameDutyReady(uint8 cohort, std::string_view duty, uint8 level) -> bool;
void endgameWakeTick(timer::time_point tick);

// Endgame farm parties (Halvung, Mount Zhayolm, Aydeewa, then a Lower Jeuno bazaar).
// EG_FARM false: each of these returns without touching a bot, a party, or a pull.
auto canSellId(uint16 id) -> bool; // a drop a bazaar can list: not currency, gear, rare, ex, or a medicine
void egMaintain(std::vector<Bot>& online, PacketSystem& packets, timer::time_point now);
auto egAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool; // true: think stops here
auto egAllowsPull(const CCharEntity* PChar, const CMobEntity* PMob) -> bool; // false only for a farm party and a mob it will not take
auto egPlace(CCharEntity* PLeader, timer::time_point tick) -> std::optional<Place>; // the next farm camp, or empty when it should wait
auto egCampCenter(const CCharEntity* PLeader) -> std::optional<Place>; // S415 R37c: the eg run's picked cluster center (zone and mid)

// bot_auction.cpp — deposit surplus when freetail_storehouse_prices is loaded; otherwise list, collect, and bid.
// AH_ENABLED false leaves every hook dormant. AH_BUY false does not bid. A deposit has no fee; the gil is paid into inventory.
// PLAYER_ITEMS on: a missed bid is not granted. The want list buys, crafts, gathers, or hunts instead.
auto auctionProtects(const Bot& bot, CCharEntity* PChar, const CItem* PItem) -> bool; // the house, not a bazaar or a vendor
auto auctionHoldsReplaced(const Bot& bot, const CItem* PItem) -> bool; // prepare would delete this piece; list it instead
auto auctionHeldGear(const Bot& bot, CCharEntity* PChar) -> uint16; // prepare skips this id while a bid is open. PLAYER_ITEMS off: 0 keeps the grant
auto auctionHoldsAmmo(const Bot& bot, CCharEntity* PChar) -> bool; // restock skips the ammo grant; a bid comes first
void auctionGrantLate(Bot& bot, CCharEntity* PChar, timer::time_point tick); // PLAYER_ITEMS off: a bid that never happened still grants. On: it does not
auto auctionBusy(const Bot& bot) -> bool; // a trip is in progress, so the bag purge waits
auto auctionTripOpen() -> bool; // under AH_TRIPS_PER_MINUTE
auto auctionChargesFee() -> bool; // false when the storehouse pays a deposit and there is no listing fee
auto startAuction(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
auto onAuctionTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
void stopAuctionTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const char* reason); // close the counter and drop the walk
void auctionCensus(timer::time_point tick); // the ah line, only while AH_ENABLED is on
auto matListed(CCharEntity* PChar, uint16 itemId) -> bool; // AH_BUY, AH_BUY_MATS, and a bid matOffer would place (stock above the reserve when the storehouse is on)

// bot_citizen.cpp — pool bots who live in one city. CITIZENS 0 leaves every hook dormant.
auto citizenIds(const std::vector<PoolEntry>& pool) -> std::set<uint32>; // lowest char ids, at most CITIZENS
void placeCitizen(uint32 charId);                                        // CITIZEN_ZONE, beside a named NPC
void noteCitizenLogin(uint32 charId);
void noteCitizenLogout(uint32 charId); // drop the trip and its route; a citizen who has left does not hold a slot
// None is between visits. Go and Back are the walks; Stay is the time in the other city.
enum class CitizenTrip : uint8
{
    None,
    Go,
    Stay,
    Back,
};
auto citizenTripPhase(uint32 charId) -> CitizenTrip;
auto citizenTripActive(uint32 charId) -> bool; // Go, Stay, or Back: an empty zone must not freeze the walk
void citizenAct(Bot& bot, PacketSystem& packets, timer::time_point tick);
auto citizenVisitNote(const Bot& bot) -> std::string; // empty unless this citizen is on a trip
void citizenSkip(Bot& bot); // give up the current stop and pick another
void citizenPause(Bot& bot); // a player left the zone: the next walk is staggered again
void declineInvite(Bot& bot, PacketSystem& packets);
auto citizenReplyAllowed(const Bot& bot) -> bool; // one model reply per citizen per 20 seconds
void citizenReplyUsed(const Bot& bot);
auto sayAddressedToOther(CCharEntity* PSpeaker, const std::string& text) -> bool;
auto skippedNpc(const std::string& name) -> bool; // pretty name: a machine, object, or later-era system

// bot_combat.cpp
auto knowsAbility(CCharEntity* PChar, uint16 id) -> bool; // m_Abilities, or m_PetCommands for a blood pact
auto throttle(Bot& bot, uint32 key, uint32 targetId, timer::duration cooldown, timer::time_point tick) -> bool;
auto isTank(xi::Job job) -> bool; // PLD, WAR, NIN, RUN
auto isCaster(xi::Job job) -> bool;
auto knowsNoSpells(const CCharEntity* PChar) -> bool; // no spell this job can cast yet: fight in melee. A trust bit does not count
auto spelllessMelee(const CCharEntity* PChar) -> bool; // that mage, or a RDM, with nothing to cast: prey and rest like a weak melee
// WHM, BLM, or RDM who can cast, and is under level 10 or knows at most two damaging spells. Party casters are not this.
auto lowLevelMage(const CCharEntity* PChar) -> bool;
// That mage, alone, with enough MP to cast the opening spell and still have a second one.
auto lowMageOpening(const CCharEntity* PChar) -> bool;
// Alone, and under the bar the next fight uses: 80 HP and 50 MP when it will cast, otherwise 70 HP.
auto lowMageNeedsRest(const CCharEntity* PChar) -> bool;
auto lowMageCast(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, timer::time_point tick) -> bool;
// SOLO_LOG cast line. No work when the switch is off.
void noteSoloCast(Bot& bot, CCharEntity* PChar, CSpell* PSpell, CBattleEntity* PTarget);
auto isRanged(CCharEntity* PChar) -> bool;  // a ranger or corsair that fights with its ranged weapon
auto canShoot(CCharEntity* PChar) -> bool;  // any job with something to fire, enough to pull with
auto mainTank(CCharEntity* PChar) -> CBattleEntity*;
auto pulledHate(CCharEntity* PChar, CBattleEntity* PTarget) -> bool;
auto chasedOffTank(CCharEntity* PChar) -> bool;
auto healingWanted(CCharEntity* PChar) -> bool;
auto partyHealer(CCharEntity* PChar) -> CBattleEntity*;
auto withTrusts(const CCharEntity* PChar) -> std::vector<CBattleEntity*>; // the party, then each member's trusts
auto partyComp(const CCharEntity* PChar) -> partycomp::Comp; // S415 R25: healers (Cure at their level) and the tank, party + trusts
auto memberName(const CBattleEntity* PMember) -> std::string;               // a trust as players see it ("Iron Eater")
auto namedAs(const CBattleEntity* PMember, std::string_view name) -> bool;  // ignoring case, spaces and underscores
auto signetWorks(const CBattleEntity* PEntity) -> bool; // resting heals more and costs no TP here
auto healerBeside(const CCharEntity* PChar) -> bool;    // another living WHM, RDM, or SCH in the party
auto wantsRest(const CBattleEntity* PMember) -> bool;   // the out-of-fight kneel rest() and willRest share
auto cureUnanswered(const CCharEntity* PChar) -> bool;  // spell-less, asked, 20s, HP percent did not rise 5 from its floor
auto needsCleanse(const CCharEntity* PChar, const CBattleEntity* PMember) -> bool; // a WHM ailment from that list
void askForCure(Bot& bot, timer::time_point tick);      // the party's healer answers it first
void clearCureWait(uint32 charId);                      // logout: the 20s clock does not carry into the next session
void forgetPreyState(uint32 charId);                    // logout and handoff: the approach, the skips, and a road-hunt cooldown do not carry over
auto askedForCure(uint32 charId, timer::time_point tick) -> bool;
auto hateStatus(CCharEntity* PChar, CBattleEntity* PTarget) -> std::string;
auto raiseReady(CBattleEntity* PCaster, xi::Spell id) -> bool;    // the job casts it at this level; with RAISE_KNOWN_FIX, and has learned it
auto raiseReach(CBattleEntity* PCaster) -> raiseknown::Reach;    // Raise or Raise II: no, after a rest, now
auto raiseCastable(CCharEntity* PChar, xi::Spell id) -> bool;    // spell::CanUseSpell, but a Raise it can really cast now
auto raiseUnlearned(CCharEntity* PChar, xi::Spell id) -> bool;   // RAISE_KNOWN_FIX: a Raise its job has at this level and it never learned
auto raiseAsked(const std::string& text, CCharEntity* PSpeaker) -> bool; // a party line for takePartyRaise
auto restsToRaise(CCharEntity* PChar) -> bool;                   // a party member lies here, and this bot needs MP to raise it
auto deadToRaise(CCharEntity* PChar) -> CCharEntity*;
auto raiseShout(const std::string& lower) -> bool;                         // "raise", "rr", "raise me"...
auto noteRaiseShout(std::vector<Bot>& online, CCharEntity* PDead) -> bool; // one free raiser in the zone takes it
// A line of auto-translate phrases that includes Raise. One party raiser takes the body. True when the line was handled.
auto takePartyRaise(const std::vector<Bot*>& hearing, CCharEntity* PSpeaker) -> bool;
auto raiseCallFor(const Bot& bot) -> CCharEntity*;                         // the body this bot agreed to raise
auto raiseCallPending(const Bot& bot) -> bool;                            // a live raise call. A stale one is dropped here, same as raiseCallFor
// Dead real player in this party, same zone: walk to cast range, Raise, Tractor if the body is outside camp
// and Raise is not the spell this bot has. True while that owns the tick. follow() leaves a dead leader to this.
auto raiseErrand(Bot& bot, PacketSystem& packets, timer::time_point tick) -> bool;
auto raiserNearby(CCharEntity* PChar) -> bool;
auto pullRange(CCharEntity* PChar) -> float;
auto openPull(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, timer::time_point tick) -> bool;
auto prettyName(const std::string& name) -> std::string;
auto sleepLink(Bot& bot, PacketSystem& packets, CBattleEntity* PMob, const CBattleEntity* PBesides, timer::time_point tick) -> bool;
auto speedUp(Bot& bot, PacketSystem& packets, timer::time_point tick) -> bool;
auto asleep(const CBattleEntity* PEntity) -> bool;
void forgetSleepTries(uint32 mobId); // the monster died: its next spawn has the same id
auto knowsSleep(CCharEntity* PChar) -> bool; // has learned a sleep its level allows (MP and recast are not asked)
auto sleepsNow(CCharEntity* PChar) -> bool;  // alive, knows one and would spend the MP for it now (recast is not asked)
auto addNeedsSleep(CCharEntity* PChar, CBattleEntity* PTarget) -> bool;
auto conceal(Bot& bot, PacketSystem& packets, const CCharEntity* PGuide, timer::time_point tick) -> bool;
auto familyName(const std::string& name) -> std::string; // "Cure III" or "cure_iii" -> "cure"
auto canKeepUp(xi::Spell id) -> bool;                       // its effect can be seen, so it can be kept on someone
auto songDoes(xi::Spell id) -> const char*;                 // "accuracy" for a Madrigal; null for anything but a party song
auto rollDoes(uint16 abilityId) -> const char*;           // "attack" for Chaos Roll; null for anything but a roll
auto songsHeldBy(CCharEntity* PChar) -> int;
auto directivesOf(Bot& bot) -> Directives&;               // its instructions, cleared when its party has changed
auto describeDirectives(const Bot& bot) -> std::string;   // for the brain's roster and the bot's own chat
auto restraintFor(const std::string& word) -> uint16;   // the flag for "nukes", "weapon skills" and so on; 0 for anything else
auto songLadder(const std::string& words) -> std::vector<xi::Spell>; // "madrigal" or "accuracy song": that song's tiers, best first
void setMainTank(uint32 partyId, uint32 memberId);
auto chosenTank(uint32 partyId) -> uint32;

// bot_pull.cpp
// Members at the spot who count toward the arrival bar (alive, HP at least 70, within gather range).
struct ArrivedSpot
{
    int  count{};
    bool healer{};
};
auto arrivedSpot(const CCharEntity* PChar, const position_t& camp) -> ArrivedSpot;
void setPuller(CBattleEntity* PLeader, uint32 pullerId, bool fromArrived = false);
void stopPulling(CBattleEntity* PLeader);
void setCamp(CBattleEntity* PLeader);
// HUNTHELP_FIX: camp on the player's spot, this helper pulls, and the reach is the leash.
auto placeFollowCamp(CBattleEntity* PLeader, const position_t& pos, uint32 pullerId, float reach) -> bool;
void shiftFollowCamp(CBattleEntity* PLeader, const position_t& pos); // the player moved; an ordered follow camp follows
auto followCampLeashed(const CBattleEntity* PLeader) -> bool;
void releaseFollowLeash(CBattleEntity* PLeader); // the camp stays; later pulls use the normal reach
// Drops every follow camp this character leads or pulls. The party is gone: that character's own entry is erased.
void endFollowCamp(uint32 charId);
// None when something can be pulled. Range: nothing close enough. Con: close, and outside the level window.
auto huntFollowBlock(CCharEntity* PChar, const position_t& at, float reach, bool named) -> HuntPullBlock;
// Why pull() would hold before the first pull (waitingOn, including one fight), or empty when it would go.
auto followHoldSay(CCharEntity* PChar, const position_t& at) -> std::string;
// pullChoice writes the list before the follow gate can refuse. The gate keeps it or puts the old list back.
void commitPullChoice();
void rollbackPullChoice();
void markFollowCampPlaced(uint32 leaderId);
auto takeFollowCampPlaced() -> uint32;
void undoPlacedFollowCamp(uint32 leaderId);
void moveCamp(CBattleEntity* PLeader, const position_t& pos); // shift a camp the party picked; a set_camp order stays
void breakCamp(CBattleEntity* PLeader);
void dropCampIfLeft(CCharEntity* PChar); // a pull for a zone this leader has left, so a town party can head out
auto campSpot(const CCharEntity* PChar) -> std::optional<position_t>;
auto campBlocked(xi::ZoneId zone, const position_t& pos, uint32 exceptLeader) -> bool; // another party's camp is on this spot
auto partiesCamping(xi::ZoneId zone, uint32 exceptLeader) -> int;                     // other parties' pulls in this zone
auto tableCampActive(const CCharEntity* PChar) -> bool;                               // this party is camped on a table row
auto tableSpotCenter(const CCharEntity* PChar) -> std::optional<position_t>;          // the built spot this party is standing, if it has one
auto tableSpotRadius(const CCharEntity* PChar) -> float;                              // that spot's radius, or 0 when the party is on the old wander
// CAMP_DANGER: a link/add at camp (wipe false) or a wipe (true) at the party's camp spot in `zone` (none: nothing noted).
// `camp` is the Pull's camp: a camp more than 30 yalms off the spot center is not that spot.
// ground (CAMP_HOT_WIDER): where the dead of a wipe lay (campdanger::wipeGround).
void noteCampDanger(const CCharEntity* PChar, xi::ZoneId zone, const position_t& camp, bool wipe, timer::time_point tick,
                    const std::vector<campdanger::Ground>& ground = {});
// The id a camp's danger is booked under: the leader's built spot when the camp stands on it, else with `cells` the
// camp's zone and 40-yalm cell (campdanger::cellId), else 0.
auto campDangerSpot(const CCharEntity* PChar, xi::ZoneId zone, const position_t& camp, bool cells) -> uint32;
void campWipesLook(); // CAMP_HOT_BINDING: reads the shared wipe table into the danger book, once a minute at most
// DEATH_LOG: what a dead bot's party (or the bot alone) looked like. Asked once per death.
struct DeathScene
{
    bool                 campHere{};
    std::optional<float> campYalms;
    std::optional<bool>  pulled; // the killer was sent for by this camp's puller; empty with no camp here
    int                  mobs{};
    std::string          leader;
    uint32               party{}; // the leader's id, 0 alone
    int                  avg{};
    int                  size{};
    std::vector<deathlog::MobSeen> onIt; // the monsters counted in mobs
    uint32               sentFor{};      // the mob the puller last went for
    std::optional<deathlog::LinkFrom> link; // what a killer that was not pulled linked from
};
auto deathScene(CCharEntity* PChar, const CMobEntity* PKiller) -> DeathScene;
// CAMP_DANGER: a bot-only party's spot picks skip hot spots (campdanger::pickCoolFirst). Off or a real player: false.
auto hotPickOn(const CCharEntity* PLeader) -> bool;
auto campPreferredMob(const CCharEntity* PChar, const CMobEntity* PMob) -> bool;      // a table target in the stay's camp window (R35b: preywin::mobRanks)
// The row's group when the party's active stay, in this zone, is one whose pulls keep clear of monsters: DELKFUTT_TOUGH_26's
// row, or the Qufim row with QUFIM_NM_GUARD on. Else None.
auto campGuardGroup(const CCharEntity* PChar) -> bandcamps::Group;
auto campRowTarget(const CCharEntity* PChar, const CMobEntity* PMob) -> bool;         // PULLSAFE: in the active stay row's target list (any level)
auto campPlace(const CCharEntity* PChar) -> std::optional<Place>; // copy of the Pull camp; empty when the party has none
auto beingPulled(const CCharEntity* PChar, const CBattleEntity* PMob) -> bool;
auto linkersBeside(CMobEntity* PMob) -> int; // S415 R23: roaming camp-mates that would link (linkBeside counted)
auto pullerOut(const CCharEntity* PChar) -> bool; // S415 R23: the party's puller is out on a pull (not Waiting)
auto campRuleFor(const CCharEntity* PChar, bool assistOrder) -> bool; // S415 R24: combatTarget's camp rule (the Pull, not campSpot)
auto pull(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PLeader, timer::time_point tick) -> bool;
// PARTY_GATHER: starts (or restarts) this leader's gather clock. Called at "heading to camp" and at a
// wipe's "heading back". No-op while the switch is off.
void noteCampHeading(uint32 leaderId, timer::time_point tick, int partySize = 0);
// PARTY_GATHER (S4142R): the party size a heading stamps. Switch off: 0 and nothing is read. One map:
// members.size(). Split: the larger of that and accounts_parties (members on other maps count).
auto gatherPartySize(const CCharEntity* PChar) -> int;
void watchPull(CCharEntity* PChar); // every tick: what the pull under way is taking out of the party
void watchTooFew(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick); // S415 R27: a leader with too few at camp for 10 min breaks up
void watchIdleParty(Bot& bot, CCharEntity* PChar, timer::time_point tick); // S415 R27 item 4: "idle party" lines (logging only)
void noteIdlePull(uint32 leaderId, timer::time_point tick);                // S415 R27 item 4: this party just pulled ("is going for")
void noteIdleBlocker(uint32 leaderId, const std::string& why, timer::time_point tick); // S415 R27 item 4: a head-out hold, for the idle line
// S415 R19 (PARTY_LOCAL_FIRST): the party rests to full after a heavy pull (rest() kneels this member), and a wiped
// camp zone is unsafe for that level and below for 30 min (ms left, 0 when none). Both false / 0 with the switch off.
// S415 R20: the mark is this process's table and the one PLeader carries (char vars set at the wipe; another process).
auto partyRestAsked(const CCharEntity* PChar) -> bool;
// S415 R32 (PARTY_LOCAL_FIRST): after a lift (the short cap lifted, or the composition escape at step 2) the bounded
// window found only prey above it for a minute: the spot is dry. watchCampLevel moves the party (another spot of the row
// it has not left dry this stay, or another camp). clearCapDry starts it over (after the move).
auto capSpotDry(const CCharEntity* PLeader) -> bool;
void clearCapDry(const CCharEntity* PLeader);
// S415 R35 (PARTY_LOCAL_FIRST): the dry mark held 5 min with no move (pullcap::boundGiveUpStep). It no longer widens the
// window; watchCampLevel drops the camp instead (the row stays avoided 30 min), so the party re-picks or holds in town.
auto capDryGaveUp(const CCharEntity* PLeader) -> bool;
// The leader's Pull, when it is in the leader's zone. lookAt is the last pull() stage stamp
// (0: none). since is that stamp, or campAtMs when no stage has been stamped. pullOut: the stage is not Waiting.
// nullopt: no Pull in this zone (the caller does not drop).
struct CampStallLook
{
    std::int64_t lookAt{};
    std::int64_t since{};
    bool         pullOut{};
};
auto campStallLook(const CCharEntity* PLeader) -> std::optional<CampStallLook>;
// A head-out that ends in the camp zone starts the 10-minute look from now. The walk itself
// is longer than that, and pull() does not enter a stage while the leader is off the spot.
void notePullLook(CCharEntity* PLeader, timer::time_point tick);
// S415 R45: the composition cap binds this party's Pull now and the player has not waived it ("pull anyway"): decided as
// the Waiting look does (compCapOver on the Pull's zone and camp). false: no Pull, exempt, or no cap applies.
auto giveUpOfferCapped(const CCharEntity* PLeader) -> bool;
// S415 R37: the leader's camp-stay clock (bot_pull_clock.h), for bot_ai.cpp's watchPullClock. nullopt: party-local off,
// no Pull for this leader in its zone. due: pullclock::Due as int (0 none, 1 move, 2 give up); kind: pullclock::MoveKind
// as int (0 spot, 1 drop, 2 offer).
struct PullClockState
{
    int          due{};
    int          kind{};
    std::int64_t idleMs{};
    const char*  reason{}; // the last look's reason (pullclock::nameOf: a literal)
};
auto pullClockState(const CCharEntity* PLeader) -> std::optional<PullClockState>;
// S415 R37b: watchPullClock dropped this non-table camp spot: it is out for this party for 30 min
// (pullclock::DroppedSpots, zone + 30 yalms). clockDropHeld: the spot is out (false when party-local is off). sayHold: the
// caller has no other spot, so "<leader>'s party: no other camp, holding" is logged (once per dropped spot).
void noteClockDrop(const CCharEntity* PLeader, xi::ZoneId zone, const position_t& pos, timer::time_point tick);
auto clockDropHeld(const CCharEntity* PLeader, xi::ZoneId zone, const position_t& pos, timer::time_point tick, bool sayHold) -> bool;
// S415 R35: the prey window this party camps on (bot_prey_window.h): its con window by composition, cut at its own caps,
// from the whole party (size and healers, as when it picks a camp). PARTY_LOCAL_FIRST off: the old band, avg +1..+5.
// (bot_prey_window.h is included by bot_ai.cpp and bot_pull.cpp only: it brings bot_solo_pick.h along.)
auto partyPreyFit(const CCharEntity* PLeader, int level) -> preywin::Fit;
// QUFIM (CAMP_TABLE_WIKI, PARTY_LOCAL_FIRST): the fit of the members who will be at camp (bot_camp_arrive.h: the leader's
// zone or one zone line from it), sized as pullLevels sizes the present. nullopt: the switch off, an exempt party (a real
// player's, a farm), or the whole party arrives.
auto arrivingPreyFit(const CCharEntity* PLeader, int level) -> std::optional<preywin::Fit>;
// S415 R33: CAMP_TABLE on and this party (any member) has an active TableStay (bot_ai.cpp): where the bound applies.
auto tableStayActive(const CCharEntity* PChar) -> bool;
// S415 R35b: the prey tier (int of preywin::Tier) the party's active table stay was picked for, and (R35c) the stay's
// serial (a new stay, a new below-tier hold budget); nullopt: none.
struct StayTier
{
    int    tier{};
    uint32 serial{};
};
auto tableStayTier(const CCharEntity* PChar) -> std::optional<StayTier>;
// S415 R21: the mark is the asking party's own only (its leader's row, and the marks its own bots carry).
// S415 R22: a carried mark counts only when the leader it was set under leads this party or is still a member.
auto campUnsafeFor(const CCharEntity* PLeader, xi::ZoneId zone, int level, timer::time_point tick) -> std::int64_t;
// S415 R53 (PARTY_LOCAL_FIRST): ms left on this bot's party's wipe mark for `zone` (its leader, the party average; 0: none),
// for the wipe return. wipeMarkCampLeft: the same for the leader's own Pull zone, only on a bot-only camp (not a set_camp
// order, a farm, a mission-trip stop, or a real player's party; 0 otherwise), for the camp drop.
auto wipeMarkLeft(const CCharEntity* PChar, xi::ZoneId zone, timer::time_point tick) -> std::int64_t;
auto wipeMarkCampLeft(const CCharEntity* PLeader, timer::time_point tick) -> std::int64_t;
auto wipeCampKept(const CCharEntity* PLeader) -> bool; // CAMP_HOT_WIDER: an ordered camp, a trip's stop, a farm: never left for a wipe nearby
// S415 R36 (PARTY_LOCAL_FIRST): a partied bot died (killer: the mob that killed it, or null). bot_party_deaths.h.
void notePartyDeath(const CCharEntity* PChar, const CBattleEntity* PKiller, timer::time_point tick);
// S415 R36: the mob families this party may not pull or hunt in its zone now (2 deaths to it here in 15 min).
auto unsafeFamiliesFor(const CCharEntity* PChar, timer::time_point tick) -> std::vector<uint16>;
auto pullStatus(const CCharEntity* PChar) -> std::string;
auto pullChoice(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>; // the note to answer with, when the line says what to pull
auto pullChoiceText(const CCharEntity* PChar) -> std::string; // "Pulling only Siege Bat." or ""
auto pullOnlyList(const CCharEntity* PChar) -> std::string;   // "Siege Bat and Borer Beetle", or ""
auto recallPuller(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>; // "come back": the puller's note
auto pullAnyway(const std::string& text, CCharEntity* PSpeaker) -> std::optional<std::string>;   // the leader's "pull anyway": the puller's note
auto pullOutlook(CCharEntity* PPuller) -> std::string; // why there's nothing to pull, or ""
auto pullReport(CCharEntity* PPuller) -> std::string;  // what the puller is doing, for its answer
auto pullerOf(const CCharEntity* PChar) -> uint32;             // 0 when nobody pulls
auto realPlayerInParty(const CParty* PParty) -> bool;           // S415 R44c: a real player in THIS party (not the alliance)
auto playerWaivedCap(const CCharEntity* PChar) -> bool;        // S415 R44b: a player said "pull anyway" (composition cap off)
void askHealerSwap(uint32 leaderId);                           // S415 R44b: "swap for a healer" (bot_ai.cpp watchHealerSwap acts)
auto pullZoneIs(const CCharEntity* PChar, xi::ZoneId zone) -> bool; // the party's Pull camp is in this zone
auto hasPull(const CCharEntity* PChar) -> bool;                // the party has a Pull, whether or not anyone is pulling
auto pullMadeOnTrip(const CCharEntity* PChar) -> bool;         // S415 R29: that Pull was made by autoCamp while the leader bot was on a mission trip
void clearPullTripMark(uint32 leaderId);                      // S415 R30: that leader's trip ended (the Pull is a camp now)
// S415 R30 (5): a bot with no mission trip clears its Pull's madeOnTrip and its recruit row's onTrip.
// A cohort party between steps keeps the marks. onTrip does not change the camp hold.
void clearTripMarks(uint32 leaderId);
auto autoCamp(CCharEntity* PLeader, bool withPlayer) -> bool;
auto jugnerCampRefused(const CCharEntity* PLeader) -> bool; // NO_JUGNER_PARTY_CAMPS: a bot-only party may not camp in Jugner, where it stands
auto jugnerCampEnds(const CCharEntity* PLeader) -> bool;    // its Pull there, opened under the switch, has lost its excuse
void leaveJugnerCamp(CCharEntity* PLeader);                 // back to forming, so the head-out or the disband moves it on
// Split: a party just logged in from a handoff into a camp zone. Logs as members land.
void noteRemoteParty(CCharEntity* PChar);
auto canAct(CCharEntity* PChar) -> bool;
auto act(Bot& bot, PacketSystem& packets, CBattleEntity* PTarget, bool travelling, timer::time_point tick) -> bool;
auto followOrder(Bot& bot, PacketSystem& packets, timer::time_point tick) -> bool;

// Why travel() did not move. Refused* is a hold on purpose. Failed is any other miss.
// Only Failed counts toward leaving a pool party. Moved is a zone change or a handoff.
enum class TravelResult : uint8
{
    Moved = 0,
    RefusedEvent,      // refuseEvent: Sky, Sea, or Dynamis this bot must not enter
    RefusedZoneLoop,   // zoneLoopBlocked
    RefusedSwap,       // moveSwapHeld
    RefusedHarem,      // the Harem hunt gate
    RefusedBazaar,     // bazaarHoldZone
    RefusedZoneTravel, // zoneTravelHeld, the 30 minute drop
    RefusedPass,       // zonePassHolds, a short deferral
    RefusedFollow,     // zoneFollowHeld: own trips wait, and the party is not dropped
    RefusedMission,    // a mission, subjob, hourglass, or bag trip owns the move
    Failed,
    RefusedSea,        // KAZHAM_RIDE: over the sea to or from Elshimo, only the airship crosses
};

// fix66: true only inside deadLineCross's travel() call (DeadLineCrossScope). travel() then treats the move as the
// running walk's own, so a held mission does not refuse it.
auto deadLineCrossing() -> bool;
struct DeadLineCrossScope
{
    DeadLineCrossScope();
    ~DeadLineCrossScope();
    DeadLineCrossScope(const DeadLineCrossScope&)            = delete;
    DeadLineCrossScope& operator=(const DeadLineCrossScope&) = delete;
};
auto travel(CCharEntity* PChar, xi::ZoneId zone, const position_t& pos, const char* source = "travel") -> TravelResult;
// refuseEvent and the harem hunt gate, the checks travel() runs before a handoff.
auto travelRefused(CCharEntity* PChar, xi::ZoneId dest, const char* source) -> bool;
// Shop, fish, craft, bazaar, and auction own the bot until the trip ends. For a minute after one of
// those changes zone, a starter, solo, farm, gather, prey, roam, or recruit trip does not zone the
// other way, and the reverse is true too. Same-zone moves are not held.
auto errandBusy(const Bot& bot) -> bool;
void noteMoveSwap(CCharEntity* PChar, xi::ZoneId dest, const char* source);
auto moveSwapHeld(CCharEntity* PChar, xi::ZoneId dest, const char* source) -> bool;
// A first-spell shop is leaving a farm zone. The minute's hold would keep the route from ever stepping.
void clearMoveSwap(uint32 charId);
// Walked zone lines and warps. The 30-minute drop, the follow-only hold (source "follow" still
// crosses), and the same five-destinations counter travel() uses, including its caller census.
auto walkZoneHeld(CCharEntity* PChar, xi::ZoneId dest, const char* source) -> bool;

// Finite, and each axis inside ±100000. Wider than the chars row: a path may still step through it.
auto positionOk(const position_t& pos) -> bool;
// chars.pos_* and the home columns are float(7,3). Finite, and |v| <= 9999.999 on x, y, and z.
// A wider value fails the UPDATE.
auto charsPosOk(const position_t& pos) -> bool;
// Once per bot per source: `bots: <name> bad position <x,y,z> from <source>`.
void noteBadPosition(CCharEntity* PChar, const position_t& pos, const char* source);
// Once per bot per hour: `bots: <name> bad position <x> <y> <z> in <zone> from <caller>`.
void noteSavePosition(const std::string& name, uint32 charId, const position_t& pos, uint16 zone, const char* caller);
// Bad pos: log once and replace pos (and zone, when the home point names one) with the home point.
// False when the home point is unusable too, so the caller must not write the position.
// A value outside the chars column is bad. A home point that had to be repaired is not used.
auto keepPosition(CCharEntity* PChar, position_t& pos, xi::ZoneId& zone, const char* source) -> bool;
// loc.p or the home point is not a position the chars row can store. Log once. When x and z fit
// the column, snap to the navmesh, then the last settled spot; the home point is the last resort.
// A home point that had to be repaired is not copied. Sets UPDATE_POS when loc.p changes.
void repairPosition(CCharEntity* PChar, const char* source);

// Disappear, a zone request, or no zone yet. A character in that state is not invited.
auto charZoning(const CCharEntity* PChar) -> bool;
// Engaged, a battle target, hate already recorded, or a mob that already has this character targeted.
auto underAttack(CCharEntity* PChar) -> bool;
// The mob this bot reserved in a starter zone. Dropped when it stops going after that mob.
void releaseCrowdHold(uint32 charId);

// True when charId is already in the leader's party or alliance. The in-memory list drops a
// member for the zone change; accounts_parties still has the row, and that row is checked too.
auto groupedWith(const CCharEntity* PLeader, uint32 charId) -> bool;
// Any accounts_parties row for this character. groupedWith(self) does not look, and a leftover row
// still makes the next party insert fail.
auto partyRow(uint32 charId) -> bool;
// S415 R36: a real player's party accept of a pool bot's invite that would insert the bot's party row twice is held
// (bot_join_guard.h playerAcceptHeld). OnIncomingPacket swallows the packet when true.
auto holdPlayerAccept(CCharEntity* PPlayer) -> bool;
// partyRow, remembered for two seconds after a hit and one second after a miss.
// A zone-in clears PParty before that row is loaded again. The idle home walk
// must not treat that gap as free, and it must not SELECT on every later tick.
auto partyRowRecent(uint32 charId) -> bool;
auto partyRowIdRecent(uint32 charId) -> uint32; // S415 R18: accounts_parties.partyid (0: no row), cached as partyRowRecent
// The row has PARTY_LEADER, and partyid == allianceid when the character is in an alliance.
auto partyRowLeads(uint32 charId) -> bool;
// enterZone just loaded this character. PParty can stay null until ReloadParty.
// A party row holds the home walk and stillLeads only until this window closes.
void notePartyGap(uint32 charId);
auto partyGapOpen(uint32 charId) -> bool;
// A pool bot, loaded, not zoning, party pointer already null, and the zone-in gap has closed.
// The row is dropped only when no other member of that party is loaded on this map.
// A leader row takes the other members' rows with it. A real player's row is never deleted.
auto releaseStaleParty(CCharEntity* PChar) -> bool;
void dropOuting(uint32 charId); // the head-out stored under this leader; cleared when they log out

// MP a healer keeps for an emergency cure. Other spells wait. Cures, -na, and Raise still spend it.
// Cached for a second so a tick isn't a settings lookup on every cast.
inline auto healerMpReserve() -> uint8
{
    static uint8             cached = 20;
    static timer::time_point until{};
    const auto               now = timer::now();
    if (now >= until)
    {
        const auto pct = settingOr<uint32>("bots.HEALER_MP_RESERVE_PCT", 20);
        cached         = static_cast<uint8>(pct > 100 ? 100 : pct);
        until          = now + std::chrono::seconds(1);
    }
    return cached;
}

// Party level band. LEVEL_WINDOW is logins and balance only; invites use this.
auto partySpread() -> int;
auto fitsBand(int center, int lo, int hi, int level) -> bool; // lo > hi when there is no other member yet

// Where a band of this level forms. Town, and up to two entrance zones. spot is the town stand.
struct PartyMeet
{
    xi::ZoneId town{};
    xi::ZoneId door{};
    xi::ZoneId door2{};
    Place      spot{};
};

// The gathering spot for this level. A Windurst bot at 12-17 uses Mhaura; anyone already in a spot stays there.
auto partyMeetFor(uint8 level, uint8 nation, xi::ZoneId here) -> PartyMeet;
auto partyMeetZone(xi::ZoneId zone, const PartyMeet& meet) -> bool;
// The six starter fields and the three nations' cities. No stranger is asked here.
auto partyQuietZone(xi::ZoneId zone) -> bool;
// Centre of the recruit band: the recruit row, else the party's average, else this bot's level.
auto partyBandCenter(const CCharEntity* PChar) -> int;
auto partyBandRange(int center) -> std::pair<int, int>; // centre ± PARTY_LEVEL_SPREAD, clamped to 1..75
// A stranger may be asked in this zone. The band is 10 or higher, the zone is not quiet,
// and it is that band's gathering zone or one of its camps.
auto partyStrangerZone(const CCharEntity* PLeader, xi::ZoneId zone) -> bool;
// A /seek player, or an invite already queued for one. The player's zone is this party's
// meet town, a door, or its camp once a camp is picked. A quiet zone and a band under 10 never qualify.
auto partySeekerZone(const CCharEntity* PLeader, xi::ZoneId zone) -> bool;
// This party is standing in the camp it already picked. A findCamps spot has no kCamps row, so
// partyStrangerZone is false, but the party is not walked back to town from there.
auto partyAtOwnCamp(const CCharEntity* PChar) -> bool;
// The party's stay is a QUFIM_BAND_CAMPS / DELKFUTT_BAND_CAMPS row here and this character is not at its built spot.
auto bandCampOffSpot(const CCharEntity* PChar) -> bool;
// True when a real player is in this party.
auto partyHoldsPlayer(const CCharEntity* PChar) -> bool;
// A bot party at band 10+ standing anywhere else is pointed at its gathering town. A real player's party is left there.
void holdPartyToBand(Bot& bot, CCharEntity* PChar);
void setPartyMeet(Bot& bot, const Place& spot); // one log line; a walk aimed at another zone is dropped
void retargetPartyMeet(Bot& bot);              // after a job or level change: the town for the level they are now
void clearPartyMeet(Bot& bot, bool endWalk = true);

// Recruiting a party up to six. The map lives for the process; logout drops that leader's row.
void beginRecruit(CCharEntity* PLeader, timer::time_point now);
void endRecruit(uint32 leaderId, timer::time_point now); // disband: the leader waits before starting another
void dropRecruit(uint32 charId);                         // logout, no cooldown
// The leader is about to leave or log out. Every other member is noted. takeLeadDryStay moves this leader's
// dry camp rows once that leader is someone else. A member who is between zones is not in a zone list;
// their accounts_parties.partyid is the new leader after SetLeader. dropIfUnmoved: the party change has
// already been attempted, so a note that did not move is dropped. A note that could not be read is kept.
void noteLeaderDryStay(const CCharEntity* PChar);
void takeLeadDryStay(uint32 leaderId, bool dropIfUnmoved);
auto leaderCooling(uint32 charId, timer::time_point now) -> bool;
auto recruitLeaderIds() -> std::vector<uint32>;
auto recruitByLeader(uint32 leaderId) -> PartyRecruit*;
auto recruitFor(const CCharEntity* PChar) -> PartyRecruit*; // this leader, or the party's, retargeted when the lead moves
void recruitInvited(uint32 leaderId, timer::time_point now);

// PARTY_MAKE_ROOM (default false). A full bot-led party lets one bot leave so a real player can join.
auto partyMakeRoomOn() -> bool;
// asksToJoinPlain and wantsParty are bot_join_words.h. "room for" and "need a <job>" only while PARTY_MAKE_ROOM is on.
auto asksToJoin(const std::string& text) -> bool;
// True when this line was a join ask, or a yes or a no to a full-party offer, and this handled it.
// replyOwned: a Harem or JP reply already took the line. An open offer is still accepted or declined.
// A new join ask is not.
auto partySwapChat(std::vector<Bot>& online, const std::vector<Bot*>& heard, CCharEntity* PSpeaker, uint8 kind, const std::string& text, bool replyOwned) -> bool;
void partySwapMaintain(std::vector<Bot>& online, PacketSystem& packets, timer::time_point now);
void partySwapSeek(std::vector<Bot>& online, timer::time_point now); // Seek Party flag, within 40 yalms, one offer
// The bot who left walks away. True when this tick is that walk.
auto partySwapTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick) -> bool;
auto partySwapHolds(uint32 leaderId, timer::time_point now) -> bool;  // the open slot is waiting on a real player
auto partySwapSkips(uint32 charId, uint32 leaderId, timer::time_point now) -> bool; // this bot just left that leader
// True while this name was just invited, or did not accept and is inside the 10 minute hold.
// The hold is by name and outlives the recruit. Accepting clears it.
auto inviteCooling(const std::string& name, timer::time_point now) -> bool;
void askHeadOut(CCharEntity* PMember); // a real player's "head out": leave for a camp even under six
void noteDepartAsked(uint32 leaderId); // a new leave request: the town-refusal count starts over

// bot_move.cpp
auto makePathFind(CCharEntity* PChar) -> std::unique_ptr<CPathFind>;
void settle(Bot& bot);
auto combatSpot(CCharEntity* PChar, CBattleEntity* PTarget, float range) -> std::optional<position_t>;
// A stand on a ring around `around` (an NPC).
// Empty when the mesh query was deferred. With PATH_BUDGET_MS at 0 this is never empty.
auto ringAround(CCharEntity* PChar, const position_t& around, float reach = 0.0f) -> std::optional<position_t>; // reach: bot_npc_reach.h slotRadius
// Goal: walk to point. Later: the mesh query waits; point is the stand to keep walking toward, not a give-up.
// Stop: the point was dropped or the walk was given up.
enum class WalkTake : uint8_t
{
    Goal,
    Later,
    Stop,
};

struct WalkPick
{
    WalkTake   take{ WalkTake::Stop };
    position_t point{};
    float      stop{}; // what to give moveToward as its `within` for this point. NPC_REACH_FIX off: the caller's own
};
auto guardWalk(CCharEntity* PChar, const position_t& pos, float within, timer::time_point tick, std::string_view what) -> WalkPick;
auto takeStuck(uint32 charId) -> bool; // true once, the tick after a give-up
auto walkBlocked(uint32 charId, const position_t& pos) -> bool; // guardWalk already gave up on this stand
auto walkGaveUpOffMesh(uint32 charId) -> bool;   // the give-up was "off mesh" (read before clearStuck)
void clearStuck(uint32 charId);        // the errand was dropped; a later walk to a new place may try
void forgetPathTrack(uint32 charId);   // logout and handoff: the path row does not outlive the bot
// True while the pool zone-loop drop is in effect for this leader or this camp zone.
auto zoneLoopAvoids(const Bot& bot, uint32 otherId, xi::ZoneId camp, timer::time_point now) -> bool;
// A step to the side while a real player has been facing this bot, or empty when there is nothing to do.
auto asideStep(CCharEntity* PChar, timer::time_point tick) -> std::optional<position_t>;
void notePathCensus(timer::time_point tick);
void noteGapCensus(timer::time_point tick); // top 10 zone pairs whose route could not be planned, once an hour

// CAMP_SPOTS (default false). GM marks from !botcamp, and the off switch on a built spot.
// False: bots keep the built spots and ignore both. The commands still save. Read again each tick.
inline auto campSpotsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_SPOTS", false); });
}

// CAMP_TABLE_WIKI (default false). With CAMP_TABLE on, the party table pick uses kWikiCamps (bot_camps_wiki.h,
// Campsitarus camps, bands from this server's mob levels) for levels 10-75, then kCamps when no such row gives a camp.
// False: kCamps.
// The spec named this CAMP_TABLE, but that key already exists (the level-table pick itself), so it has its own key.
inline auto campTableWikiOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_TABLE_WIKI", false); });
}

// CAMP_ANCHORS (default false). With CAMP_TABLE_WIKI on, a kWikiCamps row with a Campsitarus anchor
// (bot_camp_anchor.h) gets anchor spots at startup, and a party pick takes a free anchor spot with prey before today's
// pick. Pulls still come from the row's targets, nearest the anchor first. False: no anchor spots, today's pick.
// The spec named this CAMP_SPOTS, but that key already exists (GM camp marks), so it has its own key.
inline auto campAnchorsOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.CAMP_ANCHORS", false); });
}

// CAMP_ANCHORS: a built spot standing on a row's anchor (index kAnchorSpotBase and up), never a GM mark.
auto campAnchorSpot(const camps::Spot& spot) -> bool;
// CAMP_ANCHORS: once an hour, "bots: camp anchors hour: <zone> anchor <n> pick <m>, ..." (wiki-row party stays seen
// that hour, on an anchor spot vs today's pick). Called once a minute; silent while the switch is off.
void campAnchorHour(timer::time_point tick);
// PARTY_COHESION. A camped member of a bot party may not start this solo errand. Counts the block for the hour line.
// kind is cohesion::Drift. False with the switch off.
auto cohesionBlocksDrift(const Bot& bot, CCharEntity* PChar, uint8 kind) -> bool;
// PARTY_COHESION: the hour line (hand-offs, blocked drifts). Nothing with the switch off.
void cohesionHour(timer::time_point tick);

// CAMP_TABLE_WIKI: at startup, after warmFootReach: which kWikiCamps zones a party walks to from Jeuno and the nation
// cities (logs each unreachable zone once). The pick also builds it on first use.
void warmWikiCampReach();

// A GM mark's claim id. Built ids are (zone << 16) | (row << 4) | index, and zone ids sit under 1024,
// so the top bit is free. The text a GM types is "gm-<n>", the row id in bot_camp_spots.
inline constexpr uint32 kGmSpotBit = 0x80000000u;

inline auto campSpotIsGm(const uint32 id) -> bool
{
    return (id & kGmSpotBit) != 0;
}

inline auto campGmDbId(const uint32 id) -> uint32
{
    return id & ~kGmSpotBit;
}

inline auto campGmRuntimeId(const uint32 dbId) -> uint32
{
    return dbId == 0 ? 0u : (kGmSpotBit | dbId);
}

// bot_world.cpp
// Built once at startup from each camp zone's mobs.yaml (spawn points and roam regions).
// rememberCampSpot replaces a built spot with the same id, or appends one. GM marks are a separate list.
void buildCampSpots();
auto campSpotsForRow(uint16 row) -> std::vector<camps::Spot>;
auto campSpotById(uint32 id) -> std::optional<camps::Spot>;
auto campBuiltSpots() -> std::vector<camps::Spot>; // every built spot, including one a GM has switched off
auto campSpotCrowd(uint32 spotId) -> int; // solos, plus pending and confirmed party claims, one per camp key
void rememberCampSpot(camps::Spot spot);

// bot_camp_cmd.cpp. Loaded at startup. A command updates this process at once and bumps bot_camp_rev.
// refreshCampMarks reloads from the DB when that counter moves, so other map processes catch up.
void loadCampMarks();
void refreshCampMarks();
// Enabled marks in this zone whose band overlaps [lo, hi], as spots on `row`. Empty while CAMP_SPOTS is off.
auto campMarkSpots(uint16 zone, uint16 row, uint8 lo, uint8 hi) -> std::vector<camps::Spot>;
// An enabled mark. Empty while CAMP_SPOTS is off, when the mark is off or removed, or when the id is not a mark.
auto campMarkByRuntime(uint32 runtimeId) -> std::optional<camps::Spot>;
auto campMarkLabel(uint32 runtimeId) -> std::string; // the mark's name, or empty
auto builtSpotOff(uint32 spotId) -> bool;            // a built spot a GM switched off. False while CAMP_SPOTS is off
// !botcamp. charName is the character, never an account. The lines are for that caller only.
auto botCampLines(const std::string& charName, uint16 zone, float x, float y, float z, const std::string& line) -> std::vector<std::string>;
// Claims live in CampClaims (bot_camp_claims.h). These wrap that machine: a party owner is the
// camp key, a solo owner is the character. A solo claim does not replace a party claim.
// Lookups never release one. sweepCampClaims marks a missing owner gone and sweeps, once a tick.
// releaseClaimsOnSpot drops every claim naming that id. releaseUnresolvedCampClaims does the same
// for every claim whose spot no longer resolves.
auto campClaims() -> CampClaims&;
auto builtCampSpotIds() -> std::vector<std::pair<uint32, uint16>>;
void syncCampClaims(); // marks, the built off list, and CAMP_SPOTS, then drop claims that no longer resolve
void releaseUnresolvedCampClaims();
// pending: commit. Arrival confirms with pending false.
// False: the spot is gone or full, or a solo claim lost to a party hold. The previous hold stays.
// Party claims are stored on campKey, the key the caller already chose. 0 refuses a party claim.
// A solo call leaves campKey unused. soloBlockedByParty is the party-hold refusal.
// The party may take this spot: it admits, the key is real, and the spot is free once the
// leader's own solo claim on it is set aside. Does not commit or arrive.
auto partySpotOpen(uint32 charId, uint32 spotId, uint32 campKey) -> bool;
auto claimCampSpot(uint32 charId, uint32 spotId, bool party, bool pending = false, uint32 campKey = 0) -> bool;
auto claimNextSpot(uint32 charId, uint32 nextId, uint32 campKey) -> bool; // keep the confirmed spot; hold nextId pending until arrival
auto soloBlockedByParty(uint32 charId) -> bool;                           // this character's party already holds a camp claim
void clearCampNext(uint32 campKey);                       // walkCut: drop the pending next; the spot underfoot stays
void clearPartyArrivalGrace(CCharEntity* PChar);          // returnUntil reset or a new outing: the claim stays
void releaseClaimsOnSpot(uint32 spotId); // pending or confirmed party claims, and solo claims, whose spot is this id
void dropRemovedCampSpot(uint32 runtimeId); // claims, stays, walks, and solo holds that still name a mark just removed
void releaseSoloSpot(uint32 charId);
void releasePartySpot(uint32 charId); // the party's claim, and only when this character leads it
void releaseCampSpot(uint32 charId);  // this character's solo claim, and the party claim when they lead
void releaseCampClaim(uint32 campKey);
void releasePartyClaim(uint32 partyId); // the claim stored for this party's camp key
void sweepCampClaims(const std::unordered_set<uint32>& campKeys, const std::unordered_set<uint32>& solos);
auto campKeyForParty(uint32 partyId) -> uint32; // 0 when this party has not committed to a table camp
auto ownerPartyId(uint32 charId) -> uint32; // 0 when this character is not in a party in memory
auto leadsItsParty(uint32 charId) -> bool;
auto campSpotFree(uint32 spotId, uint32 selfId, bool party) -> bool;
auto afterEra(uint16 zoneId) -> bool; // Abyssea, and zones numbered 256 and up
auto findCamps(uint8 level) -> std::vector<Place>;
auto campZoneNames(uint8 level, std::size_t count) -> std::vector<std::string>;
auto inStartingArea(xi::ZoneId zone) -> bool; // West/East Ronfaure, North/South Gustaberg, West/East Sarutabaruta
auto regionNation(xi::ZoneId zone) -> std::optional<uint8>; // 0 San d'Oria, 1 Bastok, 2 Windurst, when this zone is that nation's city or its neighboring fields
auto starterNation(xi::ZoneId zone, uint8 home) -> uint8; // regionNation, or home when this zone is Jeuno or anywhere else
auto otherStartingZone(uint8 nation, xi::ZoneId here) -> std::optional<xi::ZoneId>; // the nation's other starting zone; nation >= 3 uses the pair `here` is in
auto soloPlace(uint8 level, uint8 nation) -> std::optional<Place>; // a spot in that nation's starting zones; nation >= 3 uses all six

// ZONE_PRESENCE. presenceMaintain is the 60-120s check. presenceLogin is the CAMP_CHANCE placement.
// presenceArmLogin starts the walk once the character is in the world. Each returns immediately unless ZONE_PRESENCE
// and ACTIVITIES are both on. presenceWarm caches the on-foot search from every road-table zone (startup).
struct PresenceLogin
{
    uint16 zone{};
    bool   party{};
};
void presenceMaintain(std::vector<Bot>& online, timer::time_point now);
auto presenceLogin(uint8 level, uint8 nation, uint32 charId, const std::vector<Bot>& online) -> PresenceLogin;
auto presencePlace(uint16 zone, uint8 level, uint32 charId, bool party) -> std::optional<Place>; // a camp in that zone. null when a solo claim is refused
// False: the bot stays where login placed it, counted as inbound there for a while and not re-sent to that zone.
auto presenceArmLogin(Bot& bot, CCharEntity* PChar, uint16 zone, bool party, timer::time_point now) -> bool;
void presenceWarm();
// S415 R1. The zone a ZONE_PRESENCE fill is pinned to (walking there, or arrived and inside its stay), or 0.
// Always 0 with ZONE_PRESENCE off. Invites, recruit picks, party meets and mission trips leave a pinned fill alone,
// except a real player's invite and a bot party forming inside that zone (presence::stayRefuses).
auto presencePinned(const Bot& bot, timer::time_point now) -> uint16;
auto starterSpotExists(uint8 level, uint8 nation) -> bool; // soloPlace would find a camp. Cached per level and nation; no navmesh
// CROWD: the lighter of that nation's two starter zones, then a spawn with fewer bots nearby.
// stay is kept when it is not heavier by more than one. from, when staying, prefers a spawn past hunt range.
auto spreadStarter(uint8 level, uint8 nation, xi::ZoneId stay, const position_t* from) -> std::optional<Place>;
void noteCrowdCensus(timer::time_point now); // once an hour, and only while CROWD is on
// later: the search waited. point is not a placement. required runs it anyway (a login, a trip, a stored camp).
struct SpotNear
{
    bool       later{ false };
    position_t point{};
};
auto spotNear(xi::ZoneId zone, const position_t& around, float minRadius, float maxRadius, bool required = false) -> SpotNear;
auto nearRealPlayer(xi::ZoneId zone, const position_t& pos, float leeway) -> bool; // a real player, not a pool bot, within leeway of pos
auto realPlayerAt(xi::ZoneId zone, const position_t& pos, float leeway) -> CCharEntity*; // that player, or null. A missing zone is null
auto leaveForPlayers(const CCharEntity* PChar, const CMobEntity* PMob) -> bool;    // a real player's fight or claim, or within PLAYER_LEEWAY of one outside the party
void placeAt(uint32 charId, const Place& place);
void placeAtHome(uint32 charId);
auto floorBesideCutOff(CZone* PZone, const position_t& saved, float clearance, std::string_view name) -> std::optional<position_t>; // HOMEPOINT_FIX, city login
auto homeSpot(xi::ZoneId zone) -> std::optional<position_t>; // near a random NPC or mob spawn in the zone, for a character standing at (0,0,0)
auto playerZones(const std::set<uint32>& botIds) -> std::map<xi::ZoneId, PlayerZone>;
auto occupiedZones() -> std::set<xi::ZoneId>; // non-pool characters present; rebuilds the per-tick real-player list

// bot_http.cpp
struct HttpResult
{
    int         status{}; // 0 when there was no HTTP answer at all
    std::string body;     // the reply body, or what went wrong
};
auto httpPost(const std::string& url, const std::string& apiKey, const std::string& body, int timeoutSeconds) -> HttpResult;
// The chat endpoint. Missing key is empty. One default, so the callers do not each repeat it.
inline auto llmUrl() -> std::string
{
    return settingOr<std::string>("bots.LLM_URL", std::string());
}

// bot_orders.cpp
struct OrderPlan
{
    Bot*                 bot{};
    std::optional<Order> order; // none when the bot can't do it
    std::string          note;  // what it was asked and whether it's doing it, for its chat reply
    bool                 quiet{}; // one of several bots given the same job: only the first answers
};
auto planOrder(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> std::vector<OrderPlan>;
auto isHeadOutLine(const std::string& text) -> bool; // "head out", "ready", and the other leave-for-camp phrases
auto isMoveOnLine(const std::string& text) -> bool;  // "let's go" or "move": accept a camp the party was offered
auto takeMoveOffer(const std::string& text, CCharEntity* PSpeaker) -> bool; // true when that offer was accepted
auto parsesOrder(const std::string& text, const std::vector<std::string>* names = nullptr) -> bool;
auto autoTranslateRaise(const std::string& text) -> bool; // "{ Raise } { Can I have it? } (F-8)": a raise request, not a cast
auto suppressOrderFallback(const std::string& text) -> bool; // negated follow, or "where are you from"
auto orderSubject(const std::string& text, OrderKind kind, CCharEntity* PSpeaker) -> CBattleEntity*;
auto pullerRank(xi::Job job, uint8 level) -> int;

// bot_brain.cpp
struct BrainOutcome
{
    uint64                 id{};
    bool                   answered{}; // false when the model didn't answer: fall back to the keyword parser
    std::vector<OrderPlan> plans;      // empty when it decided there was nothing to do
};
auto askBrain(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& bots) -> uint64;
auto brainOutcomes(std::vector<Bot>& online) -> std::vector<BrainOutcome>;

// bot_chat.cpp
// Channel tests. Shout is shout only: yell is a broadcast, and the hunt-help copy that includes it stays in that file.
inline auto isTell(const uint8 kind) -> bool
{
    return kind == MESSAGE_TELL;
}

inline auto isParty(const uint8 kind) -> bool
{
    return kind == MESSAGE_PARTY || kind == MESSAGE_NS_PARTY;
}

inline auto isSay(const uint8 kind) -> bool
{
    return kind == MESSAGE_SAY || kind == MESSAGE_NS_SAY;
}

inline auto isShout(const uint8 kind) -> bool
{
    return kind == MESSAGE_SHOUT || kind == MESSAGE_NS_SHOUT;
}

inline auto isGroup(const uint8 kind) -> bool
{
    switch (kind)
    {
        case MESSAGE_PARTY:
        case MESSAGE_NS_PARTY:
        case MESSAGE_LINKSHELL:
        case MESSAGE_NS_LINKSHELL:
        case MESSAGE_LINKSHELL2:
        case MESSAGE_NS_LINKSHELL2:
            return true;
        default:
            return false;
    }
}

inline auto isBroadcast(const uint8 kind) -> bool
{
    switch (kind)
    {
        case MESSAGE_SAY:
        case MESSAGE_NS_SAY:
        case MESSAGE_SHOUT:
        case MESSAGE_NS_SHOUT:
        case MESSAGE_YELL:
        case MESSAGE_UNITY:
        case MESSAGE_JP_ASSIST:
        case MESSAGE_NA_ASSIST:
            return true;
        default:
            return false;
    }
}

// PANEL_CHAT (default false). Test server only: speak rows from bot_panel_say. Off, that table is not read.
inline auto panelChatOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PANEL_CHAT", false); });
}

// PANEL_GM (default false). Test server only: run rows from bot_panel_gm as that character. Off, that table is not read.
inline auto panelGmOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PANEL_GM", false); });
}

void startChat();
void handleChat(std::vector<Bot>& online, const std::set<std::string>& botNames);
void chatter(std::vector<Bot>& online, const std::set<std::string>& botNames, timer::time_point tick);
void deliverChat(std::vector<Bot>& online, PacketSystem& packets);
// One poll of bot_panel_say. No query while PANEL_CHAT is off. The send is sendPanelLine.
void pollPanelChat(std::vector<Bot>& online, PacketSystem& packets);
// One poll of bot_panel_gm. No query while PANEL_GM is off. The line goes through CCommandHandler::call.
void pollPanelGm();

// PANEL_PLAYERS (default false). Test server only: one row per real player in bot_panel_players.
// Off, nothing is written and the table is not queried.
inline auto panelPlayersOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PANEL_PLAYERS", false); });
}

// One pass every 2 seconds while PANEL_PLAYERS is on. Off, the only queries are one DELETE of
// this map's rows at startup and one more when the switch turns off. After that cleanup, no
// query when no real player is online and this map has no row of its own to drop. The startup
// line is logged on the first call that sees the switch on.
void writePanelPlayers();

// pushPacket during the panel command. A freed address reused for the reply is not an old packet.
void notePanelPush(CCharEntity* PChar, const CBasicPacket* packet);
auto sendPanelLine(Bot& bot, PacketSystem& packets, uint8 kind, const std::string& text) -> bool;
// True when deliverChat will send a line for this bot in the same tick. Chat packets are 200 ms apart.
auto chatReplyDue(uint32 charId) -> bool;
// A panel line just took this character's 0x0B5 slot. Space this character's unsent chat
// replies so the first is not before `until` and each later one is a logic tick after that.
// Tells are left where they are.
void holdChatReplies(uint32 charId, timer::time_point until);
auto callout(const Bot& bot, const std::string& text, bool macro) -> bool; // S415 R44b: true when queued
void partySay(const Bot& bot, const std::string& text); // a fixed party line, bot party or not; other bots don't answer it
auto lfmLine(const CCharEntity* PChar, uint8 center) -> std::string; // "LFM 18-24, need WHM + 2 DD"
void tell(const Bot& bot, const std::string& to, const std::string& text);
void shoutFixed(const Bot& bot, const std::string& text); // a fixed /shout, the same queue as tell
void shellSay(const Bot& bot, uint8 kind, const std::string& text); // a fixed linkshell line (kind MESSAGE_LINKSHELL or 2); quiet-down holds
// One model question: the monster name in the line, or NONE. 0 when chat is off or the queue is full.
auto askHuntParse(const Bot& bot, const std::string& line) -> uint32;
auto takeHuntParses() -> std::vector<std::pair<uint32, std::string>>;
// HUNT_HELP. Reads say, shout, yell, and tells. A matched line is taken off bot.heard.
void noteHuntChat(std::vector<Bot>& online, const std::set<std::string>& botNames);
auto huntHelpActive(uint32 charId) -> bool;
auto huntHelpFollows(uint32 charId) -> bool; // an active row that walks with its player, not to an NM camp
// The steer did not run. Logged once per reason, and told to the player once.
void huntHelpHeld(Bot& bot, CCharEntity* PChar, const char* reason);
// "invite me if you're going to help". Empty line: no helper yet, so the ask falls through. lead is who answers.
struct HuntInviteReply
{
    std::string line;
    uint32      lead{};
};
auto huntInviteAnswer(std::vector<Bot>& online, CCharEntity* player, const std::string& line) -> HuntInviteReply;
// A "which NM?" question stays open briefly. A bare alias or full name in that window is the answer.
void huntNoteWhichNm(uint32 playerId);
auto huntWhichNmOpen(uint32 playerId) -> bool;
void huntClearWhichNm(uint32 playerId);
auto huntBareFollow(const std::string& line, const CCharEntity* player) -> std::string;
auto huntLineNamesNm(const std::string& line, const CCharEntity* player) -> bool;
auto huntDescribedPlace(const std::string& line) -> bool; // a zone word, the same list as the model gate
auto huntPartyWith(const CCharEntity* helper, uint32 playerId) -> bool;
// Refuses a follow helper's camp / pull order that would not pull.
// nullopt when this line is not that case, or the camp was placed and the normal confirm is true.
auto huntFollowGate(const std::vector<OrderPlan>& plans, const Heard& heard) -> std::optional<std::string>;
// The player and the NM, quest, mission, or escort on this bot's active help row. No value when there is no row.
struct HuntHelpRow
{
    std::string player;
    std::string what;
};
auto huntHelpRow(uint32 charId) -> std::optional<HuntHelpRow>;
void huntHelpSteer(Bot& bot, PacketSystem& packets, CCharEntity* PChar, timer::time_point tick);
// One pass while helping, even when LOOT_PASS is off. Never lots.
void passHuntLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar);
// A fixed linkshell line, the same send path as partySay. False when the bot wears no pearl, or quiet-down holds.
auto linkshellSay(const Bot& bot, const std::string& text) -> bool;
// SAGE_BOTS through HH's flow. The parser and the help rows are HH's; these only pick Sages.
auto huntFold(std::string_view text) -> std::string;     // HH's fold: lower case, one space, no punctuation but '
auto huntAsk(const std::string& folded) -> bool;         // HH's help phrases, and not "help me find"
auto huntThanks(const std::string& folded) -> bool;      // HH's thanks and done
struct SageOffer
{
    Bot*        lead{};     // the Sage who answers; null when none was free
    bool        taken{};    // help rows were made
    bool        tooLow{};   // a Sage was free but below the level the request needs
    bool        already{};  // this player already has helpers
    bool        invite{};   // the lead will invite the player
    bool        retarget{}; // HUNTHELP_FIX: the open row switched to a different NM
    bool        status{};   // HUNTHELP_FIX: same NM, say the state (empty say means the 2 min hold)
    std::string what;       // the NM name, or the plain word for a quest, a mission or an escort
    std::string ask;        // HUNTHELP_FIX: more than one NM matched. One question, no help row
    std::string say;        // HUNTHELP_FIX: "ok, <NM> then" or the status line
};
// follow: walk with the player and fight what they fight (quests, missions, escorts). Otherwise an NM camp.
// channel is the message type the player used, stored on the row for the later answer.
auto sageOffer(std::vector<Bot>& online, CCharEntity* player, const std::string& folded, const std::vector<uint32>& sages, bool follow,
               const std::string& what, uint8 channel) -> SageOffer;

// The live help row, or the one recent line kept for 30 min after it ended. Empty when HUNTHELP_FIX is off.
struct HuntHelpFacts
{
    std::string player;
    std::string nm;
    std::string asked;
    std::string where;
    std::string zoneName;
    std::string why;
    uint16      zone{};
    bool        follow{};
    bool        waiting{};
    bool        recent{};
};
auto huntHelpFacts(uint32 charId) -> std::optional<HuntHelpFacts>;

// Who an invite came from, for a bot that is already helping someone.
struct HuntInviteKind
{
    bool helped{};
    bool coHelper{};
    bool otherBot{};
};
auto huntInviteKind(uint32 botId, uint32 fromId) -> HuntInviteKind;
auto thankHelpers(std::vector<Bot>& online, CCharEntity* player, uint8 kind) -> bool; // thanks from a helped player: the helpers say goodbye and leave
void forgetOfflineHelpers(const std::vector<Bot>& online);
auto sageHelping(uint32 charId) -> bool; // a Sage help row for this bot
void replyJpOnly(const Bot& bot, uint8 kind, const std::string& to); // fixed "jp only", same channel
auto noteJpOnly(uint32 charId) -> bool;                              // true the first time inside JP_ONLY_MINUTES
void markJpOk(uint32 charId);                                        // this real player may group with JP bots for 30 minutes
auto jpOk(uint32 charId) -> bool;
auto jpInviteQueued(uint32 charId, const std::string& name) -> bool; // this leader owes this real player a JP invite
auto jpRoomPending(uint32 charId, const std::string& name) -> bool;  // kick a bot before that invite
auto jpTakeRoom(uint32 charId, const std::string& name) -> bool;     // true once, then the kick flag is gone
void jpClearInvite(uint32 charId, const std::string& name);
// Free party slots for a JP leader who can invite. Mid-zone never counts. An event zone counts only when
// skipEvent is set (the asked party inviting its own ask). A handoff target passes skipEvent false. -1 when they cannot.
auto jpOpenSlots(const Bot& bot, bool skipEvent = false) -> int;
// Move this leader's queued JP invite onto the JP leader with the most free slots. Logs the handoff.
auto passJpInvite(std::vector<Bot>& online, Bot& from, const std::string& player) -> bool;
void jpHoldRoom(uint32 charId, const std::string& name);                 // kick sent; invite waits for 5 members
auto jpRoomWaiting(uint32 charId, const std::string& name) -> bool;      // that wait is still running
auto jpRoomWaitOver(uint32 charId) -> bool;                              // the wait has reached 10 seconds
auto shiftJisToUtf8(const std::string& text) -> std::string; // FFXI chat bytes (CP932) to UTF-8
auto containsJapanese(const std::string& text) -> bool;      // hiragana, katakana, or CJK. Auto-translate braces do not count
auto sayCanned(const Bot& bot, const std::string& text) -> bool; // a fixed /say, logged by say()
void refuseInvites(uint32 charId);       // a tell of "no invites": not asked again until the server restarts
auto invitesRefused(uint32 charId) -> bool;
void greet(const Bot& bot);
auto partyChat(uint32 partyId) -> std::vector<std::string>; // the party's recent lines, "Name: text", oldest first

// bot_linkshell.cpp
void ensureLinkshell();
auto offersPearls(const Bot& bot) -> bool;
// 1 Keystone, 2 Yamato, 3 Famiglia, 4 Harem. That group is on, this bot is in it, and it is wearing the pearl.
auto offersCohort(const Bot& bot, uint8 cohort) -> bool;
// 0 is Wanderers. 1-4 are the cohort shells. True when a real player is in that shell right now.
auto cohortHasPlayers(uint8 cohort) -> bool;
auto wearsCohortShell(const CCharEntity* PChar, uint8 cohort) -> bool;
auto cohortSecondSlot(const CCharEntity* PChar, uint8 cohort) -> bool; // that cohort's pearl is equipped in linkshell slot 2
void linkshellUpkeep(Bot& bot, sol::state& lua, timer::time_point tick);
// Both session linkshell slots, one UPDATE. force writes even when the cache matches, and does not log.
// enterZone passes true after the previous character is destroyed: its destructor clears these columns.
// Other calls log once ("bots: name linkshell session id/id") and skip an unchanged UPDATE.
void syncSessionLinkshells(CCharEntity* PChar, bool force);
auto playerShellKind(const CCharEntity* PChar) -> uint8; // MESSAGE_LINKSHELL or MESSAGE_LINKSHELL2 for the slot wearing PLAYER_LS_NAME; 0 when not worn
void retryCohortPearl(Bot& bot, sol::state& lua); // census: one more handout if this key or JP bot is not wearing its pearl

// bot_gear.cpp
// Support subjob for a home job. ensurePlan stores it; the goals card calls the same pick.
auto nameHash(const Bot& bot, uint8 race, uint8 home) -> uint32;
auto pickSupport(uint32 hash, uint8 home, uint8 race) -> uint8;
auto nextGearBuy(CCharEntity* PChar) -> uint16; // first planned piece it does not hold; the ammo slot is a separate bid
void playerPlan(const Bot& bot, CCharEntity* PChar, uint16* out); // 16 slots. PLAYER_ITEMS applies skips and a no-ammo ranged weapon
void prepare(Bot& bot, sol::state& lua);
void teachSpells(CCharEntity* PChar);
void equipLearnedBlue(Bot& bot, CCharEntity* PChar); // learned blue spells only, within set points and level
void notePrepareRun(bool fromRegear, bool fromLevel, const char* why); // one prepare that just started
void reportPrepareRuns();                                              // minute line, then the counters clear
void wearOwned(Bot& bot, PacketSystem& packets, CCharEntity* PChar); // PLAYER_ITEMS: client equip packet, then save
auto claimMainWeapon(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool; // empty main is the first want
auto mainWeaponReady(const CCharEntity* PChar) -> bool; // a weapon this job can use is in the main slot. MNK and PUP can fight with nothing
void noteBareWeapon(Bot& bot, CCharEntity* PChar, const char* reason, timer::time_point tick); // hourly: has no <weapon> for <job>
// Buy a weapon before a party or an activity, and cheap armour after a job change.
// True while a buy or an equip is in progress. A failed buy returns false so the bot can still earn gil.
auto holdForWeapon(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
// A party idle in town buys a weapon from a vendor in that town. True when the caller should run the trip.
auto shopWeaponInTown(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> bool;
void grantGatherTool(Bot& bot, sol::state& lua); // the trip's tool, on the tick it is waiting, ahead of the routine clock
// S415 R51c (PLAYER_ITEMS): the free gathering tool's 6-hour limit is kept by charId in bot_ai.cpp, so a login does not reset it.
void noteFreeToolGiven(uint32 charId, timer::time_point tick); // restock, once the tool is in the bag
auto gatherToolsHeld(CCharEntity* PChar, uint16 tool) -> int32; // PLAYER_ITEMS: main inventory only; off: getItemCount
auto keepsGatherTool(CCharEntity* PChar, const CItem* PItem) -> bool; // PLAYER_ITEMS: this slot is within the tool keep cap
void restock(Bot& bot, sol::state& lua, timer::time_point tick);
void sortBags(Bot& bot, PacketSystem& packets, timer::time_point tick);
auto freshStartJob(uint8 cardJob, uint8 race) -> uint8; // jobs 1-6, or the race default for an advanced card
void reviewJob(Bot& bot); // a login, or the first stop of a stay in town. No-op when JOB_CHANGE is false
auto jobRollPending(Bot& bot) -> bool; // standing in a town this stay has not rolled. Cheap; the module asks every tick
// 0 tank, 1 healer, 2 support. A leveled job that fills it and the band, or 0 when the bot should not change.
auto partyJob(Bot& bot, uint8 role, int center, int lo, int hi) -> uint8;
auto takeJob(Bot& bot, uint8 job, const char* reason) -> bool;
auto jobChangeAllowed(Bot& bot) -> bool; // canChangeJob: JOB_CHANGE, in town, idle, not in a party or a fight
auto otherLevelledJobs(const CCharEntity* PChar) -> std::string; // "also WHM 34, NIN 18", or empty

// bot_schedule.cpp. EVENT_SCHEDULE false: every gate that calls these leaves the start path as it was.
// The slot is worked out once a minute for the group, not once per bot.
void eventScheduleTick(timer::time_point tick);
auto eventGathering(uint8 cohort) -> bool;                         // the meet before the start. false when the switch is off
auto eventRunning(uint8 cohort, const char* kind) -> bool;        // the slot itself. false when the switch is off
auto eventWindow(uint8 cohort, const char* kind) -> bool;         // meet or slot. true when the switch is off
auto eventSlotOpen(uint8 cohort) -> bool;                         // sky, sea, or dynamis, meet or slot
auto eventKindWord(uint8 cohort) -> const char*;                  // "sky", "sea", "dynamis", "nm", "farm", or null
auto eventAttends(uint32 charId, uint8 cohort) -> bool;           // some members sit a night out. true when the switch is off
auto eventFarmOpen() -> bool;                                     // a new EG_FARM party may form. true when the switch is off
auto eventBusy(uint8 cohort) -> bool;                             // the group's meet or run, any kind. false when the switch is off
auto eventSitsOut(const Bot& bot) -> bool;                        // a cohort member sitting tonight's meet or run out
auto eventNextLine(uint8 cohort) -> std::string;                  // "Dynamis Saturday 8pm, meet in Bastok"
auto eventAsk(const std::string& text) -> bool;
void eventReply(const Bot& bot, uint8 kind, const std::string& to, const std::string& text);

// bot_hnm.cpp. HNM_CAMP false: no tick, no answers, and nothing is reserved.
void hnmTick(std::vector<Bot>& online, timer::time_point tick);                                                 // window and pop tells, missed pops
auto hnmChat(const Bot& bot, uint8 kind, const std::string& from, CCharEntity* PSender, const std::string& text) -> bool; // notify, reserve, line, cancel
auto hnmReservedPass(CCharEntity* PChar, uint16 itemId) -> bool; // same, and hands it to the first one in line who is in this pool

// bot_keyalliance.cpp — key-bot alliances. KEY_ALLIANCE false leaves every one of these dormant,
// except keyAllianceTakeLead, which still hands a bot's party to a real member.
auto hasPrismaticHourglass(const Bot& bot) -> bool;
void keyAllianceTick(std::vector<Bot>& online, PacketSystem& packets, timer::time_point tick);
void keyEventEntrance(Bot& bot, CCharEntity* PChar); // scheduled sky or sea: the leader travels to the entrance
auto keyAllianceGather(const Bot& bot, CCharEntity* PChar) -> bool; // follow the bot alliance leader; no camp or pull
auto keyAllianceAccepts(const Bot& bot, uint32 fromId) -> bool;     // same cohort, and the switch is on
auto keyAllianceTakeLead(Bot& bot, PacketSystem& packets, uint8 kind, const std::string& from, const std::string& text) -> bool;
// 0x077 is dropped while a cutscene is open. The leader sends it on the first tick that is not one.
void deliverLeadHandoff(Bot& bot, PacketSystem& packets, CCharEntity* PChar);
void dropLeadHandoff(uint32 charId);

// One JSON reader for the pilot and the party brain. JsonDialect keeps the places the two
// copies disagreed: space before an object key, \u / \b / \f, and how a number token is cut.
// Chat does not use this. Its jsonEscape is a stricter encoder and stays in bot_chat.cpp.
enum class JsonDialect : uint8
{
    Pilot,
    Brain,
};

struct JsonMember;

struct Json
{
    using Array  = std::vector<Json>;
    using Object = std::vector<JsonMember>;

    std::variant<std::nullptr_t, bool, double, std::string, Array, Object> value;

    auto get(const std::string& key) const -> const Json*;
    auto at(std::size_t index) const -> const Json*;
    auto size() const -> std::size_t;
    auto str() const -> std::string;
    auto num() const -> double;
};

struct JsonMember
{
    std::string name;
    Json        value;
};

class JsonReader
{
public:
    // Copies text, so a temporary argument is still alive in read().
    JsonReader(const std::string& text, JsonDialect dialect);

    auto read() -> std::optional<Json>;

private:
    static constexpr int kMaxDepth = 32;

    void skipSpace();
    auto parseString() -> std::optional<std::string>;
    auto parse(int depth) -> std::optional<Json>;

    std::string text_;
    std::size_t at_{};
    JsonDialect dialect_;
};

// Pilot and brain. '"' '\\' and newline are escaped; every other control byte becomes a space.
auto llmEscape(const std::string& text) -> std::string;

// bot_pilot.cpp. ORB_PILOT false: each of these returns without changing a bot.
void notePilotPool(const std::vector<PoolEntry>& pool); // a name in ORB_PILOTS with no pool row
auto pilotNamed(const std::string& name) -> bool; // ORB_PILOT on and the name is in ORB_PILOTS
void pilotThink(Bot& bot, PacketSystem& packets, timer::time_point tick);
// An ask is in flight, a stop is waiting to be sent, or an invite answer is not finished.
auto pilotDecisionPending(const Bot& bot) -> bool;
// Suffix for the minute line while ORB_PILOT is on. Empty while it is off.
auto pilotMinuteNote() -> std::string;
void pilotOnLevel(const Bot& bot);
void pilotOnChat(const Bot& bot, const Heard& heard);
// True when the incoming invite is held or already answered, so think does not accept or decline it.
// Outgoing invites and join requests still run.
auto pilotTakeInvite(Bot& bot, PacketSystem& packets, timer::time_point tick) -> bool;
// Solo stay is honored on the hunt, seek, and wander paths only for a piloted bot.
auto pilotHoldsStay(const Bot& bot) -> bool;
// Drop this bot's pilot state and any queued result. A later login starts clean.
void pilotOnLogout(uint32 charId);

// The pilot's worker also runs shard asks. kind 1 on that queue. A pilot result is never this.
struct ShardReply
{
    bool        ok{};
    std::string tool;
    std::string args;
    std::string reason;
    int         status{};
    uint32      epoch{};
};

void enqueueShardJob(uint32 charId, uint32 epoch, std::string body, std::string walk);
// The worker reads the chronicle file named in walk and splices it into the ask. The tick does not.
// SHARD_STEP_WINDOW re-checks that file on the worker, still not on the tick.
void shardSpliceWalk(std::string& body, const std::string& walk);
auto takeShardReply(uint32 charId, uint32 epoch) -> std::optional<ShardReply>;
void dropShardJobs(uint32 charId);

// The step key the stuck hooks share, from the trip still on the bot. "step" when there is no trip.
auto rescueStepKey(const Bot& bot) -> std::string;
// SHARDS and RESCUE_SHARDS off, a cohort other than JP, or fact 65535: returns false and writes no row.
// blocker is the mob id when the caller has one. 0 leaves a stored id alone.
// fightKind matches shard::FightKind (0 none, 1 farm, 2 mission fight, 3 NM/boss, 4 mission farm).
auto noteRescueStuck(Bot& bot, std::string step, std::string line, bool excluded, uint32 blocker = 0, uint8 fightKind = 0) -> bool;
// RESCUE_SHARDS off: empty, and no stuck row is written. On: ", row" or ", no row".
auto rescueRowSuffix(Bot& bot, std::string step, std::string line, uint32 blocker = 0, uint8 fightKind = 0) -> std::string;
// SUBJOB_LEVEL_FIRST dropped the errand. A rescue shard on that step must not keep the bot.
void releaseSubjobHold(Bot& bot);
void shardThink(Bot& bot, PacketSystem& packets, timer::time_point tick);
void shardOnChat(const Bot& bot, const Heard& heard);
void shardOnLogout(Bot& bot);

// The goal card's own done check (level reached, subjob bit, job open, genkai). False when PChar is null.
auto goalStepDone(const CCharEntity* PChar, const GoalStep& step) -> bool;
// A farm grant finished the step. missionNext reopens unless a quest death guard still holds it.
void reopenMissionAfterGrant(Bot& bot, timer::time_point tick);

// The existing camp choice, the head-out walk, and a gather trip. A reason is why it was refused.
// Why think would refuse this accept. Null when the invite may be taken.
auto pilotInviteBlock(const Bot& bot, CCharEntity* PChar, timer::time_point tick) -> const char*;
// Why this bot cannot leave for a camp. Null when a hunt can start. The reason is a fixed literal.
auto pilotMoveBlock(const Bot& bot, const CCharEntity* PChar) -> const char*;
auto pilotCamp(Bot& bot, CCharEntity* PChar, timer::time_point tick, uint8 asked) -> const char*;
// Keep a pilot walk or solo activity running until the lease ends.
void pilotStretch(Bot& bot, CCharEntity* PChar, timer::time_point until);
// Drop a finished head-out so a solo hunt activity can run.
void pilotDropHead(Bot& bot, CCharEntity* PChar);
auto pilotTravel(Bot& bot, CCharEntity* PChar, const Place& place, timer::time_point tick) -> const char*;
auto pilotGather(Bot& bot, CCharEntity* PChar, timer::time_point tick) -> const char*;
void pilotRelease(Bot& bot, PacketSystem& packets, timer::time_point tick);
// ACTIVITIES on: the fish or craft trip also becomes the activity think already runs.
void pilotArmFish(Bot& bot, CCharEntity* PChar, timer::time_point tick);
void pilotArmCraft(Bot& bot, CCharEntity* PChar, timer::time_point tick);
// The chain's preparation, then the accept. False means wait and keep the claim.
auto takeInvite(Bot& bot, PacketSystem& packets, timer::time_point tick) -> bool;

// One copy of the NPC-errand helpers used by missions, the hourglass, and Gobbiebag.
// Callers keep a thin wrapper where a trip struct or a reason string differs.
namespace errand
{

inline constexpr uint32 kCancelOption = 1u << 30; // utils.EVENT_CANCELLED_OPTION
inline constexpr float  kStand        = 4.0f;     // inside the 6 yalm talk and trade range
inline constexpr float  kPlayerGap    = 6.0f;
inline constexpr auto   kEventWait    = std::chrono::seconds(30);
inline constexpr auto   kPlayerWait   = std::chrono::seconds(60);

auto eventArea(xi::ZoneId zone) -> bool; // Sky, Sea, and classic Dynamis
auto fighting(const CCharEntity* PChar) -> bool;
void standUp(Bot& bot, PacketSystem& packets, CCharEntity* PChar);
auto realPlayerNear(CCharEntity* PChar, const position_t& at) -> bool;
// matchStoredId: a cached look counts only when the stored id equals npc, and success is targid != 0.
// Otherwise any look in this zone counts, and success is npcId != 0.
auto resolveNpc(CCharEntity* PChar, uint32 npc, uint32& npcId, uint16& targid, position_t& at, bool& looked, xi::ZoneId& lookedZone, bool matchStoredId) -> bool;
void sendTalk(Bot& bot, PacketSystem& packets, uint32 id, uint16 targid);
// mode 0 is GP_CLI_COMMAND_EVENTEND_MODE::End. A mission update passes 1 (UpdatePending).
void endCutscene(Bot& bot, PacketSystem& packets, CCharEntity* PChar, uint32 option, uint16 mode = 0);
// missionStyle: return at once on a bazaar or auction, then end a wounds farm or clear the activity.
void dropSide(Bot& bot, PacketSystem& packets, timer::time_point tick, const char* reason, bool missionStyle);
auto gilOf(const CCharEntity* PChar) -> uint32;

} // namespace errand

template <typename T>
auto makePacket() -> std::unique_ptr<CBasicPacket>
{
    auto packet = std::make_unique<CBasicPacket>();
    packet->setType(static_cast<uint16>(T::packetId));
    packet->setSize(sizeof(T));
    return packet;
}

} // namespace bots
