//
// SOLO_PREY_SAFE: mobs an unpartied bot does not pick in one zone, and the hourly refusal census.
// No server types: tests/soloprey_test.cc compiles this on its own. bot_ai.cpp applies it in
// unpartiedPreyOk (every live solo pick) and soloMob (solo spot and camp liveness).
//
// Why a per-zone list and not the con window or the rest bar (JOB_SOLOPREY_NOTES.md):
// 41.5.65 h1 had 27 solo deaths in Buburimu Peninsula, all to these three, at Even Match, Decent Challenge
// and Easy Prey alike (mob 0 to 3 levels under the bot). A Decent Challenge cap would leave most of them.
// The same families elsewhere killed nobody, so the rows name the zone, not the family id.
//

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <map>
#include <string>
#include <string_view>
#include <unordered_set>
#include <vector>

namespace bots::soloprey
{

inline constexpr std::uint16_t kBuburimu = 118;

struct AvoidRow
{
    std::uint16_t    zone{};
    std::string_view name; // script spelling; matched to either name, case and '_' / ' ' ignored
};

// Evidence: 41.5.65 hour 1 on the test server (noteSoloDeath lines, DB levels).
// LINKSAFE: Mighty_Rarab and Bull_Dhalmel (both `links: true`) left the list: the general lone-bot link rule (mateLinks,
// any zone, any linking family) covers them, and a per-family skip only meant never getting their drops (41.5.67).
inline constexpr std::array kAvoid{
    // lv 24, 2 deaths of lv 24 bots. Aggressive at night, WAR/BLM undead, takes 25-50% less physical damage. It kills
    // without linking, so the link rule does not cover it: kept as an aggro avoid.
    AvoidRow{ kBuburimu, "Bogy" },
};

// "Mighty Rarab", "Mighty_Rarab" and "mighty rarab" are one name.
inline auto sameName(const std::string_view a, const std::string_view b) -> bool
{
    if (a.size() != b.size() || a.empty())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        auto fold = [](const char ch) -> char
        {
            if (ch == '_')
            {
                return ' ';
            }
            if (ch >= 'A' && ch <= 'Z')
            {
                return static_cast<char>(ch - 'A' + 'a');
            }
            return ch;
        };
        if (fold(a[i]) != fold(b[i]))
        {
            return false;
        }
    }
    return true;
}

inline auto familyAvoided(const std::uint16_t zone, const std::string_view packet, const std::string_view script) -> bool
{
    for (const auto& row : kAvoid)
    {
        if (row.zone == zone && (sameName(row.name, packet) || sameName(row.name, script)))
        {
            return true;
        }
    }
    return false;
}

// Window and Rest are the census's other columns. This round changes neither (see NOTES), so they stay 0.
enum class Refuse : std::uint8_t
{
    None = 0,
    Window,
    Rest,
    Family,
    Link, // LINKSAFE: a same-family mate within link range of the target or the bot's path to it (mateLinks)
};

// Unpartied and not ordered is the solo pick. A party, an attack order and a farm that named the mob keep their answer.
inline auto refusal(const bool on, const bool party, const bool ordered, const bool nmNamed, const std::uint16_t zone, const std::string_view packet,
                    const std::string_view script) -> Refuse
{
    if (!on || party || ordered || nmNamed)
    {
        return Refuse::None;
    }
    return familyAvoided(zone, packet, script) ? Refuse::Family : Refuse::None;
}

// Distinct (bot, mob) refusals per reason over one hour: the hunt asks the same mob every few seconds.
class Census
{
public:
    void add(const Refuse why, const std::uint32_t bot, const std::uint32_t mob)
    {
        if (why == Refuse::None)
        {
            return;
        }
        const auto key = (static_cast<std::uint64_t>(bot) << 32) | mob;
        seen_[static_cast<std::size_t>(why)].insert(key);
    }

    auto line() const -> std::string
    {
        const auto w = seen_[static_cast<std::size_t>(Refuse::Window)].size();
        const auto r = seen_[static_cast<std::size_t>(Refuse::Rest)].size();
        const auto f = seen_[static_cast<std::size_t>(Refuse::Family)].size();
        const auto l = seen_[static_cast<std::size_t>(Refuse::Link)].size();
        return "bots: soloprey hour: refused " + std::to_string(w + r + f + l) + " (window " + std::to_string(w) + ", rest " + std::to_string(r) + ", family " +
               std::to_string(f) + ", link " + std::to_string(l) + "), link waits " + std::to_string(waits_) + ", gave up " + std::to_string(gaveUp_) +
               ", farm grants " + std::to_string(grants_);
    }

