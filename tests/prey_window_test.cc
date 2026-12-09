// S415 R35: the prey window (bot_prey_window.h) and the con ceiling on every stall escape (bot_pull_cap.h conTop), from
// the 41.5.17 Valkurm traces (JOB_S415_R35.md): Saphvi, Luluno, Beryl wiped; Harman and Sasabe idled.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/prey_window_test.cc -o /tmp/prey_window_test && /tmp/prey_window_test
// -DR35_LEGACY runs the camp checks with the rule before R35 (the band avg+1..+5, packs counted): the red check.

#include "bot_party_ready.h"
#include "bot_prey_window.h"
#include "bot_pull_cap.h"

#include <array>
#include <cstdint>
#include <iostream>
#include <optional>

namespace
{

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name)
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "\n";
}

using namespace bots;
using namespace bots::preywin;

// scripts/data/experience_table.lua xi.data.experiencePoints.baseTable, rows -44..+15, columns (level - 1) / 5.
constexpr std::array<std::array<std::uint16_t, 20>, 60> kBase{ {
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0 }, // -44
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   14,   14,   14,   14,   14 }, // -43
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   15,   15,   15,   15,   15 }, // -42
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   16,   16,   16,   16,   16 }, // -41
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   17,   17,   17,   17,   17 }, // -40
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   18,   18,   18,   18,   18 }, // -39
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   19,   19,   19,   19,   19 }, // -38
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   20,   20,   20,   20,   20 }, // -37
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   22,   22,   22,   22,   22 }, // -36
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   24,   24,   24,   24,   24 }, // -35
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   26,   26,   26,   26,   26 }, // -34
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   28,   28,   28,   28,   28 }, // -33
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   30,   30,   30,   30,   30 }, // -32
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   32,   32,   32,   32,   32 }, // -31
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   34,   34,   34,   34,   34 }, // -30
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   36,   36,   36,   36,   36 }, // -29
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   38,   38,   38,   38,   38 }, // -28
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   40,   40,   40,   40,   40 }, // -27
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   42,   42,   42,   42,   42 }, // -26
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   45,   45,   45,   45,   45 }, // -25
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   48,   48,   48,   48,   48 }, // -24
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   50,   50,   50,   50,   50 }, // -23
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   55,   55,   55,   55,   55 }, // -22
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   60,   60,   60,   60,   60 }, // -21
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   60,   70,   70,   70,   70,   70 }, // -20
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   80,   80,   80,   80,   80,   80 }, // -19
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   60,   90,   90,   90,   90,   90,   90 }, // -18
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   60,   80,  100,  100,  100,  100,  100,  100 }, // -17
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   80,   80,  100,  106,  106,  106,  106,  106,  106 }, // -16
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,    0,   80,   90,  100,  106,  112,  112,  112,  112,  112,  112 }, // -15
    {    0,    0,    0,    0,    0,    0,    0,    0,    0,   60,   90,  100,  106,  112,  120,  120,  120,  120,  120,  120 }, // -14
    {    0,    0,    0,    0,    0,    0,    0,    0,   60,   80,  100,  106,  112,  120,  126,  126,  126,  126,  126,  126 }, // -13
    {    0,    0,    0,    0,    0,    0,    0,   60,   80,  100,  110,  112,  120,  126,  132,  132,  132,  132,  132,  132 }, // -12
    {    0,    0,    0,    0,    0,    0,   60,   80,  100,  110,  120,  120,  126,  132,  140,  140,  140,  140,  140,  140 }, // -11
    {    0,    0,    0,    0,   80,   80,   80,  100,  110,  120,  126,  126,  132,  140,  145,  145,  145,  145,  145,  145 }, // -10
    {    0,    0,   80,   80,   80,   80,  100,  110,  120,  126,  132,  132,  140,  144,  150,  150,  150,  150,  150,  150 }, // -9
    {    0,   60,   90,   90,  100,  100,  110,  120,  130,  132,  140,  140,  146,  150,  155,  155,  155,  155,  155,  155 }, // -8
    {    0,   80,  110,  110,  110,  110,  120,  130,  140,  140,  146,  146,  152,  154,  160,  160,  160,  160,  160,  160 }, // -7
    {  100,  100,  120,  120,  120,  120,  130,  140,  146,  146,  152,  152,  160,  160,  166,  166,  166,  166,  166,  166 }, // -6
    {  120,  120,  130,  130,  130,  130,  140,  146,  152,  152,  160,  160,  166,  166,  172,  172,  172,  172,  172,  172 }, // -5
    {  130,  130,  140,  140,  140,  140,  150,  152,  160,  160,  170,  170,  172,  172,  180,  180,  180,  180,  180,  180 }, // -4
    {  140,  140,  150,  150,  150,  150,  160,  160,  170,  170,  180,  180,  180,  180,  184,  184,  184,  184,  184,  185 }, // -3
    {  160,  160,  160,  160,  160,  160,  172,  172,  180,  180,  186,  186,  186,  186,  190,  190,  190,  190,  190,  190 }, // -2
    {  180,  180,  180,  180,  180,  180,  186,  192,  192,  192,  192,  192,  192,  192,  195,  195,  195,  195,  195,  195 }, // -1
    {  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200,  200 }, // +0
    {  220,  220,  220,  220,  220,  220,  225,  225,  225,  225,  225,  230,  230,  230,  230,  240,  240,  240,  240,  300 }, // +1
    {  240,  240,  240,  240,  240,  240,  250,  250,  250,  250,  250,  260,  260,  260,  260,  280,  280,  280,  280,  400 }, // +2
    {  260,  260,  260,  260,  260,  260,  300,  300,  300,  300,  300,  300,  300,  300,  300,  320,  320,  320,  320,  500 }, // +3
    {  310,  310,  310,  310,  310,  310,  300,  300,  300,  310,  280,  280,  280,  280,  260,  260,  240,  240,  240,  600 }, // +4
    {  350,  350,  350,  350,  350,  350,  400,  400,  400,  340,  310,  280,  280,  280,  280,  260,  260,  260,  260,  700 }, // +5
    {  450,  450,  450,  450,  450,  450,  450,  450,  450,  400,  370,  330,  320,  320,  320,  300,  300,  300,  300,  800 }, // +6
    {  550,  550,  550,  550,  550,  550,  500,  500,  500,  470,  430,  380,  360,  360,  360,  340,  340,  340,  340,  900 }, // +7
    {  600,  600,  600,  600,  600,  600,  550,  550,  550,  530,  480,  430,  400,  400,  400,  380,  380,  380,  380, 1000 }, // +8
    {  720,  720,  720,  720,  720,  720,  600,  600,  600,  600,  530,  480,  440,  440,  440,  400,  400,  400,  400, 1100 }, // +9
    {  580,  580,  580,  580,  580,  580,  530,  530,  530,  530,  530,  530,  480,  480,  480,  480,  480,  480,  480, 1200 }, // +10
    {  630,  630,  630,  630,  630,  630,  580,  580,  580,  580,  580,  580,  530,  530,  530,  530,  530,  530,  530, 1300 }, // +11
    {  720,  720,  720,  720,  720,  720,  630,  630,  630,  630,  630,  630,  580,  580,  580,  580,  580,  580,  580, 1400 }, // +12
    {  800,  800,  800,  800,  800,  800,  720,  720,  720,  720,  720,  720,  630,  630,  630,  630,  630,  630,  630, 1500 }, // +13
    {  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  720,  720,  720,  720,  720,  720,  720, 1500 }, // +14
    {  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800,  800, 1500 }, // +15
} };

