// FAR_PROBE: the once-per-hour key, the Meriphataud probe table, and the log lines.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/farprobe_test.cc -o /tmp/farprobe_test && /tmp/farprobe_test

#include "bot_stall.h"

#include <cmath>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <vector>

namespace
{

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

auto near(const float a, const float b) -> bool
{
    return std::fabs(a - b) <= 0.001f;
}

struct Yalm
{
    float x;
    float y;
    float z;
};

} // namespace

int main()
{
    using namespace bots;

    check(!farProbeRuns(false), "switch off runs nothing");
    check(farProbeRuns(true), "switch on runs");

    // The 41.5.52 basin. Both logged "at" points round to -280,-10,170.
    const auto basinA = farProbeDedupe(kFarProbeMeriph, 56, -276.9f, -12.9f, 171.0f, 3'600'000);
    const auto basinB = farProbeDedupe(kFarProbeMeriph, 56, -278.0f, -12.9f, 172.0f, 3'600'000 + 50'000);
    check(basinA == basinB, "same basin, same hour, one key");
    check(basinA.x == -280 && basinA.y == -10 && basinA.z == 170, "rounded to 10 yalms");
    check(basinA.hour == 1, "hour bucket");
    const auto prev = farProbeDedupe(kFarProbeMeriph, 56, -276.9f, -12.9f, 171.0f, 3'600'000 - 1);
    check(!(basinA == prev), "the previous hour is another key");
    check(prev.hour == 0, "just before the hour");
    const auto otherLine = farProbeDedupe(kFarProbeMeriph, 57, -276.9f, -12.9f, 171.0f, 3'600'000);
    check(!(basinA == otherLine), "another line");
    const auto otherZone = farProbeDedupe(120, 56, -276.9f, -12.9f, 171.0f, 3'600'000);
    check(!(basinA == otherZone), "another zone");
    const auto otherCell = farProbeDedupe(kFarProbeMeriph, 56, -256.0f, -12.9f, 171.0f, 3'600'000);
    check(otherCell.x == -260 && !(basinA == otherCell), "the -260 cell is not the basin");

    check(farProbeRound10(15.0f) == 20, "half away from zero");
    check(farProbeRound10(-15.0f) == -20, "negative half away from zero");
    check(farProbeRound10(std::numeric_limits<float>::quiet_NaN()) == 0, "NaN rounds to 0");
    check(farProbeRound10(std::numeric_limits<float>::infinity()) == 0, "infinity rounds to 0");

    check(farProbeHour(0) == 0, "epoch hour");
    check(farProbeHour(-5) == 0, "negative clock hour");
    check(farProbeHour(kFarProbeHourMs - 1) == 0, "last ms of hour 0");
    check(farProbeHour(kFarProbeHourMs) == 1, "first ms of hour 1");
    check(farProbeHourDue(0, false, 0), "first run is due");
    check(!farProbeHourDue(0, true, kFarProbeHourMs - 1), "same hour waits");
    check(farProbeHourDue(0, true, kFarProbeHourMs), "next hour is due");

    check(farProbeZoneCount() == 1, "only Meriphataud until Jugner is added");
    check(farProbeForZone(104) == nullptr, "Jugner z2w2 is not in the table yet");
    check(farProbeForZone(0) == nullptr, "no row for zone 0");
    const auto* meriph = farProbeForZone(kFarProbeMeriph);
    check(meriph != nullptr, "Meriphataud row");
    if (meriph == nullptr)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    check(meriph->zone == 119, "Meriphataud is zone 119");
    check(std::string_view(meriph->zoneName) == "Meriphataud Mountains", "zone name");
    check(std::string_view(meriph->lineTag) == "z3b2", "line tag");
    check(meriph->hopCount == 4 && meriph->pointCount == 4, "four hops, four points");

    const auto hopName = [&](const std::uint8_t index) -> std::string
    {
        const auto* hop = farProbeHopAt(*meriph, index);
        if (hop == nullptr)
        {
            return {};
        }
        const auto* from = farProbePointAt(*meriph, hop->from);
        const auto* to   = farProbePointAt(*meriph, hop->to);
        if (from == nullptr || to == nullptr)
        {
            return {};
        }
        return std::string(from->name) + "->" + to->name;
    };
    check(hopName(0) == "guide->aim", "a guide to the z3b2 aim");
    check(hopName(1) == "link2->guide", "b link-2 start to the guide");
    check(hopName(2) == "basin->guide", "c basin to the guide");
    check(hopName(3) == "aim->basin", "d aim back to the basin");
    check(farProbeHopAt(*meriph, 4) == nullptr, "no fifth hop");

    const auto* guide = farProbePointAt(*meriph, 0);
    const auto* link2 = farProbePointAt(*meriph, 1);
    const auto* basin = farProbePointAt(*meriph, 2);
    const auto* aim   = farProbePointAt(*meriph, 3);
    check(guide != nullptr && !guide->lineAim && near(guide->x, -298.8f) && near(guide->y, 16.9f) && near(guide->z, 421.2f), "guide point");
    check(link2 != nullptr && !link2->lineAim && near(link2->x, -248.8f) && near(link2->y, 6.6f) && near(link2->z, -126.0f), "link-2 point");
    check(basin != nullptr && !basin->lineAim && near(basin->x, -277.0f) && near(basin->y, -13.0f) && near(basin->z, 171.0f), "basin point");
    check(aim != nullptr && aim->lineAim, "aim is the line's far aim, not a stored coordinate");
    check(farProbePointAt(*meriph, 4) == nullptr, "no fifth point");

    check(std::string_view(farProbeKind(false, false)) == "none", "kind none");
    check(std::string_view(farProbeKind(false, true)) == "none", "a partial flag with no path is none");
    check(std::string_view(farProbeKind(true, true)) == "partial", "kind partial");
    check(std::string_view(farProbeKind(true, false)) == "full", "kind full");

    const std::vector<Yalm> leg{ { 0.0f, 0.0f, 0.0f }, { 0.0f, 3.0f, 4.0f } };
    const std::vector<Yalm> empty;
    const std::vector<Yalm> one{ { 1.0f, 2.0f, 3.0f } };
    check(near(farProbePathYalms(leg), 5.0f), "path length includes height");
    check(farProbePathYalms(empty) == 0.0f, "empty path length");
    check(farProbePathYalms(one) == 0.0f, "one point has no length");

    const FarProbeVec fwd{ 0.0f, 0.0f, 0.0f, true };
    const FarProbeVec rev{ 3.0f, 0.0f, 4.0f, true };
    const FarProbeVec aimAt{ 1.0f, 2.0f, 3.0f, true };
    const FarProbeVec line{ 0.0f, 0.0f, 0.0f, true };
    const auto        full = farProbeFinalLine("Meriphataud Mountains", "z3b2", fwd, rev, true, aimAt, line);
    check(full == "bots: farprobe Meriphataud Mountains line z3b2 fwd 0.0,0.0,0.0 rev 3.0,0.0,4.0 partial 1 flat 5.0 aim 1.0,2.0,3.0 gap 5.0",
          "partial-final line");
    const auto reached = farProbeFinalLine("Meriphataud Mountains", "z3b2", fwd, rev, false, aimAt, line);
    check(reached == "bots: farprobe Meriphataud Mountains line z3b2 fwd 0.0,0.0,0.0 rev 3.0,0.0,4.0 partial 0 flat 5.0 aim 1.0,2.0,3.0 gap 5.0",
          "reverse that reached is partial 0");
    const auto noRev = farProbeFinalLine("Meriphataud Mountains", "z3b2", fwd, FarProbeVec{}, false, aimAt, line);
    check(noRev == "bots: farprobe Meriphataud Mountains line z3b2 fwd 0.0,0.0,0.0 rev none partial none flat none aim 1.0,2.0,3.0 gap none",
          "no reverse search");
    // Height does not count in the flat gap: 100 yalms up, same x/z, gap 0.
    const FarProbeVec above{ 0.0f, 100.0f, 0.0f, true };
    const auto        flat = farProbeFinalLine("Meriphataud Mountains", "z3b2", fwd, above, false, aimAt, line);
    check(flat == "bots: farprobe Meriphataud Mountains line z3b2 fwd 0.0,0.0,0.0 rev 0.0,100.0,0.0 partial 0 flat 0.0 aim 1.0,2.0,3.0 gap 0.0",
          "gap and flat ignore height");

    const auto path = farProbePathLine("Meriphataud Mountains", "z3b2", "guide", "aim", "full", true, -280.0f, -10.0f, 170.0f, 12, 40.5f);
    check(path == "bots: farprobe Meriphataud Mountains z3b2 guide->aim full end -280.0,-10.0,170.0 points 12 len 40.5", "path line");
    const auto none = farProbePathLine("Meriphataud Mountains", "z3b2", "basin", "guide", "none", false, 0.0f, 0.0f, 0.0f, 0, 0.0f);
    check(none == "bots: farprobe Meriphataud Mountains z3b2 basin->guide none end none points 0 len 0.0", "none path line");
    const auto part = farProbePathLine("Meriphataud Mountains", "z3b2", "basin", "guide", "partial", true, -277.0f, -13.0f, 171.0f, 2, 5.0f);
    check(part == "bots: farprobe Meriphataud Mountains z3b2 basin->guide partial end -277.0,-13.0,171.0 points 2 len 5.0", "partial path line");
    check(farProbeNoMeshLine("Meriphataud Mountains") == "bots: farprobe Meriphataud Mountains no mesh", "no mesh line");

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "farprobe ok (" << cases << " cases)\n";
    return 0;
}
