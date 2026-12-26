//
// FARM_WALK_FIX. A farm stopped for "stuck" remembers that item, zone and route line for this bot
// for two hours, so the next pick is another source. A line of 0 is every door into the zone.
// The approach line lives on the bot, not in this book: noting it every tick used to evict bans.
// A fight or a rest that ends in another zone does not resume. A ride, an exit, or a zone-out keeps
// the hops. tests/farmloop_test.cc compiles this alone.
//

#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string_view>

namespace bots::farmloop
{

inline constexpr std::chrono::hours kStuckBanFor{ 2 };
inline constexpr std::size_t        kBansPerBot = 8;
inline constexpr std::size_t        kBotCap     = 256;

struct Ban
{
    std::uint16_t item{};
    std::uint16_t zone{};
    std::uint32_t line{};
};

enum class AfterPause : std::uint8_t
{
    Resume,
    Died,
    Zoned,
    Stopped,
};

// Why the hop clock was standing still. Only a fight or a rest treats a zone change as the walk ending.
enum class PauseKind : std::uint8_t
{
    None = 0,
    Fight,
    Rest,
    Cross, // ride, exit, zoning, event, hold: the zone change is the walk crossing
};

inline auto pauseKindOf(const char* why) -> PauseKind
{
    if (why == nullptr || why[0] == '\0')
    {
        return PauseKind::Cross;
    }
    const std::string_view word{ why };
    if (word == "fight")
    {
        return PauseKind::Fight;
    }
    if (word == "rest")
    {
        return PauseKind::Rest;
    }
    return PauseKind::Cross;
}

// A ride that lands, an exit, or a zone-out is supposed to change zone. Those hops stay.
inline auto pauseZoneDropsHops(const PauseKind kind) -> bool
{
    return kind == PauseKind::Fight || kind == PauseKind::Rest;
}

// The farm no-progress clock restarts after a gap only when that gap was a fight or a rest.
// A party walk is not this. A ride or a missed tick does not restart a farm.
inline auto farmGapRestarts(const bool fixOn, const bool farmWalk, const PauseKind kind) -> bool
{
    return fixOn && farmWalk && pauseZoneDropsHops(kind);
}

// Died wins over a zone change. A farm that was stopped is not resumed either.
// `zoned` is already limited to a fight or a rest (pauseZoneDropsHops).
inline auto farmAfterPause(const bool died, const bool zoned, const bool farmStopped) -> AfterPause
{
    if (died)
    {
        return AfterPause::Died;
    }
    if (zoned)
    {
        return AfterPause::Zoned;
    }
    if (farmStopped)
    {
        return AfterPause::Stopped;
    }
    return AfterPause::Resume;
}

inline auto pauseResumes(const AfterPause fate) -> bool
{
    return fate == AfterPause::Resume;
}

// Named lines from one book. A zone ban is not one of these.
struct LineList
{
    std::array<std::uint32_t, kBansPerBot> lines{};
    std::size_t                            n{};
};

// One bot's stuck farms. Bans only: the approach line is not stored here.
// The map is capped: a book with nothing left is dropped, and past that the least recently touched bot is dropped.
// `touched` moves on ban and on a pick that consults the book, not while the bot is walking.
template <class TimePoint>
class StuckBans
{
public:
    // True when the ban is stored. A zero character, item, or zone is ignored.
    // A line of 0 is a zone ban: every door into that zone, for this item.
    auto ban(const std::uint32_t charId, const Ban& row, const TimePoint now) -> bool
    {
        if (charId == 0 || row.item == 0 || row.zone == 0)
        {
            return false;
        }
        makeRoom(charId, now);
        auto& book = bots_[charId];
        book.touched   = now;
        const auto until = now + kStuckBanFor;
        for (auto& slot : book.rows)
        {
            if (slot.used && slot.row.item == row.item && slot.row.zone == row.zone && slot.row.line == row.line)
            {
                slot.until = until;
                return true;
            }
        }
        for (auto& slot : book.rows)
        {
            if (!slot.used || now >= slot.until)
            {
                slot.used  = true;
                slot.row   = row;
                slot.until = until;
                return true;
            }
        }
        // Full. The ban that ends first is the one replaced. Equal times keep the earliest slot.
        std::size_t oldest = 0;
        for (std::size_t i = 1; i < book.rows.size(); ++i)
        {
            if (book.rows[i].until < book.rows[oldest].until)
            {
                oldest = i;
            }
        }
        book.rows[oldest].used  = true;
        book.rows[oldest].row   = row;
        book.rows[oldest].until = until;
        return true;
    }