// charutils::GetBaseExp.
auto baseExp(const int level, const int mob) -> std::uint32_t
{
    const int lv  = std::min(level, 99);
    const int dif = std::clamp(mob - lv + 44, 0, 59);
    return lv > 0 ? kBase[static_cast<std::size_t>(dif)][static_cast<std::size_t>((lv - 1) / 5)] : 0;
}

// The camp rule under test: R35's fit, or (-DR35_LEGACY) the band camp choice used before.
auto campRule(const int level, const int present, const std::optional<int> compOver) -> Fit
{
#ifdef R35_LEGACY
    (void)present;
    (void)compOver;
    return legacyFit(level);
#else
    return fitFor(level, present, compOver, baseExp);
#endif
}

// What the party itself may pull at camp before any stall (the short cap and composition cap, bot_pull_cap.h).
auto pullTop(const int level, const int present, const std::optional<int> compOver) -> int
{
    const auto lv = pullcap::pullLevels(level, present, level, true, present, level, false, false,
                                        compOver ? std::optional<int>{ level + *compOver } : std::nullopt, false, !compOver.has_value(),
                                        conWindow(tierOf(present, compOver), level, baseExp).hi);
    return pullcap::maxPullLevel(lv);
}

// Valkurm Dunes (103) as the server spawns it (data/zones/valkurm_dunes/mobs.yaml, normal mobs with spawn points).
const RowPrey kValkurmOld{ { // the row's targets before R35 (bot_camps_data.h:58), the families seen live
    { "Sand_Bats", 12, 13, true, 7 },
    { "Night_Bats_VD", 12, 15, true, 12 },
    { "Sand_Hare", 15, 18, false, 51 },
    { "Hill_Lizard", 15, 19, false, 42 },
    { "Goblin_Ambusher", 17, 20, false, 12 },
    { "Star_Bat", 17, 20, false, 5 },
    { "Snipper", 18, 22, false, 49 },
    { "Ghoul_war", 18, 22, false, 17 },
    { "Damselfly", 20, 23, false, 53 },
    { "Beach_Pugil", 23, 26, false, 12 },
} };
const RowPrey kValkurm{ { // R35: lizards, then crabs, then pugils on the shore (the owner's Valkurm)
    { "Beach_Pugil", 23, 26, false, 12 },
    { "Hill_Lizard", 15, 19, false, 42 },
    { "Snipper", 18, 22, false, 49 },
} };
// A low camp for the parties Valkurm is not for (e.g. Gustaberg / Sarutabaruta prey around lv8-12).
const RowPrey kLowCamp{ { { "Low_Prey", 8, 12, false, 30 } } };

