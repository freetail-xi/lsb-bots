//
// Goal planner. The card is the ladder: a starting job, the subjob quest, the card's
// unlocks, the genkai breaks, then those jobs' levels. One current goal, and the call
// is code that already exists (takeJob, the job runner, the mission runner, the activity roll).
// A step with no runner is blocked for an hour, logged once, and the next goal that can
// still be done becomes current. Limit breaks walk when LIMIT_BREAKS is on (FRESH_START
// forces that). The ladder goes past 75 up to LEVEL_CAP, with genkai gates at 75, 80, 85,
// 90, and 95. CARD_BEYOND keeps the home job going after the card. Nothing here fights,
// shops, talks, teleports, or grants.
//

#include "bots.h"

#include "bot_qlog.h"
#include "bot_shard.h"
#include "bot_camps_data.h"
#include "bot_quest_group.h" // S415 R52c: kGateMs

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "map/entities/char_entity.h"
#include "map/item_container.h"
#include "map/items.h"
#include "map/utils/charutils.h"

#include <array>
#include <chrono>
#include <map>
#include <string>
#include <string_view>

#include <fmt/format.h>

namespace bots
{

namespace
{

auto jobAbbr(const uint8 job) -> const char*
{
    static constexpr std::array<const char*, 23> names = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    return job < names.size() && names[job][0] != '\0' ? names[job] : "??";
}

struct Card
{
    uint8       home{};
    uint8       homeLevel{};
    uint8       support{};
    uint8       subLevel{};
    uint8       start{};
    uint8       style{ 1 };
    std::string personality;
};

auto goalLabel(const GoalStep& step) -> std::string
{
    switch (step.kind)
    {
        case GoalKind::Level:
            return fmt::format("{} to {}", jobAbbr(step.job), step.level);
        case GoalKind::Subjob:
            return "subjob quest";
        case GoalKind::Unlock:
            return fmt::format("unlock {}", jobAbbr(step.job));
        case GoalKind::Limit:
            return fmt::format("limit break {}", step.level);
        case GoalKind::Maat:
            return "Maat";
        default:
            return "goal";
    }
}

auto loggingBot(const Bot& bot) -> bool
{
    const auto name = settingOr<std::string>("bots.GOALS_LOG_BOT", std::string{});
    if (name.empty())
    {
        return false;
    }
    return lowerCase(name) == lowerCase(bot.name);
}

auto genkaiOf(const CCharEntity* PChar) -> uint8
{
    return PChar->jobs.genkai == 0 ? static_cast<uint8>(50) : PChar->jobs.genkai;
}

auto jobOpen(const CCharEntity* PChar, const uint8 job) -> bool
{
    return job > 0 && job < MAX_JOBTYPE && (PChar->jobs.unlocked & (1u << job)) != 0 && PChar->jobs.job[job] > 0;
}

// PLD through SMN have rows in ju::kSteps. A pool bot walks those while POOL_ERRANDS is on.
// Beastmaster is the BST card, and only while PLAYER_JOBS is on. The pool jobWant path does not start that one.
// BLU through RUN have rows while JOB_UNLOCKS_EX is on and that expansion flag is on.
// The subjob quest is its own walk. Limit breaks walk when LIMIT_BREAKS is on.
auto unlockHasRunner(const Bot& bot, const uint8 job) -> bool
{
    if (job >= 7 && job <= 15)
    {
        if (endgameBot(bot))
        {
            return true;
        }
        if (job == kBstJob)
        {
            return poolErrandBot(bot) && cardJobOf(bot) == static_cast<uint8>(xi::Job::BST) && playerJobsOn();
        }
        return poolErrandBot(bot);
    }
    if (job >= 16 && job <= 22)
    {
        return jobUnlocksExOn() && expansionOpen(job) && exJobGate(bot);
    }
    return false;
}

// Jeuno quest log 3. LB1-LB5 are quests 128-132. LB6-LB9 are 133-136. LB10 is 137, and
// Prelude to Puissance (170) is the step in front of it. Accepted means the break is already underway.
auto limitQuestAccepted(const CCharEntity* PChar, const uint8 number) -> bool
{
    if (PChar == nullptr || number < 1 || number > 10)
    {
        return false;
    }
    auto* who = const_cast<CCharEntity*>(PChar);
    if (number == 10 && charutils::getQuestStatus(who, 3, 170) == 1)
    {
        return true;
    }
    return charutils::getQuestStatus(who, 3, static_cast<uint16>(127 + number)) == 1;
}

// The script's accept check. An accepted quest stays ready so a fetch already started is finished.
// LB1 is level exactly 50 and cap exactly 50. Maat is an old job, level at least 66, cap exactly 70.
// LB6-LB10 run only when LEVEL_CAP is above the cap that break lifts, and the job is on the
// level the Nomad Moogle script asks for.
auto limitReady(const CCharEntity* PChar, const GoalStep& step) -> bool
{
    if (PChar == nullptr || step.job == 0 || step.job >= MAX_JOBTYPE)
    {
        return false;
    }
    const auto number = step.kind == GoalKind::Maat ? static_cast<uint8>(5) : step.level;
    if (limitQuestAccepted(PChar, number))
    {
        // CARD_BEYOND off stops at the card on this path too. An accepted LB6-LB10 does not keep going.
        if (number >= 6 && !cardBeyondOn())
        {
            return false;
        }
        return true;
    }
    const auto cap = genkaiOf(PChar);
    const auto lvl = PChar->jobs.job[step.job];
    const auto top = levelCap();
    if (step.kind == GoalKind::Limit)
    {
        switch (step.level)
        {
            case 1: return lvl == 50 && cap == 50;
            case 2: return lvl >= 51 && cap == 55;
            case 3: return lvl >= 56 && cap == 60;
            case 4: return lvl >= 61 && cap == 65;
            case 6: return cardBeyondOn() && top > 75 && lvl == 75 && cap == 75;
            case 7: return cardBeyondOn() && top > 80 && lvl > 75 && cap == 80;
            case 8: return cardBeyondOn() && top > 85 && lvl > 80 && cap == 85;
            case 9: return cardBeyondOn() && top > 90 && lvl > 85 && cap == 90;
            case 10: return cardBeyondOn() && top > 95 && lvl > 90 && cap == 95;
            default: return false;
        }
    }
    if (step.kind == GoalKind::Maat)
    {
        return step.job <= 15 && lvl >= 66 && cap == 70;
    }
    return false;
}

auto stepDone(const CCharEntity* PChar, const GoalStep& step) -> bool
{
    switch (step.kind)
    {
        case GoalKind::Level:
            return step.job > 0 && step.job < MAX_JOBTYPE && PChar->jobs.job[step.job] >= step.level;
        case GoalKind::Subjob:
            return (PChar->jobs.unlocked & 1u) != 0;
        case GoalKind::Unlock:
            return jobOpen(PChar, step.job);
        case GoalKind::Limit:
        {
            // The cap that break has already written. 5 is Maat, which is its own step.
            static constexpr std::array<uint8, 11> need = { 0, 55, 60, 65, 70, 0, 80, 85, 90, 95, 99 };
            if ((step.level >= 1 && step.level <= 4) || (step.level >= 6 && step.level <= 10))
            {
                return genkaiOf(PChar) >= need[step.level];
            }
            return false;
        }
        case GoalKind::Maat:
            return genkaiOf(PChar) >= 75;
        default:
            return true;
    }
}

// The job is unlocked and still under the cap, so a kill can move this level goal.
auto canLevel(const CCharEntity* PChar, const GoalStep& step) -> bool
{
    return step.kind == GoalKind::Level && jobOpen(PChar, step.job) && PChar->jobs.job[step.job] < genkaiOf(PChar);
}

auto missingRunner(const Bot& bot, const GoalStep& step) -> bool
{
    switch (step.kind)
    {
        case GoalKind::Subjob:
            return !subjobQuestOn(); // Job SQ: The Old Lady / Elder Memories
        case GoalKind::Limit:
        case GoalKind::Maat:
            // The switch off stays not built yet. A cohort bot walks these. A pool bot walks them while POOL_ERRANDS is on.
            return !limitBreaksOn() || !(endgameBot(bot) || poolErrandBot(bot));
        case GoalKind::Unlock:
            return !unlockHasRunner(bot, step.job);
        default:
            return false;
    }
}

// The job runner parks for an hour on no source. A 30 second poll is not that wait.
auto runnerParked(const Bot& bot, const timer::time_point tick) -> bool
{
    return bot.jobNext != timer::time_point{} && tick + std::chrono::minutes(30) < bot.jobNext;
}

// An unlock that never leaves the short poll, or never touches jobNext, is not progress.
// Half an hour of that blocks the step so a later level goal can run.
constexpr auto kUnlockStall = std::chrono::minutes(30);

void blockStep(Bot& bot, GoalStep& step, const std::string& reason, const timer::time_point until)
{
    step.blockedUntil = until;
    if (step.blockNoted)
    {
        return;
    }
    step.blockNoted = true;
    const auto label = goalLabel(step);
    noteEvent(bot, fmt::format("goal blocked: {}", label));
    if (loggingBot(bot))
    {
        ShowInfoFmt("bots: {} goal blocked: {} ({})", bot.name, label, reason);
    }
    noteRescueStuck(bot, std::string("goal:") + label, reason, shard::goalBlockExcluded(reason));
}

void noteGap(Bot& bot, bool& noted, const char* what)
{
    if (noted)
    {
        return;
    }
    noted = true;
    noteEvent(bot, fmt::format("goal blocked: {}", what));
    if (loggingBot(bot))
    {
        ShowInfoFmt("bots: {} goal blocked: {} (not built yet: {})", bot.name, what, what);
    }
    noteRescueStuck(bot, std::string("goal:") + what, "not built yet", true);
}

auto craftLife(const std::string& text) -> bool
{
    const auto lower = lowerCase(text);
    // Whole words. "craft" is not "crafty", and "cook" is not "cookie".
    return saysPhrase(lower, { "blacksmith", "goldsmith", "smith", "craft", "crafter", "crafting", "fisher", "fishing",
                               "weaver", "alchemy", "alchemist", "cook", "cooking", "carpenter", "leather", "tanner",
                               "gather", "gatherer", "gathering" });
}

auto nationLife(const std::string& text) -> bool
{
    const auto lower = lowerCase(text);
    // "nation" sits inside "determination". Only the word, or its plural, counts.
    return saysPhrase(lower, { "nation", "nations", "mission", "missions" });
}

// 0 none, 1 some (nation 1-1 through 1-3), 2 all.
// Casual starts at some. Regular and hardcore start at all. A crafter or blacksmith
// steps down one, so a regular smith does the early missions and skips the rest, and a
// casual smith skips the line. "nation" or "mission" in the text steps back up one.
// keyRole is tank, healer, support, or damage. None of those is a crafter, so the
// personality is what changes the number. The card job is only the ladder.
auto appetiteOf(const uint8 style, const std::string& personality) -> uint8
{
    uint8 appetite = style == 0 ? static_cast<uint8>(1) : static_cast<uint8>(2);
    if (craftLife(personality) && appetite > 0)
    {
        --appetite;
    }
    if (nationLife(personality) && appetite < 2)
    {
        ++appetite;
    }
    return appetite;
}

auto earlyMissions(const CCharEntity* PChar) -> bool
{
    const auto nation = static_cast<uint8>(PChar->profile.nation);
    if (nation > 2)
    {
        return true;
    }
    return !PChar->m_missionLog[nation].complete[2];
}

auto freeSlots(CCharEntity* PChar) -> int
{
    auto* bag = PChar->getStorage(xi::Container::Inventory);
    return bag != nullptr ? static_cast<int>(bag->GetFreeSlotsCount()) : -1;
}

void addStep(std::vector<GoalStep>& goals, const GoalKind kind, const uint8 job, uint8 level)
{
    if (kind == GoalKind::Level)
    {
        if (job == 0 || level == 0)
        {
            return;
        }
        const auto cap = levelCap();
        if (level > cap)
        {
            level = cap;
        }
        for (const auto& have : goals)
        {
            if (have.kind == GoalKind::Level && have.job == job && have.level == level)
            {
                return;
            }
        }
    }
    // A second home path (the card, then CARD_BEYOND) walks the early gates again.
    // Level steps are skipped above. Limit and Maat are not, so the same gate is not pushed twice.
    if (kind == GoalKind::Limit || kind == GoalKind::Maat)
    {
        for (const auto& have : goals)
        {
            if (have.kind == kind && have.job == job && have.level == level)
            {
                return;
            }
        }
    }
    goals.push_back(GoalStep{ kind, job, level, false, {} });
}

// Genkai starts at 50. LB1 is only once the job is 50, and Maat is only when the target
// needs the cap at 75. Past that, the gates are 75, 80, 85, 90, and 95. The target never
// goes above LEVEL_CAP.
void addLevelPath(std::vector<GoalStep>& goals, const uint8 job, uint8 target)
{
    if (job == 0 || target == 0)
    {
        return;
    }
    const auto cap = levelCap();
    if (target > cap)
    {
        target = cap;
    }
    if (target <= 50)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 50);
    addStep(goals, GoalKind::Limit, job, 1);
    if (target <= 55)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 55);
    addStep(goals, GoalKind::Limit, job, 2);
    if (target <= 60)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 60);
    addStep(goals, GoalKind::Limit, job, 3);
    if (target <= 65)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 65);
    addStep(goals, GoalKind::Limit, job, 4);
    if (target <= 70)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 66);
    addStep(goals, GoalKind::Maat, job, 0);
    if (target <= 75)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 75);
    addStep(goals, GoalKind::Limit, job, 6);
    if (target <= 80)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 80);
    addStep(goals, GoalKind::Limit, job, 7);
    if (target <= 85)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 85);
    addStep(goals, GoalKind::Limit, job, 8);
    if (target <= 90)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 90);
    addStep(goals, GoalKind::Limit, job, 9);
    if (target <= 95)
    {
        addStep(goals, GoalKind::Level, job, target);
        return;
    }
    addStep(goals, GoalKind::Level, job, 95);
    addStep(goals, GoalKind::Limit, job, 10);
    addStep(goals, GoalKind::Level, job, target);
}

