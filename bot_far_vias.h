#pragma once

// FAR_VIAS. A far walk whose zone line has a row aims at one via, then the next, then the line.
// The cursor is latched for the hop and only moves forward. No server types: tests/farvias_test.cc
// compiles this header alone.

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <string>
#include <string_view>

namespace bots
{

struct FarViaPoint
{
    float x{};
    float y{};
    float z{};
};

// zone 119, from the navmesh the route was built on. A via outside this box is a bad row.
inline constexpr float kFarViaMeriphMinX = -578.25f;
inline constexpr float kFarViaMeriphMaxX = 896.25f;
inline constexpr float kFarViaMeriphMinY = -108.40f;
inline constexpr float kFarViaMeriphMaxY = 39.80f;
inline constexpr float kFarViaMeriphMinZ = -720.00f;
inline constexpr float kFarViaMeriphMaxZ = 719.50f;

// zone 110, the same way.
inline constexpr std::uint16_t kFarViaRolanberry = 110;
inline constexpr float         kFarViaRolanMinX  = -799.50f;
inline constexpr float         kFarViaRolanMaxX  = 650.50f;
inline constexpr float         kFarViaRolanMinY  = -73.92f;
inline constexpr float         kFarViaRolanMaxY  = 46.88f;
inline constexpr float         kFarViaRolanMinZ  = -999.57f;
inline constexpr float         kFarViaRolanMaxZ  = 970.43f;

// zone 104, the same way.
inline constexpr std::uint16_t kFarViaJugner     = 104;
inline constexpr float         kFarViaJugnerMinX = -799.50f;
inline constexpr float         kFarViaJugnerMaxX = 760.00f;
inline constexpr float         kFarViaJugnerMinY = -83.81f;
inline constexpr float         kFarViaJugnerMaxY = 18.99f;
inline constexpr float         kFarViaJugnerMinZ = -760.00f;
inline constexpr float         kFarViaJugnerMaxZ = 719.50f;

// zone 2, the same way.
inline constexpr std::uint16_t kFarViaCarpenters     = 2;
inline constexpr float         kFarViaCarpentersMinX = -519.50f;
inline constexpr float         kFarViaCarpentersMaxX = 560.00f;
inline constexpr float         kFarViaCarpentersMinY = -55.85f;
inline constexpr float         kFarViaCarpentersMaxY = 13.55f;
inline constexpr float         kFarViaCarpentersMinZ = -840.00f;
inline constexpr float         kFarViaCarpentersMaxZ = 879.50f;

// FAR_VIAS selection rule. tools/mesh-profile.py --simulate-vias uses these numbers.
//   kFarViaPass        15   yalms: inside this the via is reached, and it is passed
//   kFarViaCross       60   yalms: crossed-it also requires the bot this close to the segment via[k] -> via[k+1]
//   kFarViaJoin        200  yalms: a first pick farther than this from the via it would join keeps today's zone line
//   kFarViaPartialRun  2    partial-final plans on one via, then that via is skipped
//   kFarViaSkipRun     2    skipped vias in a row, then steering ends for this hop
//   kFarViaAimSlack    2    more than (via count + this) aim changes ends steering for this hop
// A via is passed only by standing within kFarViaPass, or by a positive dot
// (bot - via[k]) · (via[k+1] - via[k]) while within kFarViaCross of that segment.
// The cursor moves only forward, and only by one via. The first pick of a hop is the
// nearest via whose straight line does not cross the row's barrier, or the next via
// when that one is already crossed. A bot already past the last via along the road
// aims at the zone line. A partial-final plan to today's line joins once with the
// same pick, with no distance cap, and that join starts a fresh chain.
// A line can have several rows, one per road (Jugner z2w2). The first pick takes the row whose entrance the bot stands
// at, else the row with the nearest open via, and the hop keeps that row.
// A row with a goal (Rolanberry, Jugner, Carpenters' Landing) also keeps today's line at the first pick when the bot and the
// zone line are on the same side of the barrier. The late join stays open for it.
inline constexpr float kFarViaPass       = 15.0f;
inline constexpr float kFarViaCross      = 60.0f;
inline constexpr float kFarViaJoin       = 200.0f;
inline constexpr float kFarViaEntry      = 30.0f;  // a start this close to a row's proven entrance joins past kFarViaJoin
inline constexpr float kFarViaOnMesh     = 5.0f; // a snap farther than this is not the table point
inline constexpr int   kFarViaPartialRun = 2;
inline constexpr int   kFarViaSkipRun    = 2;
inline constexpr int   kFarViaAimSlack   = 2;
inline constexpr int   kFarViaMaxCount   = 32;

static_assert(kFarViaPass == 15.0f);
static_assert(kFarViaCross == 60.0f);
static_assert(kFarViaJoin == 200.0f);
static_assert(kFarViaPartialRun == 2);
static_assert(kFarViaSkipRun == 2);
static_assert(kFarViaAimSlack == 2);

// Meriphataud Mountains, Tahrongi entry to the Sauromugue line (z3b2). East of the canyon hole.
inline constexpr FarViaPoint kFarViaMeriphNorth[] = {
    { -194.82f, -16.56f, -519.45f },
    { -208.12f, 2.17f, -379.04f },
    { -259.40f, -2.78f, -269.31f },
    { -294.50f, 4.66f, -179.75f },
    { -194.50f, 7.88f, -78.67f },
    { -166.83f, 9.14f, 30.30f },
    { -68.05f, -8.30f, 114.03f },
    { -3.58f, -17.00f, 208.13f },
    { 36.05f, -16.05f, 327.40f },
    { -67.42f, -8.15f, 364.18f },
    { -187.08f, 0.26f, 323.17f },
    { -290.88f, 16.74f, 394.78f },
    { -394.05f, 15.51f, 476.40f },
    { -441.50f, 23.74f, 595.42f },
};

// The same road, Sauromugue line back to the Tahrongi entry (z3b0).
inline constexpr FarViaPoint kFarViaMeriphSouth[] = {
    { -419.25f, 25.13f, 555.71f },
    { -360.60f, 7.61f, 439.47f },
    { -266.92f, 3.55f, 348.17f },
    { -140.67f, -2.58f, 339.17f },
    { -14.88f, -7.88f, 360.25f },
    { 38.75f, -23.48f, 263.40f },
    { -28.35f, -14.50f, 156.00f },
    { -133.68f, -8.27f, 75.11f },
    { -163.41f, 8.35f, -19.81f },
    { -244.53f, 7.45f, -119.63f },
    { -306.26f, 0.99f, -218.49f },
    { -222.69f, 0.36f, -329.10f },
    { -207.97f, -6.01f, -431.57f },
    { -161.23f, -24.30f, -561.27f },
};

// The canyon, west bank to the east road. A straight line that crosses this segment is the hole.
// The west end is the bank: -420 put the rim crossing inside the segment, and the late join at
// (-438.8, 190.4) left via 12 for via 13.
inline constexpr FarViaPoint kFarViaMeriphBarrier[] = {
    { -418.0f, 0.0f, 218.0f },
    { -20.0f, 0.0f, 218.0f },
};

// Rolanberry Fields. The road runs west of the central high ground. Links lead up onto that ground and off it again (from
// its east pocket too, 1805 yalms to z320), but the server's 2048-node search does not find them and stops there. From
// tools/mesh-profile.py --vias on the server navmesh. Pashhow entry to the Lower Jeuno line (z326).
inline constexpr FarViaPoint kFarViaRolanJeuno[] = {
    { -39.48f, 0.12f, -851.05f },
    { -40.56f, -8.70f, -722.37f },
    { -45.20f, -0.25f, -600.91f },
    { -41.10f, -0.29f, -475.05f },
    { -53.60f, -2.10f, -362.67f },
    { -127.33f, 0.76f, -243.28f },
    { -159.96f, -0.21f, -120.53f },
    { -243.43f, -0.32f, -43.00f },
    { -281.19f, -0.32f, 75.49f },
    { -248.54f, 7.83f, 166.01f },
    { -125.13f, 7.87f, 201.20f },
    { -52.56f, 13.48f, 306.14f },
    { 65.87f, 16.41f, 359.93f },
    { 160.33f, 23.78f, 445.43f },
    { 239.75f, 24.66f, 540.18f },
};

// Pashhow entry to the Sauromugue line (z324). The first 13 are the z326 road.
inline constexpr FarViaPoint kFarViaRolanSauro[] = {
    { -39.48f, 0.12f, -851.05f },
    { -40.56f, -8.70f, -722.37f },
    { -45.20f, -0.25f, -600.91f },
    { -41.10f, -0.29f, -475.05f },
    { -53.60f, -2.10f, -362.67f },
    { -127.33f, 0.76f, -243.28f },
    { -159.96f, -0.21f, -120.53f },
    { -243.43f, -0.32f, -43.00f },
    { -281.19f, -0.32f, 75.49f },
    { -248.54f, 7.83f, 166.01f },
    { -125.13f, 7.87f, 201.20f },
    { -52.56f, 13.48f, 306.14f },
    { 65.87f, 16.41f, 359.93f },
    { 176.00f, 26.98f, 410.93f },
    { 290.44f, 24.03f, 441.25f },
};

// Lower Jeuno entry to the Pashhow line (z320).
inline constexpr FarViaPoint kFarViaRolanPashhow[] = {
    { 223.84f, 23.37f, 527.58f },
    { 159.19f, 23.73f, 445.36f },
    { 63.72f, 16.53f, 358.80f },
    { -34.38f, 16.44f, 325.94f },
    { -121.03f, 8.17f, 227.46f },
    { -217.66f, 8.34f, 198.02f },
    { -282.38f, -0.26f, 82.71f },
    { -253.01f, 0.24f, -38.19f },
    { -183.58f, 0.43f, -115.07f },
    { -128.54f, 0.11f, -217.20f },
    { -48.00f, 0.08f, -325.07f },
    { -53.60f, -1.26f, -447.47f },
    { -36.98f, 3.07f, -575.70f },
    { -37.25f, -7.69f, -694.29f },
    { -36.03f, 0.20f, -789.76f },
    { -90.50f, -2.32f, -892.74f },
};

// The high ground, west to east. Both ends are samples of --profile -200 5 400 5, inside its run without
// navmesh. The road passes west of it (x -281 to -243) and the east loop east of it (x 468). The dead end the
// z326 and z324 walks climb into (64.0, -1.4) is south of it, the z320 one (162.8, 10.1) north of it.
inline constexpr FarViaPoint kFarViaRolanBarrier[] = {
    { -160.0f, 0.0f, 5.0f },
    { 320.0f, 0.0f, 5.0f },
};

// The zone lines, for the one-side test.
inline constexpr FarViaPoint kFarViaRolanGoalJeuno{ 340.1f, 17.4f, 613.4f };
inline constexpr FarViaPoint kFarViaRolanGoalSauro{ 376.9f, 16.4f, 480.0f };
inline constexpr FarViaPoint kFarViaRolanGoalPashhow{ -124.2f, -7.6f, -920.1f };

// The Batallia Downs landing. Its way to via 2 toward Pashhow was routed on the server navmesh: 297.8 yalms, clear of
// both dead ends. The Crawlers' Nest landings are not proven, so they have no entry here.
inline constexpr FarViaPoint kFarViaRolanEntryBatallia{ -39.2f, 21.2f, 635.3f };

// Jugner Forest. The straight way to the Batallia line (z2w2) runs over raised ground that ends in cliffs: links lead up
// onto it, and the server's search stops there. The road passes west of it. From tools/mesh-profile.py --vias with heights on the server navmesh. Three roads lead to z2w2.
// Carpenters' Landing (z020) entry to z2w2.
inline constexpr FarViaPoint kFarViaJugnerFromCarpenters[] = {
    { 319.06f, 0.65f, 143.88f },
    { 292.16f, -1.21f, 269.15f },
    { 272.36f, -4.89f, 330.48f },
    { 373.99f, -3.85f, 415.18f },
    { 455.00f, -1.33f, 510.40f },
    { 577.62f, -4.24f, 563.74f },
};

// La Theine entry to z2w2.
inline constexpr FarViaPoint kFarViaJugnerFromLaTheine[] = {
    { -469.69f, 0.16f, -403.33f },
    { -381.75f, -0.78f, -306.70f },
    { -321.17f, -0.04f, -205.46f },
    { -288.50f, -2.28f, -79.15f },
    { -272.90f, -1.08f, 52.20f },
    { -150.12f, 0.04f, 78.82f },
    { -32.13f, -0.81f, 117.75f },
    { 30.66f, -2.36f, 208.56f },
    { 97.09f, -2.58f, 304.22f },
    { 204.22f, 0.39f, 382.36f },
    { 319.04f, -0.16f, 432.21f },
    { 414.42f, 6.01f, 471.65f },
    { 512.49f, 0.82f, 546.51f },
};

// Davoi entry to z2w2.
inline constexpr FarViaPoint kFarViaJugnerFromDavoi[] = {
    { -188.30f, -7.78f, -482.50f },
    { -108.03f, 0.12f, -378.14f },
    { -6.18f, -0.01f, -293.60f },
    { 48.10f, -0.51f, -186.17f },
    { 114.30f, -0.21f, -118.70f },
    { 170.03f, 1.98f, 4.55f },
    { 255.50f, -2.01f, 89.38f },
    { 264.67f, 5.63f, 207.19f },
    { 276.77f, -4.66f, 334.74f },
    { 375.55f, -3.57f, 421.60f },
    { 476.15f, -1.85f, 512.33f },
};

// Batallia entry back to the Carpenters' Landing line (z2w8).
inline constexpr FarViaPoint kFarViaJugnerToCarpenters[] = {
    { 476.15f, -1.85f, 512.33f },
    { 375.55f, -3.57f, 421.60f },
    { 297.40f, -2.99f, 340.50f },
    { 288.24f, -1.36f, 223.03f },
    { 302.94f, 1.47f, 111.89f },
};

// Batallia entry back to the La Theine line (z2w0).
inline constexpr FarViaPoint kFarViaJugnerToLaTheine[] = {
    { 463.27f, 0.48f, 517.78f },
    { 363.16f, 1.29f, 464.76f },
    { 275.92f, -0.28f, 395.94f },
    { 137.97f, 0.20f, 365.29f },
    { 70.21f, -0.62f, 257.13f },
    { 71.62f, 2.71f, 225.54f },
    { -12.48f, -1.23f, 145.07f },
    { -124.96f, -0.07f, 82.14f },
    { -258.71f, -3.44f, 66.77f },
    { -289.92f, -0.91f, -50.46f },
    { -319.85f, 0.37f, -184.17f },
    { -375.33f, -0.40f, -296.82f },
    { -447.30f, -0.07f, -398.00f },
};

// North of the raised ground, from samples of --profile 300 360 700 360. The road passes the west end (x 310 there). The
// east end is past the last floor. The cliff itself is south of this line for part of the way: see kFarViaJugnerValley.
inline constexpr FarViaPoint kFarViaJugnerBarrier[] = {
    { 335.0f, 0.0f, 360.0f },
    { 700.0f, 0.0f, 360.0f },
};

// The flat valley between the cliff and the line above. Its routes to z2w2 on the server navmesh go north, by (451, 400), so a
// start here counts as north.
// The high z edge is the barrier.
inline constexpr FarViaPoint kFarViaJugnerValley[] = {
    { 385.0f, 0.0f, 336.0f },
    { 570.0f, 0.0f, 360.0f },
};

inline constexpr FarViaPoint kFarViaJugnerGoalBatallia{ 591.936f, -15.294f, 560.095f };
inline constexpr FarViaPoint kFarViaJugnerGoalCarpenters{ 344.389f, -6.769f, 8.197f };
inline constexpr FarViaPoint kFarViaJugnerGoalLaTheine{ -599.998f, -16.683f, -440.077f };

inline constexpr FarViaPoint kFarViaJugnerEntryCarpenters{ 341.844f, -5.005f, 15.117f };

// The piece of navmesh the King Ranperre's Tomb landing stands on (its --island box). Only links join it to the roads here
// (1105 yalms to z2w2), and bots walk out by them today, so a hop that starts on it is left alone.
inline constexpr FarViaPoint kFarViaJugnerTombLanding[] = {
    { -345.5f, -7.01f, 383.5f },
    { -135.0f, 6.79f, 510.0f },
};

// Carpenters' Landing, Northern San d'Oria entry to the southern Jugner line (z020). The zone is many ground pieces joined
// by links, and today's walk ends on the ledge over the line. From tools/mesh-profile.py --any-piece --leg 250 --ratio 2 --vias.
inline constexpr FarViaPoint kFarViaCarpentersJugner[] = {
    { -419.40f, -10.14f, 536.00f },
    { -269.69f, 12.65f, 623.63f },
    { -134.52f, 6.14f, 496.46f },
    { -47.05f, -6.05f, 280.33f },
    { 46.70f, -4.89f, 81.58f },
    { 158.57f, 11.22f, -106.96f },
    { 282.50f, 12.21f, -309.06f },
    { 245.00f, -5.60f, -398.45f },
    { 145.00f, -30.40f, -460.25f },
    { 137.83f, -10.14f, -617.42f },
    { 19.92f, -6.51f, -800.17f },
};

// The cliff between that ledge and the line, from samples of --profile -80 -722 80 -722: no floor from the west end to x 50.
// The road comes down at x 59.
inline constexpr FarViaPoint kFarViaCarpentersBarrier[] = {
    { -80.0f, 0.0f, -722.0f },
    { 50.0f, 0.0f, -722.0f },
};

inline constexpr FarViaPoint kFarViaCarpentersGoalJugner{ 0.786f, -10.312f, -819.851f };

struct FarViaRow
{
    std::uint16_t      zone{};
    const char*        zoneName{};
    const char*        line{};
    const char*        direction{};
    const FarViaPoint* points{};
    int                count{};
    const FarViaPoint* barrier{};
    int                barrierCount{};
    const FarViaPoint* goal{}; // the zone line. Set: a trip that stays on one side of the barrier is not steered
    const FarViaPoint* entry{}; // an entrance whose way to the road is proven: no kFarViaJoin there, and this row wins
    const FarViaPoint* beyond{}; // two corners, low and high x/z, high z on the barrier: a start inside counts as past it
    const FarViaPoint* leave{}; // two corners, low and high x/z: a hop that starts inside is never steered
};

inline constexpr FarViaRow kFarViaRows[] = {
    { 119, "Meriphataud Mountains", "z3b2", "north", kFarViaMeriphNorth, 14, kFarViaMeriphBarrier, 2 },
    { 119, "Meriphataud Mountains", "z3b0", "south", kFarViaMeriphSouth, 14, kFarViaMeriphBarrier, 2 },
    { 110, "Rolanberry Fields", "z326", "jeuno", kFarViaRolanJeuno, 15, kFarViaRolanBarrier, 2, &kFarViaRolanGoalJeuno },
    { 110, "Rolanberry Fields", "z324", "sauromugue", kFarViaRolanSauro, 15, kFarViaRolanBarrier, 2, &kFarViaRolanGoalSauro },
    { 110, "Rolanberry Fields", "z320", "pashhow", kFarViaRolanPashhow, 16, kFarViaRolanBarrier, 2, &kFarViaRolanGoalPashhow, &kFarViaRolanEntryBatallia },
    { 104, "Jugner Forest", "z2w2", "batallia", kFarViaJugnerFromCarpenters, 6, kFarViaJugnerBarrier, 2, &kFarViaJugnerGoalBatallia, &kFarViaJugnerEntryCarpenters, kFarViaJugnerValley, kFarViaJugnerTombLanding },
    { 104, "Jugner Forest", "z2w2", "batallia", kFarViaJugnerFromLaTheine, 13, kFarViaJugnerBarrier, 2, &kFarViaJugnerGoalBatallia, nullptr, kFarViaJugnerValley, kFarViaJugnerTombLanding },
    { 104, "Jugner Forest", "z2w2", "batallia", kFarViaJugnerFromDavoi, 11, kFarViaJugnerBarrier, 2, &kFarViaJugnerGoalBatallia, nullptr, kFarViaJugnerValley, kFarViaJugnerTombLanding },
    { 104, "Jugner Forest", "z2w8", "carpenters", kFarViaJugnerToCarpenters, 5, kFarViaJugnerBarrier, 2, &kFarViaJugnerGoalCarpenters, nullptr, kFarViaJugnerValley, kFarViaJugnerTombLanding },
    { 104, "Jugner Forest", "z2w0", "latheine", kFarViaJugnerToLaTheine, 13, kFarViaJugnerBarrier, 2, &kFarViaJugnerGoalLaTheine, nullptr, kFarViaJugnerValley, kFarViaJugnerTombLanding },
    { 2, "Carpenters Landing", "z020", "jugner", kFarViaCarpentersJugner, 11, kFarViaCarpentersBarrier, 2, &kFarViaCarpentersGoalJugner },
};

static_assert(sizeof(kFarViaMeriphNorth) / sizeof(kFarViaMeriphNorth[0]) == 14);
static_assert(sizeof(kFarViaMeriphSouth) / sizeof(kFarViaMeriphSouth[0]) == 14);
static_assert(kFarViaRows[0].count == 14);
static_assert(kFarViaRows[1].count == 14);
static_assert(kFarViaRows[0].count <= kFarViaMaxCount);
static_assert(kFarViaRows[1].count <= kFarViaMaxCount);
static_assert(sizeof(kFarViaMeriphBarrier) / sizeof(kFarViaMeriphBarrier[0]) == 2);
static_assert(kFarViaRows[0].barrierCount == 2);
static_assert(kFarViaRows[1].barrierCount == 2);
static_assert(kFarViaRows[0].barrier == kFarViaMeriphBarrier);
static_assert(kFarViaRows[1].barrier == kFarViaMeriphBarrier);
static_assert(sizeof(kFarViaRolanJeuno) / sizeof(kFarViaRolanJeuno[0]) == 15);
static_assert(sizeof(kFarViaRolanSauro) / sizeof(kFarViaRolanSauro[0]) == 15);
static_assert(sizeof(kFarViaRolanPashhow) / sizeof(kFarViaRolanPashhow[0]) == 16);
static_assert(sizeof(kFarViaJugnerFromCarpenters) / sizeof(kFarViaJugnerFromCarpenters[0]) == 6);
static_assert(sizeof(kFarViaJugnerFromLaTheine) / sizeof(kFarViaJugnerFromLaTheine[0]) == 13);
static_assert(sizeof(kFarViaJugnerFromDavoi) / sizeof(kFarViaJugnerFromDavoi[0]) == 11);
static_assert(sizeof(kFarViaJugnerToCarpenters) / sizeof(kFarViaJugnerToCarpenters[0]) == 5);
static_assert(sizeof(kFarViaJugnerToLaTheine) / sizeof(kFarViaJugnerToLaTheine[0]) == 13);
static_assert(sizeof(kFarViaCarpentersJugner) / sizeof(kFarViaCarpentersJugner[0]) == 11);
static_assert(sizeof(kFarViaRolanBarrier) / sizeof(kFarViaRolanBarrier[0]) == 2);

enum class FarViaAim : std::uint8_t
{
    Today = 0, // no row, switch off, or two skips: the zone line, unchanged
    Via,
    Line, // the row's vias are behind the bot: aim at the zone line, still on the row
};

// cursor is the via this hop is walking. It never goes down. -1 until the hop joins.
// count means the vias are behind the bot and the aim is the zone line.
// aim is the via the committed plan walks. -1: that plan is not a via.
struct FarViaRun
{
    const FarViaRow* row{}; // the road this hop joined, or nullptr before the first pick
    int           cursor{ -1 };
    int           aim{ -1 };
    int           skips{};
    int           partials{};
    int           aims{};
    std::uint32_t seen{};
    std::uint32_t skipped{};
    bool          joined{};
    bool          deferred{}; // today's line: the nearest via was over kFarViaJoin, or a one-side trip
    bool          lateUsed{};
    bool          fallen{};
};

struct FarViaChoice
{
    FarViaAim     aim{ FarViaAim::Today };
    int           index{ -1 };
    int           count{};
    float         x{};
    float         y{};
    float         z{};
    bool          steering{}; // a row is in use: the road-bridge for this zone stays out of it
    std::uint32_t seen{};
};

inline auto farViaFlat(const float ax, const float az, const float bx, const float bz) -> float
{
    const float dx = ax - bx;
    const float dz = az - bz;
    return std::sqrt(dx * dx + dz * dz);
}

inline auto farViaRow(const std::uint16_t zone, const std::string_view line) -> const FarViaRow*
{
    for (const auto& row : kFarViaRows)
    {
        if (row.zone == zone && row.line != nullptr && line == row.line)
        {
            return &row;
        }
    }
    return nullptr;
}

// The Rolanberry, Jugner and Carpenters' Landing rows have their own switches (FAR_VIAS_ROLANBERRY, FAR_VIAS_JUGNER,
// FAR_VIAS_CARPENTERS). Every other row needs FAR_VIAS alone.
inline constexpr auto farViaZoneOn(const std::uint16_t zone, const bool viasOn, const bool rolanberryOn, const bool jugnerOn, const bool carpentersOn) -> bool
{
    return viasOn && (zone != kFarViaRolanberry || rolanberryOn) && (zone != kFarViaJugner || jugnerOn) && (zone != kFarViaCarpenters || carpentersOn);
}

inline constexpr auto farViaInsideCarpenters(const FarViaPoint& point) -> bool
{
    return point.x > kFarViaCarpentersMinX && point.x < kFarViaCarpentersMaxX && point.y > kFarViaCarpentersMinY && point.y < kFarViaCarpentersMaxY &&
           point.z > kFarViaCarpentersMinZ && point.z < kFarViaCarpentersMaxZ;
}

inline constexpr auto farViaInsideJugner(const FarViaPoint& point) -> bool
{
    return point.x > kFarViaJugnerMinX && point.x < kFarViaJugnerMaxX && point.y > kFarViaJugnerMinY && point.y < kFarViaJugnerMaxY &&
           point.z > kFarViaJugnerMinZ && point.z < kFarViaJugnerMaxZ;
}

inline constexpr auto farViaInsideRolan(const FarViaPoint& point) -> bool
{
    return point.x > kFarViaRolanMinX && point.x < kFarViaRolanMaxX && point.y > kFarViaRolanMinY && point.y < kFarViaRolanMaxY &&
           point.z > kFarViaRolanMinZ && point.z < kFarViaRolanMaxZ;
}

inline constexpr auto farViaInside(const FarViaPoint& point) -> bool
{
    return point.x > kFarViaMeriphMinX && point.x < kFarViaMeriphMaxX && point.y > kFarViaMeriphMinY && point.y < kFarViaMeriphMaxY &&
           point.z > kFarViaMeriphMinZ && point.z < kFarViaMeriphMaxZ;
}

// The chain and the plan cap restart only on a forward pass, not on a skip or any other aim change.
inline constexpr auto farViaRestarts(const bool forwardPass) -> bool
{
    return forwardPass;
}

// A drop that keeps the chain (the retry after a partial final, or a skip) judges the next plan
// from the link's end. The bar it replaces was measured to the previous aim. restart is a late
// join, or a forward pass: the line plan's counts do not carry over.
inline auto farHopDrop(int& plans, int& links, float& chainEnd, float& bar, const bool restart) -> void
{
    if (!restart)
    {
        if (links > 0)
        {
            bar = chainEnd;
        }
        return;
    }
    plans    = 0;
    links    = 0;
    chainEnd = 0.0f;
    bar      = 0.0f;
}

// True when an in-flight plan aims somewhere other than the choice, so it is dropped and not walked.
inline constexpr auto farViaDropPending(const bool inFlight, const bool pendingVia, const int pendingIndex, const bool choiceVia, const int choiceIndex) -> bool
{
    if (!inFlight)
    {
        return false;
    }
    if (pendingVia != choiceVia)
    {
        return true;
    }
    if (!pendingVia)
    {
        return false;
    }
    return pendingIndex != choiceIndex;
}

inline auto farViaSegmentDist(const float px, const float pz, const float ax, const float az, const float bx, const float bz) -> float
{
    const float abx = bx - ax;
    const float abz = bz - az;
    const float ab2 = abx * abx + abz * abz;
    if (!(ab2 > 0.0f))
    {
        return farViaFlat(px, pz, ax, az);
    }
    auto t = ((px - ax) * abx + (pz - az) * abz) / ab2;
    if (t < 0.0f)
    {
        t = 0.0f;
    }
    else if (t > 1.0f)
    {
        t = 1.0f;
    }
    return farViaFlat(px, pz, ax + abx * t, az + abz * t);
}

// On the far side of via[index] along the segment to the next via, and within kFarViaCross of that segment.
// The last via has no next segment.
inline auto farViaCrossed(const FarViaRow& row, const int index, const float x, const float z) -> bool
{
    if (row.points == nullptr || index < 0 || index + 1 >= row.count)
    {
        return false;
    }
    const auto& here = row.points[index];
    const auto& next = row.points[index + 1];
    const float bx   = x - here.x;
    const float bz   = z - here.z;
    const float vx   = next.x - here.x;
    const float vz   = next.z - here.z;
    if (bx * vx + bz * vz <= 0.0f)
    {
        return false;
    }
    return farViaSegmentDist(x, z, here.x, here.z, next.x, next.z) <= kFarViaCross;
}

inline auto farViaWithin(const FarViaRow& row, const int index, const float x, const float z) -> bool
{
    if (row.points == nullptr || index < 0 || index >= row.count)
    {
        return false;
    }
    return farViaFlat(x, z, row.points[index].x, row.points[index].z) <= kFarViaPass;
}

struct FarViaNear
{
    int   index{ -1 };
    float dist{};
};

inline auto farViaNearest(const FarViaRow& row, const float x, const float z) -> FarViaNear
{
    FarViaNear best;
    if (row.points == nullptr || row.count <= 0)
    {
        return best;
    }
    auto limit = row.count;
    if (limit > kFarViaMaxCount)
    {
        limit = kFarViaMaxCount;
    }
    best.index      = 0;
    best.dist       = farViaFlat(x, z, row.points[0].x, row.points[0].z);
    for (int index = 1; index < limit; ++index)
    {
        const float dist = farViaFlat(x, z, row.points[index].x, row.points[index].z);
        if (dist < best.dist)
        {
            best.dist  = dist;
            best.index = index;
        }
    }
    return best;
}

enum class FarViaJoinKind : std::uint8_t
{
    Defer = 0, // farther than kFarViaJoin: today's zone line, late join still open
    At,
    Line, // past the last via: the aim is the zone line, not a walk back to it
};

struct FarViaJoin
{
    FarViaJoinKind kind{ FarViaJoinKind::Defer };
    int            index{ -1 };
    int            count{};
    float          dist{};
};

inline auto farViaOrient(const float ax, const float az, const float bx, const float bz, const float cx, const float cz) -> float
{
    return (bx - ax) * (cz - az) - (bz - az) * (cx - ax);
}

// Proper crossing. Touching an endpoint does not count, so a line that clips the bank stays open.
inline auto farViaSegmentsCross(const float ax, const float az, const float bx, const float bz, const float cx, const float cz, const float dx,
                                const float dz) -> bool
{
    const float o1 = farViaOrient(ax, az, bx, bz, cx, cz);
    const float o2 = farViaOrient(ax, az, bx, bz, dx, dz);
    const float o3 = farViaOrient(cx, cz, dx, dz, ax, az);
    const float o4 = farViaOrient(cx, cz, dx, dz, bx, bz);
    const bool  ab = (o1 > 0.0f && o2 < 0.0f) || (o1 < 0.0f && o2 > 0.0f);
    const bool  cd = (o3 > 0.0f && o4 < 0.0f) || (o3 < 0.0f && o4 > 0.0f);
    return ab && cd;
}

// The z a start is judged at against the barrier: just past it for a start in the row's `beyond` box.
inline auto farViaSideZ(const FarViaRow& row, const float x, const float z) -> float
{
    if (row.beyond != nullptr && x >= row.beyond[0].x && x <= row.beyond[1].x && z >= row.beyond[0].z && z <= row.beyond[1].z)
    {
        return row.beyond[1].z + 1.0f;
    }
    return z;
}

inline auto farViaBlocked(const FarViaRow& row, const float x, const float z, const float vx, const float vz) -> bool
{
    if (row.barrier == nullptr || row.barrierCount < 2)
    {
        return false;
    }
    return farViaSegmentsCross(x, farViaSideZ(row, x, z), vx, vz, row.barrier[0].x, row.barrier[0].z, row.barrier[1].x, row.barrier[1].z);
}

// The bot and the row's zone line are on the same side of the barrier, so this trip does not go round it.
inline auto farViaOneSide(const FarViaRow& row, const float x, const float z) -> bool
{
    if (row.goal == nullptr || row.barrier == nullptr || row.barrierCount < 2)
    {
        return false;
    }
    const auto& west = row.barrier[0];
    const auto& east = row.barrier[1];
    const float bot  = farViaOrient(west.x, west.z, east.x, east.z, x, farViaSideZ(row, x, z));
    const float goal = farViaOrient(west.x, west.z, east.x, east.z, row.goal->x, row.goal->z);
    return (bot > 0.0f && goal > 0.0f) || (bot < 0.0f && goal < 0.0f);
}

// The bot starts at the row's proven entrance, so the first pick has no distance cap.
inline auto farViaAtEntry(const FarViaRow& row, const float x, const float z) -> bool
{
    return row.entry != nullptr && farViaFlat(x, z, row.entry->x, row.entry->z) <= kFarViaEntry;
}

// The hop starts on ground this row must leave alone.
inline auto farViaLeaves(const FarViaRow& row, const float x, const float z) -> bool
{
    return row.leave != nullptr && x >= row.leave[0].x && x <= row.leave[1].x && z >= row.leave[0].z && z <= row.leave[1].z;
}

// A stand snapped from across the zone sends the bot straight at the line, past the via walk. A row with a goal
// (Rolanberry, Jugner) puts that stand off until the bot is near, when the trip has to go round the barrier.
inline auto farViaBeforeStand(const FarViaRow* row, const float x, const float z, const float flatToLine, const float farYalms) -> bool
{
    return row != nullptr && row->goal != nullptr && flatToLine > farYalms && !farViaLeaves(*row, x, z) && !farViaOneSide(*row, x, z);
}

// On the far side of the last via, along the segment that arrives there. The last via has no next segment.
inline auto farViaPastLast(const FarViaRow& row, const float x, const float z) -> bool
{
    if (row.points == nullptr || row.count < 2)
    {
        return false;
    }
    const auto& prev = row.points[row.count - 2];
    const auto& last = row.points[row.count - 1];
    const float bx   = x - last.x;
    const float bz   = z - last.z;
    const float vx   = last.x - prev.x;
    const float vz   = last.z - prev.z;
    return bx * vx + bz * vz > 0.0f;
}

// The first pick of a hop. ignoreLimit is the late join: the same via, whatever its distance.
// The via is the nearest one whose straight line does not cross the barrier.
inline auto farViaJoinPick(const FarViaRow& row, const float x, const float z, const bool ignoreLimit) -> FarViaJoin
{
    FarViaJoin out;
    out.count = row.count;
    if (row.points == nullptr || row.count <= 0)
    {
        return out;
    }
    auto limit = row.count;
    if (limit > kFarViaMaxCount)
    {
        limit = kFarViaMaxCount;
    }
    int   best     = -1;
    float bestDist = 0.0f;
    for (int index = 0; index < limit; ++index)
    {
        const float dist = farViaFlat(x, z, row.points[index].x, row.points[index].z);
        if (farViaBlocked(row, x, z, row.points[index].x, row.points[index].z))
        {
            continue;
        }
        if (best < 0 || dist < bestDist)
        {
            best     = index;
            bestDist = dist;
        }
    }
    if (best < 0)
    {
        out.dist = farViaNearest(row, x, z).dist;
        return out;
    }
    out.dist = bestDist;
    if (!ignoreLimit && bestDist > kFarViaJoin)
    {
        out.kind = FarViaJoinKind::Defer;
        return out;
    }
    out.kind  = FarViaJoinKind::At;
    out.index = best;
    if (farViaCrossed(row, best, x, z))
    {
        out.index = best + 1;
    }
    if (out.index == row.count - 1 && farViaPastLast(row, x, z))
    {
        out.kind  = FarViaJoinKind::Line;
        out.index = row.count;
    }
    return out;
}

// The row a first pick (or the late join) from here uses: the one whose entrance this is, else the one with the nearest
// via not behind the barrier. One row for the line: that row.
inline auto farViaChooseRow(const std::uint16_t zone, const std::string_view line, const float x, const float z) -> const FarViaRow*
{
    const FarViaRow* best     = nullptr;
    float            bestDist = 0.0f;
    bool             bestOpen = false;
    for (const auto& row : kFarViaRows)
    {
        if (row.zone != zone || row.line == nullptr || line != row.line)
        {
            continue;
        }
        if (farViaAtEntry(row, x, z))
        {
            return &row;
        }
        const auto pick = farViaJoinPick(row, x, z, true);
        const bool open = pick.kind != FarViaJoinKind::Defer;
        if (best == nullptr || (open && !bestOpen) || (open == bestOpen && pick.dist < bestDist))
        {
            best     = &row;
            bestDist = pick.dist;
            bestOpen = open;
        }
    }
    return best;
}

// The row this hop walks: the one it joined, else the line's first.
inline auto farViaRowOf(const FarViaRun& run, const std::uint16_t zone, const std::string_view line) -> const FarViaRow*
{
    return run.row != nullptr ? run.row : farViaRow(zone, line);
}

// True when this aim change is past the hop's cap. Steering ends.
inline auto farViaBumpAim(FarViaRun& run, const int count) -> bool
{
    run.aims += 1;
    if (count > 0 && run.aims > count + kFarViaAimSlack)
    {
        run.fallen   = true;
        run.deferred = false;
        return true;
    }
    return false;
}

// What one evaluation of the cursor did. reached: inside 15 yalms. byCross: the segment test.
// restart: a forward pass, so the chain and the plan cap start over.
struct FarViaAdvance
{
    bool        joined{};
    int         joinIndex{ -1 };
    bool        passed{};
    bool        reached{};
    bool        byCross{};
    int         passIndex{ -1 };
    bool        restart{};
    bool        off{};
    const char* why{};
    int         count{};
};

inline auto farViaTakeLine(FarViaRun& run, const int count, FarViaAdvance& out) -> void
{
    run.cursor    = count;
    run.deferred  = false;
    out.joined    = true;
    out.joinIndex = -1;
    out.count     = count;
}

inline auto farViaApplyPass(FarViaRun& run, const FarViaRow& row, const float x, const float z, FarViaAdvance& out) -> void
{
    if (run.fallen || run.cursor < 0 || run.cursor >= row.count || row.points == nullptr)
    {
        return;
    }
    const int  index  = run.cursor;
    const bool within = farViaWithin(row, index, x, z);
    if (within && index < kFarViaMaxCount)
    {
        run.seen |= (std::uint32_t{ 1 } << index);
    }
    const bool latched = index < kFarViaMaxCount && (run.seen & (std::uint32_t{ 1 } << index)) != 0;
    const bool crossed = farViaCrossed(row, index, x, z);
    if (!latched && !crossed)
    {
        return;
    }
    run.cursor    = index + 1;
    out.passed    = true;
    out.passIndex = index;
    out.reached   = within;
    out.byCross   = crossed && !within;
    out.restart   = farViaRestarts(true);
    out.count     = row.count;
    if (farViaBumpAim(run, row.count))
    {
        out.off = true;
        out.why = "aim cap";
    }
}

// Join once, then pass at most one via. A later call cannot move the cursor backward.
inline auto farViaAdvance(FarViaRun& run, const FarViaRow& row, const float x, const float z) -> FarViaAdvance
{
    FarViaAdvance out;
    out.count = row.count;
    if (run.fallen)
    {
        return out;
    }
    if (!run.joined)
    {
        run.joined = true;
        run.row    = &row;
        if (farViaLeaves(row, x, z))
        {
            run.fallen = true;
            return out;
        }
        if (farViaOneSide(row, x, z))
        {
            run.deferred = true;
            return out;
        }
        const auto pick = farViaJoinPick(row, x, z, farViaAtEntry(row, x, z));
        if (pick.kind == FarViaJoinKind::Line)
        {
            farViaTakeLine(run, row.count, out);
            return out;
        }
        if (pick.kind != FarViaJoinKind::At)
        {
            run.deferred = true;
            return out;
        }
        run.cursor     = pick.index;
        run.deferred   = false;
        out.joined     = true;
        out.joinIndex  = pick.index;
        if (farViaBumpAim(run, row.count))
        {
            out.off = true;
            out.why = "aim cap";
            return out;
        }
    }
    if (run.deferred)
    {
        return out;
    }
    farViaApplyPass(run, row, x, z, out);
    return out;
}

// Today's partial-final plan joins the road once, with the same pick and no distance cap.
inline auto farViaLateJoin(FarViaRun& run, const FarViaRow& row, const float x, const float z) -> FarViaAdvance
{
    FarViaAdvance out;
    out.count = row.count;
    if (run.fallen || !run.joined || !run.deferred || run.lateUsed || row.points == nullptr || row.count <= 0)
    {
        return out;
    }
    run.lateUsed = true;
    run.deferred = false;
    run.row      = &row;
    const auto pick = farViaJoinPick(row, x, z, true);
    if (pick.kind == FarViaJoinKind::Line)
    {
        farViaTakeLine(run, row.count, out);
        return out;
    }
    if (pick.kind != FarViaJoinKind::At)
    {
        run.fallen = true;
        out.off    = true;
        out.why    = "no via";
        return out;
    }
    run.cursor    = pick.index;
    out.joined    = true;
    out.joinIndex = pick.index;
    if (farViaBumpAim(run, row.count))
    {
        out.off = true;
        out.why = "aim cap";
        return out;
    }
    farViaApplyPass(run, row, x, z, out);
    return out;
}

// The aim for the latched cursor. Does not move it.
inline auto farViaLook(const FarViaRow* row, const FarViaRun& run, const float lineX, const float lineY, const float lineZ) -> FarViaChoice
{
    FarViaChoice today;
    today.aim  = FarViaAim::Today;
    today.x    = lineX;
    today.y    = lineY;
    today.z    = lineZ;
    today.seen = run.seen;
    if (row == nullptr || row->points == nullptr || !run.joined || run.deferred || run.fallen)
    {
        return today;
    }
    if (run.cursor < 0 || run.cursor >= row->count)
    {
        FarViaChoice line;
        line.aim      = FarViaAim::Line;
        line.index    = -1;
        line.count    = row->count;
        line.x        = lineX;
        line.y        = lineY;
        line.z        = lineZ;
        line.steering = true;
        line.seen     = run.seen;
        return line;
    }
    FarViaChoice out;
    out.aim      = FarViaAim::Via;
    out.index    = run.cursor;
    out.count    = row->count;
    out.x        = row->points[run.cursor].x;
    out.y        = row->points[run.cursor].y;
    out.z        = row->points[run.cursor].z;
    out.steering = true;
    out.seen     = run.seen;
    return out;
}

// none, or the second partial-final, skips the via. Two skips, or the aim cap, end steering.
// again: the first partial-final, so the same via is planned once more.
struct FarViaPlanNote
{
    bool        skip{};
    bool        again{};
    bool        fallen{};
    const char* why{};
    const char* offWhy{};
};

inline auto farViaNotePlan(FarViaRun& run, const int index, const int count, const bool none, const bool partialFinal) -> FarViaPlanNote
{
    FarViaPlanNote out;
    if (run.fallen || index < 0 || index >= count)
    {
        return out;
    }
    if (!none && !partialFinal)
    {
        run.skips    = 0;
        run.partials = 0;
        return out;
    }
    if (partialFinal && !none)
    {
        run.partials += 1;
        if (run.partials < kFarViaPartialRun)
        {
            out.again = true;
            return out;
        }
    }
    out.skip = true;
    if (none)
    {
        out.why = "none";
    }
    else
    {
        out.why = "partial";
    }
    if (index < kFarViaMaxCount)
    {
        run.skipped |= (std::uint32_t{ 1 } << index);
    }
    run.partials = 0;
    run.skips += 1;
    if (run.skips >= kFarViaSkipRun)
    {
        run.fallen   = true;
        run.deferred = false;
        out.fallen   = true;
        out.offWhy   = "two skips";
        return out;
    }
    if (run.cursor == index)
    {
        run.cursor = index + 1;
    }
    if (farViaBumpAim(run, count))
    {
        out.fallen = true;
        out.offWhy = "aim cap";
    }
    return out;
}

inline auto farViaNum(const float value) -> std::string
{
    char buf[32] = {};
    std::snprintf(buf, sizeof(buf), "%.1f", static_cast<double>(value));
    return std::string(buf);
}

inline auto farViaAimLine(const std::string_view name, const int index, const int count, const std::string_view zone, const std::string_view line, const float x,
                          const float y, const float z) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far via ");
    out.append(std::to_string(index + 1));
    out.push_back('/');
    out.append(std::to_string(count));
    out.push_back(' ');
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(" at ");
    out.append(farViaNum(x));
    out.push_back(',');
    out.append(farViaNum(y));
    out.push_back(',');
    out.append(farViaNum(z));
    return out;
}

