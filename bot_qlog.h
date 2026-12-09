//
// Quest and mission progress lines. The caller reads the server's quest log, mission log,
// rank, genkai, and job bits at most once a minute and passes two snapshots here.
// This header has no server types. tests/qlog_test.cc compiles it on its own.
//
// A step is a number the server already stores: a quest's progress variable, a nation
// mission's status, or a rank. The first snapshot is a baseline and is not a diff.
// Hours on a finish are whole hours from when that quest or mission was first seen
// accepted in this process (the accept, or the baseline if it was already on).
//

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace bots::qlog
{

enum class Track : uint8_t
{
    Other = 0,
    Subjob,
    Limit,
    Bag,
    Licence,
    Beadeaux,
    Unlock,
};

enum class Ev : uint8_t
{
    QuestStep = 1,
    QuestDone,
    MissionStep,
    MissionDone,
    Rank,
    Unlock,
    Genkai,
};

enum class Why : uint8_t
{
    Accepted = 1,
    Progress,
    Status,
    Rank,
};

// One quest the module walks. stepVar is the char var that is the step while the quest is accepted.
// job is 0 when the quest is not one job's unlock. lb is 1-10 for that limit break, else 0.
struct QuestDef
{
    uint8_t     log;
    uint8_t     id;
    uint8_t     job;
    uint8_t     lb;
    Track       track;
    const char* name;
    const char* stepVar;
};

inline constexpr QuestDef kQuests[] = {
    { 4, 10, 0, 0, Track::Subjob, "The Old Lady", "Quest[4][10]Prog" },
    { 4, 24, 0, 0, Track::Subjob, "Elder Memories", "Quest[4][24]Prog" },

    { 3, 4, 0, 0, Track::Licence, "Chocobo's Wounds", "Quest[3][4]Prog" },

    { 0, 10, 7, 0, Track::Unlock, "A Squire's Test", "Quest[0][10]Prog" },
    { 0, 19, 7, 0, Track::Unlock, "A Squire's Test II", "Quest[0][19]Prog" },
    { 0, 29, 7, 0, Track::Unlock, "A Knight's Test", "Quest[0][29]Prog" },
    { 1, 28, 8, 0, Track::Unlock, "Blade of Darkness", "Quest[1][28]Prog" },
    { 3, 5, 9, 0, Track::Unlock, "Save My Son", "Quest[3][5]Prog" },
    { 3, 19, 9, 0, Track::Unlock, "Path of the Beastmaster", "Quest[3][19]Prog" },
    { 3, 11, 10, 0, Track::Unlock, "The Old Monument", "Quest[3][11]Prog" },
    { 3, 12, 10, 0, Track::Unlock, "A Minstrel in Despair", "Quest[3][12]Prog" },
    { 3, 20, 10, 0, Track::Unlock, "Path of the Bard", "Quest[3][20]Prog" },
    { 2, 31, 11, 0, Track::Unlock, "The Fanged One", "Quest[2][31]Prog" },
    { 5, 129, 12, 0, Track::Unlock, "Forge Your Destiny", "Quest[5][129]Prog" },
    { 1, 60, 13, 0, Track::Unlock, "Ayame and Kaede", "Quest[1][60]Prog" },
    { 0, 93, 14, 0, Track::Unlock, "The Holy Crest", "TheHolyCrest_Event" },
    { 2, 75, 15, 0, Track::Unlock, "I Can Hear a Rainbow", "Quest[2][75]Prog" },
    { 3, 91, 0, 0, Track::Unlock, "The Road to Aht Urhgan", "Quest[3][91]Prog" },
    { 6, 5, 16, 0, Track::Unlock, "An Empty Vessel", "Quest[6][5]Prog" },
    { 6, 6, 17, 0, Track::Unlock, "Luck of the Draw", "Quest[6][6]Prog" },
    { 6, 7, 18, 0, Track::Unlock, "No Strings Attached", "Quest[6][7]Prog" },
    { 3, 95, 19, 0, Track::Unlock, "Lakeside Minuet", "Quest[3][95]Prog" },
    { 7, 6, 20, 0, Track::Unlock, "A Little Knowledge", "Quest[7][6]Prog" },
    { 9, 118, 21, 0, Track::Unlock, "Dances with Luopans", "Quest[9][118]Prog" },
    { 9, 119, 22, 0, Track::Unlock, "Children of the Rune", "RUN_COTR" },

    { 3, 31, 0, 0, Track::Beadeaux, "Mysteries of Beadeaux I", "Quest[3][31]Prog" },
    { 3, 32, 0, 0, Track::Beadeaux, "Mysteries of Beadeaux II", "Quest[3][32]Prog" },

    { 3, 27, 0, 0, Track::Bag, "The Gobbiebag Part I", "Quest[3][27]Prog" },
    { 3, 28, 0, 0, Track::Bag, "The Gobbiebag Part II", "Quest[3][28]Prog" },
    { 3, 29, 0, 0, Track::Bag, "The Gobbiebag Part III", "Quest[3][29]Prog" },
    { 3, 30, 0, 0, Track::Bag, "The Gobbiebag Part IV", "Quest[3][30]Prog" },
    { 3, 74, 0, 0, Track::Bag, "The Gobbiebag Part V", "Quest[3][74]Prog" },
    { 3, 75, 0, 0, Track::Bag, "The Gobbiebag Part VI", "Quest[3][75]Prog" },
    { 3, 93, 0, 0, Track::Bag, "The Gobbiebag Part VII", "Quest[3][93]Prog" },
    { 3, 94, 0, 0, Track::Bag, "The Gobbiebag Part VIII", "Quest[3][94]Prog" },
    { 3, 123, 0, 0, Track::Bag, "The Gobbiebag Part IX", "Quest[3][123]Prog" },
    { 3, 124, 0, 0, Track::Bag, "The Gobbiebag Part X", "Quest[3][124]Prog" },

    { 3, 128, 0, 1, Track::Limit, "In Defiant Challenge", "Quest[3][128]Prog" },
    { 3, 129, 0, 2, Track::Limit, "Atop the Highest Mountains", "Quest[3][129]Prog" },
    { 3, 130, 0, 3, Track::Limit, "Whence Blows the Wind", "Quest[3][130]Prog" },
    { 3, 131, 0, 4, Track::Limit, "Riding on the Clouds", "Quest[3][131]Prog" },
    { 3, 132, 0, 5, Track::Limit, "Shattering Stars", "Quest[3][132]Prog" },
    { 3, 133, 0, 6, Track::Limit, "New Worlds Await", "Quest[3][133]Prog" },
    { 3, 134, 0, 7, Track::Limit, "Expanding Horizons", "Quest[3][134]Prog" },
    { 3, 135, 0, 8, Track::Limit, "Beyond the Stars", "Quest[3][135]Prog" },
    { 3, 136, 0, 9, Track::Limit, "Dormant Powers Dislodged", "Quest[3][136]Prog" },
    { 3, 170, 0, 0, Track::Limit, "Prelude to Puissance", "Quest[3][170]Prog" },
    { 3, 137, 0, 10, Track::Limit, "Beyond Infinity", "Quest[3][137]Prog" },
};

inline constexpr std::size_t kQuestCount = sizeof(kQuests) / sizeof(kQuests[0]);
inline constexpr uint16_t    kNoMission  = 65535;
inline constexpr uint16_t    kNoVar      = 0xFFFF;

// Grok merge fix round (Claude #9): a look more than this long after the last one is a fresh baseline, not a diff.
inline constexpr int64_t kRebaseSeconds = 300;
inline auto rebaseline(const int64_t sinceLast) -> bool
{
    return sinceLast > kRebaseSeconds;
}

constexpr auto uniqueQuests() -> bool
{
    for (std::size_t i = 0; i < kQuestCount; ++i)
    {
        if (kQuests[i].name == nullptr || kQuests[i].name[0] == '\0' || kQuests[i].stepVar == nullptr || kQuests[i].stepVar[0] == '\0')
        {
            return false;
        }
        for (std::size_t j = i + 1; j < kQuestCount; ++j)
        {
            if (kQuests[i].log == kQuests[j].log && kQuests[i].id == kQuests[j].id)
            {
                return false;
            }
        }
    }
    return true;
}

static_assert(uniqueQuests());
static_assert(kQuestCount > 0);

// status 0 available, 1 accepted, 2 completed. step is the progress var while accepted, else -1.
struct QuestSnap
{
    uint8_t status{};
    int32_t step{ -1 };
};

// current 65535 is no mission. complete is the mission log's complete bits. varKey identifies
// the char var being watched; 0xFFFF means this snapshot did not read one.
struct MissionSnap
{
    uint16_t current{ kNoMission };
    uint32_t status{};
    uint64_t complete{};
    int32_t  var{};
    uint16_t varKey{ kNoVar };
    uint8_t  rank{};
};

struct View
{
    MissionSnap                        mission[3]{};
    std::array<QuestSnap, kQuestCount> quests{};
    uint32_t                           unlocked{};
    uint8_t                            genkai{};
};

struct Change
{
    Ev      ev{ Ev::QuestStep };
    Why     why{ Why::Progress };
    Track   track{ Track::Other };
    int64_t from{};
    int64_t to{};
    uint16_t index{};
    uint8_t  nation{};
};

// The trip the bot was on at the previous look. A matching fact name is "what happened".
struct ActHint
{
    bool    mission{};
    bool    job{};
    bool    subjob{};
    bool    lb{};
    uint8_t nation{};
};

struct Hour
{
    int steps{};
    int completed{};
    int subjob{};
    int lb{};
    int rank3{};
    int bag{};

    void add(const Change& c)
    {
        switch (c.ev)
        {
            case Ev::QuestStep:
            case Ev::MissionStep:
                ++steps;
                break;
            case Ev::Rank:
                ++steps;
                if (c.from < 3 && c.to >= 3)
                {
                    ++rank3;
                }
                break;
            case Ev::QuestDone:
                ++completed;
                if (c.track == Track::Subjob)
                {
                    ++subjob;
                }
                // Grok merge fix round (agy #13): Prelude to Puissance is on the limit track but raises no break.
                if (c.track == Track::Limit && c.index < kQuestCount && kQuests[c.index].lb != 0)
                {
                    ++lb;
                }
                if (c.track == Track::Bag)
                {
                    ++bag;
                }
                break;
            case Ev::MissionDone:
            case Ev::Unlock:
                ++completed;
                break;
            case Ev::Genkai:
                ++completed;
                ++lb;
                break;
        }
    }

    void clear()
    {
        *this = Hour{};
    }
};

inline auto findQuest(const uint8_t log, const uint8_t id) -> int
{
    for (std::size_t i = 0; i < kQuestCount; ++i)
    {
        if (kQuests[i].log == log && kQuests[i].id == id)
        {
            return static_cast<int>(i);
        }
    }
    return -1;
}

// The cap a limit break writes. 0 when this cap is not one of those steps.
inline auto breakNumber(const uint8_t cap) -> int
{
    switch (cap)
    {
        case 55: return 1;
        case 60: return 2;
        case 65: return 3;
        case 70: return 4;
        case 75: return 5;
        case 80: return 6;
        case 85: return 7;
        case 90: return 8;
        case 95: return 9;
        case 99: return 10;
        default: return 0;
    }
}

// Whole hours. A missing start, or a finish in the same hour, is 0.
inline auto hoursSince(const int64_t startUnix, const int64_t nowUnix) -> int
{
    if (startUnix <= 0 || nowUnix <= startUnix)
    {
        return 0;
    }
    return static_cast<int>((nowUnix - startUnix) / 3600);
}

inline auto whyWord(const Why why) -> const char*
{
    switch (why)
    {
        case Why::Accepted: return "accepted";
        case Why::Progress: return "progress";
        case Why::Status: return "status";
        case Why::Rank: return "rank";
    }
    return "progress";
}

// fact is the trip name from the previous look. It is used only when that trip is the one this change belongs to.
inline auto happenedWord(const Change& change, const ActHint& hint, const char* fact) -> const char*
{
    if (fact != nullptr && fact[0] != '\0')
    {
        if (change.ev == Ev::MissionStep && hint.mission && change.nation == hint.nation)
        {
            return fact;
        }
        if (change.ev == Ev::QuestStep && hint.subjob && change.track == Track::Subjob)
        {
            return fact;
        }
        if (change.ev == Ev::QuestStep && hint.lb && change.track == Track::Limit)
        {
            return fact;
        }
        if (change.ev == Ev::QuestStep && hint.job &&
            (change.track == Track::Unlock || change.track == Track::Licence || change.track == Track::Beadeaux))
        {
            return fact;
        }
        if (change.ev == Ev::QuestStep && hint.mission && change.track == Track::Beadeaux)
        {
            return fact;
        }
    }
    return whyWord(change.why);
}

// True when this genkai line repeats a limit-break quest that finished in the same look.
inline auto genkaiEcho(const std::vector<Change>& all, const Change& one) -> bool
{
    if (one.ev != Ev::Genkai)
    {
        return false;
    }
    const auto number = breakNumber(static_cast<uint8_t>(one.to));
    if (number == 0)
    {
        return false;
    }
    for (const auto& change : all)
    {
        if (change.ev == Ev::QuestDone && change.track == Track::Limit && change.index < kQuestCount && kQuests[change.index].lb == number)
        {
            return true;
        }
    }
    return false;
}

inline auto nationName(const uint8_t nation) -> const char*
{
    switch (nation)
    {
        case 0: return "sandoria";
        case 1: return "bastok";
        case 2: return "windurst";
        default: return "nation";
    }
}

inline auto jobAbbr(const uint8_t job) -> const char*
{
    static constexpr const char* kNames[] = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    if (job == 0 || job >= sizeof(kNames) / sizeof(kNames[0]) || kNames[job][0] == '\0')
    {
        return "??";
    }
    return kNames[job];
}

inline auto missionTitle(const uint8_t nation, const int64_t mission) -> std::string
{
    std::string name = "mission ";
    name.append(nationName(nation));
    name.append(" ");
    name.append(std::to_string(mission));
    return name;
}

inline auto unlockTitle(const uint8_t job) -> std::string
{
    if (job == 0)
    {
        return "support job";
    }
    std::string name = "unlock ";
    name.append(jobAbbr(job));
    return name;
}

inline auto limitTitle(const int number) -> std::string
{
    std::string name = "limit break ";
    name.append(std::to_string(number));
    return name;
}

inline auto questStepLine(const std::string_view bot, const std::string_view quest, const int64_t from, const int64_t to,
                          const std::string_view happened) -> std::string
{
    std::string line = "bots: ";
    line.append(bot);
    line.append(" quest ");
    line.append(quest);
    line.append(" step ");
    line.append(std::to_string(from));
    line.append(" -> ");
    line.append(std::to_string(to));
    line.append(" (");
    line.append(happened);
    line.append(")");
    return line;
}

inline auto missionStepLine(const std::string_view bot, const std::string_view nation, const int64_t mission, const int64_t from, const int64_t to,
                            const std::string_view happened) -> std::string
{
    std::string line = "bots: ";
    line.append(bot);
    line.append(" mission ");
    line.append(nation);
    line.append(" ");
    line.append(std::to_string(mission));
    line.append(" step ");
    line.append(std::to_string(from));
    line.append(" -> ");
    line.append(std::to_string(to));
    line.append(" (");
    line.append(happened);
    line.append(")");
    return line;
}

inline auto rankStepLine(const std::string_view bot, const std::string_view nation, const int64_t from, const int64_t to) -> std::string
{
    std::string line = "bots: ";
    line.append(bot);
    line.append(" mission ");
    line.append(nation);
    line.append(" rank step ");
    line.append(std::to_string(from));
    line.append(" -> ");
    line.append(std::to_string(to));
    line.append(" (rank)");
    return line;
}

inline auto doneLine(const std::string_view bot, const std::string_view what, const int hours) -> std::string
{
    std::string line = "bots: ";
    line.append(bot);
    line.append(" completes ");
    line.append(what);
    line.append(" (");
    line.append(std::to_string(hours));
    line.append(" h since start)");
    return line;
}

inline auto goalLine(const std::string_view bot, const std::string_view from, const std::string_view to) -> std::string
{
    std::string line = "bots: ";
    line.append(bot);
    line.append(" goal ");
    line.append(from);
    line.append(" -> ");
    line.append(to);
    return line;
}

inline auto censusLine(const Hour& hour) -> std::string
{
    std::string line = "bots: quests: ";
    line.append(std::to_string(hour.steps));
    line.append(" steps, ");
    line.append(std::to_string(hour.completed));
    line.append(" completed (last hour); subjob ");
    line.append(std::to_string(hour.subjob));
    line.append(", LB ");
    line.append(std::to_string(hour.lb));
    line.append(", rank3+ ");
    line.append(std::to_string(hour.rank3));
    line.append(", bag ");
    line.append(std::to_string(hour.bag));
    return line;
}

inline auto diff(const View& before, const View& after) -> std::vector<Change>
{
    std::vector<Change> out;
    for (uint8_t nation = 0; nation < 3; ++nation)
    {
        const auto& was = before.mission[nation];
        const auto& now = after.mission[nation];
        // Any complete bit that flipped. A mission accepted and finished inside one minute
        // leaves current at 65535, so the previous current id is not enough.
        const auto gainedBits = now.complete & ~was.complete;
        if (gainedBits != 0)
        {
            for (uint16_t bit = 0; bit < 64; ++bit)
            {
                if ((gainedBits & (static_cast<uint64_t>(1) << bit)) == 0)
                {
                    continue;
                }
                Change change;
                change.ev     = Ev::MissionDone;
                change.why    = Why::Progress;
                change.from   = bit;
                change.to     = bit;
                change.index  = bit;
                change.nation = nation;
                out.push_back(change);
            }
        }
        if (now.current < 64 && now.current != was.current)
        {
            Change change;
            change.ev     = Ev::MissionStep;
            change.why    = Why::Accepted;
            change.from   = -1;
            change.to     = static_cast<int64_t>(now.status);
            change.index  = now.current;
            change.nation = nation;
            out.push_back(change);
        }
        else if (now.current < 64 && now.current == was.current && now.status != was.status)
        {
            Change change;
            change.ev     = Ev::MissionStep;
            change.why    = Why::Status;
            change.from   = static_cast<int64_t>(was.status);
            change.to     = static_cast<int64_t>(now.status);
            change.index  = now.current;
            change.nation = nation;
            out.push_back(change);
        }
        if (now.current < 64 && now.current == was.current && was.varKey != kNoVar && was.varKey == now.varKey && was.var != now.var &&
            now.status == was.status)
        {
            Change change;
            change.ev     = Ev::MissionStep;
            change.why    = Why::Progress;
            change.from   = was.var;
            change.to     = now.var;
            change.index  = now.current;
            change.nation = nation;
            out.push_back(change);
        }
        if (now.rank > was.rank)
        {
            Change change;
            change.ev     = Ev::Rank;
            change.why    = Why::Rank;
            change.from   = was.rank;
            change.to     = now.rank;
            change.nation = nation;
            out.push_back(change);
        }
    }

    for (std::size_t i = 0; i < kQuestCount; ++i)
    {
        const auto& was = before.quests[i];
        const auto& now = after.quests[i];
        if (was.status != 2 && now.status == 2)
        {
            Change change;
            change.ev    = Ev::QuestDone;
            change.why   = Why::Progress;
            change.track = kQuests[i].track;
            change.from  = was.step;
            change.to    = now.step;
            change.index = static_cast<uint16_t>(i);
            out.push_back(change);
        }
        else if (now.status == 1 && was.status == 0)
        {
            Change change;
            change.ev    = Ev::QuestStep;
            change.why   = Why::Accepted;
            change.track = kQuests[i].track;
            change.from  = -1;
            change.to    = now.step;
            change.index = static_cast<uint16_t>(i);
            out.push_back(change);
        }
        else if (now.status == 1 && was.status == 1 && was.step != now.step)
        {
            Change change;
            change.ev    = Ev::QuestStep;
            change.why   = Why::Progress;
            change.track = kQuests[i].track;
            change.from  = was.step;
            change.to    = now.step;
            change.index = static_cast<uint16_t>(i);
            out.push_back(change);
        }
    }

    const auto gained = after.unlocked & ~before.unlocked;
    for (uint8_t job = 0; job <= 22; ++job)
    {
        if ((gained & (static_cast<uint32_t>(1) << job)) == 0)
        {
            continue;
        }
        Change change;
        change.ev    = Ev::Unlock;
        change.why   = Why::Progress;
        change.track = job == 0 ? Track::Subjob : Track::Unlock;
        change.index = job;
        out.push_back(change);
    }

    if (after.genkai > before.genkai && breakNumber(after.genkai) != 0)
    {
        Change change;
        change.ev    = Ev::Genkai;
        change.why   = Why::Progress;
        change.track = Track::Limit;
        change.from  = before.genkai;
        change.to    = after.genkai;
        change.index = static_cast<uint16_t>(breakNumber(after.genkai));
        out.push_back(change);
    }
    return out;
}

} // namespace bots::qlog