auto loadCard(Bot& bot, CCharEntity* PChar) -> Card
{
    Card card;
    // loadPool read the card. The query is only for a character that was not in that load.
    uint8       columnJob        = 0;
    uint8       cardJob          = 0;
    uint8       cardLevel        = 0;
    bool        cardSubNull      = true;
    uint8       cardSub          = 0;
    bool        cardSubLevelNull = true;
    uint8       cardSubLevel     = 0;
    uint8       poolLevel        = 0;
    bool        subNull          = true;
    uint8       subjob           = 0;
    uint8       startJob         = 0;
    bool        styleNull        = true;
    uint8       style            = 1;
    bool        personalityNull  = true;
    std::string personality;
    bool        have = false;
    if (const auto* row = poolRowOf(bot.charId))
    {
        have             = true;
        columnJob        = row->poolJob;
        cardJob          = row->cardJob;
        cardLevel        = row->cardLevel;
        cardSubNull      = row->cardSubNull;
        cardSub          = row->cardSub;
        cardSubLevelNull = row->cardSubLevelNull;
        cardSubLevel     = row->cardSubLevel;
        poolLevel        = row->poolLevel;
        subNull          = row->subjobNull;
        subjob           = row->subjob;
        startJob         = row->startJob;
        styleNull        = row->playStyleNull;
        style            = row->playStyle;
        personalityNull  = row->personalityNull;
        personality      = row->personality;
    }
    else if (const auto rset = db::preparedStmt("SELECT card_job, card_level, card_subjob, card_sublevel, start_job, play_style, "
                                                "job, level, subjob, personality FROM bot_pool WHERE charid = ?",
                                                bot.charId);
             rset && rset->next())
    {
        have      = true;
        columnJob = rset->get<uint8>("job");
        poolLevel = rset->get<uint8>("level");
        startJob  = rset->get<uint8>("start_job");
        if (!rset->isNull("card_job"))
        {
            cardJob = rset->get<uint8>("card_job");
        }
        if (!rset->isNull("card_level"))
        {
            cardLevel = rset->get<uint8>("card_level");
        }
        if (!rset->isNull("card_subjob"))
        {
            cardSubNull = false;
            cardSub     = rset->get<uint8>("card_subjob");
        }
        if (!rset->isNull("card_sublevel"))
        {
            cardSubLevelNull = false;
            cardSubLevel     = rset->get<uint8>("card_sublevel");
        }
        if (!rset->isNull("subjob"))
        {
            subNull = false;
            subjob  = rset->get<uint8>("subjob");
        }
        if (!rset->isNull("play_style"))
        {
            styleNull = false;
            style     = rset->get<uint8>("play_style");
        }
        if (!rset->isNull("personality"))
        {
            personalityNull = false;
            personality     = rset->get<std::string>("personality");
        }
    }
    if (!have)
    {
        return card;
    }

    const bool haveCard = cardJob != 0;
    if (haveCard)
    {
        card.home      = cardJob;
        card.homeLevel = cardLevel;
        if (!cardSubNull)
        {
            card.support = cardSub;
        }
        if (!cardSubLevelNull)
        {
            card.subLevel = cardSubLevel;
        }
        else
        {
            card.subLevel = static_cast<uint8>(card.homeLevel / 2);
        }
    }
    else
    {
        card.home      = columnJob != 0 ? columnJob : bot.job;
        card.homeLevel = poolLevel;
        if (!subNull)
        {
            card.support = subjob;
        }
        card.subLevel = static_cast<uint8>(card.homeLevel / 2);
    }
    if (card.home == 0)
    {
        card.home = bot.job;
    }
    // The stored card is LEAST(level, 75). A pool row with no card copied yet still has the raw
    // level. Clip both to that stored cap. Only CARD_BEYOND, in buildGoals, raises the home target.
    const auto cardCap = levelCap() < 75 ? levelCap() : static_cast<uint8>(75);
    if (card.homeLevel > cardCap)
    {
        card.homeLevel = cardCap;
    }
    if (!haveCard || cardSubLevelNull)
    {
        card.subLevel = static_cast<uint8>(card.homeLevel / 2);
    }
    else if (card.subLevel > cardCap)
    {
        card.subLevel = cardCap;
    }
    if (card.support == card.home || card.support >= MAX_JOBTYPE || static_cast<xi::Job>(card.support) == xi::Job::MON)
    {
        card.support = 0;
    }
    if (card.support == 0)
    {
        if (bot.plan.ready && bot.plan.home == card.home && bot.plan.support != 0 && bot.plan.support != card.home)
        {
            card.support = bot.plan.support;
        }
        else
        {
            // Same pick as ensurePlan, so a NULL subjob stays in step before that plan exists.
            card.support = pickSupport(nameHash(bot, PChar->look.race, card.home), card.home, PChar->look.race);
        }
    }

    card.start = startJob >= 1 && startJob <= 6 ? startJob : freshStartJob(card.home, PChar->look.race);
    if (!styleNull)
    {
        card.style = style <= 2 ? style : static_cast<uint8>(1);
    }
    else
    {
        // catchUp rolls this once. FRESH_START makes catchUp return before that roll.
        card.style = xirand::GetRandomNumber<uint8>(3);
        if (!db::preparedStmt("UPDATE bot_pool SET play_style = ? WHERE charid = ? AND play_style IS NULL", card.style, bot.charId))
        {
            ShowErrorFmt("bots: could not store {}'s play style", bot.name);
        }
        else
        {
            notePoolPlayStyle(bot.charId, card.style);
        }
    }
    if (!personalityNull)
    {
        card.personality = std::move(personality);
    }
    return card;
}

