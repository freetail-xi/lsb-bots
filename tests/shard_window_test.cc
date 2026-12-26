// Walkthrough window: the step the bot is on, embassy legs, and the reload timers.
// Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/shard_window_test.cc -o /tmp/shard_window_test && /tmp/shard_window_test

#include "bot_mission_data.h"
#include "bot_shard.h"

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

auto countOf(const std::string& hay, const std::string_view needle) -> int
{
    int n = 0;
    for (auto at = hay.find(needle); at != std::string::npos; at = hay.find(needle, at + needle.size()))
    {
        ++n;
    }
    return n;
}

namespace sh = bots::shard;

auto longMission() -> std::vector<sh::ChronicleLine>
{
    std::vector<sh::ChronicleLine> lines;
    for (int i = 1; i <= 8; ++i)
    {
        lines.push_back(sh::ChronicleLine{ 22, "|" + std::to_string(i), "aaaa" });
    }
    return lines;
}

int main()
{
    const auto mission = longMission();
    const auto start   = sh::chronicleWindow(mission, 22, 0, 34);
    const auto middle  = sh::chronicleWindow(mission, 22, 4, 34);
    const auto end     = sh::chronicleWindow(mission, 22, 7, 34);
    check(start == "-> |1 aaaa |2 aaaa |3 aaaa |4 aaaa", "window at the start", start);
    check(middle == "|3 aaaa |4 aaaa -> |5 aaaa |6 aaaa", "window in the middle", middle);
    check(end == "|5 aaaa |6 aaaa |7 aaaa -> |8 aaaa" && end.size() == 34, "leftover bytes are spent backward", end);
    check(start.find("|8") == std::string::npos && end.find("|1 ") == std::string::npos, "start and end do not show the other extreme");
    check(countOf(start, "-> ") == 1 && countOf(middle, "-> ") == 1 && countOf(end, "-> ") == 1, "the marker appears once");

    const auto exact = sh::chronicleWindow(mission, 22, 4, 26);
    const auto shy   = sh::chronicleWindow(mission, 22, 4, 25);
    const auto one   = sh::chronicleWindow(mission, 22, 4, 10);
    const auto clip  = sh::chronicleWindow(mission, 22, 4, 9);
    check(exact == "|4 aaaa -> |5 aaaa |6 aaaa" && exact.size() == 26, "alternate growth fills the cap", std::to_string(exact.size()));
    check(shy == "|4 aaaa -> |5 aaaa" && shy.size() == 18, "one byte under drops a whole step", shy);
    check(one == "-> |5 aaaa" && one.size() == 10, "cap equal to the marked step");
    check(clip == "-> |5 aaa" && clip.size() == 9, "one byte under the marked step is clipped", clip);
    check(sh::chronicleWindow(mission, 22, 4, 0).empty(), "cap zero is empty");
    for (std::size_t cap = 0; cap <= 80; ++cap)
    {
        const auto text = sh::chronicleWindow(mission, 22, 4, cap);
        if (text.size() > cap || (cap > 0 && text.empty()) || (cap >= 3 && countOf(text, "-> ") != 1))
        {
            check(false, "cap holds to the byte", std::to_string(cap) + " -> " + std::to_string(text.size()) + " " + text);
            break;
        }
        if (cap == 80)
        {
            check(true, "cap holds to the byte");
        }
    }
    check(sh::chronicleWindow(mission, 22, 100, 34) == end, "around past the end clamps");
    check(sh::chronicleWindow(mission, 22, -3, 34) == start, "around before the start clamps");
    check(sh::chronicleWindow(mission, 99, 0, 34).empty(), "another mission is not this window");

    const auto tied = sh::parseChronicle(R"(
return {
    [4] = { ["|9"] = "tail", ["|2"] = "beta", ["|2"] = "alpha", ["|1"] = "lead", ["|2"] = "gamma" },
}
)");
    const auto ordered = sh::chronicleWindow(tied, 4, 2, 400);
    check(ordered == "|1 lead |2 beta -> |2 alpha |2 gamma |9 tail", "ties keep file order", ordered);
    const auto today = sh::chronicleText(tied, 4, 20);
    check(sh::chronicleShown(tied, 4, 2, 20, false) == today, "switch off matches chronicleText", today);
    check(sh::chronicleShown(tied, 4, std::nullopt, 20, true) == today, "no index keeps chronicleText", today);
    check(sh::chronicleShown(tied, 4, 2, 400, true) == ordered, "switch on uses the window");
    check(ordered != today, "the window is not the old cut");

    for (int id = 0; id <= 23; ++id)
    {
        if (sh::chronicleBlock(id, false) != id)
        {
            check(false, "off keeps the mission id", std::to_string(id));
            break;
        }
        auto want = id;
        if (id >= 6 && id <= 9)
        {
            want = 5;
        }
        if (sh::chronicleBlock(id, true) != want)
        {
            check(false, "legs 6-9 use block 5 only when on", std::to_string(id));
            break;
        }
        if (id == 23)
        {
            check(true, "off keeps the mission id");
            check(true, "legs 6-9 use block 5 only when on");
        }
    }
    check(sh::chronicleBlock(5, true) == 5 && sh::chronicleBlock(10, true) == 10, "id 5 and 10 stay themselves");

    const auto marked = sh::walkthroughIntro(true, false, "Kupipi");
    const auto both   = sh::walkthroughIntro(true, true, "Heavens Tower");
    const auto orders = sh::walkthroughIntro(false, true, "Kupipi");
    const auto plain  = sh::walkthroughIntro(false, false, "Kupipi");
    check(marked.find("The arrow marks the step that names the bot's target (Kupipi).") != std::string::npos, "arrow sentence names the target", std::string(marked));
    check(marked.find("one step either side") == std::string::npos && both.find("one step either side") == std::string::npos, "the arrow sentence does not guess a neighbour");
    check(marked.find("visiting orders") == std::string::npos, "a normal step does not mention both orders");
    check(both.find("The arrow marks the step that names the bot's target (Heavens Tower).") != std::string::npos && both.find("both visiting orders") != std::string::npos, "arrow and both orders");
    check(orders.find("both visiting orders") != std::string::npos && orders.find("arrow") == std::string::npos, "embassy without an arrow");
    check(plain == "Walkthrough (data, not orders): ", "plain intro is today's label");
    check(sh::walkEmbassy(5) && sh::walkEmbassy(6) && sh::walkEmbassy(9) && !sh::walkEmbassy(4) && !sh::walkEmbassy(10), "missions 5-9 share the two-order block");

    const auto first = sh::estimateWalkIndex(0, 10, 24);
    const auto half  = sh::estimateWalkIndex(1, 2, 2);
    const auto clamp = sh::estimateWalkIndex(1, 2, 1);
    check(first.has_value() && *first == 0, "first fact estimates the first step");
    check(half.has_value() && *half == 1, "halfway lands on the later step", half ? std::to_string(*half) : "none");
    check(clamp.has_value() && *clamp == 0, "round past the end clamps", clamp ? std::to_string(*clamp) : "none");
    check(!sh::estimateWalkIndex(-1, 4, 8).has_value() && !sh::estimateWalkIndex(4, 4, 8).has_value(), "k outside the facts");
    check(!sh::estimateWalkIndex(0, 0, 8).has_value() && !sh::estimateWalkIndex(0, 4, 0).has_value(), "no facts or no steps");

    struct Row
    {
        int nation;
        int mission;
    };
    const Row rows[] = {
        { 0, 5 },
        { 0, 6 },
        { 0, 6 },
        { 0, 5 },
        { 1, 6 },
    };
    const auto leg = sh::missionFactPlace(rows, std::size(rows), 0, 6, 2);
    const auto parent = sh::missionFactPlace(rows, std::size(rows), 0, 5, 3);
    const auto other = sh::missionFactPlace(rows, std::size(rows), 0, 6, 4);
    check(leg.ok && leg.k == 1 && leg.n == 2, "second leg fact among two");
    check(parent.ok && parent.k == 1 && parent.n == 2, "module order skips the leg rows");
    check(!other.ok, "a different nation's fact is not this mission");

    const Row keyRows[] = {
        { 0, 0 },
        { 0, 6 },
    };
    check(sh::factMission(keyRows, std::size(keyRows), 0, 0, 1) == 6, "a leg fact supplies the mission the trip left unset");
    check(sh::factMission(keyRows, std::size(keyRows), 0, 0, 0) == 0, "a 1-1 fact stays mission 0");
    check(sh::factMission(keyRows, std::size(keyRows), 1, 4, 1) == 4, "a different nation keeps the key's mission");
    // The rescue row's key. With the trip's own (never written) mission 0, a bot whose log is on mission 6 read as
    // finished at once and the row was cleared as "not stuck". The fact row's mission keeps the step open.
    {
        const auto fromTrip = sh::missionKey("mission:0:0:1");
        const auto fromFact = sh::missionKey("mission:0:" + std::to_string(sh::factMission(keyRows, std::size(keyRows), 0, 0, 1)) + ":1");
        check(fromTrip.ok && sh::missionFinished(fromTrip, 6), "the old key reads a bot on mission 6 as finished");
        check(fromFact.ok && fromFact.mission == 6 && !sh::missionFinished(fromFact, 6), "the fact's mission keeps the step open while the log is on it");
        check(sh::missionFinished(fromFact, 7), "and it finishes when the log moves past that mission");
    }

    const auto sandy = sh::missionFactPlace(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 0, 0);
    const auto sandyLast = sh::missionFactPlace(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 0, 2);
    const auto notThis = sh::missionFactPlace(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 0, 3);
    check(sandy.ok && sandy.k == 0 && sandy.n == 3, "sandy 1-1 starts at fact 0");
    check(sandyLast.ok && sandyLast.k == 2 && sandyLast.n == 3, "sandy 1-1 has three facts");
    check(!notThis.ok, "the next mission's fact is not sandy 1-1");
    int beforeGap = -1;
    int afterGap  = -1;
    int last5     = -1;
    auto sawOther = false;
    for (std::size_t i = 0; i < std::size(bots::ms::kFacts); ++i)
    {
        if (bots::ms::kFacts[i].nation == 0 && bots::ms::kFacts[i].mission == 5)
        {
            if (sawOther && last5 >= 0)
            {
                beforeGap = last5;
                afterGap  = static_cast<int>(i);
                break;
            }
            last5     = static_cast<int>(i);
            sawOther  = false;
        }
        else if (last5 >= 0)
        {
            sawOther = true;
        }
    }
    const auto early5 = sh::missionFactPlace(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 5, beforeGap);
    const auto next5  = sh::missionFactPlace(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 5, afterGap);
    check(beforeGap >= 0 && afterGap > beforeGap + 1 && early5.ok && next5.ok && next5.k == early5.k + 1 && early5.n == next5.n,
          "interleaved facts keep module order", std::to_string(early5.k) + " then " + std::to_string(next5.k));

    const auto spec = sh::parseWalkSpec("/dir/progress/next/mission_sandoria.lua|5|2|8|3");
    check(spec.ok && spec.path == "/dir/progress/next/mission_sandoria.lua" && spec.number == 5 && spec.k == 2 && spec.nFacts == 8 && spec.mode == 3 &&
              spec.npc.empty() && spec.zone.empty(),
          "an old token keeps k and n and has no anchors");
    const auto piped = sh::parseWalkSpec("/tmp/a|b.lua|12|0|4|1");
    check(piped.ok && piped.path == "/tmp/a|b.lua" && piped.number == 12 && piped.k == 0 && piped.nFacts == 4 && piped.mode == 1, "a pipe in the path stays in the path");
    const auto brief = sh::parseWalkSpec("/tmp/a|b.lua|5");
    check(brief.ok && brief.path == "/tmp/a|b.lua" && brief.number == 5 && brief.mode == 0 && brief.npc.empty() && brief.zone.empty(), "a short token parses");
    const auto anchored = sh::parseWalkSpec("/dir/progress/next/mission_sandoria.lua|5|2|Kupipi|Heavens Tower");
    check(anchored.ok && anchored.path == "/dir/progress/next/mission_sandoria.lua" && anchored.number == 5 && anchored.mode == 2 && anchored.npc == "Kupipi" &&
              anchored.zone == "Heavens Tower" && anchored.k == 0,
          "an anchor token is parsed from the right");
    const auto named = sh::parseWalkSpec("/tmp/a|b.lua|13|0|Sattal-Mansal|");
    check(named.ok && named.path == "/tmp/a|b.lua" && named.number == 13 && named.mode == 0 && named.npc == "Sattal-Mansal" && named.zone.empty(),
          "an empty zone stays empty");
    check(sh::parseWalkSpec("/tmp/mission.lua|5|2||").ok, "empty anchors still parse");

    check(!sh::walkCheckDue(299) && sh::walkCheckDue(300) && sh::walkCheckDue(-1), "stat at most every five minutes");
    check(!sh::walkMissingLogDue(3599) && sh::walkMissingLogDue(3600) && sh::walkMissingLogDue(-1), "missing log at most once an hour");
    check(sh::walkReloadKeeps(true, true, 0) && sh::walkReloadKeeps(true, false, 4), "a failed stat or a parse with no steps keeps cached lines");
    check(!sh::walkReloadKeeps(false, true, 0) && !sh::walkReloadKeeps(true, true, 3), "no cache stays empty, and a parse with steps replaces it");

    check(sh::textHasAnchor("Speak with Kupipi.", "kupipi"), "case is ignored");
    check(!sh::textHasAnchor("Speak with Kupipis.", "Kupipi"), "a longer word is not a match");
    check(!sh::textHasAnchor("xKupipi waits", "Kupipi"), "a match cannot start mid-word");
    check(sh::textHasAnchor("Enter Heavens Tower now.", "heavens tower"), "a two-word name matches");
    check(!sh::textHasAnchor("Enter Heavens Towers now.", "Heavens Tower"), "the last word must be whole");
    check(sh::textHasAnchor("Trade with Sattal-Mansal.", "Sattal-Mansal"), "a hyphenated name matches");
    check(!sh::textHasAnchor("Trade with Sattal-Mansals.", "Sattal-Mansal"), "a hyphenated name stops at a letter");
    check(sh::textHasAnchor("Go to Chateau d'Oraguille.", "d'Oraguille"), "an apostrophe splits the name and the words still match");
    check(!sh::textHasAnchor("Go to Chateau dOraguille.", "d'Oraguille"), "a missing apostrophe does not match");
    check(sh::textHasAnchor("Speak with Savae E. Paleade (I-9).", "Savae E Paleade"), "a period between words still matches");
    check(!sh::textHasAnchor("Speak with Kupipis.", "Kupipi") && sh::textHasAnchor("Kupipi's chamber.", "Kupipi"), "a possessive is the word, a longer word is not");
    check(sh::knownZoneAnchor("zone") == "" && sh::knownZoneAnchor("Zone 12") == "Zone 12" && sh::knownZoneAnchor("Ru'Lude Gardens") == "Ru'Lude Gardens",
          "the unknown zone word is empty and a real zone name is kept");
    check(sh::cleanAnchor("Sattal-Mansal!") == "Sattal-Mansal" && sh::cleanAnchor("a|b") == "ab" && sh::cleanAnchor("Chateau d'Oraguille") == "Chateau d'Oraguille",
          "anchors keep letters, digits, space, apostrophe, and hyphen");
    check(sh::cleanAnchor("Door:Audience Chamber") == "Door Audience Chamber", "a colon stays a word break", sh::cleanAnchor("Door:Audience Chamber"));
    check(sh::cleanAnchor("Door:San d'Orian Emb.") == "Door San d'Orian Emb" && sh::cleanAnchor("???") == "" && sh::cleanAnchor("???:Audience Chamber") == "Audience Chamber",
          "a question mark is a break and a trailing mark is dropped");
    const auto chamber = sh::npcNeedle("Door:Audience Chamber");
    check(chamber.phrase == "Audience Chamber" && !chamber.generic && chamber.fromObject, "a door prefix is dropped and the place name is kept");
    check(sh::npcNeedle("Gate:South").fromObject && sh::npcNeedle("Entrance:Chocobo").fromObject && sh::npcNeedle("Exit:Chocobo").fromObject &&
              !sh::npcNeedle("Kupipi").fromObject,
          "gate, entrance, and exit are object names, and a person is not");
    const auto magicite = sh::npcNeedle("Magicite");
    check(magicite.phrase == "Magicite" && magicite.generic, "magicite is a stop-list word");
    check(sh::npcNeedle("San d'Oria").generic && sh::npcNeedle("Bastok").generic && !sh::npcNeedle("Nelcabrit").generic, "a nation name is generic and a person is not");
    check(sh::entityAnchor("Door:Audience Chamber", "_6r9") == "Door:Audience Chamber", "the packet name is the anchor, not the script");
    check(sh::entityAnchor("", "Kupipi") == "Kupipi", "a script name is used when the packet name is empty");
    check(sh::npcAnchorName("Aldo", "Kupipi") == "Aldo", "the npc in range is the anchor");
    check(sh::npcAnchorName("", "Audience Chamber") == "Audience Chamber", "a name looked up by id is the anchor when the npc is not in range");
    check(sh::npcAnchorName("", "").empty(), "a fact label is never the anchor");

    std::vector<sh::ChronicleLine> oneStep;
    oneStep.push_back({ 5, "|1", "Enter Heavens Tower." });
    oneStep.push_back({ 5, "|2", "Speak with Kupipi there." });
    oneStep.push_back({ 5, "|3", "Leave." });
    const auto oneHit = sh::chronicleAnchors(oneStep, 5, "Kupipi", "Heavens Tower");
    const auto oneArrow = sh::chronicleArrow(oneHit.steps);
    check(oneHit.steps.size() == 1 && oneHit.target == "Kupipi" && oneArrow.has_value() && *oneArrow == 1, "one match arrows that step");
    const auto oneShown = sh::chronicleAnchored(oneStep, 5, oneHit, 900);
    check(oneShown.marked && oneShown.target == "Kupipi" && oneShown.text.find("-> |2 Speak with Kupipi there.") != std::string::npos, "the arrow is on the one match", oneShown.text);
    const auto zoneHit = sh::chronicleAnchors(oneStep, 5, "Nobody", "Heavens Tower");
    const auto zoneShown = sh::chronicleAnchored(oneStep, 5, zoneHit, 900);
    check(zoneHit.steps.size() == 1 && zoneHit.steps[0] == 0 && !zoneHit.fromNpc && zoneHit.target == "Heavens Tower", "the zone is used only when the npc matches nothing");
    check(!zoneShown.marked && zoneShown.text.find("-> ") == std::string::npos && zoneShown.text.find("|1 ") != std::string::npos, "a zone-only hit does not arrow", zoneShown.text);
    const auto noneHit = sh::chronicleAnchors(oneStep, 5, "Aldo", "Davoi");
    const auto noneShown = sh::chronicleAnchored(oneStep, 5, noneHit, 900);
    check(noneHit.steps.empty() && !noneShown.marked && noneShown.text == sh::chronicleText(oneStep, 5, 900), "no match is the block from the top");
    const auto oldTop = sh::chronicleAnchored(oneStep, 5, sh::chronicleAnchors(oneStep, 5, spec.npc, spec.zone), 900);
    check(oldTop.text == sh::chronicleText(oneStep, 5, 900) && !oldTop.marked, "an old token's k and n do not place the arrow");

    std::vector<sh::ChronicleLine> far;
    far.push_back({ 5, "|1", "West gate." });
    far.push_back({ 5, "|2", "Speak with Kupipi." });
    far.push_back({ 5, "|3", "Leave the tower." });
    far.push_back({ 5, "|4", "Cross the woods." });
    far.push_back({ 5, "|5", "A long road." });
    far.push_back({ 5, "|6", "Another road." });
    far.push_back({ 5, "|7", "Return to Kupipi." });
    far.push_back({ 5, "|8", "Done." });
    const auto farHit = sh::chronicleAnchors(far, 5, "Kupipi", "Heavens Tower");
    const auto farShown = sh::chronicleAnchored(far, 5, farHit, 900);
    check(farHit.steps.size() == 2 && farHit.target == "Kupipi" && !sh::chronicleArrow(farHit.steps).has_value(), "two far matches have no arrow");
    check(!farShown.marked && farShown.text.find("-> ") == std::string::npos, "far matches are not marked");
    check(farShown.text.find("|2 Speak with Kupipi.") != std::string::npos && farShown.text.find("|7 Return to Kupipi.") != std::string::npos, "both far matches are in the window", farShown.text);
    check(farShown.text.find("|1 ") != std::string::npos && farShown.text.find("|3 ") != std::string::npos && farShown.text.find("|6 ") != std::string::npos &&
              farShown.text.find("|8 ") != std::string::npos,
          "one step either side of each far match");
    check(farShown.text.find("|4 ") != std::string::npos && farShown.text.find("|5 ") != std::string::npos, "leftover bytes fill the gap between far matches", farShown.text);

    std::vector<sh::ChronicleLine> close;
    close.push_back({ 5, "|1", "Road." });
    close.push_back({ 5, "|2", "See Kupipi." });
    close.push_back({ 5, "|3", "Still with Kupipi." });
    close.push_back({ 5, "|4", "Kupipi again." });
    close.push_back({ 5, "|5", "Leave." });
    const auto closeHit = sh::chronicleAnchors(close, 5, "Kupipi", "");
    const auto closeShown = sh::chronicleAnchored(close, 5, closeHit, 900);
    check(closeHit.steps.size() == 3 && !sh::chronicleArrow(closeHit.steps).has_value() && !closeShown.marked, "adjacent matches do not arrow");
    check(closeShown.text.find("|2 ") != std::string::npos && closeShown.text.find("|3 ") != std::string::npos && closeShown.text.find("|4 ") != std::string::npos,
          "adjacent matches stay in the window", closeShown.text);

    std::vector<sh::ChronicleLine> huge;
    huge.push_back({ 3, "|1", std::string(2000, 'q') });
    const auto cut = sh::chronicleWindow(huge, 3, 0, 20);
    check(cut.size() == 20 && cut.starts_with("-> |1 "), "an over-long marked step is clipped", cut);

    std::vector<sh::ChronicleLine> bulky;
    bulky.push_back({ 8, "|1", std::string(40, 'a') });
    bulky.push_back({ 8, "|2", "Kupipi " + std::string(40, 'b') });
    bulky.push_back({ 8, "|3", std::string(40, 'c') });
    bulky.push_back({ 8, "|4", std::string(40, 'd') });
    bulky.push_back({ 8, "|5", "Kupipi " + std::string(40, 'e') });
    const auto bulkyHit = sh::chronicleAnchors(bulky, 8, "Kupipi", "");
    const auto bulkyShown = sh::chronicleAnchored(bulky, 8, bulkyHit, 30);
    check(!sh::chronicleArrow(bulkyHit.steps).has_value() && bulkyShown.text == sh::chronicleText(bulky, 8, 30), "a cover that does not fit starts at the top");

    std::vector<sh::ChronicleLine> aldo;
    for (int i = 1; i <= 8; ++i)
    {
        auto text = std::string("step");
        if (i == 2 || i == 3)
        {
            text = "Aldo";
        }
        aldo.push_back({ 13, "|" + std::to_string(i), text });
    }
    const auto aldoHit = sh::chronicleAnchors(aldo, 13, "Aldo", "Lower Jeuno");
    const auto aldoWide = sh::chronicleAnchored(aldo, 13, aldoHit, 900);
    check(aldoHit.steps.size() == 2 && aldoHit.fromNpc && !aldoWide.marked && aldoWide.text.find("-> ") == std::string::npos, "two adjacent npc hits do not arrow");
    check(aldoWide.text.find("|2 ") != std::string::npos && aldoWide.text.find("|3 ") != std::string::npos, "both adjacent hits are in the window", aldoWide.text);
    check(aldoWide.text.find("|4 ") != std::string::npos && aldoWide.text.find("|5 ") != std::string::npos, "the next two steps are in the window when the cap allows", aldoWide.text);
    const auto aldoCover = sh::chronicleGrown(aldo, 13, aldoHit.steps, std::nullopt, 31);
    check(aldoCover.find("|2 ") != std::string::npos && aldoCover.find("|3 ") != std::string::npos && aldoCover.find("|4 ") != std::string::npos && aldoCover.find("|5 ") == std::string::npos,
          "a tight cap keeps the cover and drops the step that does not fit", aldoCover);

    std::vector<sh::ChronicleLine> stones;
    for (int i = 1; i <= 11; ++i)
    {
        auto text = std::string("road");
        if (i == 7 || i == 8)
        {
            text = "Magicite";
        }
        stones.push_back({ 13, "|" + std::to_string(i), text });
    }
    const auto stoneHit = sh::chronicleAnchors(stones, 13, "Magicite", "Davoi");
    const auto stoneShown = sh::chronicleAnchored(stones, 13, stoneHit, 900);
    check(stoneHit.generic && stoneHit.steps.size() == 2 && !stoneShown.marked && stoneShown.text.find("-> ") == std::string::npos, "a stop-list word alone does not arrow");
    check(stoneShown.text.find("|6 ") != std::string::npos && stoneShown.text.find("|9 ") != std::string::npos && stoneShown.text.find("|10 ") != std::string::npos,
          "a cover of steps 6-9 grows forward into step 10", stoneShown.text);
    oneStep[1].text = "A crystal rests here.";
    const auto crystalOnly = sh::chronicleAnchors(oneStep, 5, "Crystal", "");
    const auto crystalShown = sh::chronicleAnchored(oneStep, 5, crystalOnly, 900);
    check(crystalOnly.steps.size() == 1 && crystalOnly.generic && crystalOnly.fromNpc && !crystalShown.marked && crystalShown.text.find("-> ") == std::string::npos &&
              crystalShown.text.find("|2 ") != std::string::npos,
          "one stop-list hit shapes the window and does not arrow", crystalShown.text);

    std::vector<sh::ChronicleLine> door;
    door.push_back({ 13, "|1", "Enter the San d'Orian Embassy door in Ru'Lude Gardens." });
    door.push_back({ 13, "|2", "Examine the Audience Chamber to receive the Letter to Aldo." });
    door.push_back({ 13, "|3", "Speak with Aldo there." });
    door.push_back({ 13, "|12", "Return to the Audience Chamber after obtaining all three Magicites." });
    const auto doorHit = sh::chronicleAnchors(door, 13, "Door:Audience Chamber", "Ru'Lude Gardens");
    const auto doorShown = sh::chronicleAnchored(door, 13, doorHit, 900);
    check(doorHit.steps.size() == 2 && doorHit.target == "Audience Chamber" && !doorShown.marked, "Door:Audience Chamber matches the place, and two hits do not arrow", doorHit.target);
    check(doorShown.text.find("|2 ") != std::string::npos && doorShown.text.find("|12 ") != std::string::npos, "both Audience Chamber steps are in the window", doorShown.text);
    std::vector<sh::ChronicleLine> oneDoor;
    oneDoor.push_back({ 13, "|1", "Enter Ru'Lude Gardens." });
    oneDoor.push_back({ 13, "|2", "Examine the Audience Chamber." });
    oneDoor.push_back({ 13, "|3", "Leave." });
    const auto oneDoorHit = sh::chronicleAnchors(oneDoor, 13, "Door:Audience Chamber", "Ru'Lude Gardens");
    const auto oneDoorShown = sh::chronicleAnchored(oneDoor, 13, oneDoorHit, 900);
    check(oneDoorHit.steps.size() == 1 && oneDoorHit.fromNpc && oneDoorHit.fromObject && !oneDoorHit.generic && !oneDoorShown.marked &&
              oneDoorShown.text.find("-> ") == std::string::npos && oneDoorShown.text.find("|2 Examine the Audience Chamber.") != std::string::npos,
          "a door name shapes the window and does not arrow", oneDoorShown.text);
    auto repeated = oneHit;
    repeated.repeatVisit = true;
    const auto repeatedShown = sh::chronicleAnchored(oneStep, 5, repeated, 900);
    check(repeated.steps.size() == 1 && !repeatedShown.marked && repeatedShown.text.find("-> ") == std::string::npos && repeatedShown.text.find("|2 ") != std::string::npos,
          "a repeated npc id shapes the window and does not arrow", repeatedShown.text);

    struct IdRow
    {
        int      nation;
        int      mission;
        uint32_t npc;
    };
    const IdRow ids[] = {
        { 0, 3, 10 },
        { 0, 3, 10 },
        { 0, 3, 11 },
        { 1, 3, 10 },
    };
    check(sh::npcRepeated(ids, 4, 0, 3, 10), "two facts of one mission share the npc");
    check(!sh::npcRepeated(ids, 4, 0, 3, 11), "a single visit is not a repeat");
    check(!sh::npcRepeated(ids, 4, 1, 3, 10), "the same id in another mission is not this mission's repeat");
    check(!sh::npcRepeated(ids, 4, 0, 3, 0), "npc id 0 is not an npc");
    check(sh::npcRepeated(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 3, 17195616u), "vicorpasse is shared inside sandy 2-1");
    check(sh::npcRepeated(bots::ms::kFacts, std::size(bots::ms::kFacts), 0, 3, 17195609u), "deaufrain is shared inside sandy 2-1");
    check(sh::npcRepeated(bots::ms::kFacts, std::size(bots::ms::kFacts), 1, 7, 17371593u), "uu zhoumo is shared inside bastok's windurst leg");
    check(!sh::npcRepeated(bots::ms::kFacts, std::size(bots::ms::kFacts), 1, 15, 17748054u), "the president's door is the only fact of bastok 5-2 with that id");

    check(sh::anchorNpcId(0, 17195616u) == 17195616u, "a trip id of 0 uses the fact's npc id");
    check(sh::anchorNpcId(42u, 17195616u) == 42u, "a resolved trip id stays the anchor");
    check(sh::anchorNpcId(0, 0) == 0, "no id is no anchor");

    const auto built = sh::markedWalk("/tmp/a|b.lua", 15, 6, "Kupipi", "12");
    const auto round = sh::parseWalkSpec(built);
    check(round.ok && round.path == "/tmp/a|b.lua" && round.number == 15 && round.mode == 6 && round.npc == "Kupipi" && round.zone == "12" && round.k == 0,
          "the w2 marker keeps an integer zone", built);
    const auto spaces = sh::parseWalkSpec(sh::markedWalk("/dir/mission.lua", 5, sh::kWalkEmbassy | sh::kWalkRepeatNpc, "Savae E Paleade", "Chateau d'Oraguille"));
    check(spaces.ok && spaces.number == 5 && spaces.mode == (sh::kWalkEmbassy | sh::kWalkRepeatNpc) && spaces.npc == "Savae E Paleade" &&
              spaces.zone == "Chateau d'Oraguille",
          "a marked token keeps spaces, an apostrophe, and both mode bits");
    check(sh::parseWalkSpec("/tmp/mission.lua|5|w2|2||").ok && sh::parseWalkSpec("/tmp/mission.lua|5|w2|2||").npc.empty() &&
              sh::parseWalkSpec("/tmp/mission.lua|5|w2|2||").zone.empty(),
          "a marked token may have empty anchors");

    std::vector<sh::ChronicleLine> hole;
    for (int i = 0; i < 9; ++i)
    {
        auto text = std::string("aa");
        if (i == 1 || i == 7)
        {
            text = "Kupipi";
        }
        hole.push_back({ 1, "|" + std::to_string(i + 1), text });
    }
    const auto holeHits = sh::chronicleAnchors(hole, 1, "Kupipi", "").steps;
    const auto coverOnly = sh::chronicleGrown(hole, 1, holeHits, std::nullopt, 43);
    const auto lowEnd    = sh::chronicleGrown(hole, 1, holeHits, std::nullopt, 49);
    const auto bothEnds  = sh::chronicleGrown(hole, 1, holeHits, std::nullopt, 55);
    const auto gapFull   = sh::chronicleGrown(hole, 1, holeHits, std::nullopt, 61);
    check(holeHits.size() == 2 && coverOnly.find("|4 ") == std::string::npos && coverOnly.find("|2 ") != std::string::npos, "the cover is kept when nothing more fits", coverOnly);
    check(lowEnd.find("|4 ") != std::string::npos && lowEnd.find("|6 ") == std::string::npos && lowEnd.find("|5 ") == std::string::npos, "the low end of the gap is filled first", lowEnd);
    check(bothEnds.find("|4 ") != std::string::npos && bothEnds.find("|6 ") != std::string::npos && bothEnds.find("|5 ") == std::string::npos,
          "both ends of the gap are filled before the middle", bothEnds);
    check(gapFull.find("|4 ") != std::string::npos && gapFull.find("|5 ") != std::string::npos && gapFull.find("|6 ") != std::string::npos, "a cap that fits the gap fills it", gapFull);

    std::vector<sh::ChronicleLine> ends;
    for (int i = 0; i < 11; ++i)
    {
        auto text = std::string("z");
        if (i == 2 || i == 8)
        {
            text = "Kupipi";
        }
        ends.push_back({ 2, std::string(1, static_cast<char>('a' + i)), text });
    }
    const auto endHits = sh::chronicleAnchors(ends, 2, "Kupipi", "").steps;
    const auto gapThen = sh::chronicleGrown(ends, 2, endHits, std::nullopt, 49);
    check(endHits.size() == 2 && gapThen.find("e ") != std::string::npos && gapThen.find("f ") != std::string::npos && gapThen.find("g ") != std::string::npos &&
              gapThen.find("k ") != std::string::npos && gapThen.find("a ") == std::string::npos,
          "after the gap, leftover bytes grow outward", gapThen);
    ends[4].text = std::string(100, 'q');
    const auto blocked = sh::chronicleGrown(ends, 2, endHits, std::nullopt, 41);
    check(blocked.find("e ") == std::string::npos && blocked.find("g ") != std::string::npos && blocked.find("f ") != std::string::npos,
          "a gap step that does not fit closes that end and the other end still fills", blocked);

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
