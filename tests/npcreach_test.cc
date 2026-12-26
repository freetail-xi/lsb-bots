// NPC_REACH_FIX: where a walk to an NPC ends, from every slot and side, and the moved places.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/npcreach_test.cc -o /tmp/npcreach_test && /tmp/npcreach_test

#include "bot_npc_reach.h"

#include <cmath>
#include <iostream>
#include <iterator>
#include <numbers>
#include <string>
#include <vector>

namespace
{

namespace nr = bots::npcreach;

int failed = 0;
int cases  = 0;

void check(const bool ok, const std::string& what)
{
    ++cases;
    if (!ok)
    {
        ++failed;
        std::cerr << "FAIL " << what << "\n";
    }
}

struct P
{
    float x{};
    float z{};
};

auto away(const P& a, const P& b) -> float
{
    return std::hypot(a.x - b.x, a.z - b.z);
}

// ringAround's slot: the angle is the slot's, the radius is the header's.
auto slotOf(const int slot, const float reach) -> P
{
    const float r = nr::slotRadius(slot, reach);
    const float a = static_cast<float>(slot) * 2.0f * std::numbers::pi_v<float> / 8.0f;
    return { std::cos(a) * r, std::sin(a) * r };
}

struct End
{
    bool  ok{};
    P     at{};
    int   ticks{};
};

// One walk on open ground, the NPC at 0,0. Each tick, in the code's order: the caller's own test (near, from the NPC), then
// moveToward: inside `stop` of the stand it clears the path, else the bot steps, and the path ends at 0.75 x stop + 0.2.
auto walk(P at, const P& stand, const float stop, const float near, const float step) -> End
{
    for (int tick = 0; tick < 400; ++tick)
    {
        if (away(at, { 0.0f, 0.0f }) <= near)
        {
            return { true, at, tick };
        }
        const float left = away(at, stand);
        if (left <= stop)
        {
            return { false, at, tick };
        }
        const float go = std::min(step, left - 0.75f * stop);
        at.x += (stand.x - at.x) / left * go;
        at.z += (stand.z - at.z) / left * go;
    }
    return { false, at, 400 };
}

struct Caller
{
    const char* what;
    float       within; // asked of walkTo / guardWalk
    float       near;   // the caller's own arrival test
};

// The numbers in the code. A changed caller belongs here too.
constexpr Caller kCallers[] = {
    { "shop", 4.0f, 5.5f },
    { "Regine", 3.0f, 4.5f },
    { "mission, job quest, artifact, bag, hourglass, dynamis (kStand)", 4.0f, 4.0f },
    { "crystal, guide, stable, outpost, clerk (kLineStand / kCrowd)", 4.0f, 6.0f },
    { "trust registrar and teacher", 6.0f, 6.0f },
    { "cipher, first walk", 6.0f, 6.0f },
    { "cipher, last walk", nr::kCipherWalk, 5.5f },
    { "auction counter", 3.0f, 3.0f },
    { "citizen", 3.0f, 3.0f },
};

} // namespace