void buildGoals(std::vector<GoalStep>& goals, const Card& card)
{
    if (card.home == 0 || card.homeLevel == 0 || card.start == 0)
    {
        return;
    }
    const auto subquest    = settings::get<uint8>("main.SUBJOB_QUEST_LEVEL");
    const auto advanced    = settings::get<uint8>("main.ADVANCED_JOB_LEVEL");
    const bool unlockHome  = card.home >= 7 && card.home < MAX_JOBTYPE;
    const bool unlockSub   = card.support >= 7 && card.support != card.home && card.subLevel > 0;
    const bool needsUnlock = unlockHome || unlockSub;
    const bool wantSub     = subquest > 0 && (card.homeLevel >= subquest || needsUnlock);

    if (wantSub)
    {
        addStep(goals, GoalKind::Level, card.start, subquest);
        addStep(goals, GoalKind::Subjob, 0, 0);
    }
    if (needsUnlock && advanced > subquest)
    {
        addStep(goals, GoalKind::Level, card.start, advanced);
    }
    if (unlockHome)
    {
        addStep(goals, GoalKind::Unlock, card.home, 0);
    }
    if (unlockSub)
    {
        addStep(goals, GoalKind::Unlock, card.support, 0);
    }
    // Finish the card first: home to the card level, then support to the card sub level.
    // Only then, with CARD_BEYOND, the home job from the card level up to LEVEL_CAP.
    addLevelPath(goals, card.home, card.homeLevel);
    if (card.support != 0 && card.support != card.home && card.subLevel > 0)
    {
        addLevelPath(goals, card.support, card.subLevel);
    }
    if (cardBeyondOn() && levelCap() > card.homeLevel)
    {
        addLevelPath(goals, card.home, levelCap());
    }
}

