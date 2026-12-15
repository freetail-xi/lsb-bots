// Subjob level-first. Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/subjob_test.cc -o /tmp/subjob_test && /tmp/subjob_test

#include "bot_subjob.h"

#include <iostream>
#include <string>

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

namespace sj = bots::subjob;
namespace qg = bots::questgroup;

int main()
{
    // Switch off: the old walk, whatever the mob and the road.
    check(sj::take(false, 18, 30, qg::kVeryTough, false, false) == sj::Take::Now, "off: no path, Very Tough, still the old walk");
    check(sj::take(false, 18, 30, qg::kTough, true, false) == sj::Take::Now, "off: Tough with a path stays the old walk");
    check(sj::take(false, 30, 30, qg::kTough, true, false) == sj::Take::Now, "off: at the solo level stays the old walk");

    // A helper's yes is the party farm. The solo refusal does not apply.
    check(sj::take(true, 18, 30, qg::kVeryTough, false, true) == sj::Take::Now, "helper yes: no path still walks");
    check(sj::take(true, 18, 30, 7, true, true) == sj::Take::Now, "helper yes: Incredibly Tough still walks");

    // Under the solo level: above Even Match, or no walk, levels first.
    check(sj::take(true, 18, 30, qg::kTough, true, false) == sj::Take::LevelFirst, "lv 18 Tough: levels first");
    check(sj::take(true, 18, 30, qg::kVeryTough, true, false) == sj::Take::LevelFirst, "lv 18 Very Tough: levels first");
    check(sj::take(true, 18, 30, 7, true, false) == sj::Take::LevelFirst, "lv 18 Incredibly Tough: levels first");
    check(sj::take(true, 29, 30, qg::kTough, true, false) == sj::Take::LevelFirst, "one under the solo level: levels first");
    check(sj::take(true, 18, 30, 0, false, false) == sj::Take::LevelFirst, "lv 18 no source: levels first");
    check(sj::take(true, 18, 30, qg::kEvenMatch, false, false) == sj::Take::LevelFirst, "lv 18 Even Match but no walk: levels first");
    check(sj::take(true, 18, 30, qg::kEvenMatch, true, false) == sj::Take::Now, "lv 18 Even Match with a walk: takes it");
    check(sj::take(true, 18, 30, 3, true, false) == sj::Take::Now, "lv 18 easier than Even Match: takes it");

    // At the solo level: Tough is a solo farm. Above Tough stays the old refusal. No walk is tried.
    check(sj::take(true, 30, 30, qg::kTough, true, false) == sj::Take::SoloNow, "lv 30 Tough: solos it");
    check(sj::take(true, 30, 30, qg::kEvenMatch, true, false) == sj::Take::SoloNow, "lv 30 Even Match: solos it");
    check(sj::take(true, 36, 30, qg::kTough, true, false) == sj::Take::SoloNow, "above the solo level, Tough: solos it");
    check(sj::take(true, 30, 30, qg::kVeryTough, true, false) == sj::Take::Now, "lv 30 Very Tough: the old refusal");
    check(sj::take(true, 30, 30, 7, true, false) == sj::Take::Now, "lv 30 Incredibly Tough: the old refusal");
    check(sj::take(true, 30, 30, 0, false, false) == sj::Take::Now, "lv 30 no walk: tries the step");

    // allowTough relaxes the even-only farm refusal. It does not refuse a mob the old rule kept.
    check(!qg::runnerFarmRefused(true, false, qg::kTough, true, true), "allow tough: Tough, even-only, kept");
    check(qg::runnerFarmRefused(true, false, qg::kVeryTough, true, true), "allow tough: Very Tough, even-only, still refused");
    check(!qg::runnerFarmRefused(false, false, qg::kVeryTough, false, true), "allow tough: Very Tough with both farm switches off stays kept");
    check(!qg::runnerFarmRefused(true, true, qg::kVeryTough, true, true), "allow tough: a party is never refused");
    check(qg::runnerFarmRefused(true, false, qg::kTough, true, false), "allow tough off: Tough, even-only, refused");

    qg::FarmCandidate tough;
    tough.up       = true;
    tough.prefer   = true;
    tough.conKnown = true;
    tough.con      = qg::kTough;
    qg::FarmCandidate easier;
    easier.up       = true;
    easier.here     = true;
    easier.conKnown = true;
    easier.con      = qg::kEvenMatch;
    check(qg::farmSpotIndex({ tough }, true, true) == 0, "allow tough: a Tough preferred spawn is kept");
    check(qg::farmSpotIndex({ tough }, true, false) == -1, "allow tough off: that Tough spawn is skipped");
    check(qg::farmSpotIndex({ tough, easier }, true, false) == 1, "allow tough off: the Even Match spawn remains");

    // Ask. The switch off sends nothing. A fight, a cutscene, an open ask, the cooldown, or a step
    // already asked also sends nothing.
    check(sj::mayAsk(false, true, true, false, false, false, false, false) == sj::Ask::Skip, "ask off: no tell");
    check(sj::mayAsk(true, false, true, false, false, false, false, false) == sj::Ask::Skip, "ask: nobody online");
    check(sj::mayAsk(true, true, false, false, false, false, false, false) == sj::Ask::Skip, "ask: not in this zone or region");
    check(sj::mayAsk(true, true, true, true, false, false, false, false) == sj::Ask::Skip, "ask: in combat");
    check(sj::mayAsk(true, true, true, false, true, false, false, false) == sj::Ask::Skip, "ask: in an event");
    check(sj::mayAsk(true, true, true, false, false, true, false, false) == sj::Ask::Skip, "ask: this player already has an open ask");
    check(sj::mayAsk(true, true, true, false, false, false, true, false) == sj::Ask::Skip, "ask: still inside 2 hours");
    check(sj::mayAsk(true, true, true, false, false, false, false, true) == sj::Ask::Skip, "ask: this bot already asked for this step");
    check(sj::mayAsk(true, true, true, false, false, false, false, false) == sj::Ask::Send, "ask: one tell");

    // Reply. No is the decline list. Yes is a short agreement, a join phrase, or a hunt-help phrase.
    check(sj::heardReply("yes") == sj::HeardReply::Yes, "reply: yes");
    check(sj::heardReply("Sure") == sj::HeardReply::Yes, "reply: sure");
    check(sj::heardReply("not ok") == sj::HeardReply::Wait, "reply: not ok is not a yes");
    check(sj::heardReply("no") == sj::HeardReply::No, "reply: no");
    check(sj::heardReply("sorry, busy") == sj::HeardReply::No, "reply: sorry");
    check(sj::heardReply("invite me") == sj::HeardReply::Yes, "reply: a join phrase");
    check(sj::heardReply("help me farm") == sj::HeardReply::Yes, "reply: a hunt-help phrase");
    check(sj::heardReply("I'll help") == sj::HeardReply::Yes, "reply: I'll help");
    check(sj::heardReply("what are you doing later") == sj::HeardReply::Wait, "reply: not an answer");
    check(sj::heardReply("no problem") == sj::HeardReply::Yes, "reply: no problem");
    check(sj::heardReply("No worries") == sj::HeardReply::Yes, "reply: no worries");
    check(sj::heardReply("sure no prob") == sj::HeardReply::Yes, "reply: sure no prob");
    check(sj::heardReply("im ok thanks") == sj::HeardReply::No, "reply: im ok thanks");
    check(sj::heardReply("i'm good") == sj::HeardReply::No, "reply: i'm good");
    check(sj::heardReply("nah") == sj::HeardReply::No, "reply: nah");

    check(sj::askOutcome(sj::HeardReply::Yes, true, false, false) == sj::HeardReply::Yes, "outcome: a yes is not silence");
    check(sj::askOutcome(sj::HeardReply::Wait, true, false, false) == sj::HeardReply::No, "outcome: 3 minutes of silence levels");
    check(sj::askOutcome(sj::HeardReply::No, false, false, false) == sj::HeardReply::No, "outcome: a no levels");
    check(sj::askOutcome(sj::HeardReply::Wait, false, true, false) == sj::HeardReply::No, "outcome: the player left");
    check(sj::askOutcome(sj::HeardReply::Wait, true, true, true) == sj::HeardReply::Yes, "outcome: they joined");
    check(sj::askOutcome(sj::HeardReply::Wait, false, false, false) == sj::HeardReply::Wait, "outcome: still waiting");

    // Switch off: the old rank, including a walk over the hop cap.
    check(sj::farmKept(false, false, false, true, false), "route fix off: a far drop stays");
    check(sj::farmKept(false, true, false, true, false), "route fix off: the quest zone stays");

    // Switch on. Inside the hop cap stays whether or not the quest zone has a spawn. Over the cap is dropped.
    check(sj::farmKept(true, true, false, true, false), "route fix: the quest zone is kept, down or over the cap");
    check(sj::farmKept(true, false, true, true, false), "route fix: a drop where the bot stands is kept");
    check(sj::farmKept(true, false, false, true, true), "route fix: inside the hop cap stays even when the quest zone has a spawn");
    check(sj::farmKept(true, false, false, false, true), "route fix: inside the hop cap stays when the quest zone has no spawn");
    check(!sj::farmKept(true, false, false, true, false), "route fix: over the hop cap is dropped when the quest zone has a spawn");
    check(!sj::farmKept(true, false, false, false, false), "route fix: over the hop cap is dropped with no quest-zone spawn");

    check(sj::preferCandidate(true, true, qg::kEvenMatch, true, false), "prefer: Even Match counts");
    check(!sj::preferCandidate(true, true, qg::kTough, true, false), "prefer: Tough does not count while even-only");
    check(sj::preferCandidate(true, true, qg::kTough, true, true), "prefer: Tough counts when allow-tough");
    check(sj::preferCandidate(true, true, qg::kTough, false, false), "prefer: Tough counts when even-only is off");
    check(!sj::preferCandidate(true, true, qg::kVeryTough, true, true), "prefer: Very Tough does not count");
    check(!sj::preferCandidate(false, true, qg::kEvenMatch, false, false), "prefer: another zone does not set it");

    // Unfinished farm only. A turn-in, or an item already held, keeps the old stop.
    check(sj::farmPathYields(true, 538, false), "no path: an unfinished farm leg yields");
    check(!sj::farmPathYields(false, 538, false), "no path: a turn-in walk does not yield");
    check(!sj::farmPathYields(true, 538, true), "no path: holding the item does not yield");
    check(!sj::farmPathYields(true, 0, false), "no path: no item does not yield");

    // Above Even Match yields with the other farm switches off. A down spawn under the solo level uses max level.
    check(sj::yieldsAboveEven(true, true, 18, 30, qg::kTough), "level-first: Tough yields with the other switches off");
    check(!sj::yieldsAboveEven(false, true, 18, 30, qg::kTough), "level-first off: Tough does not yield here");
    check(!sj::yieldsAboveEven(true, false, 18, 30, qg::kTough), "level-first: a party does not yield");
    check(!sj::yieldsAboveEven(true, true, 30, 30, qg::kTough), "level-first: at the solo level Tough does not yield");
    check(!sj::yieldsAboveEven(true, true, 18, 30, qg::kEvenMatch), "level-first: Even Match does not yield");
    check(!sj::yieldsAboveEven(true, true, 18, 30, 0), "level-first: no con does not yield");
    check(sj::downSpawnUsesMax(true, 18, 30), "down spawn: under the solo level uses max level");
    check(sj::downSpawnUsesMax(true, 24, 30), "down spawn: minLevel == the bot still uses max level");
    check(!sj::downSpawnUsesMax(true, 30, 30), "down spawn: at the solo level the old check stays");
    check(!sj::downSpawnUsesMax(false, 18, 30), "down spawn: switch off keeps the old check");
    check(sj::sourceHasPath(true), "path: a farm spot is a walk");
    check(!sj::sourceHasPath(false), "path: no farm spot is no walk");

    // Helper off the member list waits out the grace, then is left. Back on the list, the farm resumes.
    check(sj::helperGap(true, true) == sj::HelperGap::Here, "grace: back in the party, the farm resumes");
    check(sj::helperGap(false, false) == sj::HelperGap::Wait, "grace: missing, still inside the grace");
    check(sj::helperGap(false, true) == sj::HelperGap::Left, "grace: missing past the grace is left");

    check(sj::forgetAsk(false, true), "ask switch off: an open ask is forgotten");
    check(!sj::forgetAsk(true, true), "ask switch on: an open ask is polled");
    check(!sj::forgetAsk(false, false), "ask switch off: nothing open");

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