    // LINKSAFE: a farm's link wait started / gave up (2 min), a farm death grant.
    void addWait()
    {
        ++waits_;
    }
    void addGaveUp()
    {
        ++gaveUp_;
    }
    void addGrant()
    {
        ++grants_;
    }

    void clear()
    {
        for (auto& set : seen_)
        {
            set.clear();
        }
        waits_  = 0;
        gaveUp_ = 0;
        grants_ = 0;
    }

private:
    std::array<std::unordered_set<std::uint64_t>, 5> seen_{};
    int                                              waits_{};
    int                                              gaveUp_{};
    int                                              grants_{};
};

// Process-wide; tests build their own.
inline auto census() -> Census&
{
    static Census book;
    return book;
}

inline constexpr auto kCensusPeriod = std::chrono::hours(1);

// The first call arms it; due once per period after that.
class HourClock
{
public:
    auto due(const std::chrono::steady_clock::time_point now) -> bool
    {
        if (next_ == std::chrono::steady_clock::time_point{})
        {
            next_ = now + kCensusPeriod;
            return false;
        }
        if (now < next_)
        {
            return false;
        }
        next_ = now + kCensusPeriod;
        return true;
    }

    void reset()
    {
        next_ = {};
    }

private:
    std::chrono::steady_clock::time_point next_{};
};

// ---- LINKSAFE: lone-bot link safety ----
// A same-family mate links when it is within its link radius of the fighting mob (CMobEntity::CanLink, TryLink every
// combat tick). For a lone bot the fight is at the target and on the way to it, so a mate counts when it is within
// `radius` of the segment from the bot (b) to the target (t), measured flat, and within `radius` in height of the
// nearest point (another floor of a dungeon does not count). No facing test: mates turn (JOB_FINDINGS R53).
inline auto mateLinks(const float mx, const float my, const float mz, const float tx, const float ty, const float tz, const float bx, const float by,
                      const float bz, const float radius) -> bool
{
    const float dx  = tx - bx;
    const float dz  = tz - bz;
    const float len = dx * dx + dz * dz;
    float       u   = len > 0.0f ? ((mx - bx) * dx + (mz - bz) * dz) / len : 1.0f;
    u               = u < 0.0f ? 0.0f : u > 1.0f ? 1.0f : u;
    const float nx  = bx + u * dx;
    const float ny  = by + u * (ty - by);
    const float nz  = bz + u * dz;
    const float fx  = mx - nx;
    const float fz  = mz - nz;
    const float fy  = my - ny;
    return fx * fx + fz * fz <= radius * radius && fy <= radius && -fy <= radius;
}

// The wait when every safe-looking target has a mate beside it: at most kLinkWaitMs per pick, then the farm moves to
// another of its spots (or the farm / solo clocks end it). The clocks never stop.
inline constexpr std::int64_t kLinkWaitMs = 2 * 60 * 1000;

struct LinkWait
{
    std::int64_t since{}; // ms the wait started (0: not waiting)
};

enum class WaitStep : std::uint8_t
{
    None,   // a safe pick (or nothing refused): no wait
    Start,  // the first refusal: the wait starts
    Wait,   // still inside kLinkWaitMs
    GiveUp, // kLinkWaitMs over: move on (the wait is cleared)
};

inline auto linkWaitStep(LinkWait& w, const bool refused, const std::int64_t now) -> WaitStep
{
    if (!refused)
    {
        w.since = 0;
        return WaitStep::None;
    }
    if (w.since == 0)
    {
        w.since = now > 0 ? now : 1;
        return WaitStep::Start;
    }
    if (now - w.since >= kLinkWaitMs)
    {
        w.since = 0;
        return WaitStep::GiveUp;
    }
    return WaitStep::Wait;
}

// Review fix: the spots a farm already gave up on (the bot's position when its link wait ran out). The "another spot"
// move skips spawns within the hunt range of any of them, so it does not bounce between two refused fields; with every
// known spawn refused there is no move (the caller ends the farm with "no mob"). Per bot, cleared when a farm starts
// or ends; bounded (the oldest drops).
struct Xz
{
    float x{};
    float z{};
};

inline constexpr std::size_t kRefusedSpotsMax = 16;

inline void noteRefusedSpot(std::vector<Xz>& refused, const Xz at)
{
    if (refused.size() >= kRefusedSpotsMax)
    {
        refused.erase(refused.begin());
    }
    refused.push_back(at);
}

inline auto nearXz(const Xz a, const Xz b, const float range) -> bool
{
    return (a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z) <= range * range;
}