constexpr std::optional<int> kRealHealer = std::nullopt;
constexpr std::optional<int> kNoHealer   = 0;
constexpr std::optional<int> kLowHealer  = 1;

} // namespace

int main()
{
    // ---- con by the server's table ----
    {
        check(conOf(11, 11, baseExp) == SoloCon::EvenMatch, "con: lv11 vs lv11 Even Match");
        check(conOf(11, 15, baseExp) == SoloCon::Tough, "con: lv11 vs lv15 Tough");
        check(conOf(11, 16, baseExp) == SoloCon::VeryTough, "con: lv11 vs lv16 Very Tough");
        check(conOf(11, 17, baseExp) == SoloCon::IncrediblyTough, "con: lv11 vs lv17 Incredibly Tough");
        check(conOf(10, 13, baseExp) == SoloCon::Tough, "con: lv10 vs lv13 Tough (bot_solo_pick.h note)");
        const auto full11 = conWindow(Tier::Full, 11, baseExp);
        check(full11.lo == 16 && full11.hi == 17, "window: full avg-11 party with a healer: VT..IT = lv16-17");
        const auto low11 = conWindow(Tier::Low, 11, baseExp);
        check(low11.lo == 11 && low11.hi == 15, "window: no healer avg 11: Even..Tough = lv11-15");
        const auto mid11 = conWindow(Tier::Mid, 11, baseExp);
        check(mid11.lo == 12 && mid11.hi == 15, "window: 5 here with a healer avg 11: Tough = lv12-15");
        check(tierOf(6, kRealHealer) == Tier::Full && tierOf(6, kLowHealer) == Tier::Mid && tierOf(5, kRealHealer) == Tier::Mid &&
                  tierOf(4, kRealHealer) == Tier::Low && tierOf(6, kNoHealer) == Tier::Low,
              "tier: full+healer Full; 5 or a low healer Mid; 4 or no healer Low");
        // Valkurm's progression by con: lizards (15-19) at avg 10-13, crabs (18-22) at 13-16, pugils (23-26) at 18-20.
        check(conWindow(Tier::Full, 10, baseExp).has(15) && conWindow(Tier::Full, 14, baseExp).has(19) && conWindow(Tier::Full, 18, baseExp).has(23),
              "window: full parties walk lizards -> crabs -> pugils as they level");
    }

    // ---- camp choice (item 2): the row must hold prey inside the party's window ----
    {
        // Harman / Sasabe: no healer, avg 10 (full size). Before: the band 11-15 met the linking bats; the pull cap was lv10.
        const auto harman = campRule(10, 6, kNoHealer);
        check(!preyFits(kValkurmOld, harman), "Harman (no healer, avg 10) does not pick Valkurm (old row)");
        check(!preyFits(kValkurm, harman), "Harman (no healer, avg 10) does not pick Valkurm (R35 row)");
        check(preyFits(kLowCamp, harman), "Harman lands on a low camp instead");
        check(preyFloor(kValkurmOld, harman) == 15, "skip line: Valkurm's floor for a party that may not take packs is lv15");
        // Saphvi: avg 11, 4 at camp.
        const auto saphvi = campRule(11, 4, kRealHealer);
        check(!preyFits(kValkurmOld, saphvi) && !preyFits(kValkurm, saphvi), "Saphvi (4, avg 11) does not pick Valkurm");
        // Luluno: avg 11, RDM10 healers with a melee tank (low healer).
        const auto luluno = campRule(11, 6, kLowHealer);
        check(!preyFits(kValkurmOld, luluno) && !preyFits(kValkurm, luluno), "Luluno (low healer, avg 11) does not pick Valkurm");
        // Beryl: 4 here, no healer.
        const auto beryl = campRule(11, 4, kNoHealer);
        check(!preyFits(kValkurmOld, beryl), "Beryl (4, no healer) does not pick Valkurm");
        // Invariant behind all three wipes: a camp the rule admits has prey the party may pull without any escape.
        for (const auto& [lv, n, comp, name] : { std::tuple{ 10, 6, kNoHealer, "Harman" }, std::tuple{ 11, 4, kRealHealer, "Saphvi" },
                                                 std::tuple{ 11, 6, kLowHealer, "Luluno" }, std::tuple{ 11, 4, kNoHealer, "Beryl" },
                                                 std::tuple{ 11, 6, kRealHealer, "full avg 11" }, std::tuple{ 11, 5, kRealHealer, "five avg 11" } })
        {
            const auto fit = campRule(lv, n, comp);
            if (!preyFits(kValkurmOld, fit))
            {
                continue;
            }
            const int top = pullTop(lv, n, comp);
            bool      any = false;
            for (const auto& f : kValkurmOld.families)
            {
                any = any || ((fit.packsOk || !f.packed) && f.lo <= top && f.hi >= fit.live.lo && (n >= 6 || !f.packed));
            }
            check(any, name);
        }
        // A full avg-11 party with a real healer picks Valkurm's lizards (VT..IT), not the bats or hares.
        const auto full = campRule(11, 6, kRealHealer);
        check(preyFits(kValkurm, full), "a full avg-11 party with a healer picks Valkurm (R35 row)");
        check(full.win.lo == 16 && full.win.hi == 17, "its camp window is VT..IT (lv16-17)");
        check(fitScore(kValkurm, full) >= 0 && fitScore(kValkurm, campRule(10, 6, kRealHealer)) >= 0, "the lizards fit avg 10 and 11");
        // A short avg-11 party with a healer does not count the linking bats: no Valkurm.
        // NOTE R39: the header still honours Family::packed, but live code never sets it (packedMob() is false: one
        // zone-wide mob party per linking family). Packs are refused at pull time by linkersBeside / linkRule.
        const auto five = campRule(11, 5, kRealHealer);
        check(!five.packsOk && !preyFits(kValkurmOld, five), "a 5-man avg-11 party does not pick Valkurm on its linking bats");
        // Prefer prey mid-window.
        const RowPrey edge{ { { "Edge", 17, 17, false, 5 } } };
        const RowPrey mid{ { { "Mid", 16, 17, false, 5 } } };
        check(fitScore(mid, full) < fitScore(edge, full), "pick: prey centred in the window ranks first");
    }

    // ---- escapes (item 3): never above the con window, no link lift without a healer ----
    {
        // Saphvi: 4 here, avg 11, the short cap lifted and (R33) the bound given up: before R35 that pulled Sand_Hare lv16.
        const int conTop = conWindow(tierOf(4, kRealHealer), 11, baseExp).hi;
        const auto before = pullcap::pullLevels(11, 6, 11, true, 4, 11, true, true, std::nullopt, false, true);
        check(pullcap::maxPullLevel(before) == 16, "Saphvi before R35: the lift with the bound off pulls up to lv16 (the wipe)");
        const auto lifted = pullcap::pullLevels(11, 6, 11, true, 4, 11, true, true, std::nullopt, false, true, conTop);
        check(pullcap::maxPullLevel(lifted) <= 15, "Saphvi R35: the lift ends at the con top (lv15, Tough)");
        check(lifted.boundCapped && pullcap::maxPullLevel(lifted) + pullcap::kConSkipOver >= 16 &&
                  lifted.level + lifted.beforeBound >= 16,
              "Saphvi R35: the lv16 hare counts as prey above the window (feeds the dry clock)");
        // The composition escape at step 2 (cap off) and the step-up: never above the con top.
        const int lowTop = conWindow(Tier::Low, 11, baseExp).hi;
        const auto comp2 = pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, true, false, lowTop);
        check(pullcap::maxPullLevel(comp2) <= lowTop, "Harman R35: the composition escape's 'cap off' ends at Tough (lv15)");
        const auto notch = pullcap::pullLevels(11, 6, 11, true, 5, 11, true, false, std::nullopt, true, true, conWindow(Tier::Mid, 11, baseExp).hi);
        check(pullcap::maxPullLevel(notch) <= 15, "five R35: the step-up stays inside Tough");
        // A full party with a real healer: no cap, up to IT (R32's avg+3 bound is gone).
        const int fullTop = conWindow(Tier::Full, 11, baseExp).hi;
        const auto full   = pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, true, true, fullTop);
        check(pullcap::maxPullLevel(full) == 17, "full R35: pulls up to lv17 (IT), the avg+3 bound is gone");
        check(pullcap::maxPullLevel(pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, true, true)) == 14,
              "full before R35: a released full party was held at avg+3 (lv14)");
        // A real player's party (conRaise false): the con top only lowers. Player lv10 in an avg-14 party: before, the band
        // and the size gap gave lv15; never more now (the avg-14 con top would be lv20).
        const auto player = pullcap::pullLevels(10, 6, 14, true, 6, 14, false, false, std::nullopt, false, true, conWindow(Tier::Full, 14, baseExp).hi, false);
        check(pullcap::maxPullLevel(player) == 15, "real player's party: no widening (lv15 as before)");
        const auto playerLow = pullcap::pullLevels(11, 4, 11, true, 4, 11, true, true, std::nullopt, false, true, 15, false);
        check(pullcap::maxPullLevel(playerLow) <= 15, "real player's short party: the lift still ends at the con top");
        // Link lift: only a full party with a healer at camp.
        check(!linkLiftOk(4, kNoHealer), "Beryl: 4 here, no healer: the link rule never lifts");
        check(!linkLiftOk(5, kRealHealer), "a short party with a healer: the link rule never lifts (bats stay unpulled)");
        check(!linkLiftOk(6, kNoHealer), "a full party without a healer: no link lift");
        check(linkLiftOk(6, kRealHealer) && linkLiftOk(6, kLowHealer), "a full party with a healer at camp: the lift may fire");
        check(partyready::linkRule(5, 2, 13, 13) == partyready::LinkRule::Short, "the short party's rule refuses the linking Sand_Bats lv13");
    }

    // ---- move instead of widen ----
    {
        constexpr std::int64_t kMin = 60'000;
        pullcap::BoundDry d;
        const auto        lv = pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, false, true, 17);
        check(windowExhausted(lv.shortCapped, lv.healerCapped), "full party: nothing left to release");
        check(!pullcap::boundDryStep(d, true, false, true, kMin, dryAfterMs()), "stall: the clock starts on prey above the window");
        check(!pullcap::boundDryStep(d, true, false, true, 6 * kMin, dryAfterMs()), "stall: not dry before 6 min (R35b)");
        check(pullcap::boundDryStep(d, true, false, true, 7 * kMin, dryAfterMs()) && d.dry, "stall: dry at 6 min: the party moves");
        const auto after = pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, true, true, 17);
        check(pullcap::maxPullLevel(after) == pullcap::maxPullLevel(lv), "stall: the window did not widen");
        check(pullcap::boundGiveUpStep(d, 7 * kMin + pullcap::kBoundGiveUpMs) && d.gaveUp, "give-up: still dry 5 min later (the caller drops the camp)");
        const auto given = pullcap::pullLevels(11, 6, 11, true, 4, 11, true, true, std::nullopt, false, true, conWindow(Tier::Low, 11, baseExp).hi);
        check(pullcap::maxPullLevel(given) <= 15, "give-up: the bound being 'off' widens nothing past the con top");
        check(dryAfterMs() > 5 * kMin, "R35b: the dry clock is longer than a 5-min respawn");
    }

    // ==== S415 R35b (audit of R35) ====
    // ---- item 1: liveness over the pull window; the narrow con window only ranks ----
    {
        // Full avg-40 party with a healer: the camp window is 1-2 levels wide; the spot's Tough lv42-44 prey is live.
        const auto full40 = fitFor(40, 6, kRealHealer, baseExp);
        check(full40.win.hi - full40.win.lo <= 1, "R35b 1: full avg-40 camp window is narrow (VT..IT)");
        check(full40.live.lo == 37 && full40.live.hi == full40.con.hi, "R35b 1: its live window is the pull window (avg-3 .. con top)");
        check(mobFits(full40, 42, false) && mobFits(full40, 44, false), "R35b 1: lv42-44 Tough prey keeps the spot live (noteSeen / pickLiveSpot)");
        check(!mobRanks(full40, 42, false), "R35b 1: ... but does not rank as preferred prey");
        check(!mobFits(full40, full40.con.hi + 1, false), "R35b 1: prey above the con top is not live");
        const RowPrey tough{ { { "Tough_Prey", 42, 44, false, 20 } } };
        const RowPrey centred{ { { "VT_Prey", full40.win.lo, full40.win.hi, false, 20 } } };
        check(preyFits(tough, full40), "R35b 1: a row of Tough prey is still a camp for the full party (admitted on the pull window)");
        check(rankScore(&centred, full40, 40, 38, 48) < rankScore(&tough, full40, 40, 38, 48), "R35b 1: the VT..IT row ranks first");
        // The short and capped parties keep their R35 admissions (the Valkurm checks above): their live window ends at their cap.
        const auto harman = fitFor(10, 6, kNoHealer, baseExp);
        check(harman.live.hi == 10 && !preyFits(kValkurm, harman), "R35b 1: no-healer avg 10: live window ends at its cap (no Valkurm)");
    }

    // ---- item 2: real-player / farm parties camp on their pull ceiling ----
    {
        const auto player = fitFor(55, 6, std::nullopt, baseExp, true);
        check(player.win.hi <= 60, "R35b 2: real player's avg-55 party: camp window ends at avg+5 (its pull ceiling)");
        check(player.win.lo <= 56, "R35b 2: ... and starts no higher than avg+1");
        const RowPrey mid56{ { { "Mid_Prey", 56, 60, false, 20 } } };
        const RowPrey high62{ { { "High_Prey", 62, 63, false, 20 } } };
        check(preyFits(mid56, player) && rankScore(&mid56, player, 55, 50, 60) < kOffWindow, "R35b 2: prey at 56-60 is in its window");
        check(rankScore(&high62, player, 55, 50, 60) < 0, "R35b 2: a row of prey above what it may pull is not a camp for it");
        const auto shortPlayer = fitFor(20, 3, std::nullopt, baseExp, true);
        check(shortPlayer.win.lo == 17 && shortPlayer.win.hi == 20, "R35b 2: a 3-man real player's party camps on its pull window (17-20), not [L,L]");
        const auto bots3 = fitFor(20, 3, kRealHealer, baseExp);
        check(bots3.win.lo == 20 && bots3.win.hi == 20 && bots3.live.lo == 17, "R35b 2: a 3-man bot party: narrow [L,L], live from L-3");
    }

    // ---- item 3: non-Full tiers after a release stay at min(con top, avg + 2) ----
    {
        // Lirasha: 5 here, low healer with a melee tank, avg 12: Low tier. The composition escape at step 2 (cap off).
        const int liraTop = conWindow(tierOf(5, kLowHealer), 12, baseExp).hi;
        check(liraTop >= 15, "R35b 3: Lirasha's con top is Tough (lv15-16)");
        const auto lira = pullcap::pullLevels(12, 6, 12, true, 5, 12, false, false, std::nullopt, true, false, liraTop);
        check(pullcap::maxPullLevel(lira) == 14, "R35b 3: Lirasha after the composition escape pulls up to lv14 (avg+2), not the con top");
        // Its short cap lifted as well: only the release bound holds it, and prey up to the con top counts as refused by it.
        const auto liraLifted = pullcap::pullLevels(12, 6, 12, true, 5, 12, true, true, std::nullopt, true, false, liraTop);
        check(pullcap::maxPullLevel(liraLifted) == 14 && liraLifted.boundCapped && !liraLifted.shortCapped && !liraLifted.healerCapped &&
                  liraLifted.level + liraLifted.beforeBound >= liraTop,
              "R35b 3: lifted too: still lv14, and prey up to the con top counts as refused (dry clock)");
        // Saphvi / Beryl: 4 here, no healer, avg 11, the short cap lifted.
        const int lowTop = conWindow(tierOf(4, kNoHealer), 11, baseExp).hi;
        const auto beryl = pullcap::pullLevels(11, 4, 11, true, 4, 11, true, true, std::nullopt, true, false, lowTop);
        check(pullcap::maxPullLevel(beryl) == 13, "R35b 3: a no-healer 4-man avg 11 after the lift pulls up to lv13 (avg+2), not lv15");
        // A five-man with a healer: Mid. The step-up stays at avg+2.
        const auto five = pullcap::pullLevels(11, 6, 11, true, 5, 11, true, true, std::nullopt, true, true, conWindow(Tier::Mid, 11, baseExp).hi);
        check(pullcap::maxPullLevel(five) == 13, "R35b 3: a 5-man with a healer after the lift: lv13 (avg+2)");
        // Full with a real healer: the con top (never bounded).
        const auto full = pullcap::pullLevels(11, 6, 11, true, 6, 11, false, false, std::nullopt, true, true, conWindow(Tier::Full, 11, baseExp).hi);
        check(pullcap::maxPullLevel(full) == 17, "R35b 3: a full party with a real healer reaches its con top (IT lv17)");
        // Unreleased: unchanged (the cap holds it).
        const auto noRel = pullcap::pullLevels(11, 4, 11, true, 4, 11, false, false, std::nullopt, false, false, lowTop);
        check(pullcap::maxPullLevel(noRel) == 12, "R35b 3: before any release the 4-man short cap holds (lv12)");
    }

    // ---- item 4: the dry clock waits longer than a respawn ----
    {
        constexpr std::int64_t kMin = 60'000;
        pullcap::BoundDry d;
        pullcap::boundDryStep(d, true, false, true, kMin, dryAfterMs());
        check(!pullcap::boundDryStep(d, true, false, true, kMin + 5 * kMin + kMin / 2, dryAfterMs()), "R35b 4: not dry 5.5 min in (kills respawn at 5)");
        check(!pullcap::boundDryStep(d, true, true, false, kMin + 5 * kMin + 40'000, dryAfterMs()) && d.since == 0, "R35b 4: a respawn pullable clears the clock");
        check(!pullcap::boundDryStep(d, false, false, true, 20 * kMin, dryAfterMs()) && d.since == 0,
              "R35b 4: no release (lifted false): the clock never runs");
    }

    // ---- item 5: fewer at camp than the stay's tier holds the clocks ----
    {
        constexpr std::int64_t kMin = 60'000;
        check(belowTier(tierOf(5, kRealHealer), tierOf(6, kRealHealer)), "R35b 5: a full party with one dead is below its camp's tier");
        check(belowTier(tierOf(6, kNoHealer), tierOf(6, kRealHealer)), "R35b 5: the healer dead: below");
        check(!belowTier(tierOf(6, kRealHealer), tierOf(6, kRealHealer)), "R35b 5: all here: not below");
        constexpr std::int64_t kSec = 1000;
        BelowHold h;
        const std::uint32_t stay = 7;
        check(!belowHoldStep(h, stay, true, 10 * kMin), "R35c 2: below: not held before 30 s in a row (debounce)");
        check(!belowHoldStep(h, stay, true, 10 * kMin + 20 * kSec), "R35c 2: 20 s: still not held");
        check(!belowHoldStep(h, stay, false, 10 * kMin + 25 * kSec), "R35c 2: a blink back: the debounce starts over");
        check(!belowHoldStep(h, stay, true, 11 * kMin), "R35c 2: below again: debounce");
        check(belowHoldStep(h, stay, true, 11 * kMin + 30 * kSec), "R35c 2: 30 s in a row: the clocks hold");
        check(belowHoldStep(h, stay, true, 14 * kMin + 30 * kSec), "R35b 5: still held 3 min in");
        check(!belowHoldStep(h, stay, false, 14 * kMin + 30 * kSec), "R35c 2: the member back (3 min of the budget used)");
        check(!belowHoldStep(h, stay, true, 15 * kMin) && belowHoldStep(h, stay, true, 15 * kMin + 30 * kSec), "R35c 2: a new dip holds again");
        check(belowHoldStep(h, stay, true, 17 * kMin + 20 * kSec), "R35c 2: ... while the budget lasts (4 min 50 s used)");
        check(!belowHoldStep(h, stay, true, 17 * kMin + 31 * kSec), "R35c 2: 5 min in total per stay: no re-arm by the dip");
        check(!belowHoldStep(h, stay, false, 18 * kMin) && !belowHoldStep(h, stay, true, 19 * kMin) && !belowHoldStep(h, stay, true, 25 * kMin),
              "R35c 2: budget spent: later dips hold nothing this stay");
        check(!belowHoldStep(h, stay + 1, true, 26 * kMin) && belowHoldStep(h, stay + 1, true, 26 * kMin + 30 * kSec), "R35c 2: a new stay: a new budget");
    }

    // ---- R35c 2: the hold freezes the clocks but keeps a finished escape ----
    {
        constexpr std::int64_t kMin = 60'000;
        pullcap::ShortStall    sh;
        pullcap::CompStall     comp;
        partyready::LinkStall  link;
        pullcap::BoundDry      dry;
        // A full party with a healer: the link rule lifts after 4 min of linking packs only.
        check(!partyready::linkStallStep(link, false, true, 10 * kMin), "R35c 2: link stall starts");
        check(partyready::linkStallStep(link, false, true, 10 * kMin + partyready::kLinkLiftMs) && link.lifted, "R35c 2: the link rule lifts");
        sh.notch      = true;
        sh.liftTier   = 1;
        sh.stuckSince = 5 * kMin;
        comp.step     = 1;
        comp.since    = 6 * kMin;
        dry.since     = 7 * kMin;
        // A member dies: below the stay's tier, the hold runs (debounced) -> freezeClocks.
        BelowHold h;
        belowHoldStep(h, 1, true, 20 * kMin);
        check(belowHoldStep(h, 1, true, 20 * kMin + 30'000), "R35c 2: a member dead 30 s: the hold");
        freezeClocks(sh, comp, link, dry);
        check(link.lifted, "R35c 2: the link lift survives the member's death");
        check(sh.notch && pullcap::shortLifted(sh) && comp.step == 1, "R35c 2: the step-up, the lift and the composition step survive");
        check(sh.stuckSince == 0 && comp.since == 0 && dry.since == 0, "R35c 2: running clocks stop (start over after the hold)");
        pullcap::BoundDry marked;
        marked.dry   = true;
        marked.since = 3 * kMin;
        freezeClocks(sh, comp, link, marked);
        check(marked.dry && marked.since == 3 * kMin, "R35c 2: a dry mark already set is kept");
    }

    // ---- R35c 1: a 5-present Full-picked party at a pack-only row moves ----
    {
        constexpr std::int64_t kMin = 60'000;
        const auto picked  = fitFor(11, 6, kRealHealer, baseExp);
        const RowPrey bats{ { { "Night_Bats_VD", 15, 17, true, 12 } } };
        check(picked.tier == Tier::Full && preyFits(bats, picked), "R35c 1: the Full-picked party camps on packs");
        const int  present = 5;
        const bool below   = belowTier(tierOf(present, kRealHealer), picked.tier);
        const bool noLift  = !linkLiftOk(present, kRealHealer);
        check(below && noLift, "R35c 1: 5 here: below the stay's tier, and the link rule never lifts");
        BelowHold          h;
        pullcap::BoundDry  d;
        bool               moved = false;
        std::int64_t       movedAt = 0;
        // Every 10 s for 20 min: nothing pullable, the packs refused (linkStuck), nothing released, nothing above the window.
        for (std::int64_t t = kMin; t <= 21 * kMin && !moved; t += 10'000)
        {
            const bool held = belowHoldStep(h, 3, below, t);
            if (held)
            {
                pullcap::ShortStall   sh;
                pullcap::CompStall    comp;
                partyready::LinkStall link;
                freezeClocks(sh, comp, link, d); // as pull() does while held
                continue;
            }
            const bool runs = dryClockRuns(true, held, false, false, noLift);
            if (pullcap::boundDryStep(d, runs, false, true, t, dryAfterMs()))
            {
                moved   = true;
                movedAt = t;
            }
        }
        check(moved, "R35c 1: the party ends up moving (the spot goes dry)");
        check(movedAt >= kMin + 30'000 + kBelowTierHoldMs + dryAfterMs(), "R35c 1: ... only after the hold (30 s + 5 min) and the 6-min clock");
        check(!dryClockRuns(true, false, false, true, false), "R35c 1: a full party with a healer and no release: no dry clock (liveness moves it)");
    }

    // ---- R35c 3: camp pick by tier first ----
    {
        const auto    full = fitFor(11, 6, kRealHealer, baseExp);
        const RowPrey centred{ { { "Hill_Lizard", 16, 17, false, 42 } } };
        const RowPrey below{ { { "Low_Prey", 8, 12, false, 30 } } };
        const int     sc = rankScore(&centred, full, 11, 10, 16);
        const int     sb = rankScore(&below, full, 11, 8, 16);
        check(rankTier(sc) == 0 && rankTier(sb) == 1 && rankTier(rankScore(nullptr, full, 11, 10, 16)) == 2, "R35c 3: tiers: camp window, pull window, unknown");
        const RankKey busyCentred{ rankTier(sc), 2, sc, 1 };
        const RankKey emptyBelow{ rankTier(sb), 0, sb, 0 };
        check(rankBefore(busyCentred, emptyBelow) && !rankBefore(emptyBelow, busyCentred),
              "R35c 3: a centred row beats a below-window row with fewer parties");
        const RankKey quietCentred{ rankTier(sc), 0, sc + 4, 2 };
        check(rankBefore(quietCentred, busyCentred), "R35c 3: inside a tier, fewer parties first");
    }

    // ---- item 6: one ranking scale ----
    {
        const auto    full = fitFor(11, 6, kRealHealer, baseExp);
        const RowPrey lizards{ { { "Hill_Lizard", 15, 19, false, 42 } } };
        const RowPrey low{ { { "Low_Prey", 8, 12, false, 30 } } };
        check(rankScore(&lizards, full, 11, 10, 16) < rankScore(nullptr, full, 11, 10, 16), "R35b 6: a known row ranks before an unknown one");
        check(rankScore(&low, full, 11, 8, 16) >= kOffWindow && rankScore(&low, full, 11, 8, 16) < kUnknownPrey,
              "R35b 6: prey only in the pull window ranks after the camp window, before unknown");
        check(rankScore(nullptr, full, 11, 12, 16) < rankScore(nullptr, full, 11, 4, 11), "R35b 6: unknown rows keep the old order among themselves");
        check(rankScore(&lizards, full, 11, 10, 16) < rankScore(&lizards, full, 11, 10, 11), "R35b 6: a row the party outgrows now ranks behind");
        check(rankScore(&lizards, full, 11, 10, 14) == rankScore(&lizards, full, 11, 10, 16), "R35b 6: no penalty with 3+ levels left");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
