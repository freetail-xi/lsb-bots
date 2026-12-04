// PARTY_GATHER: the pull gate (k/N at camp, the 4-minute timeout, the off switch) and the
// present-day camp preference. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/party_gather_test.cc -o /tmp/party_gather_test && /tmp/party_gather_test

#include "bot_party_gather.h"

#include <chrono>
#include <iostream>
#include <string>
#include <vector>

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

    // The gate holds only the first pull after a heading. A member dying mid-camp does not stall
    // the party; the next heading (a wipe's "heading back") starts a fresh hold.
    {
        using bots::gatherGate;
        bool done = false;
        check(gatherGate(true, done, false, 6, 1, seconds(10)) == GatherStep::Wait && !done, "first pull waits");
        check(gatherGate(true, done, false, 6, 3, seconds(40)) == GatherStep::Pull && done, "three at camp pull, done");
        check(gatherGate(true, done, false, 6, 1, seconds(90)) == GatherStep::Pull, "member died: next pull does not wait");
        check(gatherGate(true, done, false, 6, 0, seconds(100)) == GatherStep::Pull, "none at camp: still no wait");
        done = false; // the wipe's "heading back"
        check(gatherGate(true, done, false, 6, 1, seconds(5)) == GatherStep::Wait, "wipe return waits again");
        check(gatherGate(true, done, false, 6, 1, seconds(240)) == GatherStep::Late && done, "late lets one through, done");
        check(gatherGate(true, done, false, 6, 1, seconds(241)) == GatherStep::Pull, "after late: Pull");
        bool exemptDone = false;
        check(gatherGate(true, exemptDone, true, 6, 0, seconds(0)) == GatherStep::Pull && exemptDone, "exempt pull marks done");
        bool offDone = false;
        check(gatherGate(false, offDone, false, 6, 0, seconds(0)) == GatherStep::Pull && !offDone, "off pulls, done untouched");
    }
    ++cases;

    // Camp choice with local and remote lists (pickPartyCamp, split mode). The coverage test reads
    // the local list before any [S] drop; each list applies the preference; the logged reason comes
    // from the camp actually returned.
    {
        using bots::PastCampWhy;
        using bots::preferPresentRows;
        using bots::returnedCampWhy;
        struct Camp
        {
            int  zone;
            bool past;
        };
        const auto isPast = [](const Camp& c) { return c.past; };
        // pickPartyCamp's order, with a covers flag per local camp.
        struct Pick
        {
            int         zone{ -1 };
            PastCampWhy why{ PastCampWhy::Off };
        };
        const auto pick = [&](const bool on, const bool meet, std::vector<Camp> local, const std::vector<bool>& covers, std::vector<Camp> remote) -> Pick
        {
            bool anyCovers = false;
            for (const bool c : covers)
            {
                anyCovers = anyCovers || c;
            }
            if (local.empty() || !anyCovers)
            {
                const auto listWhy = preferPresentRows(on, meet, remote, isPast);
                if (!remote.empty())
                {
                    return Pick{ remote.front().zone, returnedCampWhy(listWhy, on && remote.front().past) };
                }
                if (local.empty())
                {
                    return Pick{};
                }
            }
            const auto why = preferPresentRows(on, meet, local, isPast);
            return Pick{ local.front().zone, why };
        };
        // The audit case: the only covering local camp is [S] (West Sarutabaruta [S] = 95), the present
        // one is not covered. Coverage on the whole list keeps the party local; the drop then picks
        // the present-day camp, and the reason names it. 78ee617 dropped first and went remote to [S].
        {
            const auto p = pick(true, true, { { 95, true }, { 115, false } }, { true, false }, { { 84, true } });
            check(p.zone == 115 && p.why == PastCampWhy::PresentFits, "covering [S] keeps local, present picked");
        }
        // Remote: a present-day remote beats a better-ranked [S] one.
        {
            const auto p = pick(true, true, {}, {}, { { 84, true }, { 103, false } });
            check(p.zone == 103 && p.why == PastCampWhy::PresentFits, "remote prefers present-day");
        }
        // Remote: only [S] fits, it stays, and the reason says so (not "no [S] camp fits").
        {
            const auto p = pick(true, true, {}, {}, { { 84, true } });
            check(p.zone == 84 && p.why == PastCampWhy::OnlyPast, "remote only [S]");
            check(std::string(bots::pastCampText(p.why)) == "only [S] camps fit", "remote only [S] text");
        }
        // Remote, no [S] on the list: "no [S] camp fits".
        {
            const auto p = pick(true, true, {}, {}, { { 103, false } });
            check(p.zone == 103 && p.why == PastCampWhy::NoPast, "remote no [S]");
        }
        // Not from the meet town, or the switch off: the lists are untouched, the reason silent.
        {
            const auto p = pick(true, false, {}, {}, { { 84, true }, { 103, false } });
            check(p.zone == 84 && p.why == PastCampWhy::NotMeetTown, "not meet town keeps remote [S]");
            const auto q = pick(false, true, { { 95, true }, { 115, false } }, { true, false }, { { 84, true } });
            check(q.zone == 95 && q.why == PastCampWhy::Off, "off keeps local [S] first");
            const auto r = pick(false, true, {}, {}, { { 84, true }, { 103, false } });
            check(r.zone == 84 && r.why == PastCampWhy::Off, "off keeps remote ranking");
        }
        // pickTableCamp: no local row, the remote pin's own reason is the one logged.
        {
            std::vector<Camp> remote{ { 84, true } };
            const auto        listWhy = preferPresentRows(true, true, remote, isPast);
            check(returnedCampWhy(listWhy, remote.front().past) == PastCampWhy::OnlyPast, "table remote [S] named");
        }
        // returnedCampWhy table.
        check(returnedCampWhy(PastCampWhy::Off, true) == PastCampWhy::Off, "ret off");
        check(returnedCampWhy(PastCampWhy::NotMeetTown, true) == PastCampWhy::NotMeetTown, "ret not meet");
        check(returnedCampWhy(PastCampWhy::NoPast, false) == PastCampWhy::NoPast, "ret no past");
        check(returnedCampWhy(PastCampWhy::PresentFits, false) == PastCampWhy::PresentFits, "ret present");
        check(returnedCampWhy(PastCampWhy::OnlyPast, true) == PastCampWhy::OnlyPast, "ret only past");
        // preferPresentRows off leaves the list alone.
        std::vector<Camp> rows{ { 84, true }, { 103, false } };
        check(preferPresentRows(false, true, rows, isPast) == PastCampWhy::Off && rows.size() == 2, "rows off untouched");
        check(preferPresentRows(true, true, rows, isPast) == PastCampWhy::PresentFits && rows.size() == 1 && rows.front().zone == 103, "rows on dropped");
    }
    ++cases;

    // S4142R: the party size across map processes, and the "gathered" line.
    {
        using bots::gatherPassSay;
        using bots::gatherSize;
        // One map: the heading's known size is 0, the live count is N's source.
        check(gatherSize(6, 0) == 6 && gatherNeed(gatherSize(6, 0)) == 3, "size one map");
        // Split: the leader lands first and is alone in members; the heading counted six.
        check(gatherSize(1, 6) == 6 && gatherNeed(gatherSize(1, 6)) == 3, "size split leader first");
        // Members already landed are counted live; a stale smaller count never lowers N.
        check(gatherSize(4, 2) == 4, "size live wins when larger");
        // That leader waits at 1/3 instead of pulling at 1/1 (sync41.4.1 Adanne, a member on another map).
        bool done = false;
        check(bots::gatherGate(true, done, false, gatherSize(1, 6), 1, seconds(5)) == GatherStep::Wait && !done, "split leader alone waits");
        // The first pass with enough at camp says "gathered" once; a later pull does not.
        done           = false;
        const bool was = done;
        const auto st  = bots::gatherGate(true, done, false, 6, 6, seconds(2));
        check(st == GatherStep::Pull && done && gatherPassSay(true, was, false, st), "gathered said on first pass");
        const bool was2 = done;
        const auto st2  = bots::gatherGate(true, done, false, 6, 6, seconds(90));
        check(st2 == GatherStep::Pull && !gatherPassSay(true, was2, false, st2), "gathered not said again");
        // Exempt, Wait, Late, and off say nothing.
        check(!gatherPassSay(true, false, true, GatherStep::Pull), "gathered exempt quiet");
        check(!gatherPassSay(true, false, false, GatherStep::Wait), "gathered wait quiet");
        check(!gatherPassSay(true, false, false, GatherStep::Late), "gathered late quiet");
        check(!gatherPassSay(false, false, false, GatherStep::Pull), "gathered off quiet");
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
