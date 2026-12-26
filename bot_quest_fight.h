//
// QUEST_FIGHT_FIX. A quest-group mission fight a lone bot and its trusts cannot win stops looping:
// - an NM step is judged with every trust the bot can call before it calls any; if that still loses, it is skipped
//   with a named reason instead of casting and giving up;
// - a battlefield is entered at its solo floor, floor - 3 in a bot-only party, or freely with a real player in the
//   party; trusts never lower it and no trust is walked, unlocked or granted for it;
// - the same fight giving up kParkAfter times with no change (level, party PCs, trusts) parks it for that bot until
//   it reaches the level it needs or joins a party with another PC.
// One bounded row per bot, erased at logout. tests/quest_fight_test.cc compiles this alone.
//

#pragma once

#include "bot_quest_group.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <string_view>

namespace bots::questfight
{

inline constexpr int         kParkAfter   = 3;
inline constexpr std::size_t kBotCap      = 512;
inline constexpr int         kFullTrusts  = 3;

// What the fight was tried with. A change in any of these is a new try, not a repeat.
struct Shape
{
    int level{};
    int pcs{};    // PCs in the party, the bot included
    int trusts{}; // trusts out or callable

    auto operator==(const Shape&) const -> bool = default;
};

struct Row
{
    std::uint8_t  nation{};
    std::uint16_t mission{};
    Shape         shape{};
    int           count{};
    bool          parked{};
    int           untilLevel{};
    std::uint64_t touched{};
};

struct Census
{
    std::uint32_t started{};
    std::uint32_t won{};
    std::uint32_t lost{};
    std::uint32_t gaveUp{};
    std::uint32_t skipped{}; // refused before any try started (no trust call, no entry)
    std::uint32_t parked{};
};

struct Book
{
    std::map<std::uint32_t, Row> bots;
    Census                       count;
    std::uint64_t                seq{};
};

enum class Park : std::uint8_t
{
    None,
    Holds,
    Unpark,
};

// The lowest level that takes an NM of `intended` with these bodies (bot_quest_group.h's boss rule).
inline auto trustNeed(const int intended, const int pcs, const int trusts, const bool healer) -> int
{
    return intended - questgroup::bossSlack(pcs + trusts, healer);
}

inline auto callRefused(const int level, const int pcs, const int trusts, const bool healer, const int intended) -> bool
{
    return questgroup::bossFightRefused(false, false, pcs + trusts, healer, level, intended);
}

// The level a battlefield with this solo floor is entered at. QUESTFIGHTS2: trusts (out or callable) never lower it
// (41.5.86 Save the Children: every win lv 19-26 in a party, every loss lv 10-13 with 1 or 3 trusts, bot parties too).
// A real player in the party (alive or KO'd) enters as before: no floor. A bot-only party: the bot's own level against
// floor - 3. Solo: the floor. 0: no floor.
inline constexpr int kBotPartySlack = 3;

inline auto battlefieldEntryNeed(const int floor, const bool realPlayer, const int otherPcs) -> int
{
    if (floor <= 0 || realPlayer)
    {
        return 0;
    }
    return otherPcs > 0 ? floor - kBotPartySlack : floor;
}

// The skip line: one level, the one that applies.
inline auto battlefieldSkipText(const std::string_view bot, const std::string_view nation, const int mission, const std::string_view field,
                                const int level, const int callable, const int need, const bool botParty) -> std::string
{
    return "bots: " + std::string(bot) + " skips " + std::string(nation) + " " + std::to_string(mission) + " battlefield: " + std::string(field) +
           " lv " + std::to_string(level) + " with " + std::to_string(callable) + " trusts (needs lv " + std::to_string(need) +
           (botParty ? " or a real player in the party)" : " or a party)");
}

// One give-up of a mission fight (the census counts give-ups where they are logged). Returns the level it is parked until when this one parks it, else 0.
inline auto noteGiveUp(Book& book, const std::uint32_t charId, const std::uint8_t nation, const std::uint16_t mission, const Shape& shape,
                       const int need) -> int
{
    if (!book.bots.contains(charId) && book.bots.size() >= kBotCap)
    {
        const auto oldest = std::ranges::min_element(book.bots, {}, [](const auto& row) { return row.second.touched; });
        book.bots.erase(oldest);
    }
    auto&      row  = book.bots[charId];
    const bool same = row.count > 0 && row.nation == nation && row.mission == mission && row.shape == shape;
    row.touched     = ++book.seq;
    if (!same)
    {
        row         = Row{};
        row.nation  = nation;
        row.mission = mission;
        row.shape   = shape;
        row.touched = book.seq;
    }
    ++row.count;
    if (row.parked || row.count < kParkAfter)
    {
        return 0;
    }
    row.parked     = true;
    row.untilLevel = std::max(shape.level + 1, need);
    ++book.count.parked;
    return row.untilLevel;
}

// partied: in a party with another PC (trusts do not count).
inline auto parkCheck(Book& book, const std::uint32_t charId, const std::uint8_t nation, const std::uint16_t mission, const int level,
                      const bool partied) -> Park
{
    const auto it = book.bots.find(charId);
    if (it == book.bots.end() || !it->second.parked || it->second.nation != nation || it->second.mission != mission)
    {
        return Park::None;
    }
    if (partied || level >= it->second.untilLevel)
    {
        book.bots.erase(it);
        return Park::Unpark;
    }
    return Park::Holds;
}

inline auto parkedUntil(const Book& book, const std::uint32_t charId) -> int
{
    const auto it = book.bots.find(charId);
    return it == book.bots.end() ? 0 : it->second.untilLevel;
}

inline void forget(Book& book, const std::uint32_t charId)
{
    book.bots.erase(charId);
}

inline auto censusText(const Census& c) -> std::string
{
    return "quest fights hour: started " + std::to_string(c.started) + " won " + std::to_string(c.won) + " lost " + std::to_string(c.lost) +
           " gave up " + std::to_string(c.gaveUp) + " skipped " + std::to_string(c.skipped) + " parked " + std::to_string(c.parked);
}

} // namespace bots::questfight