int main()
{
    const float steps[] = { 1.18f, 2.35f, 4.7f }; // beside a real player, normal, FAST_WALK
    int         oldShort = 0;
    for (const auto& c : kCallers)
    {
        check(nr::ringFits(c.within), std::string(c.what) + " has room for a ring");
        for (int slot = 0; slot < 8; ++slot)
        {
            const P     stand = slotOf(slot, c.within);
            const float stop  = nr::stopAt(c.within, away(stand, { 0.0f, 0.0f }));
            check(stop >= nr::kLeastStop && 0.75f * stop + 0.2f <= stop + 0.001f, std::string(c.what) + " path ends inside its stop");
            for (int dir = 0; dir < 4; ++dir)
            {
                const float a = static_cast<float>(dir) * std::numbers::pi_v<float> / 2.0f;
                for (const float step : steps)
                {
                    for (const float from : { 30.0f, 30.8f, 31.6f })
                    {
                        const P    start{ std::cos(a) * from, std::sin(a) * from };
                        const auto end = walk(start, stand, stop, c.near, step);
                        check(end.ok, std::string(c.what) + " slot " + std::to_string(slot) + " side " + std::to_string(dir));
                        check(end.ticks < 60, "no walk goes on for ever");
                        oldShort += walk(start, slotOf(slot, 0.0f), c.within, c.near, step).ok ? 0 : 1;
                    }
                }
            }
        }
    }
    check(oldShort > 200, "the old rule stops short in this model");

    // Clarion Star, as logged: asked 5.5 of the slot, and the bot ended 6.0 to 7.4 from her.
    {
        float worst = 0.0f;
        for (int slot = 0; slot < 8; ++slot)
        {
            const auto end = walk({ 30.0f, 0.0f }, slotOf(slot, 0.0f), 5.5f, 5.5f, 2.35f);
            worst          = end.ok ? worst : std::max(worst, away(end.at, { 0.0f, 0.0f }));
        }
        check(worst > 6.0f && worst <= 8.0f, "the old cipher walk ends past the server's 6.0");
        check(nr::kCipherWalk + 2.5f <= 5.5f, "3.0 from any slot is inside the 5.5 test");
    }

    // A crowd: eight bots down one road, one slot each. All arrive, and they do not end on one point.
    for (const auto& c : kCallers)
    {
        std::vector<P> ends;
        for (int slot = 0; slot < 8; ++slot)
        {
            const P stand = slotOf(slot, c.within);
            // The caller's test held shut, so each goes on to its own slot: the furthest the walk can push it.
            const auto end = walk({ -30.0f, 0.0f }, stand, nr::stopAt(c.within, away(stand, { 0.0f, 0.0f })), -1.0f, 2.35f);
            check(end.ticks < 60 && away(end.at, { 0.0f, 0.0f }) <= c.within, std::string(c.what) + " crowd: at the slot, in reach, standing");
            ends.push_back(end.at);
        }
        int apart = 0;
        for (std::size_t i = 0; i < ends.size(); ++i)
        {
            bool alone = true;
            for (std::size_t j = 0; j < i; ++j)
            {
                alone = alone && away(ends[i], ends[j]) > 0.5f;
            }
            apart += alone ? 1 : 0;
        }
        check(apart >= 4, std::string(c.what) + " crowd: at least four separate places, got " + std::to_string(apart));
    }

    // Slots. Off (reach 0) is the ring as it was. A tight reach pulls the slots in; under 2.5 there is no ring.
    check(nr::slotRadius(0, 0.0f) == 1.5f && nr::slotRadius(1, 0.0f) == 2.0f && nr::slotRadius(2, 0.0f) == 2.5f, "the old radii");
    check(nr::slotRadius(2, 4.0f) == 2.5f, "a reach of 4 keeps them");
    check(std::fabs(nr::slotRadius(2, 3.0f) - 2.0f) < 0.001f, "a reach of 3 pulls the far slot in");
    check(!nr::ringFits(0.8f) && !nr::ringFits(1.5f) && !nr::ringFits(2.0f) && nr::ringFits(3.0f), "no ring for a trap handle or a bazaar spot");
    check(nr::stopAt(0.8f, 0.0f) == 0.8f, "a trap handle: 0.8 from the point itself");
    check(nr::slotServes(3.0f, 4.0f) && !nr::slotServes(4.5f, 4.0f), "a slot the mesh moved away does not serve");
    check(nr::stopAt(4.0f, 5.0f) == nr::kLeastStop, "a slot out of reach is walked right up to, then given up");

    // Places.
    constexpr P kLines[] = { { 54.979f, -0.019f },   { -150.994f, -22.820f }, { -157.114f, 100.055f }, { -197.560f, 0.005f }, { -106.095f, 189.999f },
                             { 4.763f, -54.883f },   { 46.000f, -30.915f },   { 49.180f, -82.946f },   { -123.065f, -200.691f }, { 0.177f, 59.589f },
                             { 29.694f, 41.444f },   { 43.944f, 88.580f } };
    for (const std::uint16_t zone : { 244, 245, 246 })
    {
        const auto& row = nr::bazaarRow(zone);
        for (std::size_t i = 0; i < row.size(); ++i)
        {
            check(row[i].zone == zone, "the row is its zone's");
            for (std::size_t j = 0; j < i; ++j)
            {
                check(away({ row[i].x, row[i].z }, { row[j].x, row[j].z }) >= 2.99f, "bazaar spots 3 apart");
            }
        }
    }
    const auto lines = [&](const nr::Spot& s, const std::size_t from)
    {
        for (std::size_t i = from; i < from + 4; ++i)
        {
            check(away({ s.x, s.z }, kLines[i]) >= 12.0f, "bazaar spot clear of the zone lines");
        }
    };
    for (const auto& s : nr::kPortRow)
    {
        lines(s, 0);
    }
    for (const auto& s : nr::kUpperRow)
    {
        lines(s, 4);
    }
    for (const auto& s : nr::kLowerRow)
    {
        lines(s, 8);
    }

    constexpr P       kCraft[] = { { -22.0f, -26.0f }, { -17.0f, -26.0f }, { -12.0f, -26.0f }, {}, { -22.0f, -36.0f }, { -17.0f, -36.0f }, {}, {} };
    std::vector<P>    craft;
    for (std::uint8_t i = 0; i < 8; ++i)
    {
        const auto moved = nr::crafterSpot(i);
        check(moved.has_value() == (i == 3 || i == 6 || i == 7), "only places 3, 6 and 7 move");
        craft.push_back(moved ? P{ moved->x, moved->z } : kCraft[i]);
        for (std::size_t j = 0; j + 1 < craft.size(); ++j)
        {
            check(away(craft[j], craft.back()) >= 4.0f, "crafters 4 apart");
        }
    }

    const auto* arnau = nr::standFor(17723406u);
    check(arnau != nullptr && nr::standFor(17723407u) == nullptr, "only Arnau has a stand");
    if (arnau != nullptr)
    {
        const float dy = arnau->y + 0.601f;
        const float d  = std::hypot(away({ arnau->x, arnau->z }, { 149.892f, 141.873f }), dy);
        check(d + arnau->within <= 6.0f, "Arnau is in talk range from anywhere the walk may end");
    }
    check(nr::vendorCutOff(245, "Rhimonne") && !nr::vendorCutOff(245, "Yoskolo") && !nr::vendorCutOff(246, "Rhimonne"), "one vendor");
    check(nr::stableCutOff(245) && nr::stableCutOff(246) && !nr::stableCutOff(244) && !nr::stableCutOff(230), "two stables");

    std::cout << cases << " cases, " << failed << " failed\n";
    return failed == 0 ? 0 : 1;
}
