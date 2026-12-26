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
        const auto plainOrder = sh::fallbackOrder(false);
        check(!plainOrder.empty() && plainOrder.back() == sh::RescueTool::Skip, "skip is last in the fallback");
        check(sh::pickFallback(other, {}) == sh::RescueTool::LevelFirst, "otherwise level_first comes before skip");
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

    {
        check(!sh::stepMayAttach("") && !sh::stepMayAttach("mission:0:0:65535") && !sh::stepMayAttach("mission:1:2:65535"), "fact 65535 never attaches");
        check(sh::stepMayAttach("mission:1:2:18") && sh::stepMayAttach("errand:rank:0"), "a real step still attaches");
        check(sh::rankStepKey(0) == "errand:rank:0" && sh::rankNationOf("errand:rank:2") == 2, "rank key is its own step");
        check(sh::rankNationOf("mission:0:0:65535") < 0, "a mission key is not a rank key");
        sh::RankLook rank;
        rank.was = 2;
        rank.now = 2;
        check(!sh::rankFinished(rank), "rank unchanged is not finished");
        rank.now = 3;
        check(sh::rankFinished(rank), "a higher rank finishes the donation");
        sh::StuckBook book;
        book.note(3, "mission:0:0:65535", "quest death guard", false, 1000);
        check(book.get(3) == nullptr, "the book refuses fact 65535");
        book.note(3, "errand:rank:1", "quest death guard", false, 1000, 2);
        check(book.get(3) != nullptr && book.get(3)->step == "errand:rank:1" && book.get(3)->mark == 2, "a rank step is stored with its rank");
    }
    {
        auto facts = ready();
        facts.cooled       = true;
        facts.stallMinutes = 30;
        facts.failures     = 0;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "after a leave, 30 min is not enough");
        facts.failures = 2;
        check(sh::decideAttach(facts).verdict == sh::AttachVerdict::Wait, "after a leave, two new failures wait");
        facts.failures = 3;
        const auto again = sh::decideAttach(facts);
        check(again.verdict == sh::AttachVerdict::Attach && std::string(again.why) == "failed", "after a leave, three new failures attach");
        sh::StuckBook book;
        book.note(9, "mission:1:2:4", "died", false, 1000);
        book.quiet(9, 5000);
        check(book.get(9)->cooled && book.get(9)->failures == 0, "quiet requires new failures");
        book.note(9, "mission:1:2:4", "died", false, 5100);
        check(book.get(9)->cooled && book.get(9)->failures == 1, "a new failure keeps the cooled step");
    }
    {
        const auto left = 1'700'000'000;
        check(!sh::lateDue(left, left + 60, false), "an open step is not a late rescue");
        check(sh::lateDue(left, left + 23 * 3600, true), "finished inside 24 h");
        check(!sh::lateDue(left, left + 24 * 3600 + 1, true), "finished after 24 h is not late");
        check(sh::lateLine("Quell", "errand:rank:0") == "bots: shard late rescue Quell errand:rank:0", "late rescue line");
        check(sh::stepDoneLine("Quell", "mission:1:2:18", "go_to_step") == "bots: shard step done Quell mission:1:2:18 via go_to_step", "step done names the tool");
    }
    {
        sh::FightGate fight;
        check(std::string(sh::fightRefuseReason(fight)) == "no blocker", "fight: no mob");
        fight.hasMob = true;
        check(std::string(sh::fightRefuseReason(fight)) == "no gate", "fight: a mob with no stored gate is refused");
        fight.kind     = sh::FightKind::Mission;
        fight.con      = sh::kConIncrediblyTough;
        fight.botLevel = 10;
        check(std::string(sh::fightRefuseReason(fight)) == "con", "fight: incredibly tough solo uses missionFightRefused");
        fight.inParty = true;
        check(sh::fightRefuseReason(fight) == nullptr, "fight: a live party is not refused on con");
        fight.inParty   = false;
        fight.kind      = sh::FightKind::Boss;
        fight.mobLevel  = 20;
        fight.partySize = 1;
        check(std::string(sh::fightRefuseReason(fight)) == "needs a party", "fight: an NM under the level uses bossFightRefused");
        fight.botLevel = 22;
        check(sh::fightRefuseReason(fight) == nullptr, "fight: an NM two levels under is taken, con ignored");
        // The old "SAFE_SOLO_PICKS off keeps the boss pick" case was the retired switch.
        sh::FightGate farm;
        farm.hasMob   = true;
        farm.kind     = sh::FightKind::Farm;
        farm.con      = 6;
        check(std::string(sh::fightRefuseReason(farm)) == "con", "farm: Very Tough solo uses runnerFarmRefused");
        farm.con = 5;
        // The old "Tough is kept when even-only is off" case was the retired switch.
        check(std::string(sh::fightRefuseReason(farm)) == "con", "farm: Tough solo is refused");
        farm.inParty = true;
        farm.con     = 7;
        check(sh::fightRefuseReason(farm) == nullptr, "farm: a live party is not refused");
        sh::FightGate missionFarm;
        missionFarm.hasMob = true;
        missionFarm.kind   = sh::FightKind::MissionFarm;
        missionFarm.con    = 5;
        check(std::string(sh::fightRefuseReason(missionFarm)) == "con", "mission farm: Tough solo uses the farm cap");
        missionFarm.con = 4;
        check(sh::fightRefuseReason(missionFarm) == nullptr, "mission farm: Even Match is kept");
        missionFarm.con     = 7;
        missionFarm.inParty = true;
        check(sh::fightRefuseReason(missionFarm) == nullptr, "mission farm: a live party is not capped");
        missionFarm.inParty     = false;
        missionFarm.con         = 4;
        missionFarm.runner      = sh::stepIsRunner("errand:subjob quest:3001");
        missionFarm.nmNear      = true;
        check(sh::fightRefuseReason(missionFarm) == nullptr, "mission farm: a subjob step is the runner, so the camp is not capped");
        missionFarm.runner = sh::stepIsRunner("mission:1:2:4");
        check(std::string(sh::fightRefuseReason(missionFarm)) == "NM near", "mission farm: the stuck mission step still refuses an NM nearby");
        missionFarm.nmNear = false;
        missionFarm.linker = true;
        check(std::string(sh::fightRefuseReason(missionFarm)) == "links", "mission farm: a linking camp is refused");
        missionFarm.linker      = false;
        missionFarm.higherAggro = true;
        check(std::string(sh::fightRefuseReason(missionFarm)) == "aggro near", "mission farm: a higher aggressive mob is refused");
        missionFarm.higherAggro = false;
        missionFarm.inParty     = true;
        missionFarm.nmNear      = true;
        missionFarm.linker      = true;
        missionFarm.higherAggro = true;
        missionFarm.con         = 7;
        check(sh::fightRefuseReason(missionFarm) == nullptr, "mission farm: a live party is not capped by the camp checks");
        sh::FightGate bossStep;
        bossStep.hasMob    = true;
        bossStep.kind      = sh::FightKind::Boss;
        bossStep.mobLevel  = 20;
        bossStep.botLevel  = 10;
        bossStep.partySize = 1;
        bossStep.runner    = sh::stepIsRunner("mission:0:1:2");
        check(std::string(sh::fightRefuseReason(bossStep)) == "needs a party", "boss: the stuck mission step is not a runner");
        bossStep.runner = sh::stepIsRunner("errand:limit break:1");
        check(sh::fightRefuseReason(bossStep) == nullptr, "boss: a limit-break step is the runner");
        bossStep.kind   = sh::FightKind::Mission;
        bossStep.con    = sh::kConIncrediblyTough;
        bossStep.runner = sh::stepIsRunner("errand:artifact quest:3");
        check(std::string(sh::fightRefuseReason(bossStep)) == "con", "mission fight: an artifact step is not a runner");
        bossStep.runner = sh::stepIsRunner("errand:job quest:9");
        check(sh::fightRefuseReason(bossStep) == nullptr, "mission fight: a job step is the runner");
        check(sh::stepIsRunner("errand:job quest:1004") && sh::stepIsRunner("errand:subjob quest:3001") && sh::stepIsRunner("errand:limit break:2") &&
                  !sh::stepIsRunner("mission:1:2:4") && !sh::stepIsRunner("errand:artifact quest:12") && !sh::stepIsRunner("errand:rank:0"),
              "runner is the stuck step, not a later trip");
        sh::FightMember dead;
        dead.dead     = true;
        dead.sameZone = true;
        dead.level    = 1;
        dead.healer   = true;
        sh::FightMember away;
        away.sameZone = false;
        away.level    = 75;
        away.healer   = true;
        sh::FightMember zoning;
        zoning.sameZone = true;
        zoning.zoning   = true;
        zoning.level    = 75;
        sh::FightMember here;
        here.sameZone = true;
        here.level    = 12;
        here.healer   = true;
        const auto counted = sh::countFightParty(20, false, { dead, away, zoning, here });
        check(counted.size == 2 && counted.minLevel == 12 && counted.healer, "fight party counts only a live member in the zone");
        const auto alone = sh::countFightParty(20, false, { dead, away, zoning });
        check(alone.size == 1 && alone.minLevel == 20 && !alone.healer, "dead, away, and zoning members are not the party");

        sh::JobGate job;
        check(std::string(sh::jobRefuseReason(job)) == "no job", "job: none named");
        job.job = 3;
        check(std::string(sh::jobRefuseReason(job)) == "JOB_CHANGE is off", "job: switch off");
        job.changeOn = true;
        check(std::string(sh::jobRefuseReason(job)) == "not on the card", "job: not on the card");
        job.onCard = true;
        check(std::string(sh::jobRefuseReason(job)) == "not at level", "job: locked");
        job.unlocked = true;
        job.hasLevel = true;
        job.already  = true;
        check(std::string(sh::jobRefuseReason(job)) == "already that job", "job: already wearing it");
        job.already = false;
        check(std::string(sh::jobRefuseReason(job)) == "can't change", "job: not in town");
        job.canChange = true;
        check(sh::jobRefuseReason(job) == nullptr, "job: the card allows it");

        check(std::string(sh::goRefuseReason(false)) == "no trip", "go: no trip");
        check(sh::goRefuseReason(true) == nullptr, "go: the trip can run");
        check(sh::refusalRemoves("no trip") && sh::refusalRemoves("JOB_CHANGE is off") && sh::refusalRemoves("no card job possible") &&
                  sh::refusalRemoves("lease ending") && !sh::refusalRemoves("con") && !sh::refusalRemoves("needs a party") &&
                  !sh::refusalRemoves("can't change") && !sh::refusalRemoves("no job") && !sh::refusalRemoves("not on the card") &&
                  !sh::refusalRemoves("already that job"),
              "a bad job name stays listed; no card job possible is removed");
        job.cardPossible = false;
        check(std::string(sh::jobRefuseReason(job)) == "no card job possible", "job: the card has nothing else to wear");
        job.cardPossible = true;
        job.job          = 0;
        check(std::string(sh::jobRefuseReason(job)) == "no job" && !sh::refusalRemoves("no job"), "job: a missing name does not remove change_job");

        sh::ToolFacts tool;
        tool.tool      = sh::RescueTool::GoToStep;
        tool.reasonOk  = true;
        tool.goOk      = false;
        check(std::string(sh::checkTool(tool).refuse) == "no trip", "check: go refuses");
        tool.tool            = sh::RescueTool::FightBlocker;
        tool.fight.hasMob    = true;
        tool.fight.kind      = sh::FightKind::Mission;
        tool.fight.con       = sh::kConIncrediblyTough;
        check(std::string(sh::checkTool(tool).refuse) == "con", "check: fight refuses on con");
        tool.tool          = sh::RescueTool::ChangeJob;
        tool.job.job       = 3;
        tool.job.changeOn  = false;
        check(std::string(sh::checkTool(tool).refuse) == "JOB_CHANGE is off", "check: job refuses");
        tool.tool       = sh::RescueTool::LevelFirst;
        tool.reasonOk   = true;
        tool.leaseShort = true;
        tool.botLevel   = 10;
        tool.untilLevel = 15;
        tool.levelCap   = 99;
        check(std::string(sh::checkTool(tool).refuse) == "lease ending", "level: the lease is inside five minutes");
    }
    {
        check(sh::isYes("Yes I'll help") && sh::isYes("ok") && !sh::isYes("no") && !sh::isYes("maybe later"), "yes words");
        check(!sh::isYes("nope, I'm in the middle of a fight right now, ask someone else for help"), "a long nope that says help is not a yes");
        check(!sh::isYes("I won't help") && !sh::isYes("help") && !sh::isYes("coming"), "help and coming are not a yes");
        std::string longYes(49, 'a');
        longYes.replace(0, 4, "yes ");
        check(!sh::isYes(longYes) && sh::isYes("yes"), "a yes has to be a short tell");
        check(!sh::thinkNowAfterAnswer(true) && sh::thinkNowAfterAnswer(false), "a yes does not think again on that tick");
        check(!sh::escortingNow(true, false, false, false) && sh::escortingNow(true, true, false, false), "escorting starts when the asked player has joined");
        check(!sh::escortingNow(true, true, true, false) && !sh::escortingNow(true, true, false, true), "a decline or a timeout clears escorting");
        check(sh::followAfterLeave(5, 5) == 0 && sh::followAfterLeave(9, 5) == 9, "leaving clears the follow this ask set");
        const auto accept = sh::helpPlan(true, true);
        check(accept.act == sh::HelpAct::Accept && accept.follow && accept.hold, "a yes to their invite accepts and follows");
        const auto invite = sh::helpPlan(true, false);
        check(invite.act == sh::HelpAct::Invite && invite.follow, "a yes with no invite sends one");
        check(sh::helpPlan(false, false).act == sh::HelpAct::None, "not a yes: no follow");
    }
    {
        sh::OfferFacts farm;
        farm.grantStepOk = true;
        farm.grantsOn    = true;
        farm.botLevel    = 10;
        farm.levelCap    = 99;
        farm.askable     = 1;
        farm.players     = 1;
        const auto smallFarm = sh::listedTools(farm, {}, true);
        check(smallFarm.size() == 3 && smallFarm[0] == sh::RescueTool::Grant && smallFarm[1] == sh::RescueTool::LevelFirst &&
                  smallFarm[2] == sh::RescueTool::AskPlayer,
              "small model, farm: grant, level, ask");
        sh::OfferFacts block;
        block.monster   = true;
        block.canFight  = true;
        block.groupOk   = true;
        block.freeBot   = true;
        block.askable   = 1;
        block.players   = 1;
        block.botLevel  = 10;
        block.levelCap  = 99;
        const auto smallBlock = sh::listedTools(block, {}, true);
        check(smallBlock.size() == 3 && smallBlock[0] == sh::RescueTool::FightBlocker && smallBlock[1] == sh::RescueTool::GroupBots &&
                  smallBlock[2] == sh::RescueTool::AskPlayer,
              "small model, blocker: fight, group, ask");
        sh::OfferFacts walk;
        walk.canGo    = true;
        walk.groupOk  = true;
        walk.freeBot  = true;
        walk.askable  = 1;
        walk.players  = 1;
        walk.botLevel = 10;
        walk.levelCap = 99;
        const auto smallWalk = sh::listedTools(walk, {}, true);
        check(smallWalk.size() == 3 && smallWalk[0] == sh::RescueTool::GoToStep && smallWalk[1] == sh::RescueTool::AskPlayer &&
                  smallWalk[2] == sh::RescueTool::Skip,
              "small model, walk: go, ask, skip");
        const auto full = sh::listedTools(walk, {}, false);
        const auto old  = sh::offerTools(walk, {});
        check(full == old && full.size() > 3 && full.front() == sh::RescueTool::GroupBots, "small model off: the old full list");
        sh::OfferFacts bare;
        bare.monster   = true;
        bare.deathGuard = true;
        bare.botLevel  = 10;
        bare.levelCap  = 99;
        const auto filled = sh::listedTools(bare, {}, true);
        check(filled.size() == 2 && filled[0] == sh::RescueTool::LevelFirst && filled[1] == sh::RescueTool::Skip,
              "small model, no fight or player: level_first, then skip");
        check(sh::cohortBlocksRescue(true, false) && !sh::cohortBlocksRescue(true, true) && !sh::cohortBlocksRescue(false, false),
              "a JP cohort bot is not excluded");
    }
    {
        check(sh::verdictDue(0, 1000) && !sh::verdictDue(1000, 1000 + 599) && sh::verdictDue(1000, 1000 + 600), "verdict line at most once per 10 min");
        check(sh::verdictStampKey(7, sh::VerdictKind::Attach) != sh::verdictStampKey(7, sh::VerdictKind::Excluded) &&
                  sh::verdictStampKey(7, sh::VerdictKind::Attach) == sh::verdictStampKey(7, sh::VerdictKind::Attach),
              "verdict rate limit is per bot and kind");
        check(!sh::lateArmed("with a player") && !sh::lateArmed("switch off") && sh::lateArmed("timeout"), "a player join or a switch-off is not a late rescue");
        check(sh::lateCheckDue(0, 100) && !sh::lateCheckDue(1000, 1059) && sh::lateCheckDue(1000, 1060), "a late check is at most once a minute");
        const auto limitRelease = sh::stepRelease("errand:limit break:1");
        check(limitRelease.backoff && !limitRelease.limitBlock && !limitRelease.questGate, "change_job releases the wait, not the limit block");
        const auto gateRelease = sh::stepRelease("mission:1:2:18");
        check(gateRelease.backoff && !gateRelease.questGate && !gateRelease.limitBlock, "go_to_step does not release a quest gate");
        sh::StuckBook fought;
        fought.note(4, "mission:1:2:4", "fight", false, 1000, -1, 99, sh::FightKind::Boss);
        check(fought.get(4) != nullptr && fought.get(4)->fight == sh::FightKind::Boss && fought.get(4)->blocker == 99, "the stuck row keeps the gate that refused");
        fought.note(4, "mission:1:2:4", "again", false, 1100);
        check(fought.get(4)->fight == sh::FightKind::Boss, "a later note without a gate keeps the one stored");
        check(sh::verdictLine("Quell", "mission:1:2:18", sh::VerdictKind::Attach, {}) == "bots: shard verdict Quell mission:1:2:18 attach", "verdict attach");
        check(sh::verdictLine("Quell", "mission:1:2:18", sh::VerdictKind::Excluded, "cohort") == "bots: shard verdict Quell mission:1:2:18 excluded:cohort",
              "verdict excluded");
        check(sh::verdictLine("Quell", "mission:1:2:18", sh::VerdictKind::NotStuck, {}) == "bots: shard verdict Quell mission:1:2:18 not stuck", "verdict not stuck");
        check(sh::verdictLine("Quell", "mission:1:2:18", sh::VerdictKind::Cap, {}) == "bots: shard verdict Quell mission:1:2:18 cap", "verdict cap");
        check(sh::verdictLine("Quell", "mission:1:2:18", sh::VerdictKind::Cap, "attached cap") == "bots: shard verdict Quell mission:1:2:18 cap:attached cap", "a cap verdict names its cap");
        sh::AttachFacts excluded;
        excluded.cohort = true;
        check(std::string(sh::exclusionWhy(excluded)) == "cohort", "exclusion names the cohort");
        check(sh::levelHuntSeconds(0, 60 * 60) == 55 * 60, "level_first ends five minutes before the lease");
        check(sh::levelHuntSeconds(58 * 60, 60 * 60) == 0, "inside the last five minutes the hunt does not start");
        sh::StepPlace place;
        place.npc  = "Ambrotien";
        place.zone = "Southern San d'Oria";
        place.item = "4148";
        check(sh::stepPlaceLine(place) == "Next: Ambrotien in Southern San d'Oria, item 4148.", "state names the npc, zone, and item");
        check(sh::stepPlaceLine({}).empty(), "no place: no next line");
        sh::OfferFacts company;
        company.withPlayer  = true;
        company.canFight    = true;
        company.canGo       = true;
        company.canJob      = true;
        company.monster     = true;
        company.groupOk     = true;
        company.freeBot     = true;
        company.grantsOn    = true;
        company.grantStepOk = true;
        company.askable     = 1;
        company.players     = 1;
        company.botLevel    = 10;
        company.levelCap    = 99;
        const auto beside = sh::listedTools(company, {}, true);
        check(beside.size() == 3 && beside[0] == sh::RescueTool::Done && beside[1] == sh::RescueTool::Skip && beside[2] == sh::RescueTool::AskPlayer,
              "a real player's party keeps done, skip, and ask");
        check(std::string(sh::dropWhy(sh::RescueTool::FightBlocker, company)) == "with a player" && sh::dropWhy(sh::RescueTool::Skip, company) == nullptr &&
                  !sh::allowedBesidePlayer(sh::RescueTool::GoToStep) && !sh::allowedBesidePlayer(sh::RescueTool::ChangeJob),
              "fight, go, and a job change are off beside a real player");
    }
    {
        sh::ToolFacts named;
        named.withPlayer = true;
        named.reasonOk   = true;
        named.goOk       = true;
        named.tool       = sh::RescueTool::GoToStep;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: go the model named is refused beside a player");
        named.tool         = sh::RescueTool::Grant;
        named.grantsOn     = true;
        named.grantWordOk  = true;
        named.grantStepOk  = true;
        named.grantAllowed = true;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: a grant the model named is refused beside a player");
        named.tool        = sh::RescueTool::GroupBots;
        named.roleOk      = true;
        named.questGroups = true;
        named.hasGate     = true;
        named.partyInBand = true;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: grouping bots is refused beside a player");
        named.tool            = sh::RescueTool::FightBlocker;
        named.fight.hasMob    = true;
        named.fight.kind      = sh::FightKind::Mission;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: a fight the model named is refused beside a player");
        named.tool          = sh::RescueTool::ChangeJob;
        named.job.job       = 3;
        named.job.changeOn  = true;
        named.job.onCard    = true;
        named.job.unlocked  = true;
        named.job.hasLevel  = true;
        named.job.canChange = true;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: a job change is refused beside a player");
        named.tool        = sh::RescueTool::LevelFirst;
        named.leaseShort  = false;
        named.untilLevel  = 20;
        named.botLevel    = 10;
        named.levelCap    = 99;
        check(std::string(sh::checkTool(named).refuse) == "with a player", "check: level_first is refused beside a player");
        named.tool        = sh::RescueTool::Skip;
        named.skipMinutes = 30;
        check(sh::checkTool(named).ok, "check: skip stays beside a player");
        named.tool = sh::RescueTool::Done;
        check(sh::checkTool(named).ok, "check: done stays beside a player");
        named.tool      = sh::RescueTool::AskPlayer;
        named.hasPlayer = true;
        named.ask       = sh::AskVerdict::Ok;
        check(sh::checkTool(named).ok, "check: ask stays beside a player");
        named.withPlayer = false;
        named.tool       = sh::RescueTool::GoToStep;
        check(sh::checkTool(named).ok, "check: go still runs when no real player is there");
        check(!sh::refusalRemoves("with a player") && !sh::refusalRemoves("NM near") && !sh::refusalRemoves("links") && !sh::refusalRemoves("aggro near"),
              "a player beside the bot, or a farm camp, does not remove the tool");

        const sh::CardJob war{ 1, true };
        const sh::CardJob pldLocked{ 7, false };
        const sh::CardJob samLocked{ 12, false };
        const sh::CardJob pldOpen{ 7, true };
        check(!sh::cardSwitchPossible(false, true, 1, pldLocked, samLocked, war), "card: locked home and support, wearing start, no switch");
        check(sh::cardSwitchPossible(false, true, 1, pldOpen, samLocked, war), "card: an unlocked home at a level can be worn");
        check(!sh::cardSwitchPossible(true, false, 1, war, pldOpen, samLocked), "neverChange already on its home job: no switch");
        check(sh::cardSwitchPossible(true, false, 7, war, pldOpen, samLocked), "neverChange off its home job: home is the switch");
        check(!sh::cardSwitchPossible(true, false, 1, pldLocked, pldOpen, war), "neverChange: a locked home is not a switch");
        check(sh::cardSwitchPossible(false, false, 1, pldLocked, samLocked, war), "no card: change_job stays listed");
        check(!sh::noteBlankThisTick(true, false, true) && !sh::noteBlankThisTick(true, true, true), "a yes drops the same-tick timeout blank");
        check(!sh::noteBlankThisTick(false, true, true) && sh::noteBlankThisTick(false, false, true) && !sh::noteBlankThisTick(false, false, false),
              "a timeout blank is noted only when this tick has no yes and no reply");
    }

    {
        check(sh::toolSettles(sh::RescueTool::LevelFirst) && sh::toolSettles(sh::RescueTool::Skip) && sh::toolSettles(sh::RescueTool::Grant) &&
                  sh::toolSettles(sh::RescueTool::ChangeJob) && sh::toolSettles(sh::RescueTool::FightBlocker) && sh::toolSettles(sh::RescueTool::Done),
              "level, skip, grant, job, fight, and done settle the step");
        check(!sh::toolSettles(sh::RescueTool::GoToStep) && !sh::toolSettles(sh::RescueTool::AskPlayer) && !sh::toolSettles(sh::RescueTool::GroupBots),
              "a trip, an ask, and a group still need the shard");
        check(std::string(sh::settleOutcome(sh::RescueTool::LevelFirst)) == "level_first" &&
                  std::string(sh::settleOutcome(sh::RescueTool::Skip)) == "skipped" &&
                  std::string(sh::settleOutcome(sh::RescueTool::Grant)) == "granted" &&
                  std::string(sh::settleOutcome(sh::RescueTool::FightBlocker)) == "fight",
              "a settling tool names its outcome");
        check(sh::leaseWaitFor(sh::RescueTool::GoToStep) == sh::LeaseWait::Trip && sh::leaseWaitFor(sh::RescueTool::AskPlayer) == sh::LeaseWait::Ask &&
                  sh::leaseWaitFor(sh::RescueTool::GroupBots) == sh::LeaseWait::Group &&
                  sh::leaseWaitFor(sh::RescueTool::LevelFirst) == sh::LeaseWait::Decision,
              "only a trip, an ask, or a group holds the slot");
        check(sh::holdMinutes(sh::LeaseWait::Trip, 30, 5) == 30 && sh::holdMinutes(sh::LeaseWait::Group, 90, 5) == 90 &&
                  sh::holdMinutes(sh::LeaseWait::Ask, 30, 5) == 5 && sh::holdMinutes(sh::LeaseWait::Decision, 30, 5) == sh::kShardMinutes &&
                  sh::holdMinutes(sh::LeaseWait::Trip, 0, 5) == 1,
              "a trip and a group use the hop budget, an ask uses its window");
        check(std::string(sh::timeoutName(sh::LeaseWait::Trip)) == "timeout: trip" && std::string(sh::timeoutName(sh::LeaseWait::Ask)) == "timeout: ask" &&
                  std::string(sh::timeoutName(sh::LeaseWait::Group)) == "timeout: group" && std::string(sh::timeoutName(sh::LeaseWait::Decision)) == "timeout",
              "a timeout names the wait");
        check(sh::rescueAgainBlocked("mission:0:1:2", "mission:0:1:2", 1000, 1001) &&
                  sh::rescueAgainBlocked("mission:0:1:2", "mission:0:1:2", 1000, 1000 + sh::kRescueAgainSec - 1) &&
                  !sh::rescueAgainBlocked("mission:0:1:2", "mission:0:1:2", 1000, 1000 + sh::kRescueAgainSec),
              "the same step is not rescued again for 2 hours");
        check(!sh::rescueAgainBlocked("mission:0:1:3", "mission:0:1:2", 1000, 1001) && !sh::rescueAgainBlocked("mission:0:1:2", "mission:0:1:2", 1000, 999) &&
                  !sh::rescueAgainBlocked("", "mission:0:1:2", 1000, 2000),
              "a different step, a future stamp, or an empty step is not blocked");
        check(sh::stepDoneLateLine("Akichi", "mission:0:1:2", "level_first") == "bots: shard step done Akichi mission:0:1:2 via level_first (late)",
              "a later finish is credited on the step-done line");
        const std::vector<sh::Waiter> waiting{ { 4, 200, 1000 }, { 2, 100, 1000 }, { 9, 100, 1000 } };
        check(sh::pickLongestWaiting(waiting, 1050, sh::kWaiterStaleSec) == 2, "the longest-waiting bot is the one refused first");
        check(sh::pickLongestWaiting(waiting, 1000 + sh::kWaiterStaleSec, sh::kWaiterStaleSec) == 2, "a bot seen exactly 60 seconds ago is still waiting");
        const std::vector<sh::Waiter> stale{ { 2, 100, 1000 }, { 4, 300, 1061 } };
        check(sh::pickLongestWaiting(stale, 1061, sh::kWaiterStaleSec) == 4, "a bot not seen for over 60 seconds drops out");
        check(sh::pickLongestWaiting({}, 1000, sh::kWaiterStaleSec) == 0, "nobody waiting: no pick");
        const auto summary = sh::hourLine(2, { { "skip_step_for_now", 1 }, { "level_first", 2 } }, { { "timeout: trip", 1 }, { "level_first", 1 } }, 15, 0, 4, 120);
        check(summary ==
                  "bots: shard hour: attached 2, decisions by tool level_first 2, skip_step_for_now 1, outcomes level_first 1, timeout: trip 1, refused 15 "
                  "(attached cap) 0 (hourly cap), slot minutes used 4 of 120",
              "the hour line names attaches, tools, outcomes, refusals, and slot minutes");
        check(sh::hourLine(0, {}, {}, 0, 0, 0, 120) ==
                  "bots: shard hour: attached 0, decisions by tool none, outcomes none, refused 0 (attached cap) 0 (hourly cap), slot minutes used 0 of 120",
              "an empty hour still prints the line");
        check(sh::hourToolOutcome("done", "the model wrote a long unique outcome about this step") == "done", "done is counted by the tool name");
        check(sh::hourToolOutcome("level_first", "level_first") == "level_first" && sh::hourToolOutcome("go_to_step", "timeout: trip") == "timeout: trip",
              "a named outcome stays the hour key");
        std::vector<std::pair<std::string, int>> longOutcomes;
        for (int i = 0; i < 30; ++i)
        {
            longOutcomes.emplace_back("outcome-text-" + std::to_string(i) + "-xxxx", 1);
        }
        const auto clipped = sh::hourLine(1, {}, std::move(longOutcomes), 3, 4, 9, 120, 180);
        const std::string tail = "slot minutes used 9 of 120";
        check(clipped.size() <= 180 && clipped.size() >= tail.size() && clipped.compare(clipped.size() - tail.size(), tail.size(), tail) == 0,
              "the slot-minutes tail is appended after the clip");

        std::vector<sh::StepFollow> follows;
        std::vector<sh::StepLate>   lates;
        sh::StepFollow              stepA;
        stepA.step      = "mission:0:1:2";
        stepA.decision  = "level_first";
        stepA.atSec     = 1000;
        stepA.mark      = 1;
        sh::rememberStep(follows, stepA);
        sh::StepFollow stepB;
        stepB.step      = "mission:0:1:3";
        stepB.decision  = "skipped";
        stepB.atSec     = 1100;
        stepB.mark      = 2;
        sh::rememberStep(follows, std::move(stepB));
        check(follows.size() == 2 && sh::rescueBlockedBy(follows, "mission:0:1:2", 1100) && sh::rescueBlockedBy(follows, "mission:0:1:3", 1100),
              "settling B leaves A's two-hour block");
        check(!sh::rescueBlockedBy(follows, "mission:0:1:9", 1100), "a step with no row is not blocked");
        const auto finishedA = [](const std::string& step, const int) -> bool { return step == "mission:0:1:2"; };
        const auto hits = sh::takeLateCredits(follows, lates, 1200, finishedA);
        check(hits.size() == 1 && hits[0].follow && hits[0].step == "mission:0:1:2" && hits[0].decision == "level_first",
              "a finish of A is still credited after B settled");
        check(sh::stepDoneLateLine("Akichi", hits[0].step, hits[0].decision).find("(late)") != std::string::npos, "that credit is the (late) line");
        check(follows.size() == 1 && sh::rescueBlockedBy(follows, "mission:0:1:3", 1200) && !sh::rescueBlockedBy(follows, "mission:0:1:2", 1200),
              "crediting A drops only A's row");

        std::vector<sh::StepFollow> follows2;
        std::vector<sh::StepLate>   lates2;
        sh::StepLate                lateA;
        lateA.step    = "mission:0:1:2";
        lateA.leftSec = 1000;
        lateA.mark    = 1;
        sh::rememberStep(lates2, std::move(lateA));
        sh::StepFollow settleB;
        settleB.step     = "mission:0:1:3";
        settleB.decision = "skipped";
        settleB.atSec    = 1100;
        sh::rememberStep(follows2, std::move(settleB));
        sh::dropStep(lates2, std::string("mission:0:1:3"));
        check(lates2.size() == 1 && lates2[0].step == "mission:0:1:2", "settling B does not drop A's late row");
        const auto lateHits = sh::takeLateCredits(follows2, lates2, 1200, finishedA);
        check(lateHits.size() == 1 && !lateHits[0].follow && lateHits[0].step == "mission:0:1:2", "a finish of A's late row is still credited");
        check(follows2.size() == 1 && follows2[0].step == "mission:0:1:3", "B's follow is still there");

        std::vector<sh::StepFollow> bounded;
        for (int i = 0; i < 5; ++i)
        {
            sh::StepFollow row;
            row.step  = "step:" + std::to_string(i);
            row.atSec = 1000 + i;
            sh::rememberStep(bounded, std::move(row));
        }
        check(bounded.size() == static_cast<std::size_t>(sh::kStepRows) && bounded.front().step == "step:1" && bounded.back().step == "step:4",
              "a fifth step drops the oldest row");
        sh::StepFollow again;
        again.step  = "step:4";
        again.atSec = 2000;
        sh::rememberStep(bounded, std::move(again));
        check(bounded.size() == 4 && bounded.back().step == "step:4" && bounded.back().atSec == 2000 && bounded.front().step == "step:1",
              "the same step replaces its own row");
    }
    {
        check(sh::tooHardSoloText("mission fight too hard solo: Warchief Vatgit") && sh::tooHardSoloText("Battlefield too hard solo"),
              "a solo fight and a solo battlefield are the same reason");
        check(!sh::tooHardSoloText("mission fight too hard for the party") && !sh::tooHardSoloText("farm too hard"),
              "a party refusal and a farm line are not too hard solo");
        check(sh::hardSoloRecent(1000, 1000 + sh::kHardSoloWindowSec - 1) && !sh::hardSoloRecent(1000, 1000 + sh::kHardSoloWindowSec),
              "too hard solo blocks go_to_step for 30 minutes, then not");
        check(!sh::hardSoloRecent(0, 5000) && !sh::hardSoloRecent(2000, 1000), "no stamp, or a stamp in the future, does not block");
        check(sh::attemptFailed(true, 2) && sh::attemptFailed(true, 0) && !sh::attemptFailed(false, 4) && !sh::attemptFailed(true, -1),
              "a tool that started is dropped while the same step is still stuck, even when the failure count did not rise");

        sh::StuckBook solo;
        solo.note(4, "mission:2:6:139", "mission fight too hard solo", false, 1000);
        check(solo.get(4) != nullptr && solo.get(4)->hardSoloSec == 1000, "the stuck row keeps the too-hard-solo time");
        solo.note(4, "mission:2:6:139", "again", false, 1100);
        check(solo.get(4)->hardSoloSec == 1000, "a later note that is not too hard solo keeps the time");
        solo.note(4, "mission:2:6:139", "mission fight too hard solo", false, 2000);
        check(solo.get(4)->hardSoloSec == 2000, "a new too-hard-solo note moves the time");
        solo.note(4, "mission:0:2:9", "mission battlefield too hard solo", false, 3000);
        check(solo.get(4)->step == "mission:0:2:9" && solo.get(4)->hardSoloSec == 3000, "a new step starts its own too-hard-solo time");
        solo.note(4, "mission:0:2:9", "mission fight too hard for the party", false, 4000);
        check(solo.get(4)->hardSoloSec == 3000, "a party refusal does not count as too hard solo");

        sh::OfferFacts stale;
        stale.monster    = true;
        stale.canFight   = true;
        stale.fightWhy   = "no blocker";
        stale.canGo      = true;
        stale.hardSoloRecent = true;
        stale.botLevel   = 15;
        stale.levelCap   = 99;
        const auto oldList = sh::listedTools(stale, {}, true);
        check(std::ranges::find(oldList, sh::RescueTool::FightBlocker) != oldList.end(), "switch off: a stored mob id still offers fight_blocker");
        check(std::ranges::find(oldList, sh::RescueTool::GoToStep) == oldList.end(),
              "switch off: a monster list that still has fight_blocker does not add go_to_step");
        stale.toolFit = true;
        const auto fitted = sh::listedTools(stale, {}, true);
        check(std::ranges::find(fitted, sh::RescueTool::FightBlocker) == fitted.end(), "too hard solo: fight_blocker is not offered without a live fight");
        check(std::ranges::find(fitted, sh::RescueTool::GoToStep) == fitted.end(), "too hard solo inside 30 minutes: go_to_step is not offered");
        check(!fitted.empty() && fitted.front() == sh::RescueTool::LevelFirst && std::ranges::find(fitted, sh::RescueTool::Skip) != fitted.end(),
              "the think falls through to level_first and skip");
        check(std::string(sh::dropWhy(sh::RescueTool::FightBlocker, stale)) == "no blocker", "the unavailable reason is no blocker");
        check(std::string(sh::dropWhy(sh::RescueTool::GoToStep, stale)) == "too hard solo", "the unavailable reason is too hard solo");
        stale.fightWhy = "needs a party";
        check(std::string(sh::dropWhy(sh::RescueTool::FightBlocker, stale)) == "needs a party", "a boss that needs a party is not offered");
        stale.fightWhy       = nullptr;
        stale.hardSoloRecent = false;
        const auto open = sh::listedTools(stale, {}, true);
        check(std::ranges::find(open, sh::RescueTool::FightBlocker) != open.end(), "a fight the gate allows is still offered");

        sh::OfferFacts walk;
        walk.canGo          = true;
        walk.askable        = 1;
        walk.players        = 1;
        walk.botLevel       = 10;
        walk.levelCap       = 99;
        walk.hardSoloRecent = true;
        const auto walkOld = sh::listedTools(walk, {}, true);
        check(!walkOld.empty() && walkOld.front() == sh::RescueTool::GoToStep, "switch off: a recent too-hard-solo still offers go_to_step");
        walk.toolFit = true;
        const auto walkFit = sh::listedTools(walk, {}, true);
        check(std::ranges::find(walkFit, sh::RescueTool::GoToStep) == walkFit.end() && !walkFit.empty() && walkFit.front() == sh::RescueTool::AskPlayer,
              "switch on: the walk list starts at ask once go_to_step is blocked");

        sh::OfferFacts repeat;
        repeat.monster   = true;
        repeat.canFight  = true;
        repeat.toolFit   = true;
        repeat.groupOk   = true;
        repeat.askable   = 1;
        repeat.players   = 1;
        repeat.botLevel  = 10;
        repeat.levelCap  = 99;
        const std::vector<sh::RescueTool> removed{ sh::RescueTool::FightBlocker, sh::RescueTool::GoToStep };
        repeat.alreadyAsked = true;
        const auto left = sh::listedTools(repeat, removed, true);
        check(std::ranges::find(left, sh::RescueTool::FightBlocker) == left.end() && std::ranges::find(left, sh::RescueTool::GoToStep) == left.end() &&
                  !left.empty() && left.front() == sh::RescueTool::GroupBots,
              "after the ask, a refused fight and a failed go_to_step stay off the list; the party is next");
        std::vector<sh::RescueTool> none = removed;
        none.push_back(sh::RescueTool::GroupBots);
        none.push_back(sh::RescueTool::AskPlayer);
        none.push_back(sh::RescueTool::LevelFirst);
        none.push_back(sh::RescueTool::Skip);
        none.push_back(sh::RescueTool::Grant);
        none.push_back(sh::RescueTool::ChangeJob);
        none.push_back(sh::RescueTool::Done);
        check(sh::nothingUseful(sh::listedTools(repeat, none, true)), "nothing left to offer is not a workable list");

        sh::ToolFacts go;
        go.tool            = sh::RescueTool::GoToStep;
        go.reasonOk        = true;
        go.goOk            = true;
        go.toolFit         = true;
        go.hardSoloRecent  = true;
        check(std::string(sh::checkTool(go).refuse) == "too hard solo", "check: go_to_step refuses a recent too-hard-solo");
        go.toolFit = false;
        check(sh::checkTool(go).ok, "check: the same call still runs when the switch is off");

        const std::vector<sh::StepMate> mates{
            { 1, true, "mission:2:6:139", "mission fight too hard solo" },
            { 2, true, "mission:2:6:139", "mission fight too hard solo: Warchief Vatgit" },
            { 3, true, "mission:2:6:139", "mission fight too hard solo" },
            { 4, true, "mission:2:6:140", "mission fight too hard solo" },
            { 5, true, "mission:0:2:9", "mission battlefield too hard solo" },
            { 6, true, "mission:2:6:139", "mission fight too hard for the party" },
            { 7, false, "mission:2:6:139", "mission fight too hard solo" },
            { 8, true, "mission:1:6:139", "mission fight too hard solo" },
        };
        const auto same = sh::sameStepMates(1, "mission:2:6:139", "mission fight too hard solo", mates);
        check(same.size() == 2 && same[0] == 2 && same[1] == 3, "two other pool bots on the same nation, mission, and fact");
        check(sh::sameStepMates(1, "mission:2:6:139", "needs a party", mates).empty(), "the caller's reason has to be too hard solo");
        check(sh::sameStepMates(5, "mission:0:2:9", "mission battlefield too hard solo", mates).empty(), "a different step has no mate");
        std::vector<sh::StepMate> crowd;
        crowd.push_back({ 1, true, "mission:2:6:139", "mission fight too hard solo" });
        for (std::uint32_t id = 2; id <= 8; ++id)
        {
            crowd.push_back({ id, true, "mission:2:6:139", "mission fight too hard solo" });
        }
        check(sh::sameStepMates(1, "mission:2:6:139", "mission fight too hard solo", crowd).size() == sh::kSameStepInviteCap,
              "same-step mates stop at five");
        check(sh::restateLine({ sh::RescueTool::LevelFirst, sh::RescueTool::Skip }) == "Call one of these tools: level_first skip_step_for_now.",
              "a no-decision retry names the tools that are actually offered");
        const auto counted = sh::hourLine(1, { { "level_first", 1 } }, { { "level_first", 1 } }, 0, 0, 4, 120, sh::kHourLineChars, 2, 1);
        check(counted.find("no decision 2 retried, 1 fallback") != std::string::npos && counted.find("slot minutes used 4 of 120") != std::string::npos,
              "the hour line counts a restated retry and the fallback");
        check(sh::hourLine(0, {}, {}, 0, 0, 0, 120).find("no decision") == std::string::npos, "switch off: the hour line is unchanged");

        sh::OfferFacts askOnly;
        askOnly.monster   = true;
        askOnly.canFight  = false;
        askOnly.askable   = 1;
        askOnly.players   = 1;
        askOnly.botLevel  = 15;
        askOnly.levelCap  = 99;
        const auto oldAsk = sh::listedTools(askOnly, {}, true);
        check(oldAsk.size() == 1 && oldAsk[0] == sh::RescueTool::AskPlayer, "switch off: ask surviving is the whole small list");
        askOnly.toolFit = true;
        const auto mustAsk = sh::listedTools(askOnly, {}, true);
        check(mustAsk.size() == 1 && mustAsk[0] == sh::RescueTool::AskPlayer, "ask first: the list is only ask_player_help");
        const auto fullAsk = sh::listedTools(askOnly, {}, false);
        check(fullAsk.size() == 1 && fullAsk[0] == sh::RescueTool::AskPlayer, "small model off: ask first is still only that tool");
        askOnly.alreadyAsked = true;
        askOnly.fightWhy     = "no blocker";
        const auto besideAsk = sh::listedTools(askOnly, {}, true);
        check(besideAsk.size() == 3 && besideAsk[0] == sh::RescueTool::AskPlayer && besideAsk[1] == sh::RescueTool::LevelFirst &&
                  besideAsk[2] == sh::RescueTool::Skip,
              "after the ask, level and skip stay beside ask when fight and group are gone");
        sh::OfferFacts openFight = askOnly;
        openFight.alreadyAsked   = false;
        openFight.canFight       = true;
        openFight.fightWhy       = nullptr;
        const auto hiddenFight   = sh::listedTools(openFight, {}, true);
        check(hiddenFight.size() == 1 && hiddenFight[0] == sh::RescueTool::AskPlayer, "a fight the gate allows waits until the player has been asked");
        openFight.alreadyAsked = true;
        const auto shownFight  = sh::listedTools(openFight, {}, true);
        check(!shownFight.empty() && shownFight.front() == sh::RescueTool::FightBlocker, "after the ask, that fight is offered");

        check(sh::argumentMiss("bad level") && sh::argumentMiss("bad minutes") && sh::argumentMiss("bad grant"), "a bad argument can be retried");
        check(!sh::argumentMiss("no blocker") && !sh::argumentMiss("already that level") && !sh::argumentMiss("ask a player first") &&
                  !sh::argumentMiss("no reason"),
              "a precondition or an ordering refusal is not a bad argument");
        check(!sh::argumentRules(sh::RescueTool::LevelFirst).empty() && sh::argumentRules(sh::RescueTool::LevelFirst).find("until") != std::string_view::npos,
              "level_first restates its until rule");
        check(sh::argumentRules(sh::RescueTool::Skip).find("1 to 240") != std::string_view::npos, "skip restates the minutes range");
        check(sh::argumentRules(sh::RescueTool::Grant).find("item") != std::string_view::npos, "grant restates the item word");
        check(sh::argumentRules(sh::RescueTool::GoToStep).empty(), "go_to_step has no argument rule to restate");

        check(sh::nextBlank(0, false, false) == 1 && sh::nextBlank(1, true, false) == 2, "switch off: a timeout still counts as a blank");
        check(sh::nextBlank(0, false, true) == 0 && sh::nextBlank(1, false, true) == 1, "switch on: a timeout does not use a blank strike");
        check(sh::nextBlank(0, true, true) == 1 && sh::nextBlank(1, true, true) == 2 && sh::nextBlank(1000, true, true) == 1000,
              "a reply with no tool call uses a blank strike");
        check(sh::countBlankHour(true, true, true) && !sh::countBlankHour(true, true, false) && !sh::countBlankHour(false, true, true) &&
                  !sh::countBlankHour(true, false, true),
              "blank hour counts need the free switch, the fit switch, and a real reply");
        check(sh::restateBlank(true, true) && !sh::restateBlank(true, false) && !sh::restateBlank(false, true),
              "the tool list is restated for a real blank reply while the fit switch is on");

        check(!sh::handedCampStill(false, true, false) && !sh::handedCampStill(true, false, false), "a finished camp or a later activity is not the watch");
        check(sh::handedCampStill(true, true, false) && sh::handedCampStill(false, false, true), "a stretched solo or the watch's walk home is still the camp");

        struct WatchRow
        {
            std::string step;
            int         level{};
        };
        std::vector<WatchRow> watches;
        auto dropped = sh::rememberWatch(watches, WatchRow{ "mission:0:1:2", 15 });
        check(dropped.empty() && watches.size() == 1 && watches[0].level == 15, "the first level watch is kept");
        dropped = sh::rememberWatch(watches, WatchRow{ "mission:0:1:3", 20 });
        check(dropped.empty() && watches.size() == 2 && watches[0].step == "mission:0:1:2" && watches[1].step == "mission:0:1:3",
              "a second step keeps the first watch");
        dropped = sh::rememberWatch(watches, WatchRow{ "mission:0:1:2", 18 });
        check(dropped.size() == 1 && dropped[0].step == "mission:0:1:2" && dropped[0].level == 15 && watches.size() == 2 &&
                  watches.back().step == "mission:0:1:2" && watches.back().level == 18,
              "the same step replaces its watch and that old row is the one to unpark");
        for (int i = 0; i < 3; ++i)
        {
            dropped = sh::rememberWatch(watches, WatchRow{ "mission:0:1:" + std::to_string(4 + i), 20 + i });
        }
        check(watches.size() == static_cast<std::size_t>(sh::kStepRows) && !dropped.empty() && dropped.back().step == "mission:0:1:3",
              "a fifth level watch drops the oldest step");
        check(watches.front().step == "mission:0:1:2" && watches.back().step == "mission:0:1:6", "the replaced step stays and the new one is last");

        auto quiet = ready();
        quiet.failures     = 0;
        quiet.stallMinutes = 0;
        check(sh::decideAttach(quiet).verdict == sh::AttachVerdict::Wait && !sh::waiterStillQueued(sh::AttachVerdict::Wait),
              "no verdict drops the cap waiter");
        check(sh::waiterStillQueued(sh::AttachVerdict::RefuseLimit) && !sh::waiterStillQueued(sh::AttachVerdict::Attach),
              "only a cap refusal keeps a place in the line");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