// The forward walk found nothing that can run. The last level step that can still gain a
// level stays current, so a blocked break does not drop the bot off the ladder.
auto fallbackLevel(const Bot& bot, const CCharEntity* PChar, const timer::time_point tick) -> uint8
{
    uint8 found = 0xFF;
    for (std::size_t i = 0; i < bot.goals.size(); ++i)
    {
        const auto& step = bot.goals[i];
        if (step.kind != GoalKind::Level || stepDone(PChar, step) || tick < step.blockedUntil || !canLevel(PChar, step))
        {
            continue;
        }
        found = static_cast<uint8>(i);
    }
    return found;
}

// A party at this level has a camp row whose mobs are above it. Past 75 the old table ended,
// and a party sent to that top band checks Too Weak. No row means the level goal waits.
auto highCamp(const int level) -> bool
{
    const bool capped = levelCap() <= 75;
    for (const auto& row : camps::kCamps)
    {
        // A 76-99 row does not exist while the working cap is still 75.
        if (camps::levelcapRow(row) && capped)
        {
            continue;
        }
        if (camps::optionalRow(row) && !campsGusgenOn())
        {
            continue;
        }
        if (level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi) && !afterEra(row.zone))
        {
            return true;
        }
    }
    return false;
}

// SUBJOB_LEVEL_FIRST sent this bot to level. The subjob step stays on the ladder. The walk clears the
// flag at the solo level, or once the item is in the bag, and the step is current again on the next tick.
// A party keeps the step: the solo refusal does not apply.
auto subjobYielding(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.subjobYieldItem == 0 || PChar == nullptr || PChar->PParty != nullptr || !subjobLevelFirstOn())
    {
        return false;
    }
    if (static_cast<int>(PChar->GetMLevel()) >= static_cast<int>(subjobSoloLevel()))
    {
        return false;
    }
    return true;
}

