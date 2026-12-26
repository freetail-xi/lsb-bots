//
// BAZAAR_STUCK_FIX. A bazaar walk that gives up ("stuck") bans that row spot for that bot for 30 minutes; a spot the
// mesh does not reach ("off mesh") is banned for every bot. Two stucks inside 5 minutes put bazaar on a 10-minute
// cooldown for that bot, so it picks another activity. Bounded maps; nothing scans all bots.
// tests/bazaarstuck_test.cc compiles this alone.
//

#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <string>

namespace bots::bazaarstuck
{

using Clock     = std::chrono::steady_clock;
using TimePoint = Clock::time_point;

inline constexpr std::chrono::minutes kBanFor{ 30 };
inline constexpr std::chrono::minutes kRepeatWithin{ 5 };
inline constexpr std::chrono::minutes kCooldownFor{ 10 };
inline constexpr std::size_t          kBansPerBot   = 6;
inline constexpr std::size_t          kBotCap       = 256;
inline constexpr std::size_t          kServerBanCap = 32;

struct SpotBan
{
    std::uint16_t zone{};
    std::uint8_t  index{};
    TimePoint     until{};
};

struct BotRow
{
    std::array<SpotBan, kBansPerBot> bans{};
    TimePoint                        lastStuck{};
    TimePoint                        coolUntil{};
    TimePoint                        touched{};
};

struct Counts
{
    std::uint32_t stucks{};
    std::uint32_t bans{};
    std::uint32_t serverBans{};
    std::uint32_t cooldowns{};
};

struct Book
{
    std::map<std::uint32_t, BotRow>   bots;
    std::map<std::uint32_t, TimePoint> server; // key: zone << 8 | index
    Counts                             count;
};

struct Verdict
{
    bool banned{};
    bool serverWide{};
    bool cooldown{};
};

inline auto spotKey(const std::uint16_t zone, const std::uint8_t index) -> std::uint32_t
{
    return (static_cast<std::uint32_t>(zone) << 8) | index;
}

// atSpot: the give-up was the walk to this bazaar spot. A give-up on the way (a line, a door, another zone) bans
// nothing; it only counts toward the cooldown. A full ban table keeps its active bans and skips this one.
inline auto noteStuck(Book& book, const std::uint32_t charId, const std::uint16_t zone, const std::uint8_t index, const bool atSpot,
                      const bool offMesh, const TimePoint now) -> Verdict
{
    Verdict verdict;
    ++book.count.stucks;

    std::erase_if(book.server, [&](const auto& row) { return row.second <= now; });
    if (atSpot && offMesh && (book.server.size() < kServerBanCap || book.server.contains(spotKey(zone, index))))
    {
        book.server[spotKey(zone, index)] = now + kBanFor;
        verdict.serverWide                = true;
        ++book.count.serverBans;
    }

    if (!book.bots.contains(charId) && book.bots.size() >= kBotCap)
    {
        const auto oldest = std::ranges::min_element(book.bots, {}, [](const auto& row) { return row.second.touched; });
        book.bots.erase(oldest);
    }
    auto& row   = book.bots[charId];
    row.touched = now;

    if (atSpot)
    {
        // The same spot's active ban first, else a free (expired) slot.
        SpotBan* slot = nullptr;
        for (auto& ban : row.bans)
        {
            if (ban.until > now && ban.zone == zone && ban.index == index)
            {
                slot = &ban;
                break;
            }
            if (slot == nullptr && ban.until <= now)
            {
                slot = &ban;
            }
        }
        if (slot != nullptr)
        {
            *slot          = SpotBan{ zone, index, now + kBanFor };
            verdict.banned = true;
            ++book.count.bans;
        }
    }

    if (row.lastStuck != TimePoint{} && now - row.lastStuck <= kRepeatWithin)
    {
        if (row.coolUntil <= now)
        {
            ++book.count.cooldowns;
        }
        row.coolUntil    = now + kCooldownFor;
        verdict.cooldown = true;
    }
    row.lastStuck = now;
    return verdict;
}

inline void forget(Book& book, const std::uint32_t charId)
{
    book.bots.erase(charId);
}

inline auto spotBanned(const Book& book, const std::uint32_t charId, const std::uint16_t zone, const std::uint8_t index, const TimePoint now) -> bool
{
    if (const auto it = book.server.find(spotKey(zone, index)); it != book.server.end() && it->second > now)
    {
        return true;
    }
    const auto it = book.bots.find(charId);
    if (it == book.bots.end())
    {
        return false;
    }
    return std::ranges::any_of(it->second.bans, [&](const SpotBan& ban) { return ban.until > now && ban.zone == zone && ban.index == index; });
}

inline auto coolingDown(const Book& book, const std::uint32_t charId, const TimePoint now) -> bool
{
    const auto it = book.bots.find(charId);
    return it != book.bots.end() && it->second.coolUntil > now;
}

inline auto censusLine(const Counts& count) -> std::string
{
    return "bots: bazaar stuck census: stucks " + std::to_string(count.stucks) + ", bans " + std::to_string(count.bans) + " (server " +
           std::to_string(count.serverBans) + "), cooldowns " + std::to_string(count.cooldowns);
}

} // namespace bots::bazaarstuck
