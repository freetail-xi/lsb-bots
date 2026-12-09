// Job-unlock tables (bot_job_data.h): constructors and the invariants the comments state.
// The runner that matches a row lives in bot_mission.cpp and is not in this header.
// Not part of the xi_map build. From the repo root:
//   g++ -std=c++20 -Wall -Wextra -Werror -I. -x c++ tests/job_data_test.cc -o /tmp/job_data_test && /tmp/job_data_test

#include "bot_job_data.h"

#include <cstdint>
#include <iostream>
#include <map>
#include <set>
#include <string>
#include <string_view>

namespace
{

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

auto viewOf(const char* text) -> std::string_view
{
    return text == nullptr ? std::string_view{} : std::string_view{ text };
}

// Fields stepReady reads for every row: quest state, vars, key items, lackItem, level, flags, arg,
// and (for an NM) the kind and the mob. A name-specific gate in bot_mission.cpp is not in this key.
// Two rows with the same key: the runner takes the first and the second never runs.
auto matchKey(const bots::ju::Step& step) -> std::string
{
    std::string key;
    key += std::to_string(step.job);
    key += "|";
    key += std::to_string(step.log);
    key += "|";
    key += std::to_string(step.quest);
    key += "|";
    key += std::to_string(step.status);
    key += "|";
    // stepReady reads kind and npc only to skip an NM that is not up. Other kinds are not matched on those.
    if (step.kind == bots::ms::Kind::Nm)
    {
        key += std::to_string(static_cast<unsigned>(step.kind));
        key += "|";
        key += std::to_string(step.npc);
        key += "|";
    }
    key += std::string(viewOf(step.var));
    key += "|";
    key += std::to_string(step.varEq);
    key += "|";
    key += std::to_string(step.varLt);
    key += "|";
    key += std::to_string(step.varGe);
    key += "|";
    key += std::to_string(step.needKi);
    key += "|";
    key += std::to_string(step.lackKi);
    key += "|";
    key += std::to_string(step.needKi2);
    key += "|";
    key += std::to_string(step.lackItem);
    key += "|";
    key += std::to_string(step.level);
    key += "|";
    key += std::to_string(step.preLog);
    key += "|";
    key += std::to_string(step.preQuest);
    key += "|";
    key += std::to_string(step.flags);
    key += "|";
    key += std::to_string(step.arg);
    key += "|";
    key += std::string(viewOf(step.also));
    key += "|";
    key += std::to_string(step.alsoEq);
    return key;
}

template <typename Range>
auto uniqueNames(const Range& rows) -> bool
{
    std::set<std::string_view> seen;
    for (const auto& step : rows)
    {
        if (step.name == nullptr || !seen.insert(step.name).second)
        {
            return false;
        }
    }
    return true;
}

// stepReady / exReady also gate these by name (mission log, an item in the bag). A pair of those is not
// two rows the generic fields cannot tell apart.
auto nameGated(const std::string_view name) -> bool
{
    static constexpr std::string_view kNames[] = {
        "squire pool",        "spawn forger",       "spawn treant",     "oriental steel again", "sprig again",
        "door road items",    "sandoria soil",      "bastok soil",      "windurst soil",        "door maw",
        "door rumors",        "door fount",         "door charter",     "door onward",          "door ceizak",
        "door heartwings",
    };
    for (const auto known : kNames)
    {
        if (name == known)
        {
            return true;
        }
    }
    return false;
}

template <typename Range>
auto noDeadTwin(const Range& rows, const char* label) -> bool
{
    std::map<std::string, std::string_view> seen;
    bool                                    ok = true;
    for (const auto& step : rows)
    {
        const auto key  = matchKey(step);
        const auto name = viewOf(step.name);
        if (const auto it = seen.find(key); it != seen.end())
        {
            if (nameGated(it->second) && nameGated(name))
            {
                continue;
            }
            std::cout << "FAIL  twin " << label << ": " << it->second << " then " << name << "\n";
            ok = false;
        }
        else
        {
            seen.emplace(key, name);
        }
    }
    return ok;
}

} // namespace

