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

    check(farProbeZoneCount() == 3, "Meriphataud, Jugner and Rolanberry");
    // ROADPEN round 2: the Rolanberry pocket row.
    const auto* rolan = farProbeForZone(kFarProbeRolanberry);
    check(rolan != nullptr && farProbeHopsInRange(*rolan), "Rolanberry row, hops in range");
    if (rolan != nullptr)
    {
        check(rolan->zone == 110 && std::string_view(rolan->lineTag) == "z326", "Rolanberry is zone 110, line z326");
        check(rolan->pointCount == 5 && rolan->hopCount == 4, "Rolanberry: five points, four hops");
        const auto name = [&](const std::uint8_t i) -> std::string
        {
            const auto* hop  = farProbeHopAt(*rolan, i);
            const auto* from = hop != nullptr ? farProbePointAt(*rolan, hop->from) : nullptr;
            const auto* to   = hop != nullptr ? farProbePointAt(*rolan, hop->to) : nullptr;
            return from != nullptr && to != nullptr ? std::string(from->name) + "->" + to->name : std::string();
        };
        check(name(0) == "pocket->entry" && name(1) == "entry->aim" && name(2) == "east->low" && name(3) == "pocket->aim", "Rolanberry hops");
        const auto* pocket = farProbePointAt(*rolan, 0);
        check(pocket != nullptr && near(pocket->x, 64.0f) && near(pocket->y, -53.3f) && near(pocket->z, -1.4f), "pocket point (41.5.94 stalls)");
        const auto* aimR = farProbePointAt(*rolan, 4);
        check(aimR != nullptr && aimR->lineAim, "Rolanberry aim is the z326 far aim");
    }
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
    check(farProbePointAt(*meriph, 4) == nullptr, "Meriphataud has no fifth point");

    const auto* jugner = farProbeForZone(kFarProbeJugner);
    check(jugner != nullptr && farProbeHopsInRange(*jugner), "Jugner row, hops in range");
    if (jugner != nullptr)
    {
        check(jugner->zone == 104, "Jugner is zone 104");
        check(std::string_view(jugner->zoneName) == "Jugner Forest", "Jugner zone name");
        check(std::string_view(jugner->lineTag) == "z2w2", "Jugner line");
        check(jugner->pointCount == 5 && jugner->hopCount == 4, "five points, four hops");
        const auto jugHop = [&](const std::uint8_t index) -> std::string
        {
            const auto* hop = farProbeHopAt(*jugner, index);
            if (hop == nullptr)
            {
                return {};
            }
            const auto* from = farProbePointAt(*jugner, hop->from);
            const auto* to   = farProbePointAt(*jugner, hop->to);
            if (from == nullptr || to == nullptr)
            {
                return {};
            }
            return std::string(from->name) + "->" + to->name;
        };
        check(jugHop(0) == "z020->stand", "z020 arrival to the stand");
        check(jugHop(1) == "z2u2->stand", "z2u2 arrival to the stand");
        check(jugHop(2) == "z022->stand", "z022 arrival to the stand");
        check(jugHop(3) == "high->stand", "high ground to the stand");
        check(farProbeHopAt(*jugner, 4) == nullptr, "no fifth Jugner hop");
        const auto* z020  = farProbePointAt(*jugner, 0);
        const auto* z2u2  = farProbePointAt(*jugner, 1);
        const auto* z022  = farProbePointAt(*jugner, 2);
        const auto* high  = farProbePointAt(*jugner, 3);
        const auto* stand = farProbePointAt(*jugner, 4);
        check(z020 != nullptr && !z020->lineAim && near(z020->x, 341.844f) && near(z020->y, -5.005f) && near(z020->z, 15.117f), "z020 entry");
        check(z2u2 != nullptr && !z2u2->lineAim && near(z2u2->x, -583.857f) && near(z2u2->y, -9.344f) && near(z2u2->z, -441.110f), "z2u2 entry");
        check(z022 != nullptr && !z022->lineAim && near(z022->x, -536.152f) && near(z022->y, 1.163f) && near(z022->z, 336.587f), "z022 entry");
        check(high != nullptr && !high->lineAim && near(high->x, 477.4f) && near(high->y, -38.5f) && near(high->z, 319.7f), "high ground");
        check(stand != nullptr && !stand->lineAim && near(stand->x, 591.9f) && near(stand->y, -7.6f) && near(stand->z, 560.1f), "z2w2 stand");
    }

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

    // Two local rows, neither with a mesh. The probe restarts every other tick because the hour
    // is not consumed. Each row logs once, then stays quiet until the hour turns.
    FarProbeMeshNotes notes{};
    const auto        visit = [&](const int set, const std::int64_t now) -> bool
    {
        notes = farProbeMeshCurrent(notes, now);
        if (farProbeMeshNoted(notes.mask, set))
        {
            return false;
        }
        notes.mask = farProbeMeshNote(notes.mask, set);
        return true;
    };
    check(visit(0, 1'000), "set 0 logs the first time");
    check(visit(1, 1'000), "set 1 logs the first time");
    check(!visit(0, 2'000), "set 0 stays quiet when the probe restarts");
    check(!visit(1, 2'000), "set 1 stays quiet when the probe restarts");
    check(!visit(0, kFarProbeHourMs - 1), "set 0 still quiet at the end of the hour");
    check(visit(0, kFarProbeHourMs), "set 0 logs again next hour");
    check(visit(1, kFarProbeHourMs + 1), "set 1 logs again next hour");
    check(!visit(0, kFarProbeHourMs + 2), "set 0 quiet after its new-hour log");
    check(!visit(1, kFarProbeHourMs + 2), "set 1 quiet after its new-hour log");

    FarProbeMeshNotes cleared{};
    cleared.mask = farProbeMeshNote(0, 0) | farProbeMeshNote(0, 1);
    cleared.hour = 0;
    cleared.on   = false;
    const auto fresh = farProbeMeshCurrent(cleared, 1'000);
    check(fresh.on && fresh.mask == 0, "a cleared notes block does not keep the old bits");
    check(farProbeMeshNoted(0, -1), "a negative set does not log every tick");
    check(farProbeMeshNoted(0, 32), "set 32 does not log every tick");
    check(farProbeMeshNote(0, -1) == 0 && farProbeMeshNote(0, 32) == 0, "an out-of-range set sets no bit");

    // LINESTAND: the bot 1,150 yalms from the z2w2 stand it is "stuck" at (41.5.90 Yseult, on the z022 landing).
    const auto far = stuckAtLine("Yseult", "party", "Jugner Forest",
                                 StuckAt{
                                     .bot       = { "", -535.0f, 3.6f, 335.8f, false },
                                     .target    = { "", 591.9f, -7.6f, 560.1f, false },
                                     .start     = { "", -536.0f, 1.2f, 335.8f, false },
                                     .path      = "path",
                                     .following = false,
                                     .engaged   = false,
                                 });
    check(far == "bots: stuckat Yseult (party) in Jugner Forest pos -535.0,3.6,335.8 target 591.9,-7.6,560.1 flat 1149.0 dy 11.2 "
                 "start -536.0,1.2,335.8 began 1150.0 moved 1.0 query path following no engaged no",
          "stuckat line: " + far);
    check(far.find("stuck going to") == std::string::npos, "the stuck census does not count the new line");
    const auto blank = stuckAtLine("A", "a home point", "Lower Jeuno", StuckAt{ .bot = {}, .target = {}, .start = {}, .path = "", .following = true, .engaged = true });
    check(blank.ends_with(" flat 0.0 dy 0.0 start 0.0,0.0,0.0 began 0.0 moved 0.0 query none following yes engaged yes"), "stuckat with no query: " + blank);

    // HOMEPOINT: Peggy, 41.5.96, on the Guide Stone in Lower Jeuno. The stone is a mesh piece of one polygon; the path
    // ends on its corner (Lower_Jeuno.nav), 1.3 yalms away and inside the 3 yalm stop, so no step is ever taken.
    StuckAt peggy{
        .bot       = { "", 19.9f, -2.6f, 47.0f, false },
        .target    = { "", 16.2f, -1.0f, 52.2f, false },
        .start     = { "", 19.9f, -2.6f, 47.0f, false },
        .path      = "path",
        .following = true,
        .engaged   = false,
        .probe     = { .ran = true, .stop = 3.0f, .window = 0.0f, .speed = 80, .animation = 0, .event = false,
                       .ahead = { true, true, { "", 18.99f, -1.89f, 47.67f, false } }, .back = {} },
    };
    const auto stone = stuckAtLine("Peggy", "a home point", "Lower Jeuno", peggy);
    check(stone.ends_with(" following yes engaged no ahead partial end 19.0,-1.9,47.7 off 1.3 short 5.4 back none stop 3.0 nostep yes "
                          "window 0.0 speed 80 anim 0 event no"),
          "stuckat names a path that ends at the bot's feet: " + stone);
    peggy.probe.ahead.partial = false;
    check(!stuckNoStep(peggy), "a whole path is not a no-step path");
    peggy.probe.ahead = { true, true, { "", 25.0f, -1.9f, 47.0f, false } };
    check(!stuckNoStep(peggy), "a partial path that ends past the stop distance is walked");

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "farprobe ok (" << cases << " cases)\n";
    return 0;
}