auto chooseGoal(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool steer) -> uint8
{
    if (!steer)
    {
        for (std::size_t i = 0; i < bot.goals.size(); ++i)
        {
            if (stepDone(PChar, bot.goals[i]))
            {
                continue;
            }
            if (bot.goals[i].kind == GoalKind::Subjob && subjobYielding(bot, PChar))
            {
                continue;
            }
            return static_cast<uint8>(i);
        }
        return 0xFF;
    }

    for (std::size_t i = 0; i < bot.goals.size(); ++i)
    {
        auto& step = bot.goals[i];
        if (stepDone(PChar, step))
        {
            continue;
        }
        if (tick < step.blockedUntil)
        {
            continue;
        }
        // JOBQUEST_NOPATH_FIX: the route to this unlock needs a pass, permit or ticket the bot lacks. The next goal runs.
        if (step.kind == GoalKind::Unlock && jobquestNopathFixOn())
        {
            std::string what;
            if (const auto until = jobUnlockParked(bot, step.job, tick, &what); until != timer::time_point{})
            {
                step.stalledSince = {};
                blockStep(bot, step, fmt::format("needs {}", what), until);
                continue;
            }
        }
        if (step.kind == GoalKind::Unlock && unlockHasRunner(bot, step.job) && runnerParked(bot, tick))
        {
            step.stalledSince = {};
            blockStep(bot, step, "no source", bot.jobNext);
            continue;
        }
        if (step.kind == GoalKind::Unlock && jobUnlocksExOn() && step.job >= 16 && step.job <= 22 && !expansionOpen(step.job))
        {
            if (!step.blockNoted)
            {
                ShowInfoFmt("bots: {} {} blocked ({})", bot.name, jobAbbr(step.job), expansionBlockReason(step.job));
            }
            blockStep(bot, step, expansionBlockReason(step.job), tick + std::chrono::hours(1));
            continue;
        }
        if (missingRunner(bot, step))
        {
            blockStep(bot, step, fmt::format("not built yet: {}", goalLabel(step)), tick + std::chrono::hours(1));
            continue;
        }
        if (limitBreaksOn() && (step.kind == GoalKind::Limit || step.kind == GoalKind::Maat))
        {
            // The script refuses Maat for the jobs after SMN. LB1 refuses anyone who walked past 50.
            if (step.kind == GoalKind::Maat && step.job > 15)
            {
                blockStep(bot, step, "main job", tick + std::chrono::hours(1));
                continue;
            }
            if (step.kind == GoalKind::Limit && step.level == 1 && genkaiOf(PChar) == 50 && step.job < MAX_JOBTYPE &&
                PChar->jobs.job[step.job] > 50 && !limitQuestAccepted(PChar, 1))
            {
                blockStep(bot, step, "level", tick + std::chrono::hours(1));
                continue;
            }
            if (!limitReady(PChar, step))
            {
                continue;
            }
            // A party fight, or a piece that is not in the bag, waits an hour. The other card job levels.
            if (tick < bot.lbBlockUntil)
            {
                blockStep(bot, step, bot.lbReason.empty() ? std::string("limit break") : bot.lbReason, bot.lbBlockUntil);
                continue;
            }
        }
        if (step.kind == GoalKind::Level && !canLevel(PChar, step))
        {
            continue;
        }
        // At the cap the job cannot gain a level until the break. Below that, a level with no
        // camp that still gives exp is blocked instead of camping mobs that check Too Weak.
        if (step.kind == GoalKind::Level && step.job < MAX_JOBTYPE)
        {
            const auto now = static_cast<int>(PChar->jobs.job[step.job]);
            if (now >= 76 && now < static_cast<int>(step.level) && !highCamp(now))
            {
                if (!step.blockNoted)
                {
                    ShowInfoFmt("bots: {} goal blocked: {} (no camp)", bot.name, goalLabel(step));
                }
                blockStep(bot, step, "no camp", tick + std::chrono::hours(1));
                continue;
            }
        }
        if (step.kind == GoalKind::Limit && step.level >= 6 && bot.lbReason == "merits" && step.level == bot.lbBlockLogged &&
            step.job == bot.lbMeritJob && step.job < MAX_JOBTYPE && !highCamp(static_cast<int>(PChar->jobs.job[step.job])))
        {
            if (!step.blockNoted)
            {
                ShowInfoFmt("bots: {} goal blocked: {} (no camp)", bot.name, goalLabel(step));
            }
            blockStep(bot, step, "no camp", tick + std::chrono::hours(1));
            continue;
        }
        // A repeating short wait, or a return that never sets jobNext, used to hold this unlock forever.
        if (step.kind == GoalKind::Unlock && unlockHasRunner(bot, step.job))
        {
            const bool moving = bot.mission && bot.mission->job;
            if (moving)
            {
                step.stalledSince = {};
            }
            else if (step.stalledSince == timer::time_point{})
            {
                step.stalledSince = tick;
            }
            else if (tick >= step.stalledSince + kUnlockStall)
            {
                step.stalledSince = {};
                blockStep(bot, step, "not progressing", tick + std::chrono::hours(1));
                continue;
            }
        }
        if (step.kind == GoalKind::Subjob && subjobYielding(bot, PChar))
        {
            continue;
        }
        return static_cast<uint8>(i);
    }
    return fallbackLevel(bot, PChar, tick);
}

