// FAR_DEEP_SEARCH: when the deeper far search is asked, when its answer is taken, and the hourly line.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/fardeep_test.cc -o /tmp/fardeep_test && /tmp/fardeep_test

#include "bot_far_deep.h"

#include <iostream>
#include <string>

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

} // namespace

int main()
{
    using namespace bots::fardeep;

    check(enough(true, false, 0.5f), "a whole path is not asked again");
    check(!enough(true, true, 0.5f), "a partial one is");
    check(!enough(false, false, 0.0f), "and none");
    check(!enough(true, false, 900.0f), "and a path the server calls whole that was cut at its polygon limit");

    const Result none{};
    const Result shortEnd{ true, true, 998.0f };
    check(takeDeep({ true, false, 0.0f }, false, shortEnd), "a whole deep path is taken");
    check(takeDeep({ true, false, 0.0f }, true, none), "also when the server found nothing");
    check(!takeDeep(none, true, shortEnd), "no deep path keeps the server's");
    check(takeDeep({ true, true, 400.0f }, true, shortEnd), "a much nearer partial is taken");
    check(!takeDeep({ true, true, 985.0f }, true, shortEnd), "one 13 yalms nearer is not");
    check(!takeDeep({ true, true, 400.0f }, false, shortEnd), "a partial that ran out of ground is not: the goal is cut off");
    check(takeDeep({ true, true, 400.0f }, true, none), "a partial beats nothing");

    check(!plannerBeforeStand(false, 900.0f), "off keeps the stand");
    check(plannerBeforeStand(true, 201.0f) && !plannerBeforeStand(true, 200.0f), "on puts it off past 200 yalms");

    check(backToStand(true, true, false, false), "a failed plan goes back to the stand it put off");
    check(!backToStand(false, true, false, false), "not when no stand was put off");
    check(!backToStand(true, false, false, false) && !backToStand(true, true, false, true), "not before the plan is made, or while a search waits");
    check(!backToStand(true, true, true, false), "not while a route or a chain link is walked");

    Hour hour;
    check(hourLine(hour) == "bots: far deep hour: searches 0, 2048 nodes short 0, now whole 0, nearer 0, no mesh 0, deep avg 0.00 ms worst 0.00 ms", "an empty hour divides by nothing");
    hour.searches = 120;
    hour.short_   = 41;
    hour.whole    = 30;
    hour.nearer   = 6;
    hour.noMesh   = 1;
    for (int i = 0; i < 40; ++i)
    {
        hour.noteDeep(i == 7 ? 5'000'000 : 1'000'000);
    }
    check(hourLine(hour) == "bots: far deep hour: searches 120, 2048 nodes short 41, now whole 30, nearer 6, no mesh 1, deep avg 1.10 ms worst 5.00 ms", hourLine(hour));

    if (failed != 0)
    {
        std::cerr << failed << " failed of " << cases << "\n";
        return 1;
    }
    std::cout << "fardeep_test ok (" << cases << ")\n";
    return 0;
}