inline auto farViaReachedLine(const std::string_view name, const int index, const int count, const std::string_view zone, const std::string_view line) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far via ");
    out.append(std::to_string(index + 1));
    out.push_back('/');
    out.append(std::to_string(count));
    out.push_back(' ');
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(" reached");
    return out;
}

inline auto farViaSkippedLine(const std::string_view name, const int index, const int count, const std::string_view zone, const std::string_view line,
                              const std::string_view why) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far via ");
    out.append(std::to_string(index + 1));
    out.push_back('/');
    out.append(std::to_string(count));
    out.push_back(' ');
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(" skipped (");
    out.append(why);
    out.push_back(')');
    return out;
}

inline auto farViaPassedLine(const std::string_view name, const int index, const int count, const std::string_view zone, const std::string_view line) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far via ");
    out.append(std::to_string(index + 1));
    out.push_back('/');
    out.append(std::to_string(count));
    out.push_back(' ');
    out.append(zone);
    out.push_back(' ');
    out.append(line);
    out.append(" passed");
    return out;
}

inline auto farViaJoinLine(const std::string_view name, const int index, const int count) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far via join ");
    out.append(std::to_string(index + 1));
    out.push_back('/');
    out.append(std::to_string(count));
    return out;
}

inline auto farViaOffLine(const std::string_view name, const std::string_view why) -> std::string
{
    std::string out = "bots: ";
    out.append(name);
    out.append(" far vias off for this hop (");
    out.append(why);
    out.push_back(')');
    return out;
}

