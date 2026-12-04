#pragma once

// Who a leader invites, and why a full party drops one member.
// No server types: tests/recruit_test.cc compiles this header alone.

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

// hops: zone lines between the candidate's zone and the party's camp. 0 is that camp.
// Negative means the zone graph has no route. onFoot means the on-foot walk
// finishes inside MOVE_HOP_MINUTES. Any other zone needs both: no route, or a
// walk over the cap, is never invited, however near the zone looks.
inline auto recruitRouteOk(const int hops, const bool onFoot) -> bool
{
    if (hops < 0)
    {
        return false;
    }
    return hops == 0 || onFoot;
}

// A bot already walking to one of this band's meet zones is "heading to the meet".
// With MEET_FIX a bot standing in one of them with no walk left (waiting at the meet) counts too.
inline auto recruitToMeet(const bool walkingToMeet, const bool waitingInMeet, const bool meetFix) -> bool
{
    return walkingToMeet || (meetFix && waitingInMeet);
}

// Lower is invited first. Camp, then one line, then two, then farther.
// A bot already walking to this band's meet wins inside the same band.
inline auto recruitRankKey(const int hops, const bool toMeet) -> int
{
    const int band = hops < 0 ? 1000 : hops;
    return band * 2 + (toMeet ? 0 : 1);
}

enum class RecruitSeat : std::uint8_t
{
    Tank = 0,
    Healer,
    Support,
    Damage,
};

struct RecruitCand
{
    int         hops{ -1 };
    bool        onFoot{ false };
    bool        toMeet{ false };
    RecruitSeat seat{ RecruitSeat::Damage };
    int         rank{ 0 }; // higher fills that seat better
    int         level{ 0 };
};

struct RecruitNeed
{
    bool tank{ false };
    bool healer{ false };
    bool support{ false };
};

// Index to invite, or -1. The nearest band that has a route is filled first.
// Inside it: tank, then healer, then support, then damage. A damage dealer
// already in the camp is invited before a tank one zone away. A bot walking
// to the meet wins a tie of seat rank, then the higher level.
inline auto pickRecruit(const std::vector<RecruitCand>& cands, const RecruitNeed& need) -> int
{
    int  bestHops = 0;
    bool any      = false;
    for (const auto& cand : cands)
    {
        if (!recruitRouteOk(cand.hops, cand.onFoot))
        {
            continue;
        }
        if (!any || cand.hops < bestHops)
        {
            any      = true;
            bestHops = cand.hops;
        }
    }
    if (!any)
    {
        return -1;
    }

    const auto better = [](const RecruitCand& cand, const RecruitCand& have) -> bool
    {
        if (cand.rank != have.rank)
        {
            return cand.rank > have.rank;
        }
        if (cand.toMeet != have.toMeet)
        {
            return cand.toMeet;
        }
        return cand.level > have.level;
    };

    const RecruitSeat order[] = { RecruitSeat::Tank, RecruitSeat::Healer, RecruitSeat::Support, RecruitSeat::Damage };
    const bool        want[]  = { need.tank, need.healer, need.support, true };
    for (int slot = 0; slot < 4; ++slot)
    {
        if (!want[slot])
        {
            continue;
        }
        int best = -1;
        for (int i = 0; i < static_cast<int>(cands.size()); ++i)
        {
            const auto& cand = cands[static_cast<std::size_t>(i)];
            if (!recruitRouteOk(cand.hops, cand.onFoot) || cand.hops != bestHops || cand.seat != order[slot])
            {
                continue;
            }
            if (best < 0 || better(cand, cands[static_cast<std::size_t>(best)]))
            {
                best = i;
            }
        }
        if (best >= 0)
        {
            return best;
        }
    }

    // The wanted seats are full or missing. The best body in this band still fills it.
    int best = -1;
    for (int i = 0; i < static_cast<int>(cands.size()); ++i)
    {
        const auto& cand = cands[static_cast<std::size_t>(i)];
        if (!recruitRouteOk(cand.hops, cand.onFoot) || cand.hops != bestHops)
        {
            continue;
        }
        if (best < 0 || better(cand, cands[static_cast<std::size_t>(best)]))
        {
            best = i;
        }
    }
    return best;
}

// Why pickLeaver chose this member, in pickLeaver's own score order: the asker's job (100000),
// the asker's role (10000), an errand (200), then a role another member already covers (100).
// What is left is the lowest level and the newest seat. job is the leaver's job ("WAR").
// dupJob: another member is on that job. dupRole: another member is on that role.
struct LeaveWhy
{
    bool sameJob{};
    bool sameRole{};
    bool errand{};
    bool dupJob{};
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
    if (why.dupJob)
    {
        std::string line = "duplicate job ";
        line.append(job);
        return line;
    }
    if (why.dupRole)
    {
        return "duplicate role";
    }
    return "newest";
}

} // namespace bots
