// CAMP_ANCHORS: where a party stands on a kWikiCamps row, from the row's Campsitarus post (campsitarus.blogspot.com; owner,
// 2026-12-17: "it has pictures of where the camps are"). The posts as read are JOB_CAMPSPOTS_POSTS.md (not committed).
// Each anchor is a standing point at the edge of the spawn cluster the post names (a zone line, a gate guard, an outpost,
// a landmark the server data has), on a spawn or a roam region's edge, away from the aggro family the post warns about.
// A row with no anchor keeps today's pick. No server types, so tests/camp_anchor_test.cc compiles with -I. only.
#pragma once

#include "bot_camp_reach.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace bots::camps
{

struct Anchor
{
    uint16_t row;     // kWikiCamps index
    uint16_t zone;    // the row's zone (tests check it against kWikiCamps)
    float    x;
    float    y;
    float    z;
    uint8_t  parties; // "Supports N parties." in the post (1 when the post said 1)
    // CAMPSPOTS2: slot 9's point, a second cluster of the row's targets at least 40 yalms from the first. second false:
    // one slot only, whatever the post supports.
    bool  second{ false };
    float x2{ 0.0f };
    float y2{ 0.0f };
    float z2{ 0.0f };
};

// Built spots of a row use index 0-3 (bot_world.cpp buildCampSpots). Anchor spots use index 8 and up, so a spot id
// ((zone << 16) | (row << 4) | index) says which it is.
inline constexpr uint8_t kAnchorSpotBase = 8;
// At most this many parties stand on one anchor. A post that says 3-8 parties means several camps in the zone; the
// rest use today's pick.
inline constexpr uint8_t kAnchorSlotsMax = 2;

// Sorted by row. Each line: the post's landmark, the server cluster it matched (JOB_CAMPSPOTS_NOTES.md and
// JOB_CAMPSPOTS2_NOTES.md have the method). CAMPSPOTS2: each point stands 10-30 yalms from its nearest target spawn on
// the same floor (|dy| <= 12), toward the landmark; rows 0, 2, 4, 5, 7 and 10 were moved to meet that.
inline constexpr std::array<Anchor, 25> kWikiAnchors{ {
    // 9-11 Valkurm Hill Lizard: homepoint at the Konschtat gate guard; supports 2. Region se_152; slot 9 region se_146.
    Anchor{ 0, 103, 889.4f, -0.5f, -251.5f, 2, true, 763.4f, -9.7f, -231.5f },
    // 13-16 Valkurm Snipper/Damselfly: "Valkurm Dunes Outpost", "outside Selbina"; supports 8. Region n_209 by the
    // outpost guard (139, 100); slot 9 region c_187.
    Anchor{ 1, 103, 152.4f, -9.8f, 149.6f, 8, true, 260.9f, -8.5f, 147.6f },
    // 14-18 Korroloka Land Worm: "right as you zone in from the Zeruhn Mines"; supports 3. Region e_9; slot 9 the camp
    // toward the middle of the tunnel (region c_183).
    Anchor{ 2, 173, 368.2f, -12.1f, 137.4f, 3, true, -19.9f, -5.5f, 100.9f },
    // 16-19 Valkurm Goblin/Beach Pugil: "the north-western camp ... Goblin Hill"; supports 4. Region w_358 (was 55 y
    // from prey); slot 9 region w_325.
    Anchor{ 4, 103, -294.8f, -7.8f, 119.8f, 4, true, -252.7f, 0.1f, -24.6f },
    // 18-21 Sauromugue Diving Beetle: "set up far from the Weapons"; supports 1. Region w_281, 137 y from the Evil Weapons.
    Anchor{ 5, 120, -258.3f, 7.9f, 62.7f, 1 },
    // 19-22 Qufim Land Worm/Clipper: "just by the gate guard where the tunnel opens up"; supports 2. Region e_25 by the
    // gate guard (179, -15); slot 9 region e_55.
    Anchor{ 6, 126, 116.9f, -21.0f, -11.8f, 2, true, 39.8f, -20.0f, -21.0f },
    // 21-23 Qufim Clipper/Greater Pugil/Gigas: "right outside Delkfutt's Tower (F/G-6)", two parties; slot 9 region c_195.
    Anchor{ 7, 126, -261.6f, -20.0f, 314.9f, 2, true, -211.9f, -20.4f, 237.7f },
    // 20-23 Lower Delkfutt's Tower: "the cross junction ahead" on entry, Goblins to the east; supports 2. Ground-floor
    // region s_33; slot 9 the Gigas/Goblin room above (region c_200).
    Anchor{ 8, 184, 511.8f, 0.1f, -82.0f, 2, true, 465.6f, -31.7f, -6.4f },
    // 29-31 Sauromugue Evil Weapon: the tight passage, away from the beetle party; supports 1. Region w_275, east edge.
    Anchor{ 10, 120, -190.8f, 10.1f, 188.8f, 1 },
    // 35-38 Crawler's Nest Worker Crawler: the "sac" room, "in the middle of the Lizards"; supports 2. Region c_46;
    // slot 9 region region_65.
    Anchor{ 11, 197, 66.5f, -32.2f, -112.0f, 2, true, 44.0f, -8.6f, -20.4f },
    // 37-40 Crawler's Nest Nest Beetle: "where the tunnel begins to narrow"; supports 1. The only cluster, region c_60.
    Anchor{ 12, 197, -64.0f, -32.4f, -101.0f, 1 },
    // 38-41 Gustav Tunnel: "just before the tunnel starts to open out into a room, just past some Hell Bat spawns";
    // supports 2. Region e_47; slot 9 region s_16.
    Anchor{ 13, 212, 261.8f, -20.1f, 6.2f, 2, true, 7.8f, -10.4f, -127.5f },
    // 45-48 Crawler's Nest Rumble Crawler: "the doughnut"; supports 1 (long repop). The only cluster, region n_257.
    Anchor{ 17, 197, -65.7f, -0.5f, 245.7f, 1 },
    // 48-51 Quicksand Helm Beetle/Antica: in from Western Altepa (J-9, the z3ha line landing at 180, -148), "just
    // before the passageway opens up into the larger room"; supports 2-3. Region c_175 entry edge; slot 9 region c_204.
    Anchor{ 18, 208, 86.2f, 0.0f, -130.9f, 2, true, 85.7f, 0.0f, -34.2f },
    // 52-55 Kuftal Robber Crab: "(I-4) through to (I-7)" passageway, Cape Teriggan zone camp as overflow; supports 4.
    // Region c_137; slot 9 the southern crab run (region c_91).
    Anchor{ 19, 174, 104.0f, -9.4f, 98.7f, 4, true, 114.3f, -0.1f, -21.3f },
    // 21-23 Carpenters' Landing Diving Beetle/Shrieker: underground, in from Jugner (J-8: the z2w8 line landing at 7,
    // -819), north-most camp away from the Shriekers; supports 3. Region se_293; slot 9 region se_285.
    Anchor{ 26, 2, 75.4f, -0.3f, -795.0f, 3, true, 76.1f, -5.8f, -730.8f },
    // 34-36 Eldieme Necropolis Gazer: in from the Batallia (G-8) entrance; supports 1. Region c_72, edge toward the
    // z5fa line (-300, 115). Low confidence (G-8 matched by grid order).
    Anchor{ 32, 195, -250.4f, 0.0f, 126.4f, 1 },
    // 34-38 Sanctuary of Zi'Tah Lesser Gaylas/Ogrefly: "behind the outpost" (Li'Telor, guard at -40, -149); supports 2.
    // Region c_175; slot 9 region c_182.
    Anchor{ 33, 121, -66.8f, 0.3f, -140.5f, 2, true, -12.8f, 0.2f, -118.5f },
    // 43-46 Labyrinth of Onzozo Cockatrice: the tunnel that "opens up in the east to a room filled with Cockatrice";
    // supports 1. The east room (18 spawns), west edge toward the entrance.
    Anchor{ 35, 213, -7.5f, -0.1f, -170.7f, 1 },
    // 52-55 Uleguerand Variable Hare/Tiger: "the camp closest to the zone" (in from Xarcabard); supports 2. Region s_8;
    // slot 9 down-slope region sw_1.
    Anchor{ 39, 5, -205.6f, -40.2f, -508.9f, 2, true, -222.6f, -39.3f, -440.2f },
    // 53-55 Ro'Maeve 1st-tier Weapons: "camp right when you zone in from the Sanctuary of Zi'Tah"; supports 1.
    Anchor{ 40, 122, 0.3f, -8.3f, -140.5f, 1 },
    // 56-60 Cape Teriggan Robber Crab/Velociraptor/Terror Pugil: "by the south zone to the Valley of Sorrows" (240,
    // -180); supports 2. Region se_173; slot 9 region s_163.
    Anchor{ 44, 113, 139.4f, 4.1f, -185.8f, 2, true, 18.4f, -0.6f, -130.3f },
    // 62-65 Boyahda Tree Processionaire: "the lake at the bottom ... near the Ancient Goobbue" (its spawn -115, -244);
    // supports 4. Region sw_381; slot 9 region s_272.
    Anchor{ 56, 153, -106.7f, 8.3f, -248.6f, 4, true, -36.6f, -19.5f, -211.1f },
    // 67-70 Cape Teriggan Greater Manticore: "camp just outside the Cloister of Gales"; supports 1. Region nw_306.
    Anchor{ 65, 113, -261.2f, -0.9f, 460.3f, 1 },
    // 67-70 Dragon's Aery Darter/Bark Tarantula: "camp pretty much as soon as you zone into Dragon's Aery" (from Zi'Tah);
    // supports 1. Region ne_26.
    Anchor{ 66, 154, 103.4f, 6.1f, 106.6f, 1 },
    // Not listed (today's pick): JOB_CAMPSPOTS2_NOTES.md lists each row and why.
} };

// The anchor of this kWikiCamps row, or empty.
inline constexpr auto anchorFor(const std::size_t wikiRow) -> std::optional<Anchor>
{
    for (const auto& one : kWikiAnchors)
    {
        if (one.row == wikiRow && one.parties > 0)
        {
            return one;
        }
    }
    return std::nullopt;
}

// How many anchor spots the row gets: one per party the post supports, at most kAnchorSlotsMax. A 1-party post gets 1,
// so the second party finds the anchor claimed and takes today's pick.
inline constexpr auto anchorSlots(const Anchor& anchor) -> uint8_t
{
    // CAMPSPOTS2: slot 9 needs its own point (a second cluster); without one the row gets one slot.
    if (!anchor.second)
    {
        return 1;
    }
    return static_cast<uint8_t>(std::clamp<int>(anchor.parties, 1, kAnchorSlotsMax));
}

// The point a slot (0 = spot 8, 1 = spot 9) stands on, as an Anchor so anchorReach takes it.
inline constexpr auto anchorPoint(const Anchor& anchor, const uint8_t slot) -> Anchor
{
    Anchor out = anchor;
    if (slot == 1 && anchor.second)
    {
        out.x = anchor.x2;
        out.y = anchor.y2;
        out.z = anchor.z2;
    }
    return out;
}

inline constexpr auto anchorSpotIndex(const uint8_t index) -> bool
{
    return index >= kAnchorSpotBase;
}

struct SpawnAt
{
    float x;
    float y;
    float z;
    float spread; // a roam region's reach, 0 for a point
};

struct AnchorReach
{
    float radius{};
    int   inside{};
};

// The spawns an anchor spot boxes: the row's spawns on the anchor's floor (|dy| <= floorGap), nearest first, while the
// next one is within maxRadius. Radius covers the last one taken (plus its roam spread), clamped to minRadius..maxRadius.
// The puller already takes the nearest fitting mob to the camp, so the anchor's nearest spawns are the ones pulled.
inline auto anchorReach(const Anchor& anchor, std::span<const SpawnAt> spawns, const float floorGap, const float minRadius, const float maxRadius)
    -> AnchorReach
{
    struct Near
    {
        float away;
        float spread;
    };
    std::vector<Near> near;
    near.reserve(spawns.size());
    for (const auto& one : spawns)
    {
        if (std::fabs(one.y - anchor.y) > floorGap)
        {
            continue;
        }
        near.push_back(Near{ std::hypot(one.x - anchor.x, one.z - anchor.z), one.spread });
    }
    std::ranges::sort(near, [](const Near& a, const Near& b) { return a.away < b.away; });
    AnchorReach out{ minRadius, 0 };
    for (const auto& one : near)
    {
        if (one.away > maxRadius)
        {
            break;
        }
        out.radius = std::max(out.radius, std::min(one.away + one.spread, maxRadius));
        ++out.inside;
    }
    out.radius = std::clamp(out.radius, minRadius, maxRadius);
    return out;
}

// Which spot a party camps on: the anchor when one of its slots is free with prey (anchorLive), else today's pick.
enum class AnchorChoice : uint8_t
{
    Anchor,
    TodaysPick,
};

inline constexpr auto chooseAnchor(const bool switchOn, const bool rowHasAnchor, const bool anchorLive) -> AnchorChoice
{
    return switchOn && rowHasAnchor && anchorLive ? AnchorChoice::Anchor : AnchorChoice::TodaysPick;
}

// Fix round 1b: a head-out that ran out INSIDE the camp zone short of an anchor spot bans that point (the anchor is what
// failed, not the zone) and is not counted toward the zone's walk failures (noteCampWalkFail / kFailsToAvoid). Every
// other failure (a route, the hop cap, a walk short of the zone, or a walk to a built spot) counts as before.
struct AnchorWalkFail
{
    bool banPoint{};
    bool countZone{ true };
};

inline constexpr auto anchorWalkFail(const bool toAnchor, const bool inZone) -> AnchorWalkFail
{
    if (toAnchor && inZone)
    {
        return AnchorWalkFail{ true, false };
    }
    return AnchorWalkFail{ false, true };
}

// The ban itself: one failed walk is enough for an anchor (a built spot needs kCampBanLeaders leaders), for kCampBanMs.
inline void banAnchorPoint(campreach::CampBanBook& book, const std::uint16_t zone, const float x, const float z, const std::int64_t nowMs)
{
    auto& row    = book.rows[campreach::campPointKeyOf(zone, x, z)];
    row.banUntil = nowMs + campreach::kCampBanMs;
    row.lastMs   = nowMs;
}

// Fix round 2: a 1-party anchor another party holds keeps the second party off built spots within kAnchorGuard of it
// (campBlocked's 40 yalms). keep[i] says spot i may be picked. When every spot is that close, all are kept (today's
// pick, no new waits).
inline constexpr float kAnchorGuard = 40.0f;

struct XZ
{
    float x;
    float z;
};

inline auto anchorGuardKeep(std::span<const XZ> spots, const XZ anchor, const bool onePartyTaken) -> std::vector<bool>
{
    std::vector<bool> keep(spots.size(), true);
    if (!onePartyTaken)
    {
        return keep;
    }
    bool any = false;
    for (std::size_t i = 0; i < spots.size(); ++i)
    {
        keep[i] = std::hypot(spots[i].x - anchor.x, spots[i].z - anchor.z) >= kAnchorGuard;
        any     = any || keep[i];
    }
    if (!any)
    {
        std::fill(keep.begin(), keep.end(), true);
    }
    return keep;
}

} // namespace bots::camps
