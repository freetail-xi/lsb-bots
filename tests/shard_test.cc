// Shard rules: attach, the player-ask memory, Chronicle lines, tool checks, the outcome record.
// Not part of the xi_map build.
// g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/shard_test.cc -o /tmp/shard_test && /tmp/shard_test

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

namespace sh = bots::shard;

auto ready() -> sh::AttachFacts
{
    sh::AttachFacts facts;
    facts.enabled      = true;
    facts.failures     = sh::kRescueFails;
    facts.maxAttached  = sh::kMaxAttachedDefault;
    facts.rescuePerHour = sh::kRescuePerHourDefault;
    return facts;
}

int main()
{
    {
        auto facts = ready();
        facts.enabled = false;
        const auto off = sh::decideAttach(facts);
        check(off.verdict == sh::AttachVerdict::Wait && !off.logRefuse, "off: no attach");
    }
    {
        auto facts = ready();
        facts.realParty = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "real party: no attach");
        facts = ready();
        facts.sage = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "sage: no attach");
        facts = ready();
        facts.crafter = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "crafter: no attach");
        facts = ready();
        facts.excluded = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "switch excluded: no attach");
        facts = ready();
        facts.already = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "already attached: no attach");
    }
    {
        auto facts = ready();
        facts.failures = 2;
        facts.stallMinutes = 29;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "2 failures and 29 min: wait");
        facts.failures = 3;
        const auto failed = sh::decideAttach(facts);
        check(failed.verdict == sh::AttachVerdict::Attach && std::string(failed.why) == "failed", "3 failures: attach");
        facts.failures = 1;
        facts.stallMinutes = 30;
        const auto stalled = sh::decideAttach(facts);
        check(stalled.verdict == sh::AttachVerdict::Attach && std::string(stalled.why) == "no progress", "30 min: attach");
    }
    {
        auto facts = ready();
        facts.attached = 2;
        auto cap = sh::decideAttach(facts);
        check(cap.verdict == sh::AttachVerdict::RefuseLimit && cap.logRefuse && std::string(cap.why) == "attached cap", "2 attached: refuse once");
        facts.loggedRefuse = true;
        cap = sh::decideAttach(facts);
        check(cap.verdict == sh::AttachVerdict::RefuseLimit && !cap.logRefuse, "same hour: do not log the refuse again");
        facts = ready();
        facts.rescueHour = 6;
        const auto hour = sh::decideAttach(facts);
        check(hour.verdict == sh::AttachVerdict::RefuseLimit && std::string(hour.why) == "hourly cap", "6 rescues this hour: refuse");
    }
    check(sh::refuseStillLogged(1000, 1000 + 3599) && !sh::refuseStillLogged(1000, 1000 + 3600), "refuse log lasts one hour");

    {
        sh::StuckBook book;
        book.note(7, "mission:1:2:4", "farm too hard", false, 1000);
        book.note(7, "mission:1:2:4", "farm too hard", false, 1100);
        check(book.get(7)->failures == 2 && book.get(7)->sinceSec == 1000, "same step keeps the clock");
        book.note(7, "mission:1:2:4", "died", false, 1200);
        check(book.get(7)->failures == 3 && sh::stallMinutes(book.get(7)->sinceSec, 1200) == 3, "third failure, clock unchanged");
        book.note(7, "goal:unlock WHM", "goal blocked", true, 2000);
        check(book.get(7)->failures == 1 && book.get(7)->excluded && book.get(7)->step == "goal:unlock WHM", "a new step replaces the old one");
        book.quiet(7, 5000);
        check(book.get(7)->failures == 0 && book.get(7)->sinceSec == 5000, "quiet starts the 30 min clock over");
        for (int i = 0; i < 8; ++i)
        {
            book.note(7, "goal:unlock WHM", "again", false, 5000);
        }
        check(book.get(7)->lines.size() == static_cast<std::size_t>(sh::kStuckLines), "stuck lines stay capped");
    }

    {
        const std::int64_t morning = 1'700'000'000;
        sh::PlayerAsk row;
        check(sh::mayAsk(row, morning) == sh::AskVerdict::Ok, "first ask");
        sh::noteAsked(row, morning);
        check(sh::mayAsk(row, morning + 29 * 60) == sh::AskVerdict::TooSoon, "inside 30 min");
        check(sh::mayAsk(row, morning + 30 * 60) == sh::AskVerdict::Ok, "after 30 min");
        sh::noteDeclined(row, morning);
        check(sh::mayAsk(row, morning + 40 * 60) == sh::AskVerdict::BannedToday, "declined: rest of the UTC day");
        const auto next = (static_cast<std::int64_t>(sh::dayKey(morning)) + 1) * 86400;
        check(sh::mayAsk(row, next) == sh::AskVerdict::Ok, "next UTC day: may ask");
        check(!sh::silenceDue(morning, morning + 4 * 60, false), "4 min is not silence yet");
        check(sh::silenceDue(morning, morning + 5 * 60, false), "5 min with no answer");
        check(!sh::silenceDue(morning, morning + 5 * 60, true), "an answer is not silence");
        check(sh::isDecline("No, I'm busy") && !sh::isDecline("notice me") && !sh::isDecline("yes"), "decline words");
        check(!sh::isDecline("no problem, I will come help you with that fight right now"), "a long yes is not a decline");
    }

    {
        constexpr std::string_view fixture = R"(-- made up, not from Chronicle
return {
    [0] = {code = "Made Up 1-1", s = {["|1"] = "Talk to the statue.", ["|2"] = "Trade the 3 Seedspalls to the ??? at (G-6) in Qufim Island for a cutscene."}},
    [4] = {s = {["|10"] = "Later.", ["|1"] = "Bring the glass shell."}},
}
)";
        const auto lines = sh::parseChronicle(fixture);
        check(lines.size() == 4, "fixture: four steps", std::to_string(lines.size()));
        const auto text = sh::chronicleText(lines, 0, 400);
        check(text.find("Trade the 3 Seedspalls") != std::string::npos && text.find("|1") < text.find("|2"), "fixture: step 2 text, in order");
        const auto later = sh::chronicleText(lines, 4, 400);
        check(later.find("|1") < later.find("|10"), "fixture: |10 sorts after |1");
        const auto flat = sh::parseChronicle(R"(return { ["|2"] = "Touch the made-up stone." })");
        check(flat.size() == 1 && flat[0].number == 0 && flat[0].text == "Touch the made-up stone.", "flat table is number 0");
        const auto bastok = sh::chronicleFor("nation-mission", 1, 2);
        check(bastok && bastok->file == "mission_bastok" && bastok->number == 2, "Bastok mission 2");
        const auto sandy = sh::chronicleFor("nation-quest", 0, 4);
        check(sandy && sandy->file == "quest_sandoria" && sandy->number == 4, "San d'Oria quest 4");
        const auto zilart = sh::chronicleFor("zilart", 9, 3);
        check(zilart && zilart->file == "mission_zilart" && zilart->number == 3, "Zilart ignores nation");
        check(!sh::chronicleFor("nation-mission", 9, 0) && !sh::chronicleFor("nope", 0, 0) && !sh::chronicleFor("nation-mission", 1, -1), "unknown area or nation");
    }

    {
        sh::ToolFacts facts;
        facts.tool = sh::RescueTool::AskPlayer;
        facts.reasonOk = true;
        facts.hasPlayer = true;
        facts.ask = sh::AskVerdict::Ok;
        check(sh::checkTool(facts).ok, "ask: a real player in band");
        facts.hasPlayer = false;
        check(std::string(sh::checkTool(facts).refuse) == "no player", "ask: nobody");
        facts.hasPlayer = true;
        facts.ask = sh::AskVerdict::TooSoon;
        check(std::string(sh::checkTool(facts).refuse) == "asked lately", "ask: throttle");
        facts.ask = sh::AskVerdict::BannedToday;
        check(std::string(sh::checkTool(facts).refuse) == "declined today", "ask: remembered");

        facts = {};
        facts.tool = sh::RescueTool::GroupBots;
        facts.reasonOk = true;
        facts.monster = true;
        facts.hasPlayer = true;
        facts.ask = sh::AskVerdict::Ok;
        facts.roleOk = true;
        facts.questGroups = true;
        facts.hasGate = true;
        facts.partyInBand = true;
        check(std::string(sh::checkTool(facts).refuse) == "ask a player first", "monster: ask before a party");
        facts.tool = sh::RescueTool::Done;
        check(std::string(sh::checkTool(facts).refuse) == "ask a player first", "monster: ask before leaving");
        facts.tool = sh::RescueTool::GroupBots;
        facts.alreadyAsked = true;
        check(sh::checkTool(facts).ok, "monster: a party after the ask");
        facts.partyInBand = false;
        check(std::string(sh::checkTool(facts).refuse) == "level range", "party: out of band");
        facts.partyInBand = true;
        facts.questGroups = false;
        check(std::string(sh::checkTool(facts).refuse) == "QUEST_GROUPS is off", "party: switch off");
        facts.questGroups = true;
        facts.hasGate = false;
        check(std::string(sh::checkTool(facts).refuse) == "no quest gate", "party: no gate");
        facts.hasGate = true;
        facts.roleOk = false;
        check(std::string(sh::checkTool(facts).refuse) == "no role", "party: role");

        facts = {};
        facts.tool = sh::RescueTool::LevelFirst;
        facts.reasonOk = true;
        facts.botLevel = 10;
        facts.untilLevel = 10;
        facts.levelCap = 99;
        check(std::string(sh::checkTool(facts).refuse) == "bad level", "level: not above");
        facts.botLevel   = 99;
        facts.untilLevel = 99;
        facts.levelCap   = 99;
        check(std::string(sh::checkTool(facts).refuse) == "already that level", "level: at the cap");
        facts.botLevel   = 10;
        facts.levelCap   = 99;
        facts.untilLevel = 15;
        check(sh::checkTool(facts).ok, "level: 15 from 10");
        facts.untilLevel = 100;
        check(std::string(sh::checkTool(facts).refuse) == "bad level", "level: over the cap");

        facts.tool = sh::RescueTool::Skip;
        facts.untilLevel = 0;
        facts.skipMinutes = 0;
        check(std::string(sh::checkTool(facts).refuse) == "bad minutes", "skip: no minutes");
        facts.skipMinutes = 45;
        check(sh::checkTool(facts).ok, "skip: 45 min");

        facts.tool = sh::RescueTool::Grant;
        facts.grantsOn = false;
        facts.grantWordOk = true;
        facts.grantStepOk = true;
        facts.grantAllowed = true;
        check(std::string(sh::checkTool(facts).refuse) == "UNBLOCK_GRANTS is off", "grant: switch off");
        facts.grantsOn = true;
        facts.grantWordOk = false;
        facts.grantAllowed = false;
        check(std::string(sh::checkTool(facts).refuse) == "bad grant", "grant: word");
        facts.grantWordOk = true;
        facts.grantStepOk = false;
        facts.grantAllowed = false;
        check(std::string(sh::checkTool(facts).refuse) == "not a grant this step allows", "grant: not one the step allows");
        facts.grantStepOk = true;
        facts.grantAllowed = false;
        check(std::string(sh::checkTool(facts).refuse) == "bad grant", "grant: this item is not the short one");
        facts.grantAllowed = true;
        check(sh::checkTool(facts).ok, "grant: allowed");

        facts.tool = sh::RescueTool::Done;
        facts.reasonOk = false;
        check(sh::checkTool(facts).ok, "done");
        facts.tool = sh::RescueTool::Unknown;
        check(std::string(sh::checkTool(facts).refuse) == "not allowed", "unknown tool");
        check(sh::rescueTool("ask_player_help") == sh::RescueTool::AskPlayer, "tool name");
        check(sh::knownRole("Healer") && !sh::knownRole("bard"), "roles");
    }

    {
        sh::ShardRecord row;
        row.bot = "Qu\"ote";
        row.reason = "rescue";
        row.step = "mission:1:2";
        row.start = 10;
        row.end = 70;
        row.calls = 2;
        row.tools = { "ask_player_help", "done" };
        row.outcome = "step done";
        row.stuck = { "farm too hard", "line\n2" };
        const auto line = sh::recordLine(row);
        const auto botAt = line.find("\"bot\"");
        const auto reasonAt = line.find("\"reason\"");
        const auto stepAt = line.find("\"step\"");
        const auto startAt = line.find("\"start\"");
        const auto endAt = line.find("\"end\"");
        const auto callsAt = line.find("\"calls\"");
        const auto toolsAt = line.find("\"tools\"");
        const auto outcomeAt = line.find("\"outcome\"");
        const auto stuckAt = line.find("\"stuck\"");
        check(botAt < reasonAt && reasonAt < stepAt && stepAt < startAt && startAt < endAt && endAt < callsAt && callsAt < toolsAt && toolsAt < outcomeAt && outcomeAt < stuckAt,
              "record fields stay in order");
        check(line.find("Qu\\\"ote") != std::string::npos && line.find("step done") != std::string::npos && line.find('\n') == std::string::npos, "record escapes and stays one line");
        check(line.find("ask_player_help") != std::string::npos && line.find("farm too hard") != std::string::npos, "record keeps tools and stuck lines");
    }

    {
        check(sh::goalBlockExcluded("not built yet: unlock COR") && sh::goalBlockExcluded("ENABLE_TOAU is off") && sh::goalBlockExcluded("expansion is off"),
              "unfixable block: expansion and not built");
        check(sh::goalBlockExcluded("main job") && sh::goalBlockExcluded("level") && sh::goalBlockExcluded("no source") && sh::goalBlockExcluded("no camp"),
              "unfixable block: main job, level, no source, no camp");
        check(!sh::goalBlockExcluded("not progressing") && !sh::goalBlockExcluded("limit break"), "a wait the shard might change is not excluded");

        sh::GoalLook listed;
        listed.listed = true;
        check(sh::goalStillStuck(listed), "goal: named step still open");
        listed.done = true;
        check(!sh::goalStillStuck(listed), "goal: named step done");
        listed = {};
        check(!sh::goalStillStuck(listed), "goal: named step left the card");

        sh::ErrandLook sub;
        sub.kind = sh::ErrandKind::Subjob;
        check(!sh::errandFinished(sub), "errand: subjob still locked");
        sub.subjobUnlocked = true;
        check(sh::errandFinished(sub), "errand: subjob unlocked");
        sh::ErrandLook quest;
        quest.kind = sh::ErrandKind::Quest;
        quest.questComplete = true;
        check(sh::errandFinished(quest), "errand: quest complete");
        sh::ErrandLook limit;
        limit.kind = sh::ErrandKind::Limit;
        limit.was  = 50;
        limit.now  = 50;
        check(!sh::errandFinished(limit), "errand: limit break not advanced");
        limit.now = 55;
        check(sh::errandFinished(limit), "errand: genkai advanced");

        const auto key = sh::missionKey("mission:1:2:18");
        check(key.ok && key.nation == 1 && key.mission == 2 && key.fact == 18, "mission key");
        check(sh::missionFinished(key, 3) && !sh::missionFinished(key, 2) && !sh::missionFinished(key, 65535), "mission done from the log, not a trip");
        check(!sh::missionKey("mission:1:99999999999:1").ok, "mission key overflow");
    }
    {
        auto facts = ready();
        facts.pilot = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "pilot: no attach");
        facts = ready();
        facts.cohort = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "cohort: no attach");
        facts = ready();
        facts.questParty = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "quest party: no attach");
        facts = ready();
        facts.citizen = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "citizen: no attach");
        facts = ready();
        facts.hourglass = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "hourglass: no attach");
        facts = ready();
        facts.realParty = true;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "zoning player flag: no attach");
    }
    {
        const auto words = sh::stepWords("mission:1:2:18");
        const auto tell  = sh::helpTell(words, "Qufim Island");
        check(tell == "I'm stuck on Bastok mission 2 in Qufim Island. Can you help?", "tell names the mission and the zone");
        check(tell.find("mission:") == std::string::npos && tell.find("errand:") == std::string::npos, "tell has no step key");
        check(sh::stepWords("goal:WAR to 30") == "WAR to 30", "tell uses the goal label");
        check(sh::stepWords("errand:subjob quest:3001") == "the subjob quest", "tell names the subjob quest");
        check(sh::helpTell("the subjob quest", {}).find("reason") == std::string::npos, "tell has no model text");
    }
    {
        const auto first = sh::refusalPlan(1);
        const auto second = sh::refusalPlan(2);
        const auto third = sh::refusalPlan(3);
        check(!first.detach && first.minutes == 1, "first refusal waits 1 min");
        check(!second.detach && second.minutes == 2, "second refusal waits 2 min");
        check(third.detach, "third refusal detaches");
        check(sh::kRefusalMinutes[0] == 1 && sh::kRefusalMinutes[1] == 2 && sh::kRefusalMinutes[2] == 5, "refusal schedule is 1, 2, 5 min");
        check(sh::kFollowMinutes == 5, "grant and party wait 5 min");
    }
    {
        check(!sh::intFromDouble(1e20) && !sh::intFromDouble(std::numeric_limits<double>::infinity()) && !sh::intFromDouble(std::numeric_limits<double>::quiet_NaN()),
              "huge or non-finite double is refused");
        const auto level = sh::intFromDouble(15.0);
        check(level && *level == 15, "15.0 is 15");
        check(sh::namedItemId("item 606") == 606, "item id");
        check(sh::namedItemId("item") == sh::kItemAny, "item with no id");
        check(sh::namedItemId("item 9999999999") == sh::kItemBad, "item id overflow is refused");
        check(sh::stepOrdinal("|10") == 10 && sh::stepOrdinal("Talk|2") == 2, "step number after the bar");
        check(sh::stepOrdinal("|9999999999999") == 0, "step number overflow");
        check(sh::errandFact("errand:job quest:1004") == 1004 && sh::errandFact("errand:job quest:99999999999") == -1, "errand fact overflow");
    }
    {
        const auto named = sh::parseChronicle(R"(return { ["Talk|2"] = "Say hello.", ["|1"] = nil, ["|4"] = "Kept." })");
        check(named.size() == 2, "tab key kept, nil skipped", std::to_string(named.size()));
        const auto talk = std::ranges::find_if(named, [](const sh::ChronicleLine& line) { return line.step == "Talk|2"; });
        const auto kept = std::ranges::find_if(named, [](const sh::ChronicleLine& line) { return line.step == "|4"; });
        check(talk != named.end() && talk->text == "Say hello." && kept != named.end() && kept->text == "Kept.", "nil does not stop the file");
        const auto quotes = sh::parseChronicle(R"(return { ['{ " }'] = 1, ["|2"] = "after quote" })");
        check(quotes.size() == 1 && quotes[0].text == "after quote", "single quotes are skipped");
        const auto longStr = sh::parseChronicle("return { [[ \" { } ]], [\"|2\"] = \"after long\" }\n");
        check(longStr.size() == 1 && longStr[0].text == "after long", "long strings are skipped");
        const auto comment = sh::parseChronicle("--[[\n[\"|9\"] = \"hidden\",\n]]\nreturn { [\"|2\"] = \"after comment\" }\n");
        check(comment.size() == 1 && comment[0].text == "after comment", "block comments are skipped");
        const auto escaped = sh::parseChronicle(R"(["|1"] = "A\tB\rC\x41\065")");
        check(escaped.size() == 1 && escaped[0].text == "A B CAA", "tab, cr, and numeric escapes", escaped.empty() ? std::string{} : escaped[0].text);
        const auto huge = sh::parseChronicle(R"(return { [999999999999] = { ["|1"] = "no" }, [2] = { ["|1"] = "yes" } })");
        const auto yes = sh::chronicleText(huge, 2, 40);
        check(yes.find("yes") != std::string::npos && sh::chronicleText(huge, 999999999, 40).find("yes") == std::string::npos, "overflow index is not the current mission");
    }
    {
        check(sh::deathGuardText("quest death guard: died 3 times on its subjob quest step"), "death guard line");
        check(!sh::deathGuardText("farm too hard solo"), "a hard farm is not a death guard");

        sh::OfferFacts death;
        death.deathGuard = true;
        death.monster    = true;
        death.players    = 0;
        death.grantsOn    = true;
        death.grantStepOk = true;
        death.freeBot    = true;
        death.groupOk    = true;
        death.botLevel   = 10;
        death.levelCap   = 99;
        death.gateNeed   = 18;
        const auto offered = sh::offerTools(death, {});
        check(!offered.empty() && offered.front() == sh::RescueTool::LevelFirst, "death guard, no player: level_first leads");
        check(offered.size() >= 2 && offered[1] == sh::RescueTool::GroupBots, "then group_with_bots");
        check(std::ranges::find(offered, sh::RescueTool::AskPlayer) == offered.end(), "ask is not offered");
        const auto why = sh::unavailableLine(death);
        check(why.find("ask_player_help (no player)") != std::string::npos, "state says why ask was dropped");
        const auto listed = sh::toolsJson(offered);
        check(listed.find("ask_player_help") == std::string::npos, "tool list without a player omits ask");
        check(listed.find("level_first") < listed.find("group_with_bots"), "tool list puts level_first before the party");
        check(listed.front() == '[' && listed.back() == ']', "tool list is one JSON array");
        const auto suggest = sh::suggestionLine(offered);
        check(suggest.find("level_first") < suggest.find("group_with_bots"), "suggestion order matches");

        death.players   = 2;
        death.askable   = 0;
        death.throttled = 2;
        check(std::string(sh::playerAskWhy(death)) == "asked lately", "every player throttled");
        death.throttled = 0;
        death.declined  = 2;
        check(std::string(sh::playerAskWhy(death)) == "declined today", "every player declined today");
        death.throttled = 1;
        death.declined  = 1;
        check(std::string(sh::playerAskWhy(death)) == "no player can be asked", "throttled and declined");
        death.askable = 1;
        death.players = 1;
        const auto withPlayer = sh::offerTools(death, {});
        check(withPlayer.size() >= 3 && withPlayer[0] == sh::RescueTool::AskPlayer && withPlayer[1] == sh::RescueTool::LevelFirst &&
                  withPlayer[2] == sh::RescueTool::GroupBots,
              "a player who can be asked leads, then level, then the party");

        death.askable     = 0;
        death.players     = 0;
        death.throttled   = 0;
        death.declined    = 0;
        death.grantsOn    = false;
        death.freeBot     = false;
        death.groupOk     = false;
        death.questGroups = true;
        death.hasGate     = true;
        death.inBand      = true;
        const auto bare = sh::offerTools(death, {});
        check(std::ranges::find(bare, sh::RescueTool::Grant) == bare.end(), "grant is dropped when the switch is off");
        check(std::ranges::find(bare, sh::RescueTool::GroupBots) == bare.end(), "party is dropped when no bot is free");
        const auto dropped = sh::unavailableLine(death);
        check(dropped.find("request_grant (UNBLOCK_GRANTS is off)") != std::string::npos, "state says grants are off");
        check(dropped.find("group_with_bots (no free bot)") != std::string::npos, "state says no free bot");

        sh::ToolFacts level;
        level.tool       = sh::RescueTool::LevelFirst;
        level.reasonOk   = true;
        level.monster    = true;
        level.hasPlayer  = false;
        level.botLevel   = 10;
        level.untilLevel = 15;
        level.levelCap   = 99;
        check(sh::checkTool(level).ok, "monster, no player: level_first is not blocked on an ask");

        sh::OfferFacts plain;
        plain.askable  = 1;
        plain.players  = 1;
        plain.groupOk  = true;
        plain.grantsOn    = true;
        plain.grantStepOk = true;
        plain.botLevel = 10;
        plain.levelCap = 99;
        const auto quiet = sh::offerTools(plain, {});
        check(!quiet.empty() && quiet.front() != sh::RescueTool::AskPlayer, "a step that is not a monster does not lead with ask");
        check(std::ranges::find(quiet, sh::RescueTool::AskPlayer) != quiet.end(), "ask stays on the list when a player can be asked");

        plain.deathGuard = true;
        plain.monster    = true;
        plain.botLevel   = 99;
        plain.levelCap   = 99;
        const auto capped = sh::offerTools(plain, {});
        check(std::ranges::find(capped, sh::RescueTool::LevelFirst) == capped.end(), "level_first is dropped at the cap");
        check(sh::unavailableLine(plain).find("level_first (already that level)") != std::string::npos, "state says the bot cannot level");

        check(!sh::refusalRemoves("ask a player first") && !sh::refusalRemoves("no camp") && !sh::refusalRemoves("bad level") && !sh::refusalRemoves("no reason") &&
                  !sh::refusalRemoves("bad grant") && !sh::refusalRemoves("group not ready") && !sh::refusalRemoves("asked lately") &&
                  !sh::refusalRemoves("no player can be asked") && !sh::refusalRemoves("no player") && !sh::refusalRemoves("level range") &&
                  !sh::refusalRemoves("declined today") && !sh::refusalRemoves("no free bot") && !sh::refusalRemoves("no quest gate"),
              "a situation that can change, a bad argument, or a missing camp does not remove the tool");
        check(sh::refusalRemoves("already that level") && sh::refusalRemoves("QUEST_GROUPS is off") && sh::refusalRemoves("UNBLOCK_GRANTS is off") &&
                  sh::refusalRemoves("not a grant this step allows") && sh::refusalRemoves("not allowed"),
              "a tool this attach cannot run is removed");
    }
    {
        sh::OfferFacts facts;
        facts.deathGuard = true;
        facts.monster    = true;
        facts.grantsOn    = true;
        facts.grantStepOk = true;
        facts.freeBot    = true;
        facts.groupOk    = true;
        facts.botLevel   = 10;
        facts.levelCap   = 99;
        std::vector<sh::RescueTool> removed;
        auto offered = sh::offerTools(facts, removed);
        check(offered.front() == sh::RescueTool::LevelFirst, "loop starts at level_first");
        removed.push_back(sh::RescueTool::LevelFirst);
        offered = sh::offerTools(facts, removed);
        check(offered.front() == sh::RescueTool::GroupBots, "refused tool is removed, the party is next");
        check(!sh::leaveAfterRefusal(offered, 1), "one refusal stays while tools remain");
        removed.push_back(sh::RescueTool::GroupBots);
        offered = sh::offerTools(facts, removed);
        check(offered.front() == sh::RescueTool::Skip, "the next refusal takes skip");
        check(!sh::leaveAfterRefusal(offered, 2), "two refusals stay while a tool remains");
        check(sh::leaveAfterRefusal(offered, 3), "three refusals leave even with tools left");
        removed.push_back(sh::RescueTool::AskPlayer);
        removed.push_back(sh::RescueTool::Skip);
        removed.push_back(sh::RescueTool::Grant);
        removed.push_back(sh::RescueTool::Done);
        offered = sh::offerTools(facts, removed);
        check(offered.empty() && sh::leaveAfterRefusal(offered, 1), "leave when none are left, under the cap");
    }
    {
        const auto refused = sh::toolTried("ask_player_help", "refused", "no player");
        const auto ran     = sh::toolTried("level_first", "ok", {});
        const auto fell    = sh::toolTried("skip_step_for_now", "fallback", {});
        check(refused == "ask_player_help:refused:no player", "refused tool records the reason");
        check(ran == "level_first:ok" && fell == "skip_step_for_now:fallback", "a run and a fallback record their result");
        sh::ShardRecord row;
        row.bot     = "Lamhi";
        row.reason  = "rescue";
        row.step    = "errand:subjob quest:3002";
        row.start   = 10;
        row.end     = 70;
        row.calls   = 3;
        row.tools   = { refused, ran };
        row.outcome = "refused";
        row.stuck   = { "quest death guard: died 3 times on its subjob quest step" };
        const auto line = sh::recordLine(row);
        check(line.find("\"tools\":[\"ask_player_help:refused:no player\",\"level_first:ok\"]") != std::string::npos, "jsonl tools list the refusal and the run");
    }
    {
        sh::OfferFacts death;
        death.deathGuard = true;
        death.monster    = true;
        death.freeBot    = true;
        death.groupOk    = true;
        death.botLevel   = 10;
        death.levelCap   = 99;
        death.gateNeed   = 18;
        check(!sh::blankDue(1) && sh::blankDue(2), "two empty replies, then the fallback");
        check(sh::pickFallback(death, {}) == sh::RescueTool::LevelFirst, "death guard falls back to level_first");
        check(sh::fallbackUntil(10, 99, 18) == 18, "fallback levels to the gate");
        check(sh::fallbackUntil(10, 99, 0) == 15, "fallback levels five up when there is no gate");
        death.botLevel = 99;
        check(sh::pickFallback(death, {}) == sh::RescueTool::GroupBots, "death guard falls back to a party when level cannot rise");
        check(sh::pickFallback(death, { sh::RescueTool::GroupBots }) == sh::RescueTool::Skip, "a removed tool is not the fallback");
        sh::OfferFacts other;
        other.deathGuard = false;
        other.botLevel   = 10;
        other.levelCap   = 99;
        other.freeBot    = true;
        other.groupOk    = true;
        check(sh::pickFallback(other, {}) == sh::RescueTool::Skip, "otherwise the fallback is skip_step_for_now");
        other.skipOk   = false;
        other.freeBot  = false;
        other.groupOk  = false;
        other.botLevel = 99;
        check(sh::pickFallback(other, {}) == sh::RescueTool::None, "no workable tool: no fallback");
    }
    {
        sh::OfferFacts none;
        none.deathGuard  = true;
        none.monster     = true;
        none.players     = 0;
        none.grantsOn    = true;
        none.grantStepOk = true;
        none.freeBot     = true;
        none.groupOk     = true;
        none.botLevel    = 10;
        none.levelCap    = 99;
        const auto offered = sh::offerTools(none, {});
        check(std::ranges::find(offered, sh::RescueTool::AskPlayer) == offered.end(), "no player: ask is hidden");
        check(std::ranges::find(offered, sh::RescueTool::LevelFirst) != offered.end() && std::ranges::find(offered, sh::RescueTool::GroupBots) != offered.end(),
              "no player: the other tools stay offered");
        none.players = 1;
        none.askable = 1;
        const auto later = sh::offerTools(none, {});
        check(!later.empty() && later.front() == sh::RescueTool::AskPlayer, "a player who logs in later can be asked");

        sh::ToolFacts level;
        level.tool       = sh::RescueTool::LevelFirst;
        level.reasonOk   = true;
        level.monster    = true;
        level.hasPlayer  = true;
        level.ask        = sh::AskVerdict::Ok;
        level.askOffered = false;
        level.botLevel   = 10;
        level.untilLevel = 15;
        level.levelCap   = 99;
        check(sh::checkTool(level).ok, "a hidden ask does not block level_first");
        level.tool = sh::RescueTool::GroupBots;
        level.roleOk = true;
        level.questGroups = true;
        level.hasGate = true;
        level.partyInBand = true;
        check(sh::checkTool(level).ok, "a hidden ask does not block the party");

        sh::OfferFacts band;
        band.questGroups = true;
        band.hasGate     = true;
        band.inBand      = false;
        band.groupOk     = false;
        band.botLevel    = 10;
        band.levelCap    = 99;
        band.grantsOn    = true;
        band.grantStepOk = true;
        check(std::string(sh::dropWhy(sh::RescueTool::GroupBots, band)) == "level range", "out of band: level range");
        band.inBand  = true;
        band.groupOk = true;
        band.freeBot = true;
        check(sh::dropWhy(sh::RescueTool::GroupBots, band) == nullptr, "in band later: the party is listed again");
    }
    {
        sh::OfferFacts death;
        death.deathGuard  = true;
        death.freeBot     = true;
        death.groupOk     = true;
        death.botLevel    = 10;
        death.levelCap    = 99;
        death.grantsOn    = true;
        death.grantStepOk = true;
        const auto chain = sh::fallbackChain(death, {});
        check(chain.size() == 3 && chain[0] == sh::RescueTool::LevelFirst && chain[1] == sh::RescueTool::GroupBots && chain[2] == sh::RescueTool::Skip,
              "fallback order is level, party, skip");
        const auto next = sh::fallbackChain(death, { sh::RescueTool::LevelFirst });
        check(next.size() == 2 && next[0] == sh::RescueTool::GroupBots && next[1] == sh::RescueTool::Skip,
              "a failed level_first tries the next tool in the same call");
        check(sh::toolTried("level_first", "fallback-refused", "no camp") == "level_first:fallback-refused:no camp",
              "a refused fallback is marked as a fallback");
        death.moveBlock = "not the party leader";
        const auto held = sh::offerTools(death, {});
        check(std::ranges::find(held, sh::RescueTool::LevelFirst) == held.end(), "level_first is dropped when the bot cannot leave");
        check(sh::unavailableLine(death).find("level_first (not the party leader)") != std::string::npos, "state says why level was dropped");
        const auto around = sh::fallbackChain(death, {});
        check(!around.empty() && around.front() == sh::RescueTool::GroupBots, "a blocked level_first is not the fallback");
        death.moveBlock = "stays in town";
        const auto town = sh::offerTools(death, {});
        check(std::ranges::find(town, sh::RescueTool::LevelFirst) == town.end(), "stays in town: no level_first");
    }
    {
        sh::OfferFacts step;
        step.grantsOn  = true;
        step.botLevel  = 10;
        step.levelCap  = 99;
        step.groupOk   = true;
        step.freeBot   = true;
        const auto bare = sh::offerTools(step, {});
        check(std::ranges::find(bare, sh::RescueTool::Grant) == bare.end(), "grant is dropped when the step has nothing to grant");
        check(sh::unavailableLine(step).find("request_grant (not a grant this step allows)") != std::string::npos, "state says the step has nothing to grant");
        step.grantStepOk = true;
        const auto granted = sh::offerTools(step, {});
        check(std::ranges::find(granted, sh::RescueTool::Grant) != granted.end(), "grant is offered when the step is short a drop");

        sh::ToolFacts grant;
        grant.tool         = sh::RescueTool::Grant;
        grant.reasonOk     = true;
        grant.grantsOn     = true;
        grant.grantWordOk  = false;
        grant.grantStepOk  = false;
        grant.grantAllowed = false;
        check(std::string(sh::checkTool(grant).refuse) == "not a grant this step allows", "a bad word on an empty step removes the tool");
        check(sh::refusalRemoves("not a grant this step allows"), "that refusal removes request_grant");
    }
    {
        check(sh::reachableCap(75, 50) == 50, "genkai 50 under a server cap of 75");
        check(sh::reachableCap(75, 0) == 50, "genkai 0 is 50");
        check(sh::reachableCap(99, 99) == 99, "genkai at the server cap");
        check(sh::reachableCap(75, 99) == 75, "server cap below genkai");
        sh::OfferFacts capped;
        capped.deathGuard  = true;
        capped.botLevel    = 50;
        capped.levelCap    = sh::reachableCap(75, 50);
        capped.groupOk     = true;
        capped.freeBot     = true;
        capped.grantsOn    = true;
        capped.grantStepOk = true;
        const auto offered = sh::offerTools(capped, {});
        check(std::ranges::find(offered, sh::RescueTool::LevelFirst) == offered.end(), "level_first is dropped at genkai");
        check(sh::pickFallback(capped, {}) == sh::RescueTool::GroupBots, "at genkai the fallback is the party");
        check(!sh::levelWorkable(50, 50, 0) && sh::fallbackUntil(50, 50, 0) == 50, "genkai is not a level the bot can gain");
    }
    {
        sh::OfferFacts only;
        only.botLevel = 99;
        only.levelCap = 99;
        only.grantsOn = false;
        only.players  = 0;
        only.groupOk  = false;
        const std::vector<sh::RescueTool> removed{ sh::RescueTool::Skip };
        const auto offered = sh::offerTools(only, removed);
        check(offered.size() == 1 && offered.front() == sh::RescueTool::Done, "only done remains");
        check(sh::nothingUseful(offered) && sh::leaveAfterRefusal(offered, 0), "only done: leave without another think");
        check(!sh::nothingUseful(sh::offerTools(only, {})), "skip still counts as useful");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