    auto banned(const std::uint32_t charId, const Ban& row, const TimePoint now) -> bool
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end())
        {
            return false;
        }
        for (auto& slot : it->second.rows)
        {
            if (!slot.used)
            {
                continue;
            }
            if (now >= slot.until)
            {
                slot.used = false;
                continue;
            }
            // A zone ban (line 0) covers every door. A named line covers that door.
            if (slot.row.item == row.item && slot.row.zone == row.zone && (slot.row.line == 0 || slot.row.line == row.line))
            {
                return true;
            }
        }
        return false;
    }

    // Any ban still inside its two hours. The pick asks this before it loads a zone.
    auto hasLive(const std::uint32_t charId, const TimePoint now) -> bool
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end())
        {
            return false;
        }
        for (auto& slot : it->second.rows)
        {
            if (!slot.used)
            {
                continue;
            }
            if (now >= slot.until)
            {
                slot.used = false;
                continue;
            }
            return true;
        }
        return false;
    }

    // The stuck had no line, so every door into this zone is banned.
    auto zoneWide(const std::uint32_t charId, const std::uint16_t item, const std::uint16_t zone, const TimePoint now) -> bool
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end() || item == 0 || zone == 0)
        {
            return false;
        }
        for (auto& slot : it->second.rows)
        {
            if (!slot.used)
            {
                continue;
            }
            if (now >= slot.until)
            {
                slot.used = false;
                continue;
            }
            if (slot.row.item == item && slot.row.zone == zone && slot.row.line == 0)
            {
                return true;
            }
        }
        return false;
    }

    // Named doors banned for this item and zone. A zone ban is not listed here; zoneWide covers it.
    auto linesOf(const std::uint32_t charId, const std::uint16_t item, const std::uint16_t zone, const TimePoint now) -> LineList
    {
        LineList out;
        const auto it = bots_.find(charId);
        if (it == bots_.end() || item == 0 || zone == 0)
        {
            return out;
        }
        for (auto& slot : it->second.rows)
        {
            if (!slot.used)
            {
                continue;
            }
            if (now >= slot.until)
            {
                slot.used = false;
                continue;
            }
            if (slot.row.item != item || slot.row.zone != zone || slot.row.line == 0)
            {
                continue;
            }
            if (out.n < out.lines.size())
            {
                out.lines[out.n] = slot.row.line;
                ++out.n;
            }
        }
        return out;
    }

    // A pick consulted this book. Walking does not call this.
    void notePick(const std::uint32_t charId, const TimePoint now)
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end())
        {
            return;
        }
        it->second.touched = now;
    }

    // Any live line into this zone for the item. The pick uses this when it has no entry line to name.
    auto bannedZone(const std::uint32_t charId, const std::uint16_t item, const std::uint16_t zone, const TimePoint now) -> bool
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end() || item == 0 || zone == 0)
        {
            return false;
        }
        for (auto& slot : it->second.rows)
        {
            if (!slot.used)
            {
                continue;
            }
            if (now >= slot.until)
            {
                slot.used = false;
                continue;
            }
            if (slot.row.item == item && slot.row.zone == zone)
            {
                return true;
            }
        }
        return false;
    }

    auto size(const std::uint32_t charId) const -> std::size_t
    {
        const auto it = bots_.find(charId);
        if (it == bots_.end())
        {
            return 0;
        }
        std::size_t n = 0;
        for (const auto& slot : it->second.rows)
        {
            if (slot.used)
            {
                ++n;
            }
        }
        return n;
    }

    auto botCount() const -> std::size_t
    {
        return bots_.size();
    }

