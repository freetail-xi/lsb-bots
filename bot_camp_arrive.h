#pragma once

// QUFIM (CAMP_TABLE_WIKI, PARTY_LOCAL_FIRST). Two rules for the party table pick of a kWikiCamps row. No server types:
// tests/camp_arrive_test.cc compiles this header alone.
//
// Root cause (JOB_QUFIM_NOTES.md): the pick sizes its prey window on the WHOLE party (bot_pull.cpp partyPreyFit: "the
// camp a party picks is for the party it is"), while at camp every pull is sized on who stands there (pullLevels:
// present, the short cap shortCapOver). A party heading out with 4 of 6 (2 stalled two zone lines back) picked Qufim
// 23-24 on the Full window (targets 28-30 are VT..IT at avg 23) and then pulled capped at lv24 for two hours.
//
// 1. Arriving window: the members that will be at camp are the ones in the leader's zone or one zone line from it
//    (kArriveHops). When fewer than the whole party arrive, a wiki row must also have prey in THEIR fit (fitFor on the
//    arriving count, average and healers), or the pick skips it and tries the next row or zone.
// 2. Dry row ban: a row this party left dry on kDryBanCount spots within kDryWindowMs is out of its picks for kDryBanMs
//    (kept in the R33 DryRows map, so lead changes carry it). The spot history is a bounded, pruned map.

#include "bot_camps_wiki.h"
#include "bot_prey_window.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <vector>

namespace bots::camparrive
{

// A member at most this many zone lines from the leader walks to the camp with the party.
inline constexpr int kArriveHops = 1;

// hops: recruitFootHops from the member to the leader's zone (-1: no foot road inside the cap).
inline auto arrives(const int hops) -> bool
{
    return hops >= 0 && hops <= kArriveHops;
}

// A kWikiCamps row's prey from kWikiTargetLevels: the remote pick (a zone not loaded here) has no live mob list.
// Packs unknown there: counted as unpacked.
inline auto wikiRowPrey(const std::size_t wikiRow) -> preywin::RowPrey
{
    preywin::RowPrey out;
    for (const auto& t : camps::kWikiTargetLevels)
    {
        if (t.row == wikiRow)
        {
            out.families.push_back(preywin::Family{ t.name, static_cast<int>(t.lo), static_cast<int>(t.hi), false, 1 });
        }
    }
    return out;
}

// The pick keeps a row the party's own fit admits (rankScore >= 0, unchanged) only when the arriving fit (nullopt: the
// whole party arrives, or the rule is off) also has prey there.
inline auto arrivingKeeps(const preywin::RowPrey& prey, const std::optional<preywin::Fit>& arriving) -> bool
{
    return !arriving || preywin::preyFits(prey, *arriving);
}

// ---- 3. Placeholder spawns ----
// A spawn at the origin (0,0,0) or at the yaml placeholder (1,1,1) is not a place a mob stands (bot_world.cpp realSpawn's
// rule): camp spots, camp lists and row prey built from live spawn points leave it out (CAMP_TABLE_WIKI on).
inline auto placeholderSpawn(const float x, const float z) -> bool
{
    return (x > -2.0f && x < 2.0f) && (z > -2.0f && z < 2.0f);
}

// Fix round: the pick runs every pass (wiki rows, then the old-table fallback) with the arriving check first. Nothing
// fits the members arriving: the same passes without it (today's pick, no new hold). pick(arriving) -> optional.
template <typename Pick>
inline auto arrivingFirst(Pick&& pick) -> decltype(pick(true))
{
    if (auto out = pick(true))
    {
        return out;
    }
    return pick(false);
}

// ---- 2. Dry row ban ----
inline constexpr int          kDryBanCount = 3;
inline constexpr std::int64_t kDryWindowMs = 2LL * 60 * 60 * 1000;
inline constexpr std::int64_t kDryBanMs    = 2LL * 60 * 60 * 1000;
inline constexpr std::size_t  kBookMax     = 1024; // leaders kept before a full prune

// leader -> row -> spot id -> when (ms) that spot was last left dry. Fix round: distinct spots count, not dry events.
using DryBook = std::map<std::uint32_t, std::map<std::uint16_t, std::map<std::uint32_t, std::int64_t>>>;

struct DryNote
{
    int  count{};   // distinct dry spots of this row in the window, this one included
    bool banned{};  // this note reached kDryBanCount: ban the row now (its history is cleared, so it bans once)
};

inline void pruneBook(DryBook& book, const std::int64_t now)
{
    for (auto lead = book.begin(); lead != book.end();)
    {
        for (auto row = lead->second.begin(); row != lead->second.end();)
        {
            std::erase_if(row->second, [&](const auto& kv) { return now - kv.second > kDryWindowMs; });
            row = row->second.empty() ? lead->second.erase(row) : std::next(row);
        }
        lead = lead->second.empty() ? book.erase(lead) : std::next(lead);
    }
}

inline auto noteDrySpot(DryBook& book, const std::uint32_t leader, const std::uint16_t row, const std::uint32_t spot, const std::int64_t now) -> DryNote
{
    if (book.size() > kBookMax)
    {
        pruneBook(book, now);
    }
    auto& spots = book[leader][row];
    std::erase_if(spots, [&](const auto& kv) { return now - kv.second > kDryWindowMs; });
    spots[spot] = now;
    DryNote out{ static_cast<int>(spots.size()), false };
    if (out.count >= kDryBanCount)
    {
        out.banned = true;
        auto& rows = book[leader];
        rows.erase(row);
        if (rows.empty())
        {
            book.erase(leader);
        }
    }
    return out;
}

// Fix round: the lead changed; from's dry spots move onto to (a spot both have keeps the later time). As
// pullcap::takeDryRows: from or to 0, or the same id: nothing moves.
inline void takeDryBook(DryBook& book, const std::uint32_t from, const std::uint32_t to)
{
    if (from == 0 || to == 0 || from == to)
    {
        return;
    }
    const auto it = book.find(from);
    if (it == book.end())
    {
        return;
    }
    auto moved = std::move(it->second);
    book.erase(it);
    auto& dest = book[to];
    for (auto& [row, spots] : moved)
    {
        auto& have = dest[row];
        for (const auto& [spot, at] : spots)
        {
            auto& slot = have[spot];
            slot       = std::max(slot, at);
        }
    }
}

} // namespace bots::camparrive
