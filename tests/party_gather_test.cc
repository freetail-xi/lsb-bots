// PARTY_GATHER: the pull gate (k/N at camp, the 4-minute timeout, the off switch) and the
// present-day camp preference. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_gather_test.cc -o /tmp/party_gather_test && /tmp/party_gather_test

#include "bot_party_gather.h"

#include <chrono>
#include <iostream>
#include <string>

namespace
{

int failed = 0;

void check(const bool ok, const std::string& what)
{
    if (!ok)
    {
        std::cerr << "FAIL " << what << "\n";
        ++failed;
    }
}

} // namespace

int main()
{
    using bots::GatherStep;
    using bots::gatherNeed;
    using bots::gatherStep;
    using std::chrono::seconds;
    int cases = 0;

    // N = min(3, party size), at least 1.
    check(gatherNeed(1) == 1 && gatherNeed(2) == 2 && gatherNeed(3) == 3 && gatherNeed(6) == 3 && gatherNeed(0) == 1, "need");
    ++cases;

    // Off: every party size, every count, every wait pulls now (54082621).
    for (int size = 1; size <= 6; ++size)
    {
        for (int here = 0; here <= size; ++here)
        {
            for (const int s : { 0, 30, 239, 240, 600 })
            {
                check(gatherStep(false, false, size, here, seconds(s)) == GatherStep::Pull, "off pulls");
                check(gatherStep(false, true, size, here, seconds(s)) == GatherStep::Pull, "off exempt pulls");
            }
        }
    }
    ++cases;

    // On, party of six: waits at 0/3, 1/3, 2/3; pulls at 3/3 and above.
    for (int here = 0; here <= 6; ++here)
    {
        const auto step = gatherStep(true, false, 6, here, seconds(10));
        check(step == (here >= 3 ? GatherStep::Pull : GatherStep::Wait), "six at " + std::to_string(here));
    }
    ++cases;

    // The Adanne case: leader alone at camp 3 s after arriving, 16 s after "heading to camp". Waits.
    check(gatherStep(true, false, 6, 1, seconds(16)) == GatherStep::Wait, "adanne waits");
    // The Helane case: 30 s after joining, one at camp. Waits.
    check(gatherStep(true, false, 4, 1, seconds(30)) == GatherStep::Wait, "helane waits");
    ++cases;

    // Timeout: under 4 minutes waits, from 4 minutes on pulls anyway (Late).
    check(gatherStep(true, false, 6, 1, seconds(239)) == GatherStep::Wait, "239 s waits");
    check(gatherStep(true, false, 6, 1, seconds(240)) == GatherStep::Late, "240 s late");
    check(gatherStep(true, false, 6, 0, seconds(3600)) == GatherStep::Late, "an hour late");
    // Enough at camp wins over the clock.
    check(gatherStep(true, false, 6, 3, seconds(3600)) == GatherStep::Pull, "enough after timeout");
    ++cases;

    // Small parties: a duo needs both, a solo party needs only itself.
    check(gatherStep(true, false, 2, 1, seconds(5)) == GatherStep::Wait, "duo 1/2");
    check(gatherStep(true, false, 2, 2, seconds(5)) == GatherStep::Pull, "duo 2/2");
    check(gatherStep(true, false, 1, 1, seconds(0)) == GatherStep::Pull, "one 1/1");
    ++cases;

    // Exempt (a real player in the party, or "pull anyway"): never waits.
    check(gatherStep(true, true, 6, 0, seconds(0)) == GatherStep::Pull, "exempt");
    ++cases;

    // The line: once per change of k or N.
    {
        bots::GatherSaid said;
        check(bots::gatherSayDue(said, 1, 3), "first line");
        check(!bots::gatherSayDue(said, 1, 3), "same k/N silent");
        check(!bots::gatherSayDue(said, 1, 3), "same k/N silent again");
        check(bots::gatherSayDue(said, 2, 3), "k changed");
        check(bots::gatherSayDue(said, 1, 3), "k dropped");
        check(bots::gatherSayDue(said, 1, 2), "N changed");
        bots::GatherSaid fresh;
        check(bots::gatherSayDue(fresh, 0, 3), "fresh clock says 0/3");
    }
    ++cases;

    // Camp choice. Off keeps everything. On, only from the meet town, and only when a present-day camp fits.
    {
        using bots::PastCampWhy;
        using bots::dropPastCamps;
        using bots::pastCampWhy;
        for (const bool meet : { false, true })
        {
            for (int past = 0; past <= 2; ++past)
            {
                for (int present = 0; present <= 2; ++present)
                {
                    check(!dropPastCamps(pastCampWhy(false, meet, past, present)), "off keeps [S]");
                    const auto why  = pastCampWhy(true, meet, past, present);
                    const bool want = meet && past > 0 && present > 0;
                    check(dropPastCamps(why) == want, "on drop " + std::to_string(meet) + std::to_string(past) + std::to_string(present));
                }
            }
        }
        check(pastCampWhy(true, true, 2, 0) == PastCampWhy::OnlyPast, "only [S] stays");
        check(pastCampWhy(true, true, 0, 3) == PastCampWhy::NoPast, "no [S]");
        check(pastCampWhy(true, false, 2, 3) == PastCampWhy::NotMeetTown, "not meet town");
        check(std::string(bots::pastCampText(PastCampWhy::PresentFits)) == "present-day camp preferred over [S]", "reason text");
        check(std::string(bots::pastCampText(PastCampWhy::Off)).empty() && std::string(bots::pastCampText(PastCampWhy::NotMeetTown)).empty(), "silent reasons");
    }
    ++cases;

    if (failed != 0)
    {
        std::cerr << failed << " failed\n";
        return 1;
    }
    std::cout << "party_gather ok (" << cases << " cases)\n";
    return 0;
}