void logGoals(Bot& bot)
{
    if (!loggingBot(bot) || bot.goals.empty())
    {
        return;
    }
    const auto total = bot.goals.size();
    if (!bot.goalListed)
    {
        for (std::size_t i = 0; i < total; ++i)
        {
            ShowInfoFmt("bots: {} goal {}/{}: {}", bot.name, i + 1, total, goalLabel(bot.goals[i]));
        }
        bot.goalListed = true;
        // The list alone is not the current-goal line. Leave the index unset so that line prints next.
        bot.goalLoggedAt = 0xFF;
    }
    if (bot.goalAt == 0xFF)
    {
        // Passing through no-goal must not hide the same index when it becomes current again.
        bot.goalLoggedAt = 0xFF;
    }
    else if (bot.goalAt < bot.goals.size() && bot.goalAt != bot.goalLoggedAt)
    {
        ShowInfoFmt("bots: {} goal {}/{}: {}", bot.name, static_cast<unsigned>(bot.goalAt) + 1, total, goalLabel(bot.goals[bot.goalAt]));
        bot.goalLoggedAt = bot.goalAt;
    }
}

auto readLevelCap() -> uint8
{
    const auto server = settings::get<uint8>("main.MAX_LEVEL");
    const int  raw    = static_cast<int>(settingOr<uint32>("bots.LEVEL_CAP", 75));
    static constexpr int kSteps[] = { 75, 80, 85, 90, 95, 99 };
    int                  step     = 75;
    if (raw >= 75)
    {
        for (const auto one : kSteps)
        {
            if (one <= raw)
            {
                step = one;
            }
        }
    }
    static int sawRaw = -1;
    if (step != raw && sawRaw != raw)
    {
        sawRaw = raw;
        ShowInfoFmt("bots: LEVEL_CAP {} is not a step, using {}", raw, step);
    }
    int result = step;
    if (result > static_cast<int>(server))
    {
        result = 75;
        if (server >= 75)
        {
            for (const auto one : kSteps)
            {
                if (one <= static_cast<int>(server))
                {
                    result = one;
                }
            }
        }
        else
        {
            result = static_cast<int>(server);
        }
        static int sawClip = -1;
        if (sawClip != result)
        {
            sawClip = result;
            ShowInfoFmt("bots: LEVEL_CAP {} clipped to {} (server MAX_LEVEL {})", step, result, static_cast<unsigned>(server));
        }
    }
    if (result < 0)
    {
        result = 0;
    }
    if (result > 99)
    {
        result = 99;
    }
    return static_cast<uint8>(result);
}

auto goalSeenLabel() -> std::map<uint32, std::string>&
{
    static std::map<uint32, std::string> labels;
    return labels;
}

// Same index as last time: no string work. A settings rebuild clears goalSeenAt so a renamed step is logged.
void logGoalChange(Bot& bot)
{
    if (bot.goalSeenAt == bot.goalAt && bot.goalSeenAt != 0xFE)
    {
        return;
    }
    const auto label = (bot.goalAt == 0xFF || bot.goalAt >= bot.goals.size()) ? std::string("none") : goalLabel(bot.goals[bot.goalAt]);
    auto&      prev  = goalSeenLabel()[bot.charId];
    if (!prev.empty() && prev != label)
    {
        ShowInfoFmt("{}", qlog::goalLine(bot.name, prev, label));
    }
    else if (prev.empty() && label != "none")
    {
        ShowInfoFmt("{}", qlog::goalLine(bot.name, "none", label));
    }
    prev           = label;
    bot.goalSeenAt = bot.goalAt;
}

} // namespace

auto goalStepDone(const CCharEntity* PChar, const GoalStep& step) -> bool
{
    return PChar != nullptr && stepDone(PChar, step);
}

void forgetGoalSeen(const uint32 charId)
{
    goalSeenLabel().erase(charId);
}

