// S415 R28 Part B: camp walk failures per party leader and the head-out line once per head-out (bot_camp_reach.h).
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/camp_reach_test.cc -o /tmp/camp_reach_test && /tmp/camp_reach_test

#include "bot_camp_reach.h"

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

using namespace bots::campreach;

constexpr std::int64_t  kMin     = 60'000;
constexpr std::uint16_t kGiddeus = 145;
constexpr std::uint16_t kValkurm = 103;

} // namespace

int main()
{
    const std::int64_t t0 = 1'000'000;
    {
        Memo m;
        check(avoidLeft(m, kGiddeus, t0) == 0, "nothing noted: not avoided");
        check(noteFail(m, kGiddeus, true, t0), "Selbina -> Giddeus over the hop cap: avoided at once");
        check(avoidLeft(m, kGiddeus, t0 + kMin) == kAvoidMs - kMin, "avoided for 30 min");
        check(avoidLeft(m, kGiddeus, t0 + kAvoidMs) == 0, "the avoid runs out after 30 min");
        check(avoidLeft(m, kValkurm, t0) == 0, "another zone is not avoided");
    }
    {
        Memo m;
        check(!noteFail(m, kGiddeus, false, t0) && failsOf(m, kGiddeus) == 1, "first 'stopped heading out': counted, same camp may be tried again");
        check(avoidLeft(m, kGiddeus, t0 + kMin) == 0, "one failure: not avoided");
        check(noteFail(m, kGiddeus, false, t0 + 10 * kMin), "second failure for the same camp: avoided (another camp next)");
        check(failsOf(m, kGiddeus) == 0 && avoidLeft(m, kGiddeus, t0 + 11 * kMin) > 0, "the count resets once avoided");
        check(!noteFail(m, kGiddeus, true, t0 + 12 * kMin), "a failure while avoided is not a new avoid");
    }
    {
        Memo m;
        noteFail(m, kGiddeus, false, t0);
        check(!noteFail(m, kGiddeus, false, t0 + 71 * kMin) && failsOf(m, kGiddeus) == 1, "a failure 71 min after the last starts over (R38 final: 70-min fail window)");
        noteArrived(m, kGiddeus, t0 + 72 * kMin);
        check(failsOf(m, kGiddeus) == 0 && m.zones.empty(), "arriving forgets the failures");
        noteFail(m, kValkurm, true, t0);
        noteArrived(m, kValkurm, t0 + kMin);
        check(avoidLeft(m, kValkurm, t0 + kMin) > 0, "arriving does not lift an avoid already running");
        prune(m, t0 + kAvoidMs + kFailWindowMs + 1);
        check(m.zones.empty(), "prune drops rows with nothing left");
    }
    {
        HeadSaid said;
        check(headLineDue(said, kGiddeus, t0), "first head-out to Giddeus: said");
        check(!headLineDue(said, kGiddeus, t0 + kMin), "a minute later, same camp (failed route retried): quiet");
        check(!headLineDue(said, kGiddeus, t0 + 20 * kMin), "20 min later, same camp: quiet");
        check(headLineDue(said, kValkurm, t0 + 21 * kMin), "another camp: said");
        check(headLineDue(said, kGiddeus, t0 + 22 * kMin), "back to Giddeus after another camp: said");
        check(headLineDue(said, kGiddeus, t0 + 22 * kMin + kAvoidMs), "30 min on: said again");
    }
    // ---- S415 R29 (4): a capped head-out that made progress is not a failure ----
    {
        constexpr std::uint16_t kKonschtat = 108;
        constexpr std::uint16_t kPortBastok = 236;
        constexpr std::uint16_t kSouthGus  = 107;
        constexpr std::uint16_t kNorthGus  = 106;
        Progress p;
        Memo     m;
        // A camp 25 min away (4 hops), walked in 10 min head-outs.
        progressStart(p, kKonschtat, 1, kPortBastok, 4);
        progressStart(p, kKonschtat, 1, kPortBastok, 4); // later ticks of the same head-out: no change
        check(p.fromHops == 4 && p.zones.size() == 1, "R29: the head-out's start is recorded once");
        const bool first = progressMade(p, kKonschtat, 1, kSouthGus, 2);
        check(first, "R29: capped at 10 min with 2 hops left (from 4): progress, not counted");
        if (!first)
        {
            noteFail(m, kKonschtat, false, t0);
        }
        progressStart(p, kKonschtat, 2, kSouthGus, 2);
        const bool second = progressMade(p, kKonschtat, 2, kNorthGus, 1);
        check(second, "R29: the next head-out capped at 20 min with 1 hop left: progress");
        if (!second)
        {
            noteFail(m, kKonschtat, false, t0 + 10 * kMin);
        }
        check(avoidLeft(m, kKonschtat, t0 + 21 * kMin) == 0 && failsOf(m, kKonschtat) == 0, "R29: the 25 min camp is not avoided after two capped walks");
        progressStart(p, kKonschtat, 3, kNorthGus, 1);
        check(!progressMade(p, kKonschtat, 3, kNorthGus, 1), "R29: capped with the same hops left: no progress (counts)");
        progressStart(p, kKonschtat, 4, kNorthGus, 1);
        check(!progressMade(p, kKonschtat, 4, kSouthGus, 2), "R29: further away than at the start: counts");
        check(!progressMade(p, kKonschtat, 99, kKonschtat, 0), "R29: a head-out whose start was not seen counts as before");
        check(!progressMade(p, kValkurm, 4, kSouthGus, 2), "R29: another camp's walk counts as before");
    }
    {
        // Hops unknown (no foot walk inside the cap): a zone not seen before is progress; back and forth is not.
        constexpr std::uint16_t kA = 10, kB = 11, kC = 12;
        Progress p;
        progressStart(p, kGiddeus, 1, kA, -1);
        check(progressMade(p, kGiddeus, 1, kB, -1), "R29: hops unknown, a new zone reached: progress");
        progressStart(p, kGiddeus, 2, kB, -1);
        check(!progressMade(p, kGiddeus, 2, kA, -1), "R29: hops unknown, back to a zone already seen: counts");
        progressStart(p, kGiddeus, 3, kA, -1);
        check(progressMade(p, kGiddeus, 3, kC, -1), "R29: hops unknown, a third zone: progress");
        progressStart(p, kValkurm, 4, kC, -1);
        check(p.zones.size() == 1, "R29: another camp starts a new zone list");
    }
    // ---- S415 R29 (5): the reach fallback (watchCampLevel uses startHeadOut's) ----
    {
        struct FakeAvoid
        {
            bool reach{ true };
            bool reachCut{};
        };
        FakeAvoid a;
        int       calls = 0;
        auto      pick  = [&]() -> std::optional<int> {
            ++calls;
            if (a.reach)
            {
                a.reachCut = true; // every next-band camp is ship / warp only: cut by the reach test
                return std::nullopt;
            }
            return 7;
        };
        const auto got = pickWithReachFallback(a, pick);
        check(got && *got == 7 && calls == 2 && !a.reach, "R29: nothing in walking reach: picked again without the reach test");
        FakeAvoid b;
        int       calls2 = 0;
        auto      none   = [&]() -> std::optional<int> {
            ++calls2;
            return std::nullopt;
        };
        check(!pickWithReachFallback(b, none) && calls2 == 1 && b.reach, "R29: nothing picked, nothing cut for reach: no second pick");
        FakeAvoid c;
        auto      some = [&]() -> std::optional<int> { return 3; };
        check(pickWithReachFallback(c, some) == std::optional<int>(3) && c.reach, "R29: a pick with the reach test stands");
    }

    // CAMP_POINT_SHARED_BAN: three different leaders, a 24 h ban, and points 20 yalms apart stay separate.
    {
        CampBanBook book;
        constexpr std::uint16_t kHorutoto = 194;
        const float             x         = -253.0f;
        const float             z         = 734.0f;
        check(noteCampPointFail(book, kHorutoto, x, z, 1, t0) == CampBanNote::Noted, "one leader: counted, not banned");
        check(noteCampPointFail(book, kHorutoto, x, z, 1, t0 + kMin) == CampBanNote::Noted, "the same leader again: still one leader");
        check(noteCampPointFail(book, kHorutoto, x, z, 1, t0 + 2 * kMin) == CampBanNote::Noted, "three notes from one leader do not ban");
        check(!campPointBanned(book, kHorutoto, x, z, t0 + 2 * kMin), "one leader: the point is still open");
        check(noteCampPointFail(book, kHorutoto, x, z, 2, t0 + 3 * kMin) == CampBanNote::Noted, "a second leader: not yet");
        check(noteCampPointFail(book, kHorutoto, x, z, 3, t0 + 4 * kMin) == CampBanNote::Banned, "a third leader: banned");
        check(campPointBanned(book, kHorutoto, x, z, t0 + 4 * kMin), "the ban is in force");
        check(noteCampPointFail(book, kHorutoto, x, z, 4, t0 + 5 * kMin) == CampBanNote::Held, "a later leader does not ban it again");
        const auto bannedAt = t0 + 4 * kMin;
        check(campPointBanned(book, kHorutoto, x, z, bannedAt + kCampBanMs - 1), "still banned just before 24 h");
        check(!campPointBanned(book, kHorutoto, x + 20.0f, z, bannedAt), "a point 20 yalms away is a different point");
        check(!campPointBanned(book, kHorutoto, x, z, bannedAt + kCampBanMs), "the ban expires after 24 h");

        CampBanBook later;
        check(noteCampPointFail(later, kHorutoto, x, z, 1, t0) == CampBanNote::Noted, "day-old leaders: the first");
        check(noteCampPointFail(later, kHorutoto, x, z, 2, t0 + kMin) == CampBanNote::Noted, "day-old leaders: the second");
        const auto dayLater = t0 + kMin + kCampBanMs + 1;
        check(noteCampPointFail(later, kHorutoto, x, z, 3, dayLater) == CampBanNote::Noted, "a day later the leader set starts over");
        check(!campPointBanned(later, kHorutoto, x, z, dayLater), "three leaders a day apart do not ban");
        check(later.notes == 3, "three notes, no prune yet");
        check(campPointKeyOf(kHorutoto, x, z) != campPointKeyOf(kHorutoto, x + 20.0f, z), "20 yalms is a different cell");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