private:
    struct Slot
    {
        bool          used{};
        Ban           row{};
        TimePoint     until{};
    };

    struct Book
    {
        std::array<Slot, kBansPerBot> rows{};
        TimePoint                     touched{};
    };

    void makeRoom(const std::uint32_t charId, const TimePoint now)
    {
        if (bots_.contains(charId) || bots_.size() < kBotCap)
        {
            return;
        }
        for (auto it = bots_.begin(); it != bots_.end();)
        {
            bool live = false;
            for (const auto& slot : it->second.rows)
            {
                if (slot.used && now < slot.until)
                {
                    live = true;
                    break;
                }
            }
            if (!live)
            {
                it = bots_.erase(it);
            }
            else
            {
                ++it;
            }
        }
        if (bots_.contains(charId) || bots_.size() < kBotCap)
        {
            return;
        }
        auto oldest = bots_.begin();
        for (auto it = bots_.begin(); it != bots_.end(); ++it)
        {
            if (it->second.touched < oldest->second.touched)
            {
                oldest = it;
            }
        }
        bots_.erase(oldest);
    }

    std::map<std::uint32_t, Book> bots_;
};

// The door the current farm walk will use to enter its zone. Not a ban, and not in the book.
struct Approach
{
    std::uint16_t item{};
    std::uint16_t zone{};
    std::uint32_t line{};
};

inline void clearApproach(Approach& row)
{
    row = {};
}

inline void rememberApproach(Approach& row, const std::uint16_t item, const std::uint16_t zone, const std::uint32_t line)
{
    if (item == 0 || zone == 0 || line == 0)
    {
        return;
    }
    row.item = item;
    row.zone = zone;
    row.line = line;
}

inline auto approachLine(const Approach& row, const std::uint16_t item, const std::uint16_t zone) -> std::uint32_t
{
    if (row.item != item || row.zone != zone)
    {
        return 0;
    }
    return row.line;
}

// One hop of a planned farm route. `enters` is the zone on the far side of `line`.
struct PlanHop
{
    std::uint32_t line{};
    std::uint16_t enters{};
};

// The line that enters the farm zone. A middle hop's line is not that door.
inline auto planEntryLine(const std::span<const PlanHop> hops, const std::uint16_t goal) -> std::uint32_t
{
    if (goal == 0)
    {
        return 0;
    }
    for (const auto& hop : hops)
    {
        if (hop.line != 0 && hop.enters == goal)
        {
            return hop.line;
        }
    }
    return 0;
}

// The line a stuck stop bans. The plan's entry wins over a stored approach.
// No line is a zone ban (0).
inline auto stuckBanLine(const std::uint32_t planEntry, const std::uint32_t stored) -> std::uint32_t
{
    if (planEntry != 0)
    {
        return planEntry;
    }
    return stored;
}

// A direct door into the farm zone, and how far the bot is from it.
struct Door
{
    std::uint32_t line{};
    float         away{};
};

inline auto doorBanned(const std::uint32_t line, const std::span<const std::uint32_t> banned) -> bool
{
    for (const auto row : banned)
    {
        if (row == line)
        {
            return true;
        }
    }
    return false;
}

// The closest direct door that is not banned. 0 when every named door is banned, or a zone ban covers them.
inline auto nextOpenDoor(const std::span<const Door> doors, const std::span<const std::uint32_t> banned, const bool zoneBan) -> std::uint32_t
{
    if (zoneBan)
    {
        return 0;
    }
    std::uint32_t closest = 0;
    float         best    = 0.0f;
    bool          have    = false;
    for (const auto& door : doors)
    {
        if (door.line == 0 || doorBanned(door.line, banned))
        {
            continue;
        }
        if (!have || door.away < best)
        {
            have    = true;
            best    = door.away;
            closest = door.line;
        }
    }
    return closest;
}

// Drop the zone when a zone ban covers it, or every direct door is banned.
// No direct door: a banned far entry drops it. No line at all (already inside): any ban into the zone drops it.
inline auto dropFarmZone(const std::span<const Door> doors, const std::span<const std::uint32_t> banned, const bool zoneBan, const std::uint32_t farEntry,
                         const bool anyBan) -> bool
{
    if (zoneBan)
    {
        return true;
    }
    if (!doors.empty())
    {
        return nextOpenDoor(doors, banned, false) == 0;
    }
    if (farEntry != 0)
    {
        return doorBanned(farEntry, banned);
    }
    return anyBan;
}

} // namespace bots::farmloop