// Read once a tick, like missionsOn. A settings reload is seen on the next tick (tickMemo's generation).
// The round and clip logs still fire on the first read after the value changes.
auto levelCap() -> uint8
{
    struct Tag;
    return tickMemo<Tag, uint8>(readLevelCap);
}

namespace
{

// One other gated bot on this same fight is enough. The key counts are built once per tick.
auto peersOnStuckFight(const Bot& bot, const timer::time_point tick) -> int
{
    const auto kind = static_cast<questgroup::GateKind>(bot.gateKind);
    if (kind != questgroup::GateKind::Battlefield && kind != questgroup::GateKind::Fight)
    {
        return 0;
    }
    const auto key = questgroup::fightKey(bot.gateKind, bot.gateZone, bot.gateTarget);
    if (key == 0)
    {
        return 0;
    }
    struct Snap
    {
        timer::time_point     at{};
        std::map<uint32, int> count;
    };
    static Snap snap;
    if (snap.at != tick)
    {
        snap.at = tick;
        snap.count.clear();
        auto* online = tickBots();
        if (online != nullptr)
        {
            for (const auto& other : *online)
            {
                if (other.gateNeed == 0 || other.haremBot || other.withPlayer || !poolErrandBot(other))
                {
                    continue;
                }
                const auto otherKind = static_cast<questgroup::GateKind>(other.gateKind);
                if (otherKind != questgroup::GateKind::Battlefield && otherKind != questgroup::GateKind::Fight)
                {
                    continue;
                }
                const auto otherKey = questgroup::fightKey(other.gateKind, other.gateZone, other.gateTarget);
                if (otherKey == 0)
                {
                    continue;
                }
                snap.count[otherKey] += 1;
            }
        }
    }
    const auto found = snap.count.find(key);
    if (found == snap.count.end())
    {
        return 0;
    }
    int n = found->second;
    if (bot.gateNeed != 0 && !bot.haremBot && !bot.withPlayer && poolErrandBot(bot))
    {
        n -= 1;
    }
    if (n < 1)
    {
        return 0;
    }
    return 1;
}

} // namespace

