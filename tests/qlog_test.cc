// Quest and mission progress lines: counters, diffs, and the text the log prints.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/qlog_test.cc -o /tmp/qlog_test && /tmp/qlog_test

#include "bot_qlog.h"

#include <iostream>
#include <string>

int gFailed = 0;
int gPassed = 0;

void check(const bool ok, const char* name, const std::string& detail = {})
{
    if (ok)
    {
        ++gPassed;
        std::cout << "PASS  " << name << "  " << detail << "\n";
        return;
    }
    ++gFailed;
    std::cout << "FAIL  " << name << "  " << detail << "\n";
}

using namespace bots::qlog;

auto lady() -> int
{
    return findQuest(4, 10);
}

auto bag() -> int
{
    return findQuest(3, 27);
}

auto defiant() -> int
{
    return findQuest(3, 128);
}

int main()
{
    check(lady() >= 0 && bag() >= 0 && defiant() >= 0, "known quests are in the table");
    check(findQuest(3, 4) >= 0 && kQuests[static_cast<std::size_t>(findQuest(3, 4))].track == Track::Licence, "chocobo licence row");
    check(std::string(kQuests[static_cast<std::size_t>(lady())].name) == "The Old Lady", "old lady name");

    check(questStepLine("Ada", "The Old Lady", 0, 1, "progress") == "bots: Ada quest The Old Lady step 0 -> 1 (progress)", "quest step line");
    check(questStepLine("Ada", "The Old Lady", -1, 0, "accepted") == "bots: Ada quest The Old Lady step -1 -> 0 (accepted)", "quest accept line");
    check(missionStepLine("Ada", "sandoria", 0, 1, 2, "sandy 1-1 trade") == "bots: Ada mission sandoria 0 step 1 -> 2 (sandy 1-1 trade)",
          "mission step line");
    check(rankStepLine("Ada", "bastok", 2, 3) == "bots: Ada mission bastok rank step 2 -> 3 (rank)", "rank step line");
    check(doneLine("Ada", "The Old Lady", 2) == "bots: Ada completes The Old Lady (2 h since start)", "done line");
    check(doneLine("Ada", "mission sandoria 0", 0) == "bots: Ada completes mission sandoria 0 (0 h since start)", "mission done line");
    check(doneLine("Ada", "unlock PLD", 5) == "bots: Ada completes unlock PLD (5 h since start)", "unlock done line");
    check(goalLine("Ada", "WAR to 10", "subjob quest") == "bots: Ada goal WAR to 10 -> subjob quest", "goal line");
    check(goalLine("Ada", "none", "WAR to 10") == "bots: Ada goal none -> WAR to 10", "goal from none");

    check(hoursSince(0, 7200) == 0, "no start: 0 h");
    check(hoursSince(1000, 1000) == 0, "same instant: 0 h");
    check(hoursSince(1000, 4599) == 0, "under an hour: 0 h");
    check(hoursSince(1000, 4600) == 1, "one hour");
    check(hoursSince(1000, 1000 + 3 * 3600) == 3, "three hours");
    check(breakNumber(50) == 0 && breakNumber(55) == 1 && breakNumber(75) == 5 && breakNumber(99) == 10, "genkai to break number");
    check(std::string(unlockTitle(0)) == "support job" && std::string(unlockTitle(7)) == "unlock PLD", "unlock titles");
    check(std::string(missionTitle(0, 2)) == "mission sandoria 2", "mission title");
    check(std::string(limitTitle(1)) == "limit break 1", "limit title");

    Hour hour;
    check(censusLine(hour) == "bots: quests: 0 steps, 0 completed (last hour); subjob 0, LB 0, rank3+ 0, bag 0", "empty census");

    View before;
    View after;
    check(diff(before, after).empty(), "equal snapshots: no lines");

    const auto at = static_cast<std::size_t>(lady());
    after.quests[at].status = 1;
    after.quests[at].step   = 0;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::QuestStep && changes[0].from == -1 && changes[0].to == 0 && changes[0].why == Why::Accepted &&
                  changes[0].track == Track::Subjob,
              "accept is a step");
    }

    before                    = after;
    after.quests[at].step     = 1;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::QuestStep && changes[0].from == 0 && changes[0].to == 1 && changes[0].why == Why::Progress,
              "prog is a step");
        hour.add(changes[0]);
    }

    before                  = after;
    after.quests[at].status = 2;
    after.quests[at].step   = -1;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::QuestDone && changes[0].track == Track::Subjob, "quest finish");
        hour.add(changes[0]);
        check(hour.steps == 1 && hour.completed == 1 && hour.subjob == 1, "subjob finish counts completed and subjob");
    }

    // Dropping a quest is not a finish.
    before                  = View{};
    after                   = View{};
    before.quests[at].status = 1;
    before.quests[at].step   = 1;
    after.quests[at].status  = 0;
    check(diff(before, after).empty(), "abandoned quest is not a finish");

    const auto bagAt = static_cast<std::size_t>(bag());
    before           = View{};
    after            = View{};
    before.quests[bagAt].status = 1;
    before.quests[bagAt].step   = 0;
    after.quests[bagAt].status  = 2;
    {
        const auto changes = diff(before, after);
        Hour       bags;
        check(changes.size() == 1 && changes[0].track == Track::Bag, "bag finish");
        bags.add(changes[0]);
        check(bags.bag == 1 && bags.completed == 1 && bags.lb == 0 && bags.subjob == 0, "bag counter");
    }

    const auto lbAt = static_cast<std::size_t>(defiant());
    before          = View{};
    after           = View{};
    before.quests[lbAt].status = 1;
    after.quests[lbAt].status  = 2;
    after.genkai               = 55;
    before.genkai              = 50;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 2, "lb quest and genkai both reported");
        int echoes = 0;
        Hour lb;
        for (const auto& change : changes)
        {
            if (genkaiEcho(changes, change))
            {
                ++echoes;
                continue;
            }
            lb.add(change);
        }
        check(echoes == 1, "genkai line is the echo of the quest finish");
        check(lb.lb == 1 && lb.completed == 1, "one LB finish after dropping the echo");
    }

    before = View{};
    after  = View{};
    after.genkai  = 60;
    before.genkai = 55;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::Genkai && changes[0].index == 2, "genkai alone is limit break 2");
        check(!genkaiEcho(changes, changes[0]), "no quest finish: keep the genkai line");
    }

    before                         = View{};
    after                          = View{};
    after.mission[0].current       = 0;
    after.mission[0].status        = 0;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::MissionStep && changes[0].why == Why::Accepted && changes[0].from == -1 && changes[0].to == 0 &&
                  changes[0].nation == 0 && changes[0].index == 0,
              "mission accept");
    }

    before                  = after;
    after.mission[0].status = 2;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::MissionStep && changes[0].from == 0 && changes[0].to == 2 && changes[0].why == Why::Status,
              "mission status step");
        ActHint hint;
        hint.mission = true;
        hint.nation  = 0;
        check(std::string(happenedWord(changes[0], hint, "sandy 1-1 trade")) == "sandy 1-1 trade", "fact name when the trip matches");
        check(std::string(happenedWord(changes[0], ActHint{}, "sandy 1-1 trade")) == "status", "fact name ignored for a different trip");
        hint.subjob = true;
        hint.mission = false;
        Change quest;
        quest.ev    = Ev::QuestStep;
        quest.track = Track::Subjob;
        quest.why   = Why::Progress;
        check(std::string(happenedWord(quest, hint, "The Old Lady")) == "The Old Lady", "subjob fact name");
    }

    before                        = after;
    after.mission[0].current      = kNoMission;
    after.mission[0].complete     = 1ull << 0;
    after.mission[0].status       = 0;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::MissionDone && changes[0].index == 0, "mission complete bit");
    }

    before                    = View{};
    after                     = View{};
    before.mission[1].current = 3;
    after.mission[1].current  = kNoMission;
    check(diff(before, after).empty(), "leaving a mission without the complete bit is not a finish");

    before                     = View{};
    after                      = View{};
    after.mission[2].complete  = 1ull << 4;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::MissionDone && changes[0].index == 4 && changes[0].nation == 2,
              "a mission finished inside the minute still sets its complete bit");
    }

    before                   = View{};
    after                    = View{};
    before.mission[0].current = 1;
    before.mission[0].status  = 3;
    before.mission[0].varKey  = 4;
    before.mission[0].var     = 1;
    after                     = before;
    after.mission[0].var      = 6;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::MissionStep && changes[0].from == 1 && changes[0].to == 6 && changes[0].why == Why::Progress,
              "mission var step when status stays");
    }

    before                 = View{};
    after                  = View{};
    before.mission[2].rank = 2;
    after.mission[2].rank  = 3;
    {
        const auto changes = diff(before, after);
        Hour       ranks;
        check(changes.size() == 1 && changes[0].ev == Ev::Rank && changes[0].from == 2 && changes[0].to == 3, "rank step");
        ranks.add(changes[0]);
        check(ranks.steps == 1 && ranks.rank3 == 1 && ranks.completed == 0, "rank 3 counts rank3+ and a step");
    }

    before            = View{};
    after             = View{};
    before.mission[0].rank = 3;
    after.mission[0].rank  = 4;
    {
        Hour ranks;
        ranks.add(diff(before, after)[0]);
        check(ranks.rank3 == 0 && ranks.steps == 1, "rank 4 is a step, not another rank3+");
    }

    before           = View{};
    after            = View{};
    after.unlocked   = 1u << 7;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::Unlock && changes[0].index == 7, "PLD unlock bit");
        Hour jobs;
        jobs.add(changes[0]);
        check(jobs.completed == 1 && jobs.subjob == 0, "unlock counts completed");
    }

    before          = View{};
    after           = View{};
    after.unlocked  = 1u;
    {
        const auto changes = diff(before, after);
        check(changes.size() == 1 && changes[0].ev == Ev::Unlock && changes[0].index == 0 && changes[0].track == Track::Subjob, "support job bit");
    }

    // A bit already set is not a new unlock.
    before          = after;
    check(diff(before, after).empty(), "same unlock bits: quiet");

    // Grok merge fix round (agy #13): Prelude to Puissance finishes on the limit track but is not a break.
    {
        const int prelude = findQuest(3, 170);
        const int beyond  = findQuest(3, 137);
        check(prelude >= 0 && beyond >= 0, "prelude and beyond infinity rows");
        Hour  lbs;
        Change done;
        done.ev    = Ev::QuestDone;
        done.track = Track::Limit;
        done.index = static_cast<uint16_t>(prelude);
        lbs.add(done);
        check(lbs.lb == 0 && lbs.completed == 1, "prelude: completed, no LB");
        done.index = static_cast<uint16_t>(beyond);
        lbs.add(done);
        check(lbs.lb == 1 && lbs.completed == 2, "beyond infinity: one LB");
    }

    // Grok merge fix round (Claude #9): a gap of more than five minutes re-baselines.
    check(!rebaseline(60) && !rebaseline(300), "a minute or five: diff");
    check(rebaseline(301) && rebaseline(3600), "past five minutes: baseline");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
