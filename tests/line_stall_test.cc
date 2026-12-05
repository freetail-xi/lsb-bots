// S415 R12: the learned per-line stall penalty (bot_stall.h LineStall). Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/line_stall_test.cc -o /tmp/line_stall_test && /tmp/line_stall_test

#include "bot_stall.h"

#include <cmath>
#include <cstdint>
#include <iostream>
#include <string>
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

auto near(const float a, const float b, const float eps = 0.01f) -> bool
{
    return std::fabs(a - b) <= eps;
}

} // namespace

int main()
{
    using namespace bots;
    constexpr std::int64_t kMin = 60'000;

    // Decay: halves every half-life, never grows, nothing from nothing.
    check(near(lineStallDecayed(4.0f, 0, kLineStallHalfLifeMs), 2.0f), "decay one half-life");
    check(near(lineStallDecayed(4.0f, 0, 2 * kLineStallHalfLifeMs), 1.0f), "decay two half-lives");
    check(near(lineStallDecayed(4.0f, 1000, 1000), 4.0f), "decay no time");
    check(near(lineStallDecayed(4.0f, 5000, 1000), 4.0f), "decay clock behind");
    check(lineStallDecayed(0.0f, 0, kMin) == 0.0f, "decay zero");

    // Penalty: the first stall is free, then 60 s each, capped at 600 s.
    check(lineStallPenalty(0.0f) == 0.0f, "pen none");
    check(lineStallPenalty(1.0f) == 0.0f, "pen one stall free");
    check(near(lineStallPenalty(2.0f), 60.0f), "pen two stalls");
    check(near(lineStallPenalty(3.5f), 150.0f), "pen fractional");
    check(near(lineStallPenalty(39.0f), kLineStallMax), "pen capped (the 41.5.9 hour's 39 stalls)");

    // Learning: one row, stalls add one on top of the decayed score.
    LineStall row;
    check(near(lineStallAdd(row, 0), 1.0f) && row.stalls == 1, "add first");
    check(lineStallPenaltyAt(row, 0) == 0.0f, "first stall no penalty");
    check(!lineStallLogDue(row, lineStallPenalty(row.score), 0), "no log without a penalty");
    check(near(lineStallAdd(row, kMin), 2.0f, 0.05f) && row.stalls == 2, "add second a minute later");
    const float pen2 = lineStallPenaltyAt(row, kMin);
    check(pen2 > 55.0f && pen2 <= 60.0f, "second stall penalty about 60");
    check(lineStallLogDue(row, pen2, kMin), "first penalty logs");
    row.loggedPen = pen2;
    row.loggedMs  = kMin;
    lineStallAdd(row, kMin + 1000);
    const float pen3 = lineStallPenaltyAt(row, kMin + 1000);
    check(pen3 >= pen2 + kLineStallSeconds - 1.0f, "third stall adds about 60");
    check(lineStallLogDue(row, pen3, kMin + 1000), "a whole stall's growth logs again");
    row.loggedPen = pen3;
    row.loggedMs  = kMin + 1000;
    check(!lineStallLogDue(row, pen3 + 10.0f, kMin + 2000), "small growth inside a minute quiet");
    check(lineStallLogDue(row, pen3 + 10.0f, 3 * kMin), "small growth after a minute logs");
    check(!lineStallLogDue(row, pen3 - 10.0f, 10 * kMin), "falling penalty quiet");

    // The penalty fades with no new stalls: an hour (two half-lives) takes 3 stalls to 0.75, under the free one.
    check(lineStallPenaltyAt(row, kMin + 1000 + 2 * kLineStallHalfLifeMs) == 0.0f, "penalty fades");

    // A cross pays back half a stall, never below zero.
    LineStall crossed;
    lineStallAdd(crossed, 0);
    lineStallAdd(crossed, 0);
    lineStallAdd(crossed, 0);
    check(near(lineStallCross(crossed, 0), 2.5f), "cross credit");
    check(near(lineStallPenaltyAt(crossed, 0), 90.0f), "cross lowers the penalty");
    for (int i = 0; i < 10; ++i)
    {
        lineStallCross(crossed, 0);
    }
    check(crossed.score == 0.0f && crossed.score <= kLineStallForget, "crosses floor at zero (row dropped)");

    // Saturation stays bounded however many stalls come in.
    LineStall busy;
    for (int i = 0; i < 200; ++i)
    {
        lineStallAdd(busy, i * 1000);
    }
    check(near(lineStallPenaltyAt(busy, 200 * 1000), kLineStallMax), "busy line capped");
    check(busy.stalls == 200, "busy count");

    // S415 R13: decayed rows are dropped when read.
    {
        LineStall old;
        lineStallAdd(old, 0);
        check(!lineStallForgotten(old, 0), "fresh row kept");
        check(lineStallForgotten(old, 5 * kLineStallHalfLifeMs), "row decayed to nothing dropped on read");
    }

    // S415 R13: the order of candidate lines (nearestExit: next-best line, partyStallRetry, takeNextLine).
    {
        // The z2y6 case: the stalling line is the shorter walk, the other line wins once it is penalised.
        const std::vector<LineOption> lines{ { 10, 120.0f, 600.0f }, { 11, 300.0f, 0.0f } };
        check(lineStallPick(lines) == 11u, "penalised line ordered after a longer clean one");
        const std::vector<LineOption> light{ { 10, 120.0f, 60.0f }, { 11, 300.0f, 0.0f } };
        check(lineStallPick(light) == 10u, "a small penalty does not outweigh a much longer walk");
        const std::vector<LineOption> clean{ { 10, 120.0f, 0.0f }, { 11, 300.0f, 0.0f } };
        check(lineStallPick(clean) == 10u, "no penalty: nearest line");
        const std::vector<LineOption> tie{ { 10, 100.0f, 0.0f }, { 11, 100.0f, 0.0f } };
        check(lineStallPick(tie) == 10u, "equal: the first");
        check(!lineStallPick({}).has_value(), "no lines");
        check(near(lineOrderSeconds({ 1, 50.0f, 120.0f }), 170.0f), "order seconds");
    }

    // S415 R13: the alternative-line re-plan.
    {
        const std::vector<LineOption> others{ { 21, 400.0f, 0.0f }, { 22, 100.0f, 600.0f } };
        check(!lineStallAltPick(0.0f, others).has_value(), "a clean chosen line asks no re-plan");
        check(lineStallAltPick(300.0f, others) == 21u, "a lighter line into the same zone");
        check(!lineStallAltPick(300.0f, { { 22, 100.0f, 600.0f } }).has_value(), "only heavier lines: no re-plan");
        check(!lineStallAltPick(600.0f, { { 22, 100.0f, 600.0f } }).has_value(), "an equal penalty is no alternative");
        check(!lineStallAltPick(600.0f, {}).has_value(), "the only line into that zone: no re-plan");
        check(lineStallAltPick(600.0f, { { 21, 500.0f, 60.0f }, { 23, 450.0f, 120.0f } }) == 21u, "best by walk plus penalty");

        // The re-plan's result: only a plan over another line between the same two zones replaces the original.
        check(lineStallAltTaken(true, true, true, false, 0.0f, 600.0f), "re-plan over the other line taken");
        check(!lineStallAltTaken(false, false, false, false, 0.0f, 600.0f), "re-plan Over or None: original kept");
        check(!lineStallAltTaken(true, false, false, false, 0.0f, 600.0f), "re-plan by warp or ride only: original kept");
        check(!lineStallAltTaken(true, true, false, false, 0.0f, 600.0f), "re-plan into another zone: original kept");
        check(!lineStallAltTaken(true, true, true, true, 0.0f, 600.0f), "re-plan over the same line: original kept");
        check(!lineStallAltTaken(true, true, true, false, 600.0f, 600.0f), "re-plan over an equally penalised line: original kept");
        check(!lineStallAltTaken(true, true, true, false, 0.0f, 0.0f), "penalty gone meanwhile: original kept");
    }

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "line_stall ok (" << cases << " cases)\n";
    return 0;
}
