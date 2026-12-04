//
// Who an unpartied bot may choose to attack, and the mobs it will not pick again
// right after one of them killed it. No server types: tests/solo_pick_test.cc
// compiles this on its own. The hunt applies it; a party pull does not.
//

#pragma once

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots
{

// Same order as EMobDifficulty. CheckMob's uint8 is passed straight through.
enum class SoloCon : std::uint8_t
{
    TooWeak = 0,
    IncrediblyEasyPrey,
    EasyPrey,
    DecentChallenge,
    EvenMatch,
    Tough,
    VeryTough,
    IncrediblyTough,
};

// An unpartied bot that was not told to attack stops at Even Match.
// Tough is one level up on the experience table (base exp 220) through level 75,
// and a level 10 against a level 13 is still only Tough (260). Very Tough is 350.
// A party, or an attack order, is not this gate.
inline auto soloConAllowed(const std::uint8_t con, const bool party, const bool ordered) -> bool
{
    if (party || ordered)
    {
        return true;
    }
    return con <= static_cast<std::uint8_t>(SoloCon::EvenMatch);
}

// How long a death keeps that mob's name out of this bot's picks in that zone.
inline constexpr auto kSoloDeathFor = std::chrono::minutes(30);

// Process-wide book. Tests build their own with a smaller cap.
inline constexpr std::size_t kSoloDeathCap = 256;

// "Onyx Quadav" and "Onyx_Quadav" are the same key. The whole name, not the
// species: an Amethyst Quadav is not an Onyx Quadav.
inline auto soloDeathName(const std::string_view raw) -> std::string
{
    std::string out;
    out.reserve(raw.size());
    bool spaced = false;
    for (const char ch : raw)
    {
        const auto c = static_cast<unsigned char>(ch);
        if (c == '_' || c == '-' || std::isspace(c) != 0)
        {
            if (!out.empty() && !spaced)
            {
                out.push_back(' ');
                spaced = true;
            }
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
        spaced = false;
    }
    while (!out.empty() && out.back() == ' ')
    {
        out.pop_back();
    }
    return out;
}

// One bot, one zone, one mob name. Oldest row drops when the book is full.
// Expired rows are dropped on the next remember, so a full book of old deaths
// does not block a new one.
class SoloDeaths
{
public:
    explicit SoloDeaths(const std::size_t cap = kSoloDeathCap)
    : cap_(cap == 0 ? 1 : cap)
    {
    }

    void remember(const uint32_t bot, const uint16_t zone, const std::string_view name, const std::chrono::steady_clock::time_point now)
    {
        const auto key = soloDeathName(name);
        if (bot == 0 || key.empty())
        {
            return;
        }
        std::erase_if(rows_, [&](const Row& row) { return row.until <= now; });
        const auto it = std::ranges::find_if(rows_, [&](const Row& row) { return row.bot == bot && row.zone == zone && row.name == key; });
        const auto until = now + kSoloDeathFor;
        if (it != rows_.end())
        {
            Row kept = std::move(*it);
            rows_.erase(it);
            kept.until = until;
            rows_.push_back(std::move(kept));
            return;
        }
        if (rows_.size() >= cap_)
        {
            rows_.erase(rows_.begin());
        }
        rows_.push_back(Row{ bot, zone, key, until });
    }

    auto avoids(const uint32_t bot, const uint16_t zone, const std::string_view name, const std::chrono::steady_clock::time_point now) const -> bool
    {
        const auto key = soloDeathName(name);
        if (bot == 0 || key.empty())
        {
            return false;
        }
        return std::ranges::any_of(rows_, [&](const Row& row) { return row.bot == bot && row.zone == zone && row.name == key && row.until > now; });
    }

    auto size() const -> std::size_t
    {
        return rows_.size();
    }

    auto cap() const -> std::size_t
    {
        return cap_;
    }

private:
    struct Row
    {
        uint32_t                            bot{};
        uint16_t                            zone{};
        std::string                         name;
        std::chrono::steady_clock::time_point until{};
    };

    std::size_t       cap_;
    std::vector<Row>  rows_;
};

inline auto soloDeathBook() -> SoloDeaths&
{
    static SoloDeaths book;
    return book;
}

} // namespace bots
