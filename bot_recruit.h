#pragma once

// Who a leader invites, and why a full party drops one member.
// No server types: tests/recruit_test.cc compiles this header alone.
// Every helper here is what bot_module.cpp's RECRUIT_NEAR pass, pickRole, and bot_party_swap.cpp call.

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

// A bot already walking to one of this band's meet zones is "heading to the meet".
// With MEET_FIX a bot standing in one of them with no walk left (waiting at the meet) counts too.
inline auto recruitToMeet(const bool walkingToMeet, const bool waitingInMeet, const bool meetFix) -> bool
{
    return walkingToMeet || (meetFix && waitingInMeet);
}

// pickRole's "a is the better fill" after the slot's own score: rank first (higher or lower is better
// per slot), then, when RECRUIT_NEAR asks, a bot heading to the meet, then the higher level.
// A tie on all of them keeps the one seen first; the RECRUIT_NEAR bands are sorted by char id.
inline auto recruitBetter(const int rankA, const int rankB, const bool lowerRankWins, const bool preferMeet, const bool meetA, const bool meetB,
                          const int levelA, const int levelB) -> bool
{
    if (rankA != rankB)
    {
        return lowerRankWins ? rankA < rankB : rankA > rankB;
    }
    if (preferMeet && meetA != meetB)
    {
        return meetA;
    }
    return levelA > levelB;
}

// A candidate outside the camp zone (hops > 0) is pulled across zone lines only when it is doing
// nothing else: not busy (shop, fishing, crafting, auction, bazaar, an activity, an errand: the
// same set formParties uses), idle (no fight, no rest, no event, no head-out or return), and not
// held by a party already recruiting in its own zone. The camp zone (hops 0) keeps the old gate.
inline auto recruitFarOk(const int hops, const bool busy, const bool idle, const bool held) -> bool
{
    if (hops < 0)
    {
        return false;
    }
    return hops == 0 || (!busy && idle && !held);
}

// A zone that has bots, and its zone lines to the camp on foot (-1: no walk inside MOVE_HOP_MINUTES).
struct RecruitZone
{
    std::uint16_t zone{};
    int           hops{ -1 };
};

// The zones of one distance from the camp, in zone id order.
struct RecruitBand
{
    int                        hops{};
    std::vector<std::uint16_t> zones;
};

// Bands of zones farther than the camp (hops >= 1), nearest first, each sorted by zone id, so the
// order never depends on hash iteration. A zone with no walk inside the cap is left out.
inline auto recruitBands(std::vector<RecruitZone> zones) -> std::vector<RecruitBand>
{
    std::erase_if(zones, [](const RecruitZone& one) { return one.hops < 1; });
    std::ranges::sort(zones, [](const RecruitZone& a, const RecruitZone& b) { return a.hops != b.hops ? a.hops < b.hops : a.zone < b.zone; });
    std::vector<RecruitBand> bands;
    for (const auto& one : zones)
    {
        if (bands.empty() || bands.back().hops != one.hops)
        {
            bands.push_back(RecruitBand{ one.hops, {} });
        }
        if (bands.back().zones.empty() || bands.back().zones.back() != one.zone)
        {
            bands.back().zones.push_back(one.zone);
        }
    }
    return bands;
}

// Candidates of one band in char id order: equal fills are then picked the same way every pass.
template <typename T, typename IdOf>
void recruitSortById(std::vector<T>& band, IdOf idOf)
{
    std::ranges::stable_sort(band, [&](const T& a, const T& b) { return idOf(a) < idOf(b); });
}

// Walks the bands nearest first and stops at the first one that fills the seat. fill(band) builds
// that band's candidates and picks; nothing farther is built. Returns that band's hops, or -1.
template <typename Fill>
auto recruitFirstBand(const std::vector<RecruitBand>& bands, Fill fill) -> int
{
    for (const auto& band : bands)
    {
        if (fill(band))
        {
            return band.hops;
        }
    }
    return -1;
}

// Why pickLeaver chose this member, in pickLeaver's own score order: the asker's job (100000),
// the asker's role (10000), an errand (200), then a role another member already covers (100).
// What is left is the lowest level (score -= level); the seat index only breaks a level tie.
// job is the leaver's job ("WAR"). dupRole: another member is on that role (a second member on
// the same job counts here too; pickLeaver scores the role, not the job).
struct LeaveWhy
{
    bool sameJob{};
    bool sameRole{};
    bool errand{};
    bool dupRole{};
};

inline auto leaveReason(const LeaveWhy& why, const std::string_view job) -> std::string
{
    if (why.sameJob)
    {
        std::string line = "duplicate job ";
        line.append(job);
        return line;
    }
    if (why.sameRole)
    {
        return "same role as the asker";
    }
    if (why.errand)
    {
        return "on an errand";
    }
    if (why.dupRole)
    {
        return "duplicate role";
    }
    return "lowest level";
}

} // namespace bots