// "to via k/n" while the plan aims at a via. Otherwise "zone line <tag>", the old words.
inline auto farViaRouteWhere(const bool via, const int index, const int count, const std::string_view line) -> std::string
{
    if (via && index >= 0 && count > 0)
    {
        std::string out = "via ";
        out.append(std::to_string(index + 1));
        out.push_back('/');
        out.append(std::to_string(count));
        return out;
    }
    std::string out = "zone line ";
    out.append(line);
    return out;
}

constexpr auto farViaTableInside() -> bool
{
    for (const auto& row : kFarViaRows)
    {
        if (row.points == nullptr || row.count <= 0 || row.count > kFarViaMaxCount)
        {
            return false;
        }
        for (int index = 0; index < row.count; ++index)
        {
            const auto& point  = row.points[index];
            const bool  inside = row.zone == kFarViaRolanberry   ? farViaInsideRolan(point)
                                 : row.zone == kFarViaJugner     ? farViaInsideJugner(point)
                                 : row.zone == kFarViaCarpenters ? farViaInsideCarpenters(point)
                                                                 : farViaInside(point);
            if (!inside)
            {
                return false;
            }
        }
    }
    return true;
}

static_assert(farViaTableInside());
static_assert(farViaInside(kFarViaMeriphBarrier[0]));
static_assert(farViaInside(kFarViaMeriphBarrier[1]));
static_assert(farViaInsideRolan(kFarViaRolanBarrier[0]));
static_assert(farViaInsideCarpenters(kFarViaCarpentersBarrier[0]));
static_assert(farViaInsideCarpenters(kFarViaCarpentersBarrier[1]));
static_assert(kFarViaCarpentersBarrier[0].x < kFarViaCarpentersBarrier[1].x);
static_assert(farViaInsideJugner(kFarViaJugnerBarrier[0]));
static_assert(farViaInsideJugner(kFarViaJugnerBarrier[1]));
static_assert(farViaInsideJugner(kFarViaJugnerEntryCarpenters));
static_assert(kFarViaJugnerBarrier[0].x < kFarViaJugnerBarrier[1].x);
static_assert(kFarViaJugnerValley[0].x < kFarViaJugnerValley[1].x && kFarViaJugnerValley[0].z < kFarViaJugnerValley[1].z);
static_assert(kFarViaJugnerValley[1].z == kFarViaJugnerBarrier[0].z && kFarViaJugnerBarrier[0].z == kFarViaJugnerBarrier[1].z);
static_assert(kFarViaJugnerTombLanding[0].x < kFarViaJugnerTombLanding[1].x && kFarViaJugnerTombLanding[0].z < kFarViaJugnerTombLanding[1].z);
static_assert(farViaInsideRolan(kFarViaRolanBarrier[1]));
static_assert(farViaInsideRolan(kFarViaRolanEntryBatallia));
static_assert(kFarViaRolanBarrier[0].x < kFarViaRolanBarrier[1].x);
static_assert(kFarViaMeriphBarrier[0].x < kFarViaMeriphBarrier[1].x);
static_assert(kFarViaMeriphNorth[0].z < kFarViaMeriphNorth[13].z);
static_assert(kFarViaMeriphSouth[0].z > kFarViaMeriphSouth[13].z);

} // namespace bots