int main()
{
    using namespace bots;

    // Flag bits the comments name. Each is its own bit; none overlaps.
    {
        const std::uint16_t bits[] = { ju::kNight,    ju::kTimerWait, ju::kTimerLive, ju::kTimerDone, ju::kBitOff, ju::kBitOn,
                                       ju::kKills,    ju::kSaber,     ju::kRainbow,   ju::kLeech,     ju::kUpdate, ju::kWin,
                                       ju::kQuiz,     ju::kDayWait,   ju::kDayDone,   ju::kGilHave };
        std::uint16_t       mask = 0;
        bool                ok   = true;
        for (const auto bit : bits)
        {
            ok = ok && bit != 0 && (bit & (bit - 1)) == 0 && (mask & bit) == 0;
            mask = static_cast<std::uint16_t>(mask | bit);
        }
        check(ok && ju::kNight == 1 && ju::kGilHave == 32768, "flag bits are distinct powers of two");
        check(ju::kLevelAdv == 255 && ju::kNoPre == 255 && ju::kAnyState == 255, "255 ignores level, a prerequisite, or quest status");
    }

    // talk() is a cutscene with the var equality only. talkGe() is a minimum. make() copies every field.
    {
        const auto spoken = ju::talk(7, 0, 10, 0, "Quest[0][10]Option", 0, ju::kLevelAdv, ju::kNoPre, 0, 230, 1u, 2.0f, 3.0f, 4.0f, 616, 0, ju::kNight, "talk");
        check(spoken.kind == ms::Kind::Npc && spoken.varEq == 0 && spoken.varLt == -1 && spoken.varGe == -1, "talk: npc, equality only");
        check(spoken.level == ju::kLevelAdv && spoken.preLog == ju::kNoPre && spoken.flags == ju::kNight && spoken.arg == 0, "talk: level, prerequisite, flags");
        check(spoken.item0 == 0 && spoken.n0 == 0 && spoken.item1 == 0 && spoken.n1 == 0 && spoken.hold == 0 && spoken.lackItem == 0, "talk: no trade");
        check(spoken.also == nullptr && spoken.alsoEq == -1 && spoken.quiet == 0, "talk: no second var");

        const auto grown = ju::talkGe(9, 3, 4, 1, "Quest[3][4]Prog", 2, 20, 244, 2u, 1.0f, 2.0f, 3.0f, 57, "ge");
        check(grown.varEq == -1 && grown.varLt == -1 && grown.varGe == 2 && grown.preLog == ju::kNoPre && grown.flags == 0, "talkGe: a minimum, no flags");

        const auto row = ju::make(8, 1, 28, 1, "ChaosbringerKills", -1, 100, -1, 0, 0, 0, 0, ju::kNoPre, 0, ms::Kind::Nm, 107, 0, 1.0f, 2.0f, 3.0f, 0, 0, 16607,
                                  1, 0, 0, 16607, 0, 0, ju::kKills, 100, "kills", "also", 4);
        check(row.job == 8 && row.varLt == 100 && row.item0 == 16607 && row.hold == 16607 && row.flags == ju::kKills && row.arg == 100, "make: kills fields");
        check(std::string_view(row.also) == "also" && row.alsoEq == 4 && row.kind == ms::Kind::Nm, "make: second var and kind");
    }

    // Paladin through Summoner live in ju::kSteps. Blue Mage through Rune Fencer live in jx::kSteps.
    // The three doors in front of them are job 16 (COR/PUP), 19 (SCH) and 21 (RUN).
    {
        std::set<int> jobs;
        std::set<int> ex;
        std::set<int> doors;
        for (const auto& step : ju::kSteps)
        {
            jobs.insert(step.job);
        }
        for (const auto& step : jx::kSteps)
        {
            ex.insert(step.job);
        }
        for (const auto& step : jx::kDoors)
        {
            doors.insert(step.job);
        }
        bool classic = jobs.size() == 9;
        for (int job = 7; job <= 15; ++job)
        {
            classic = classic && jobs.count(job) == 1;
        }
        bool expanded = ex.size() == 7;
        for (int job = 16; job <= 22; ++job)
        {
            expanded = expanded && ex.count(job) == 1;
        }
        check(classic, "ju steps are jobs 7 through 15, each present");
        check(expanded, "jx steps are jobs 16 through 22, each present");
        check(doors == std::set<int>{ 16, 19, 21 }, "doors are the boarding permit, the maw, and Adoulin");
        check(uniqueNames(ju::kSteps) && uniqueNames(jx::kSteps) && uniqueNames(jx::kDoors), "step names are set and unique in each table");
        check(noDeadTwin(ju::kSteps, "ju") && noDeadTwin(jx::kSteps, "jx") && noDeadTwin(jx::kDoors, "door"),
              "no two rows share a match key unless stepReady gates both by name");
    }

    // The comments on the special flags.
    {
        int kills = 0;
        int saber = 0;
        int rainbow = 0;
        for (const auto& step : ju::kSteps)
        {
            if ((step.flags & ju::kKills) != 0)
            {
                ++kills;
                check(step.item0 != 0 && step.arg == 100 && step.varLt == 100 && std::string_view(step.name) == "chaosbringer kills",
                      "kills: equip the weapon and fight until the var reaches arg");
            }
            if ((step.flags & ju::kSaber) != 0)
            {
                ++saber;
                // kSaber is the "do not strike" flag. quiet only means the script may not open a cutscene.
                check(step.arg == 17268808u && std::string_view(step.name) == "old sabertooth",
                      "saber: the row is Old Sabertooth, and arg is that mob");
            }
            if ((step.flags & ju::kRainbow) != 0)
            {
                ++rainbow;
                check(step.kind == ms::Kind::ZoneIn && step.zone == 100 && step.csid == 51 && step.hold == 1125 && step.item0 == 0 && step.item1 == 0,
                      "rainbow: a zone-in, and the ruby is held, not traded");
                bool listed = false;
                for (const auto& light : ju::kRainbows)
                {
                    if (light.zone == step.zone)
                    {
                        listed = light.csid == step.csid && light.x == step.x && light.y == step.y && light.z == step.z;
                    }
                }
                check(listed, "rainbow light's zone-in is the West Ronfaure row");
            }
        }
        check(kills == 1 && saber == 1 && rainbow == 1, "one kills row, one saber row, one rainbow row");

        std::set<std::uint16_t> zones;
        bool                    zonesOk = true;
        for (const auto& light : ju::kRainbows)
        {
            zonesOk = zonesOk && light.zone != 0 && zones.insert(light.zone).second;
        }
        check(zonesOk && zones.count(100) == 1, "rainbow zone-ins are unique and include West Ronfaure");
    }

    // Subjob: one character does one quest. Prog -1 accepts and trades nothing. The three trades are bought, not granted.
    {
        int lady = 0;
        int elder = 0;
        bool shape = true;
        std::set<std::uint16_t> ladyItems;
        std::set<std::uint16_t> elderItems;
        for (const auto& row : sq::kSteps)
        {
            if (row.which == 0)
            {
                ++lady;
            }
            else if (row.which == 1)
            {
                ++elder;
            }
            else
            {
                shape = false;
            }
            if (row.prog == sq::kAccept)
            {
                shape = shape && row.status == sq::kAvailable && row.item == 0 && row.option == 40;
            }
            else
            {
                shape = shape && row.status == sq::kAccepted && row.item != 0 && (row.prog == 0 || row.prog == 1 || row.prog == 2);
                (row.which == 0 ? ladyItems : elderItems).insert(row.item);
            }
            shape = shape && row.name != nullptr;
        }
        check(lady == 4 && elder == 4 && shape, "each subjob quest is an accept plus three trades");
        check(ladyItems.size() == 3 && elderItems.size() == 3, "the three trades of a quest are different items");
        check(sq::kBuburimu == 118 && sq::kValkurm == 103, "Old Lady farms Buburimu, Elder Memories farms Valkurm");
    }

    // The gil door is 500000. Adoulin's option 2 is the million-gil skip and is never sent.
    {
        bool gil = false;
        bool option2 = false;
        for (const auto& step : jx::kDoors)
        {
            if ((step.flags & ju::kGilHave) != 0)
            {
                gil = step.arg == 500000u && std::string_view(step.name) == "door road gil";
            }
            if (step.npc == 17780959u && step.option == 2)
            {
                option2 = true;
            }
        }
        for (const auto& step : jx::kSteps)
        {
            if (step.npc == 17780959u && step.option == 2)
            {
                option2 = true;
            }
        }
        check(gil, "the boarding permit's gil path needs 500000");
        check(!option2, "Adoulin option 2 is never a row");
    }

    // Scholar: three trades of 48 rolanberries, then 12 vellum.
    {
        int berries = 0;
        int vellum  = 0;
        for (const auto& step : jx::kSteps)
        {
            if (step.job == 20 && step.item0 == 4365 && step.n0 == 48)
            {
                ++berries;
            }
            if (step.job == 20 && step.item0 == 2550 && step.n0 == 12)
            {
                ++vellum;
            }
        }
        check(berries == 3 && vellum == 1, "scholar: 48 rolanberries three times, then 12 vellum");
    }

    std::cout << gPassed << " passed, " << gFailed << " failed\n";
    return gFailed == 0 ? 0 : 1;
}
