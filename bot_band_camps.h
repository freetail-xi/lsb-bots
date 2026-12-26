// QUFIM_BAND_CAMPS / DELKFUTT_BAND_CAMPS (owner, Dec 21: "Qufim island ... should be viable", "Lower Delkfutt's Tower is
// also an area to use"). Two party rows at the end of kWikiCamps (bot_camps_wiki.h) for levels the Campsitarus rows of
// those two zones leave out: Qufim 27-29 (Acrophies 33-34), Lower Delkfutt 26-27 (Bogy 30-32). A Qufim 25 row (Gigas 29-30)
// was dropped (QUFIM25): a party wiped beside Acrophies, and no two Gigas regions are clear of monsters 7+ levels over it.
// Bands by the house rule (every target has spawn levels in a full party's VT..IT window; tests/camptable_test.cc).
// Off: the rows are hidden from every pick, stay check and spot build. No server types, so tests/band_camps_test.cc
// compiles with -I. only.
// DELKFUTT_TOUGH_26 (owner card, Dec 22: "Yes, level 26 only"): a third row, Lower Delkfutt 26-26, on the Gigas and
// Goblins of the tower (27-30). At 26 they check Tough, so this row alone is outside the VT..IT rule; its own switch.
#pragma once

#include "bot_camps_list.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <string_view>