void prepareGoals(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    bot.goalSteer    = false;
    bot.goalLeveling = false;
    bot.goalSeek     = false;
    bot.goalMission  = false;
    bot.goalKind     = GoalKind::None;
    bot.goalJob      = 0;
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }

    // LEVEL_CAP and CARD_BEYOND are read while the ladder is built. A settings reload
    // bumps the generation. The next tick builds again, or a live bot keeps the old list.
    const auto gen = settings::detail::generation.load();
    if (!bot.goalReady || bot.goalGen != gen)
    {
        const bool again = bot.goalReady;
        const auto card  = loadCard(bot, PChar);
        bot.goals.clear();
        buildGoals(bot.goals, card);
        bot.goalStyle    = card.style;
        bot.goalAppetite = appetiteOf(card.style, card.personality);
        bot.goalReady    = true;
        bot.goalGen      = gen;
        if (again)
        {
            bot.goalListed   = false;
            bot.goalLoggedAt = 0xFF;
            bot.goalSeenAt   = 0xFE;
        }
    }

    cardJobOf(bot);
    const bool steer = freshStartOn() && !bot.citizen && !bot.goals.empty();
    bot.goalAt       = chooseGoal(bot, PChar, tick, steer);
    // The list still steers when every remaining step is blocked. Otherwise the mission gate
    // falls open and a bot whose appetite is none starts the nation line.
    if (steer)
    {
        bot.goalSteer = true;
    }
    if (steer && bot.goalAt != 0xFF)
    {
        const auto& step = bot.goals[bot.goalAt];
        bot.goalKind     = step.kind;
        bot.goalJob      = step.job;
        if (step.kind == GoalKind::Level)
        {
            bot.goalLeveling = true;
            const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
            const auto jobLevel  = step.job < MAX_JOBTYPE ? PChar->jobs.job[step.job] : static_cast<uint8>(0);
            bot.goalSeek         = soloBelow > 0 && static_cast<uint32>(jobLevel) >= soloBelow;
        }
        // Short of merits the break stays current, and the capped job has to camp or the bar never fills.
        // A later Limit step must not inherit the wait: the break number and the job both have to match.
        if (step.kind == GoalKind::Limit && bot.lbReason == "merits" && step.level == bot.lbBlockLogged && step.job == bot.lbMeritJob)
        {
            bot.goalLeveling = true;
            const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
            const auto jobLevel  = step.job < MAX_JOBTYPE ? PChar->jobs.job[step.job] : static_cast<uint8>(0);
            bot.goalSeek         = soloBelow > 0 && static_cast<uint32>(jobLevel) >= soloBelow;
        }
        if (step.kind == GoalKind::Unlock && unlockHasRunner(bot, step.job))
        {
            bot.jobWant = step.job;
        }
    }

    // S415 R52 (3) QUEST_GROUPS: a nation step gated "too hard solo" (bot_mission.cpp armQuestGate) levels the job it
    // is on until the step's level, and from SOLO_BELOW on seeks a party, instead of retrying the step every 5-40 min.
    // S415 R52c (review 8): only a live gate (a pool errand bot, inside kGateMs); a stale one is cleared by questGroupTick
    // on the next mission check, and must not steer the ladder meanwhile.
    const bool gateLive = bot.gateNeed != 0 && poolErrandBot(bot) && bot.gateSince != timer::time_point{} &&
                          std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.gateSince).count() < questgroup::kGateMs;
    // QUEST_GROUPS_FIX: skip the ladder only when the slack covers this bot and a peer is on the same fight.
    // A lone bot levels. An artifact gate is not this flag.
    bool groupInstead = false;
    if (questGroupsFixOn() && gateLive)
    {
        const auto kind = static_cast<questgroup::GateKind>(bot.gateKind);
        const int  levelNow = static_cast<int>(PChar->GetMLevel());
        int        entry    = 0;
        if (kind == questgroup::GateKind::Battlefield)
        {
            entry = questgroup::battlefieldEntryLevel(static_cast<uint16>(bot.gateTarget), bot.gateZone);
        }
        const bool fight = kind == questgroup::GateKind::Battlefield || kind == questgroup::GateKind::Fight;
        const bool fits  = questgroup::withinGroupSlack(kind, levelNow, entry, static_cast<int>(bot.gateNeed));
        int        peers = 0;
        if (fight && fits)
        {
            peers = peersOnStuckFight(bot, tick);
        }
        groupInstead = questgroup::groupSkipsLevel(true, fight, fits, peers);
    }
    // An artifact gate levels the same way, on its own clock. It does not occupy the nation gate.
    const bool afGateLive = bot.afGateNeed != 0 && poolErrandBot(bot) && bot.afGateSince != timer::time_point{} &&
                            std::chrono::duration_cast<std::chrono::milliseconds>(tick - bot.afGateSince).count() < questgroup::kGateMs;
    const bool levelNation = gateLive && !groupInstead;
    const bool levelAf     = afGateLive;
    int        gateLevel   = 0;
    if (levelNation)
    {
        gateLevel = static_cast<int>(bot.gateNeed);
    }
    else if (levelAf)
    {
        gateLevel = static_cast<int>(bot.afGateNeed);
    }
    if (steer && questGroupsOn() && (levelNation || levelAf) && !bot.goalLeveling && PChar->PParty == nullptr &&
        static_cast<int>(PChar->GetMLevel()) < gateLevel)
    {
        bot.goalLeveling     = true;
        bot.goalJob          = static_cast<uint8>(PChar->GetMJob());
        const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
        bot.goalSeek         = soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) >= soloBelow;
    }
    // The subjob step was skipped. If the next step is not already a level goal, camp and seek anyway
    // until the solo level. A party is not yielding, so this does not pull a grouped bot off the quest.
    if (subjobYielding(bot, PChar) && !bot.goalLeveling)
    {
        bot.goalLeveling     = true;
        bot.goalJob          = static_cast<uint8>(PChar->GetMJob());
        const auto soloBelow = settingOr<uint32>("bots.SOLO_BELOW", 10);
        bot.goalSeek         = soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) >= soloBelow;
    }
    if (bot.goalSteer && PChar->GetMLevel() >= 10 && bot.goalAppetite != 0)
    {
        const bool want = bot.goalAppetite >= 2 || earlyMissions(PChar);
        if (want)
        {
            // S415 R52c HAREM_ERRANDS: a Harem bot has the runner (it walks it between hunts), so no "goal blocked" line.
            if (endgameBot(bot) || poolErrandBot(bot) || haremErrandCohort(bot))
            {
                bot.goalMission = true;
            }
            else if (missionsOn())
            {
                noteGap(bot, bot.goalMissionNoted, "nation missions");
            }
        }
    }
    if (bot.goalSteer && !endgameBot(bot) && !poolErrandBot(bot) && !haremErrandCohort(bot)) // S415 R52c HAREM_ERRANDS
    {
        const auto slots = freeSlots(PChar);
        if (slots >= 0 && slots < 5)
        {
            noteGap(bot, bot.goalBagNoted, "gobbiebag");
        }
    }

    logGoals(bot);
    logGoalChange(bot);
}

void pursueGoalJob(Bot& bot)
{
    if (!bot.goalSteer)
    {
        return;
    }
    // A job quest or an artifact quest holds the job. So does a nation trip the appetite still wants.
    // A nation trip the gate already closed is dropped before this, and must not hold the job.
    if (bot.mission && (bot.mission->job || bot.mission->af || bot.goalMission))
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr)
    {
        return;
    }
    uint8       job    = 0;
    const char* reason = "goal";
    if ((bot.goalKind == GoalKind::Level || bot.goalKind == GoalKind::Limit || bot.goalKind == GoalKind::Maat) && bot.goalJob != 0)
    {
        job = bot.goalJob;
    }
    else if (bot.goalAt == 0xFF && bot.plan.home != 0)
    {
        // The support path is done, or nothing left can level. Go back to the card home.
        job    = bot.plan.home;
        reason = "home";
    }
    else
    {
        return;
    }
    if (static_cast<uint8>(PChar->GetMJob()) == job)
    {
        return;
    }
    takeJob(bot, job, reason);
}

auto goalUnlockRuns(const Bot& bot) -> bool
{
    if (!bot.goalSteer)
    {
        return true;
    }
    if (bot.mission && bot.mission->job)
    {
        return true;
    }
    return bot.goalKind == GoalKind::Unlock;
}

auto goalLimitRuns(const Bot& bot) -> bool
{
    if (!bot.goalSteer)
    {
        return true;
    }
    // A leftover lb trip is not the current goal. limitBreak drops it.
    return bot.goalKind == GoalKind::Limit || bot.goalKind == GoalKind::Maat;
}

auto goalMissionRuns(const Bot& bot) -> bool
{
    if (!bot.goalSteer)
    {
        return true;
    }
    return bot.goalMission;
}

} // namespace bots
