#pragma once

// FAMILYDANGER (FAMILY_DANGER, default false). Owner card Dec 18 ("Learn per family"): when one mob family wipes 2 full
// bot parties within 8 hours (owner card Dec 20, "Widen to 2 in 8 h"; was 2 hours), a bot party may pull that family at most Very Tough for 6 hours, server-wide. Every other
// family keeps "a full party can pull an IT mob". 41.5.80: Shriekers at Carpenters' Landing wiped 3 parties at avg 24.
// - A wipe counts when a party of 5+ lost all but one (owner card Dec 19): size = the members the wipe line counts
//   (at camp plus the recorded dead), dead >= size - 1.
// - The killer's family is the mob family id (m_Family) of the party's deaths in that zone, never the mob's name.
// - The book is shared by every map process through the bot_family_wipes table (unix seconds); each process rebuilds
//   its view from the table every minute and adds its own wipes at once.
// No server types: tests/familydanger_test.cc compiles this header alone.

#include "bot_solo_pick.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::familydanger
{

inline constexpr std::int64_t kWindowS  = 8LL * 60 * 60; // 2 wipes inside this (owner card Dec 20; was 2 h)
inline constexpr std::int64_t kCapS     = 6LL * 60 * 60; // the cap lasts this long from the wipe that set it
inline constexpr std::int64_t kKeepS    = kWindowS + kCapS; // 14 h: the book and the table keep this
inline constexpr std::int64_t kDedupeS  = 3LL * 60;      // watchWipe and the spread-wipe mark of one wipe (~30 s apart)
inline constexpr int          kWipes    = 2;
inline constexpr int          kMinSize  = 5;             // the smallest party whose wipe counts
inline constexpr std::int64_t kRefreshS = 60;            // the table is read this often
inline constexpr std::int64_t kCensusS  = 60LL * 60;

struct Wipe
{
    std::uint16_t family{};
    std::uint16_t zone{};
    std::uint32_t party{}; // the leader's id at the wipe
    std::int64_t  atS{};   // unix seconds
};

struct Cap
{
    std::int64_t  sinceS{}; // the wipe that set it
    std::int64_t  untilS{};
    std::uint16_t zoneA{};  // the two wipes' zones (older first)
    std::uint16_t zoneB{};
};

// A wipe that counts for the family book: a party of 5+ (the wipe line's "N of M": dead of size) lost all but one.
inline auto countsForFamily(const int size, const int dead) -> bool
{
    return size >= kMinSize && dead >= size - 1;
}

// The killer family of a wipe: the most common known family among the party's deaths there (ties: the latest one).
// 0 when none is known.
inline auto killerFamily(const std::vector<std::uint16_t>& families) -> std::uint16_t
{
    std::map<std::uint16_t, int> counts;
    std::uint16_t                best  = 0;
    int                          most  = 0;
    for (const auto family : families)
    {
        if (family == 0)
        {
            continue;
        }
        const int n = ++counts[family];
        if (n >= most)
        {
            most = n;
            best = family;
        }
    }
    return best;
}

// One family's wipes in time order, a second mark of one wipe (same party within kDedupeS) counted once.
inline auto countedWipes(const std::vector<Wipe>& wipes, const std::uint16_t family) -> std::vector<Wipe>
{
    std::vector<Wipe> mine;
    for (const auto& w : wipes)
    {
        if (w.family == family)
        {
            mine.push_back(w);
        }
    }
    std::ranges::sort(mine, [](const Wipe& a, const Wipe& b) { return a.atS < b.atS; });
    std::vector<Wipe> out;
    for (const auto& w : mine)
    {
        const bool dupe = std::ranges::any_of(out, [&](const Wipe& o) { return o.party == w.party && w.atS - o.atS <= kDedupeS; });
        if (!dupe)
        {
            out.push_back(w);
        }
    }
    return out;
}

// The family's cap at `now`: every counted wipe with an earlier counted wipe within kWindowS caps the family for
// kCapS from that wipe; the latest such end wins (a third wipe inside the cap renews it). nullopt: not capped.
inline auto capOf(const std::vector<Wipe>& wipes, const std::uint16_t family, const std::int64_t now) -> std::optional<Cap>
{
    if (family == 0)
    {
        return std::nullopt;
    }
    const auto        counted = countedWipes(wipes, family);
    std::optional<Cap> best;
    for (std::size_t i = 1; i < counted.size(); ++i)
    {
        const auto& last = counted[i];
        if (last.atS > now)
        {
            break;
        }
        const auto& prev = counted[i - 1];
        if (last.atS - prev.atS > kWindowS)
        {
            continue;
        }
        const Cap cap{ last.atS, last.atS + kCapS, prev.zone, last.zone };
        if (cap.untilS > now && (!best || cap.untilS > best->untilS))
        {
            best = cap;
        }
    }
    return best;
}

// The families capped at `now` (family -> cap).
inline auto capsAt(const std::vector<Wipe>& wipes, const std::int64_t now) -> std::map<std::uint16_t, Cap>
{
    std::set<std::uint16_t> families;
    for (const auto& w : wipes)
    {
        families.insert(w.family);
    }
    std::map<std::uint16_t, Cap> out;
    for (const auto family : families)
    {
        if (const auto cap = capOf(wipes, family, now))
        {
            out.emplace(family, *cap);
        }
    }
    return out;
}

// A capped family's party target is allowed at most Very Tough; an IT one is refused.
inline auto conRefused(const bool capped, const SoloCon con) -> bool
{
    return capped && con > SoloCon::VeryTough;
}

// ---- The process's view of the shared book ----
struct Book
{
    std::vector<Wipe>            wipes;     // the last kKeepS, from the table plus this process's own
    std::map<std::uint16_t, Cap> caps;      // as of the last update
    std::set<std::uint16_t>      loggedCap; // families whose "capped" line this process wrote (it writes their lift line)
    std::int64_t                 readS{};   // the last table read
    bool                         looked{};    // look() ran before (switch on or off): only the process's first look counts from boot
    bool                         tableRead{}; // FAMCAP: the first good read was made (its caps were logged "from the table")
};

inline void prune(Book& book, const std::int64_t now)
{
    std::erase_if(book.wipes, [&](const Wipe& w) { return now - w.atS > kKeepS; });
}

struct Changes
{
    std::vector<std::pair<std::uint16_t, Cap>> capped; // newly capped (not capped at the last update)
    std::vector<std::uint16_t>                 lifted; // capped at the last update, not now
};

// Recomputes the caps and returns what changed since the last update.
inline auto update(Book& book, const std::int64_t now) -> Changes
{
    prune(book, now);
    auto    caps = capsAt(book.wipes, now);
    Changes out;
    for (const auto& [family, cap] : caps)
    {
        if (!book.caps.contains(family))
        {
            out.capped.emplace_back(family, cap);
        }
    }
    for (const auto& [family, cap] : book.caps)
    {
        if (!caps.contains(family))
        {
            out.lifted.push_back(family);
        }
    }
    book.caps = std::move(caps);
    return out;
}

// Replaces the book's wipes with the table's rows, keeping this process's own that the read did not return (a failed
// insert, or a read racing it).
inline void mergeRead(Book& book, std::vector<Wipe> rows)
{
    for (const auto& w : book.wipes)
    {
        const bool there = std::ranges::any_of(rows, [&](const Wipe& r) { return r.family == w.family && r.party == w.party && r.atS == w.atS; });
        if (!there)
        {
            rows.push_back(w);
        }
    }
    book.wipes = std::move(rows);
}

inline auto capped(const Book& book, const std::uint16_t family) -> bool
{
    return family != 0 && book.caps.contains(family);
}

// ---- Family names (scripts/enum/mob_family.codegen.lua: "    FUNGUAR            = 116,") ----
inline auto parseFamilyLine(const std::string_view line) -> std::optional<std::pair<std::uint16_t, std::string>>
{
    const auto eq = line.find('=');
    if (eq == std::string_view::npos)
    {
        return std::nullopt;
    }
    std::size_t start = 0;
    while (start < eq && std::isspace(static_cast<unsigned char>(line[start])))
    {
        ++start;
    }
    std::size_t end = eq;
    while (end > start && std::isspace(static_cast<unsigned char>(line[end - 1])))
    {
        --end;
    }
    if (start == end)
    {
        return std::nullopt;
    }
    std::string name;
    for (std::size_t i = start; i < end; ++i)
    {
        const char c = line[i];
        if (c == '_')
        {
            name += ' ';
        }
        else if (std::isupper(static_cast<unsigned char>(c)) || std::isdigit(static_cast<unsigned char>(c)))
        {
            name += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
        else
        {
            return std::nullopt;
        }
    }
    std::size_t at = eq + 1;
    while (at < line.size() && std::isspace(static_cast<unsigned char>(line[at])))
    {
        ++at;
    }
    unsigned value  = 0;
    bool     digits = false;
    while (at < line.size() && std::isdigit(static_cast<unsigned char>(line[at])))
    {
        value  = value * 10 + static_cast<unsigned>(line[at] - '0');
        digits = true;
        ++at;
        if (value > 0xFFFF)
        {
            return std::nullopt;
        }
    }
    if (!digits)
    {
        return std::nullopt;
    }
    return std::pair{ static_cast<std::uint16_t>(value), name };
}

inline auto familyLabel(const std::map<std::uint16_t, std::string>& names, const std::uint16_t family) -> std::string
{
    const auto it = names.find(family);
    return it != names.end() ? it->second : "#" + std::to_string(family);
}

// ---- Log lines ----
inline auto cappedLine(const std::string& name, const std::string& zoneA, const std::string& zoneB) -> std::string
{
    return "bots: family " + name + " capped at VT for 6 h (2 wipes in 8 h: " + zoneA + ", " + zoneB + ")";
}

// FAMCAP: "bots: family funguar capped at VT (from the table, 352 min left)"
inline auto tableCappedLine(const std::string& name, const std::int64_t leftS) -> std::string
{
    return "bots: family " + name + " capped at VT (from the table, " + std::to_string(std::max<std::int64_t>(0, (leftS + 59) / 60)) + " min left)";
}

inline auto liftedLine(const std::string& name) -> std::string
{
    return "bots: family " + name + " cap lifted";
}

// ---- The hourly census ----
struct Census
{
    bool                    on{};
    std::int64_t            startS{};
    std::set<std::uint32_t> refused; // distinct mobs refused by the family cap
};

inline auto censusDue(Census& c, const std::int64_t now) -> bool
{
    if (c.startS == 0)
    {
        c.startS = now > 0 ? now : 1;
        return false;
    }
    return now - c.startS >= kCensusS;
}

inline void censusReset(Census& c, const std::int64_t now)
{
    const bool on = c.on;
    c             = {};
    c.on          = on;
    c.startS      = now > 0 ? now : 1;
}

inline void censusSwitch(Census& c, const bool on, const std::int64_t now)
{
    if (on && !c.on)
    {
        c.on = true;
        censusReset(c, now);
    }
    c.on = on;
}

// "bots: familydanger hour: capped families 1 (funguar 312 min left), pulls refused by the family cap 4"
inline auto censusText(const Census& c, const std::map<std::uint16_t, Cap>& caps, const std::map<std::uint16_t, std::string>& names, const std::int64_t now)
    -> std::string
{
    std::string list;
    for (const auto& [family, cap] : caps)
    {
        list += (list.empty() ? "" : ", ") + familyLabel(names, family) + " " + std::to_string(std::max<std::int64_t>(0, (cap.untilS - now + 59) / 60)) + " min left";
    }
    return "bots: familydanger hour: capped families " + std::to_string(caps.size()) + (list.empty() ? std::string() : " (" + list + ")") +
           ", pulls refused by the family cap " + std::to_string(c.refused.size());
}

// ---- One puller's look (familyDangerLook in bot_pull.cpp is this plus the table read and the log) ----
// `read(now)` returns the table's rows, or nullopt when the read failed. The lines are for the log, in order.
template <class Read>
inline auto look(Book& book, Census& c, const bool on, const std::int64_t now, const std::int64_t bootS, Read&& read,
                 const std::map<std::uint16_t, std::string>& names) -> std::vector<std::string>
{
    std::vector<std::string> lines;
    // FAMCAP: the process's first look starts the census hour at the process start, not at that look. On .90/.91 the
    // first puller look came ~40 min after boot and each process ran under 1 h 30, so no census was ever due.
    // A switch turned on later (an off look came first) starts its hour at the switch-on.
    const bool firstLook = !book.looked;
    book.looked          = true;
    if (firstLook && on && !c.on && c.startS == 0 && bootS > 0 && bootS <= now)
    {
        c.on     = true;
        c.startS = bootS;
    }
    censusSwitch(c, on, now);
    if (!on)
    {
        return lines;
    }
    bool firstRead = false;
    if (now - book.readS >= kRefreshS)
    {
        book.readS = now;
        if (auto rows = read(now))
        {
            mergeRead(book, std::move(*rows));
            firstRead      = !book.tableRead;
            book.tableRead = true;
        }
    }
    const auto changes = update(book, now);
    for (const auto family : changes.lifted)
    {
        if (book.loggedCap.erase(family) > 0)
        {
            lines.push_back(liftedLine(familyLabel(names, family)));
        }
    }
    // FAMCAP: a cap already in the table when the process starts was applied silently (only the booking process logs
    // "capped"); the first good read logs each one once, and this process then logs its lift.
    if (firstRead)
    {
        for (const auto& [family, cap] : book.caps)
        {
            if (book.loggedCap.insert(family).second)
            {
                lines.push_back(tableCappedLine(familyLabel(names, family), cap.untilS - now));
            }
        }
    }
    if (censusDue(c, now))
    {
        lines.push_back(censusText(c, book.caps, names, now));
        censusReset(c, now);
    }
    return lines;
}

inline auto book() -> Book&
{
    static Book b;
    return b;
}

inline auto census() -> Census&
{
    static Census c;
    return c;
}

} // namespace bots::familydanger