namespace bots::bandcamps
{

inline constexpr uint16_t kQufim    = 126;
inline constexpr uint16_t kDelkfutt = 184;

enum class Group : uint8_t
{
    None, // every other row: nothing here applies
    Qufim,
    Delkfutt,
    DelkfuttTough, // DELKFUTT_TOUGH_26
};

// By zone and band, as camps::optionalRow. No other row of these zones starts at these levels (the test checks); the two
// Delkfutt rows differ in their top level.
inline constexpr auto groupOf(const camps::Camp& row) -> Group
{
    if (row.zone == kQufim && row.lo == 27)
    {
        return Group::Qufim;
    }
    if (row.zone == kDelkfutt && row.lo == 26)
    {
        return row.hi == 26 ? Group::DelkfuttTough : Group::Delkfutt;
    }
    return Group::None;
}

inline constexpr auto rowOn(const camps::Camp& row, const bool qufimOn, const bool delkfuttOn, const bool toughOn) -> bool
{
    switch (groupOf(row))
    {
        case Group::None: return true;
        case Group::Qufim: return qufimOn;
        case Group::Delkfutt: return delkfuttOn;
        case Group::DelkfuttTough: return toughOn;
    }
    return true;
}

// Bot parties on one row at once, walking there included. Delkfutt: one group of three Bogies on a 5 min respawn.
inline constexpr auto partyLimit(const Group group) -> int
{
    return group == Group::Delkfutt ? 1 : 2;
}

// A fresh pick leaves the row out: enough other parties hold it, or a real player is in the zone. chained: a head-out
// asking for its own camp again (it already holds its place) is kept.
inline constexpr auto pickRefused(const Group group, const int otherParties, const bool realPlayerThere, const bool chained) -> bool
{
    return group != Group::None && !chained && (realPlayerThere || otherParties >= partyLimit(group));
}

// DELKFUTT_TOUGH_26 is for bot-only parties: one with a real player never picks it (its own camp or a chained walk included).
inline constexpr auto playerPartyRefused(const Group group, const bool realPlayerInParty) -> bool
{
    return group == Group::DelkfuttTough && realPlayerInParty;
}

// The one level at which a full party may prefer Tough prey, on the DELKFUTT_TOUGH_26 row only: from kToughOver levels
// over its average (29-30 at 26; preywin::allowTough). Every other row and level keeps VT..IT.
inline constexpr int kToughLevel = 26;
inline constexpr int kToughOver  = 3;

inline constexpr auto toughAllowed(const Group group, const int level) -> bool
{
    return group == Group::DelkfuttTough && level == kToughLevel;
}

// On arrival: the party holds no built spot of the row, or parties that committed before it already fill the limit.
inline constexpr auto arrivalRefused(const Group group, const bool hasSpot, const int earlierParties) -> bool
{
    return group != Group::None && (!hasSpot || earlierParties >= partyLimit(group));
}

// Camps closer than this share mobs. A band row counts every other party in the zone, an older row only band parties.
inline constexpr float kSpacing = 40.0f;

inline constexpr auto spacingCounts(const bool mineIsBand, const bool otherIsBand) -> bool
{
    return mineIsBand || otherIsBand;
}

// Minutes a Delkfutt spot may stand empty before the party leaves: past the 5 min respawn (the Bogies; the Goblins and
// Gigas of the Tough row, three to five up at a spot).
inline constexpr int kDelkfuttDryMin = 6;

inline constexpr auto waitsRespawn(const Group group) -> bool
{
    return group == Group::Delkfutt || group == Group::DelkfuttTough;
}

// The spawns a camp spot of these rows may be built from (region centres, game coordinates, y grows downward).
// Qufim: not by Atkorkamuy (lv 73-74, aggressive, region c_158, middle -271, 34) nor in Qoofim's region (lv 47-48,
// n_270, middle -124, 365; it links with the pugils there).
// Delkfutt: only the three Bogies one floor up (region c_174, y -16). The others stand in the basement (y 23-24) or
// past a Delkfutt Key door (region w_30), or share a spawn slot with a Magic Pot (region s_232, y -32).
// DelkfuttTough: four regions (kToughRegions). No aggressive monster 7+ levels over 26 has its ground within 45 yalms of
// their middle, floors included, scripted ones too. Left out: n_184, nw_127, nw_71, n_53 (Akvan 94-95 or Orna 40,
// scripted), se_39 (Illusory Pot 45-50, scripted; Gigas 34-35), e_165 (over Tyrant 40-42 and Gigas 34-35), sw_16
// (Magic Urns 34-35), c_2, sw_237 and w_119 (an NM of 32 on the same ground), c_140 (passes, but its middle is 10 yalms
// off the walkable mesh, right above Epialtes' ground).
//
// The tower's floors are 16 yalms apart and mostly 500+ yalms from each other on foot, so this row's camps use their own
// floor only: prey more than kFloorLimit above or below the camp is neither pulled nor counted. From the region outlines:
// a spot's own ground is within 2.5 yalms of its middle, the nearest ground of another floor 13.1 (sw_107 to sw_237).
inline constexpr float kFloorLimit = 12.0f;

inline auto floorRefused(const Group group, const float campY, const float mobY) -> bool
{
    return group == Group::DelkfuttTough && std::fabs(mobY - campY) > kFloorLimit;
}

// Which spot of the row is nearest: a floor up or down costs far more on foot than its height. Other rows: straight line.
inline constexpr float kFloorWalk = 10.0f; // yalms of walk per yalm of height

inline auto spotAway(const Group group, const float straight, const float rise) -> float
{
    return group == Group::DelkfuttTough ? straight + kFloorWalk * std::fabs(rise) : straight;
}

// A pull on this row keeps clear of notorious monsters (Eurymedon, Epialtes: 32, aggressive, linking): the NM's distance
// (floors included) from the straight way between the target and the camp must be at least its detection and link ranges.
struct Point
{
    float x{};
    float y{};
    float z{};
};

inline auto wayAway(const Point& at, const Point& from, const Point& to) -> float
{
    const float dx  = to.x - from.x;
    const float dy  = to.y - from.y;
    const float dz  = to.z - from.z;
    const float len = dx * dx + dy * dy + dz * dz;
    const float t   = len <= 0.0f ? 0.0f : std::clamp(((at.x - from.x) * dx + (at.y - from.y) * dy + (at.z - from.z) * dz) / len, 0.0f, 1.0f);
    return std::hypot(at.x - from.x - t * dx, at.y - from.y - t * dy, at.z - from.z - t * dz);
}

inline auto nmRefuses(const float away, const float sight, const float sound, const float link) -> bool
{
    return away < std::max({ sight, sound, link });
}

// Which monsters a pull keeps clear of (nmRefuses). DelkfuttTough: notorious ones. Qufim (QUFIM_NM_GUARD): Trickster
// Kinetix (NM 35-36, aggressive, by two of the row's three spots) and the Light Elementals (35-36, light weather).
inline auto qufimDanger(const std::string_view name) -> bool
{
    return name == "Trickster_Kinetix" || name == "Light_Elemental";
}

inline auto pullKeepsClear(const Group group, const bool notorious, const std::string_view name) -> bool
{
    return (group == Group::DelkfuttTough && notorious) || (group == Group::Qufim && qufimDanger(name));
}

// QUFIM_NM_GUARD: a spot of the Qufim row is blocked while one of them is up this near to it (CAMP_DANGER's pull distance).
inline constexpr float kClearReach = 45.0f;

inline auto spotBlockedBy(const bool guardOn, const Group group, const std::string_view name, const float away) -> bool
{
    return guardOn && group == Group::Qufim && qufimDanger(name) && away <= kClearReach;
}

// A party camped on a blocked spot, between fights and rested. moved: it already left a spot for this in this stay.
// Another free spot of the row first; none free, but one that is not blocked (taken or empty): another camp; every spot
// blocked: it stays and pulls away from the monster.
// It goes only with nobody fighting or dead, no pull out or coming back, no mob on a member, and everyone rested.
inline constexpr auto guardMayMove(const bool busy, const bool pullOut, const bool mobOnMember, const bool rested) -> bool
{
    return !busy && !pullOut && !mobOnMember && rested;
}

enum class GuardStep : uint8_t
{
    Stay,
    NextSpot,
    PickAgain,
};

inline constexpr auto guardStep(const bool blockedHere, const bool moved, const bool freeSpot, const bool allBlocked) -> GuardStep
{
    if (!blockedHere || moved)
    {
        return GuardStep::Stay;
    }
    if (freeSpot)
    {
        return GuardStep::NextSpot;
    }
    return allBlocked ? GuardStep::Stay : GuardStep::PickAgain;
}

struct RegionMiddle
{
    float x{};
    float y{};
    float z{};
};

inline constexpr std::array<RegionMiddle, 4> kToughRegions{ {
    { 521.4f, 0.0f, -78.7f },   // s_33: Goblins, by the entrance
    { 378.1f, -15.6f, -46.6f }, // sw_107: Gigas, one floor up
    { 458.5f, -31.7f, 6.8f },   // c_200: both, two floors up
    { 410.1f, -31.8f, 51.8f },  // w_220: both, two floors up
} };

inline auto toughRegion(const float x, const float y, const float z) -> bool
{
    return std::ranges::any_of(kToughRegions, [&](const RegionMiddle& one)
                               { return std::hypot(x - one.x, z - one.z) < 2.0f && std::fabs(y - one.y) < 2.0f; });
}

inline auto spawnOk(const Group group, const float x, const float y, const float z) -> bool
{
    switch (group)
    {
        case Group::None: return true;
        case Group::Qufim: return std::hypot(x + 270.7f, z - 33.5f) >= 120.0f && std::hypot(x + 123.9f, z - 365.0f) >= 60.0f;
        case Group::Delkfutt: return y > -24.0f && y < -8.0f;
        case Group::DelkfuttTough: return toughRegion(x, y, z);
    }
    return true;
}

} // namespace bots::bandcamps