// The nearest spawn farther than `range` from the bot and not within `range` of a refused spot; -1: none.
inline auto pickOtherSpawn(const std::vector<Xz>& spawns, const Xz bot, const std::vector<Xz>& refused, const float range) -> int
{
    int   best = -1;
    float dist = 0.0f;
    for (std::size_t i = 0; i < spawns.size(); ++i)
    {
        const auto& s = spawns[i];
        if (nearXz(s, bot, range))
        {
            continue;
        }
        bool out = false;
        for (const auto& r : refused)
        {
            out = out || nearXz(s, r, range);
        }
        if (out)
        {
            continue;
        }
        const float d = (s.x - bot.x) * (s.x - bot.x) + (s.z - bot.z) * (s.z - bot.z);
        if (best < 0 || d < dist)
        {
            best = static_cast<int>(i);
            dist = d;
        }
    }
    return best;
}

// ---- LINKSAFE: farm death grant (unblockGrantsOn) ----
// Review fix: only a death in the farm's zone counts (hasSpot: the farm has a spot; a death on the walk there does not).
inline auto farmZoneDeath(const bool hasSpot, const std::uint16_t farmZone, const std::uint16_t deathZone) -> bool
{
    return hasSpot && farmZone == deathZone;
}

// Each farm item drops only from its killer family (41.5.67: magicked_skull from the Gusgen ghouls, hare meat from
// Mighty_Rarab...), so skipping the family means never getting the item. Two deaths of one bot farming one item within
// kFarmDeathWindowMs: the item is granted, the farm ends, and that farm is not started again for kFarmBanMs.
inline constexpr std::int64_t kFarmDeathWindowMs = 2LL * 60 * 60 * 1000;
inline constexpr std::int64_t kFarmBanMs         = 6LL * 60 * 60 * 1000;
inline constexpr int          kFarmDeathsForGrant = 1; // fix69: 41.5.68 still had ~90 farm deaths/h; the second death is not needed

class FarmDeathBook
{
public:
    // One death of `bot` farming `item`. Returns that pair's deaths within the window, this one included.
    auto note(const std::uint32_t bot, const std::uint16_t item, const std::int64_t now) -> int
    {
        prune(now);
        auto& rows = deaths_[key(bot, item)];
        rows.push_back(now);
        return static_cast<int>(rows.size());
    }

    // The grant was given: the pair's deaths are cleared and the farm is banned for kFarmBanMs.
    void ban(const std::uint32_t bot, const std::uint16_t item, const std::int64_t now)
    {
        deaths_.erase(key(bot, item));
        bans_[key(bot, item)] = now + kFarmBanMs;
    }

    auto banned(const std::uint32_t bot, const std::uint16_t item, const std::int64_t now) -> bool
    {
        const auto it = bans_.find(key(bot, item));
        if (it == bans_.end())
        {
            return false;
        }
        if (now >= it->second)
        {
            bans_.erase(it);
            return false;
        }
        return true;
    }

private:
    static auto key(const std::uint32_t bot, const std::uint16_t item) -> std::uint64_t
    {
        return (static_cast<std::uint64_t>(bot) << 16) | item;
    }

    void prune(const std::int64_t now)
    {
        for (auto it = deaths_.begin(); it != deaths_.end();)
        {
            auto& rows = it->second;
            std::erase_if(rows, [&](const std::int64_t at) { return now - at > kFarmDeathWindowMs; });
            it = rows.empty() ? deaths_.erase(it) : std::next(it);
        }
        if (bans_.size() > 4096)
        {
            std::erase_if(bans_, [&](const auto& kv) { return now >= kv.second; });
        }
    }

    std::map<std::uint64_t, std::vector<std::int64_t>> deaths_;
    std::map<std::uint64_t, std::int64_t>              bans_;
};

inline auto grantDue(const int deaths, const bool grantsOn) -> bool
{
    return grantsOn && deaths >= kFarmDeathsForGrant;
}

// What the farm's goal still needs, at least one (ItemClaimTransaction::give clamps to the stack size).
inline auto grantQty(const int goal, const int have) -> int
{
    return goal - have > 1 ? goal - have : 1;
}

inline auto grantText(const std::string_view name, const std::string_view item, const std::string_view why = "died farming it") -> std::string
{
    return "bots: " + std::string(name) + " granted " + std::string(item) + " (unblock: " + std::string(why) + ", review later)";
}

inline auto farmDeaths() -> FarmDeathBook&
{
    static FarmDeathBook book;
    return book;
}

} // namespace bots::soloprey
