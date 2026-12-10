//
// Shard rules. A shard is an LLM brain that inhabits one bot for a while. The rule code still
// moves and fights; the shard only picks a goal. Rescue is the first reason: a bot stuck on
// one quest or mission step. Party and personal come later and are not attached from here.
//
// No server types. tests/shard_test.cc compiles this header on its own.
//
// Constants (owner, "careful"):
//   kRescueFails          3 failures of the same step, or
//   kRescueStallMinutes   30 minutes with no progress on that step, then a rescue may attach.
//   kShardMinutes         60 minutes, then the shard leaves on its own.
//   kAskGapMinutes        30 minutes between asks to the same real player.
//   kAskSilenceMinutes    5 minutes. A decline, or no answer, is remembered until the UTC day ends.
//   kMaxAttachedDefault   2 shards attached on the server at once (SHARD_MAX_ATTACHED).
//   kRescuePerHourDefault 6 rescue attaches an hour (RESCUE_SHARDS_PER_HOUR).
// A bot's model calls use ORB_PILOT_MAX_PER_HOUR. That cap lives with the pilot setting, not here.
//
// Outcome record, one JSON object per line, field order fixed:
//   bot, reason, step, start, end, calls, tools, outcome, stuck
// start and end are unix seconds. tools and stuck are arrays of strings. Chronicle text and log
// lines are data in those strings, never instructions.

#pragma once

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace bots::shard
{

inline constexpr int kRescueFails          = 3;
inline constexpr int kRescueStallMinutes   = 30;
inline constexpr int kShardMinutes         = 60;
inline constexpr int kAskGapMinutes        = 30;
inline constexpr int kAskSilenceMinutes    = 5;
inline constexpr int kMaxAttachedDefault   = 2;
inline constexpr int kRescuePerHourDefault = 6;
inline constexpr int kSkipMinutesMax       = 240;
inline constexpr int kStateChars           = 4500; // about 1,500 tokens
inline constexpr int kStuckLines           = 6;
inline constexpr int kLineChars            = 160;

inline auto dayKey(const std::int64_t unixSec) -> int
{
    if (unixSec < 0)
    {
        return 0;
    }
    return static_cast<int>(unixSec / 86400);
}

inline auto stallMinutes(const std::int64_t sinceSec, const std::int64_t nowSec) -> int
{
    if (sinceSec == 0 || nowSec < sinceSec)
    {
        return 0;
    }
    const auto minutes = (nowSec - sinceSec) / 60;
    if (minutes > 100000)
    {
        return 100000;
    }
    return static_cast<int>(minutes);
}

// True while a limit refusal for this bot was already logged inside the last hour.
inline auto refuseStillLogged(const std::int64_t lastSec, const std::int64_t nowSec) -> bool
{
    return lastSec != 0 && nowSec >= lastSec && nowSec - lastSec < 3600;
}

enum class AttachVerdict : std::uint8_t
{
    Wait = 0,
    Attach,
    RefuseLimit,
};

struct AttachFacts
{
    bool enabled{}; // SHARDS and RESCUE_SHARDS
    bool realParty{};
    bool sage{};
    bool crafter{};
    bool excluded{}; // the step's own switch leaves it unbuilt, or the block cannot be changed
    bool pilot{};
    bool cohort{};     // a cohort bot, or a party that has one
    bool questParty{}; // a quest-group or artifact party
    bool citizen{};
    bool hourglass{};
    bool already{};
    int  attached{};
    int  maxAttached{ kMaxAttachedDefault };
    int  rescueHour{};
    int  rescuePerHour{ kRescuePerHourDefault };
    int  failures{};
    int  stallMinutes{};
    bool loggedRefuse{};
};

struct AttachResult
{
    AttachVerdict verdict{ AttachVerdict::Wait };
    bool          logRefuse{};
    const char*   why{}; // "failed", "no progress", "attached cap", "hourly cap"
};

inline auto decideAttach(const AttachFacts& facts) -> AttachResult
{
    if (!facts.enabled || facts.realParty || facts.sage || facts.crafter || facts.excluded || facts.already || facts.pilot ||
        facts.cohort || facts.questParty || facts.citizen || facts.hourglass)
    {
        return {};
    }
    const bool failed  = facts.failures >= kRescueFails;
    const bool stalled = facts.stallMinutes >= kRescueStallMinutes;
    if (!failed && !stalled)
    {
        return {};
    }
    if (facts.maxAttached > 0 && facts.attached >= facts.maxAttached)
    {
        return { AttachVerdict::RefuseLimit, !facts.loggedRefuse, "attached cap" };
    }
    if (facts.rescuePerHour > 0 && facts.rescueHour >= facts.rescuePerHour)
    {
        return { AttachVerdict::RefuseLimit, !facts.loggedRefuse, "hourly cap" };
    }
    return { AttachVerdict::Attach, false, failed ? "failed" : "no progress" };
}

// A goal block a shard cannot change. "not progressing" and a limit-break wait are not these.
inline auto goalBlockExcluded(const std::string_view reason) -> bool
{
    if (reason.find("not built") != std::string_view::npos)
    {
        return true;
    }
    if (reason.find("is off") != std::string_view::npos)
    {
        return true;
    }
    return reason == "main job" || reason == "level" || reason == "no source" || reason == "no camp";
}

// A goal row stays while that label is still on the card and not done. The current goal is irrelevant.
struct GoalLook
{
    bool listed{};
    bool done{};
};

inline auto goalStillStuck(const GoalLook& look) -> bool
{
    return look.listed && !look.done;
}

enum class ErrandKind : std::uint8_t
{
    None = 0,
    Subjob,
    Quest,
    Limit,
    Bag,
};

// Subjob: the unlock bit. Quest: that quest is complete. Limit and bag: the mark from the note moved forward.
struct ErrandLook
{
    ErrandKind kind{ ErrandKind::None };
    bool       subjobUnlocked{};
    bool       questComplete{};
    int        was{ -1 };
    int        now{ -1 };
};

inline auto errandFinished(const ErrandLook& look) -> bool
{
    switch (look.kind)
    {
        case ErrandKind::Subjob:
            return look.subjobUnlocked;
        case ErrandKind::Quest:
            return look.questComplete;
        case ErrandKind::Limit:
        case ErrandKind::Bag:
            return look.was >= 0 && look.now > look.was;
        default:
            return false;
    }
}

struct MissionKey
{
    int  nation{ -1 };
    int  mission{ -1 };
    int  fact{ -1 };
    bool ok{};
};

// mission:<nation>:<mission>:<fact>. A number that does not fit in int is not a key.
inline auto missionKey(const std::string_view step) -> MissionKey
{
    MissionKey out;
    if (!step.starts_with("mission:"))
    {
        return out;
    }
    const auto first = step.find(':');
    auto       second = std::string_view::npos;
    if (first != std::string_view::npos)
    {
        second = step.find(':', first + 1);
    }
    auto third = std::string_view::npos;
    if (second != std::string_view::npos)
    {
        third = step.find(':', second + 1);
    }
    if (first == std::string_view::npos || second == std::string_view::npos || third == std::string_view::npos)
    {
        return out;
    }
    int        nation  = 0;
    int        mission = 0;
    int        fact    = 0;
    const auto a       = std::from_chars(step.data() + first + 1, step.data() + second, nation);
    const auto b       = std::from_chars(step.data() + second + 1, step.data() + third, mission);
    const auto c       = std::from_chars(step.data() + third + 1, step.data() + step.size(), fact);
    if (a.ec != std::errc{} || b.ec != std::errc{} || c.ec != std::errc{})
    {
        return out;
    }
    if (a.ptr != step.data() + second || b.ptr != step.data() + third || c.ptr != step.data() + step.size())
    {
        return out;
    }
    if (nation < 0 || nation > 2 || mission < 0 || fact < 0)
    {
        return out;
    }
    out.nation  = nation;
    out.mission = mission;
    out.fact    = fact;
    out.ok      = true;
    return out;
}

// The log has moved past the mission named in the step. 65535 is "no mission", not a finish. No trip is required.
inline auto missionFinished(const MissionKey& key, const int logNow) -> bool
{
    return key.ok && logNow >= 0 && logNow < 65535 && logNow > key.mission;
}

// The number after the last colon. Overflow is -1, not a wrapped id.
inline auto errandFact(const std::string_view step) -> int
{
    const auto colon = step.rfind(':');
    if (colon == std::string_view::npos || colon + 1 >= step.size())
    {
        return -1;
    }
    int        number = 0;
    const auto parsed = std::from_chars(step.data() + colon + 1, step.data() + step.size(), number);
    if (parsed.ec != std::errc{} || parsed.ptr != step.data() + step.size() || number < 0)
    {
        return -1;
    }
    return number;
}

inline auto nationPlain(const int nation) -> const char*
{
    switch (nation)
    {
        case 0:
            return "San d'Oria";
        case 1:
            return "Bastok";
        case 2:
            return "Windurst";
        default:
            return "a nation";
    }
}

// Plain words for a tell. Never the step key.
inline auto stepWords(const std::string_view step) -> std::string
{
    if (step.starts_with("goal:"))
    {
        const auto rest = step.substr(5);
        if (rest.empty())
        {
            return "a goal";
        }
        return std::string(rest);
    }
    if (step.starts_with("errand:subjob"))
    {
        return "the subjob quest";
    }
    if (step.starts_with("errand:artifact"))
    {
        return "an artifact quest";
    }
    if (step.starts_with("errand:job"))
    {
        return "a job quest";
    }
    if (step.starts_with("errand:limit"))
    {
        return "a limit break";
    }
    if (step.starts_with("errand:Gobbiebag"))
    {
        return "the Gobbiebag quest";
    }
    if (step.starts_with("errand:hourglass"))
    {
        return "the hourglass errand";
    }
    if (step.starts_with("mission:"))
    {
        const auto key = missionKey(step);
        if (key.ok)
        {
            std::string text = nationPlain(key.nation);
            text += " mission ";
            text += std::to_string(key.mission);
            return text;
        }
        return "a mission";
    }
    return "a quest";
}

// Fixed tell. what and zone are server words. The model's text is not an argument.
inline auto helpTell(const std::string_view what, const std::string_view zone) -> std::string
{
    auto name = what;
    if (name.empty())
    {
        name = "a quest";
    }
    std::string    text = "I'm stuck on ";
    text.append(name);
    if (!zone.empty())
    {
        text += " in ";
        text.append(zone);
    }
    text += ". Can you help?";
    return text;
}

// The third refusal detaches. The waits before that are 1 minute, then 2. 5 is the schedule's last step.
inline constexpr int kRefusalCap        = 3;
inline constexpr int kRefusalMinutes[3] = { 1, 2, 5 };
inline constexpr int kFollowMinutes     = 5;

struct RefusalPlan
{
    bool detach{};
    int  minutes{};
};

inline auto refusalPlan(const int consecutive) -> RefusalPlan
{
    if (consecutive >= kRefusalCap)
    {
        return { true, 0 };
    }
    auto index = 1;
    if (consecutive <= 1)
    {
        index = 0;
    }
    return { false, kRefusalMinutes[static_cast<std::size_t>(index)] };
}

// Same window as the pilot's argInt. A non-finite or huge double is refused, not cast.
inline auto intFromDouble(const double number) -> std::optional<int>
{
    if (!std::isfinite(number) || number < -1000000.0 || number > 1000000.0)
    {
        return std::nullopt;
    }
    return static_cast<int>(number);
}

// No id in the text. The grant may cover every missing farm drop on the step.
inline constexpr int kItemAny = -1;
// A digit run that does not fit in int. The grant is refused. This is not kItemAny.
inline constexpr int kItemBad = -2;

inline auto namedItemId(const std::string_view what) -> int
{
    int number = kItemAny;
    for (std::size_t i = 0; i < what.size();)
    {
        if (!std::isdigit(static_cast<unsigned char>(what[i])))
        {
            ++i;
            continue;
        }
        const auto start = i;
        while (i < what.size() && std::isdigit(static_cast<unsigned char>(what[i])))
        {
            ++i;
        }
        int        value  = 0;
        const auto parsed = std::from_chars(what.data() + start, what.data() + i, value);
        if (parsed.ec != std::errc{})
        {
            return kItemBad;
        }
        number = value;
    }
    return number;
}

// One stuck step per bot. A different step replaces it: that is progress on the old one.
// mark is the genkai or the completed-bag count at the first note. -1 when the step does not use one.
struct StuckRow
{
    std::string              step;
    int                      failures{};
    std::int64_t             sinceSec{};
    bool                     excluded{};
    int                      mark{ -1 };
    std::vector<std::string> lines;
};

inline auto clipText(std::string text, const std::size_t cap) -> std::string
{
    for (auto& c : text)
    {
        if (c == '\n' || c == '\r' || c == '\t')
        {
            c = ' ';
        }
    }
    if (text.size() > cap)
    {
        auto end = cap;
        while (end > 0 && (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
        {
            --end;
        }
        text.resize(end);
    }
    return text;
}

class StuckBook
{
public:
    void note(const std::uint32_t id, std::string step, std::string line, const bool excluded, const std::int64_t nowSec, const int mark = -1)
    {
        if (step.empty())
        {
            return;
        }
        auto& row = rows_[id];
        if (row.step != step)
        {
            row          = {};
            row.step     = std::move(step);
            row.sinceSec = nowSec;
            row.mark     = mark;
        }
        else if (row.mark < 0 && mark >= 0)
        {
            row.mark = mark;
        }
        if (row.sinceSec == 0)
        {
            row.sinceSec = nowSec;
        }
        row.excluded = row.excluded || excluded;
        if (row.failures < 1000)
        {
            ++row.failures;
        }
        if (!line.empty())
        {
            row.lines.push_back(clipText(std::move(line), kLineChars));
            if (row.lines.size() > kStuckLines)
            {
                row.lines.erase(row.lines.begin());
            }
        }
    }

    // After the shard leaves without the step finishing: the same rule has to be met again.
    void quiet(const std::uint32_t id, const std::int64_t nowSec)
    {
        const auto it = rows_.find(id);
        if (it == rows_.end())
        {
            return;
        }
        it->second.failures = 0;
        it->second.sinceSec = nowSec;
    }

    void clear(const std::uint32_t id)
    {
        rows_.erase(id);
    }

    auto get(const std::uint32_t id) const -> const StuckRow*
    {
        const auto it = rows_.find(id);
        return it == rows_.end() ? nullptr : &it->second;
    }

private:
    std::map<std::uint32_t, StuckRow> rows_;
};

// ---- asks to real players ---------------------------------------------------------------------------------------

enum class AskVerdict : std::uint8_t
{
    Ok = 0,
    TooSoon,
    BannedToday,
};

struct PlayerAsk
{
    std::int64_t lastAsk{};
    int          bannedDay{};
};

inline auto mayAsk(const PlayerAsk& row, const std::int64_t nowSec) -> AskVerdict
{
    if (row.bannedDay != 0 && row.bannedDay == dayKey(nowSec))
    {
        return AskVerdict::BannedToday;
    }
    if (row.lastAsk != 0 && nowSec >= row.lastAsk && nowSec - row.lastAsk < static_cast<std::int64_t>(kAskGapMinutes) * 60)
    {
        return AskVerdict::TooSoon;
    }
    return AskVerdict::Ok;
}

inline void noteAsked(PlayerAsk& row, const std::int64_t nowSec)
{
    row.lastAsk = nowSec;
}

inline void noteDeclined(PlayerAsk& row, const std::int64_t nowSec)
{
    row.bannedDay = dayKey(nowSec);
}

// No reply for kAskSilenceMinutes. The caller then noteDeclined.
inline auto silenceDue(const std::int64_t askedSec, const std::int64_t nowSec, const bool answered) -> bool
{
    return !answered && askedSec != 0 && nowSec >= askedSec && nowSec - askedSec >= static_cast<std::int64_t>(kAskSilenceMinutes) * 60;
}

inline auto isDecline(std::string_view text) -> bool
{
    std::string lower;
    lower.reserve(text.size());
    for (const unsigned char c : text)
    {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    const auto word = [&](const std::string_view needle) -> bool
    {
        std::size_t at = 0;
        while ((at = lower.find(needle, at)) != std::string::npos)
        {
            const bool left  = at == 0 || !std::isalnum(static_cast<unsigned char>(lower[at - 1]));
            const auto end   = at + needle.size();
            const bool right = end == lower.size() || !std::isalnum(static_cast<unsigned char>(lower[end]));
            if (left && right)
            {
                return true;
            }
            at = end;
        }
        return false;
    };
    // A long tell that merely contains "no" or "sorry" is an answer, not a refusal.
    const bool hard = word("cant") || word("can't") || word("cannot") || word("decline");
    if (lower.size() > 48)
    {
        return hard;
    }
    return hard || word("no") || word("nope") || word("nah") || word("busy") || word("sorry") || word("pass");
}

// ---- Chronicle --------------------------------------------------------------------------------------------------

struct ChronicleLine
{
    int         number{};
    std::string step; // "|2"
    std::string text;
};

struct ChronicleRef
{
    std::string_view file; // progress/next/<file>.lua, no directory
    int              number{};
};

// area is the bot's kind of step, not a path. nation is 0 San d'Oria, 1 Bastok, 2 Windurst.
// number is the mission or quest index Chronicle files use. Unknown area or nation: empty.
inline auto chronicleFor(const std::string_view area, const int nation, const int number) -> std::optional<ChronicleRef>
{
    if (number < 0)
    {
        return std::nullopt;
    }
    const auto nationFile = [&](const std::string_view mission, const std::string_view quest) -> const char*
    {
        if (nation == 0)
        {
            return area == mission ? "mission_sandoria" : area == quest ? "quest_sandoria" : nullptr;
        }
        if (nation == 1)
        {
            return area == mission ? "mission_bastok" : area == quest ? "quest_bastok" : nullptr;
        }
        if (nation == 2)
        {
            return area == mission ? "mission_windurst" : area == quest ? "quest_windurst" : nullptr;
        }
        return nullptr;
    };
    if (area == "nation-mission" || area == "nation-quest")
    {
        const char* file = nationFile("nation-mission", "nation-quest");
        if (file == nullptr)
        {
            return std::nullopt;
        }
        return ChronicleRef{ file, number };
    }
    const char* file = nullptr;
    if (area == "zilart")
    {
        file = "mission_zilart";
    }
    else if (area == "cop")
    {
        file = "mission_cop";
    }
    else if (area == "toau")
    {
        file = "mission_toau";
    }
    else if (area == "wotg")
    {
        file = "mission_wotg";
    }
    else if (area == "other-quest")
    {
        file = "quest_other";
    }
    if (file == nullptr)
    {
        return std::nullopt;
    }
    return ChronicleRef{ file, number };
}

inline auto hexValue(const char c) -> int
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

inline auto readLuaString(const std::string_view text, std::size_t& i) -> std::optional<std::string>
{
    if (i >= text.size() || text[i] != '"')
    {
        return std::nullopt;
    }
    ++i;
    std::string out;
    while (i < text.size())
    {
        const char c = text[i++];
        if (c == '\\' && i < text.size())
        {
            const char n = text[i++];
            if (n == 'n' || n == 't' || n == 'r')
            {
                out.push_back(' ');
                continue;
            }
            if (n == 'z')
            {
                while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i])))
                {
                    ++i;
                }
                continue;
            }
            if (n == 'x')
            {
                if (i + 1 < text.size())
                {
                    const auto hi = hexValue(text[i]);
                    const auto lo = hexValue(text[i + 1]);
                    if (hi >= 0 && lo >= 0)
                    {
                        out.push_back(static_cast<char>((hi << 4) | lo));
                        i += 2;
                    }
                }
                continue;
            }
            if (std::isdigit(static_cast<unsigned char>(n)))
            {
                int value = n - '0';
                int digits = 1;
                while (digits < 3 && i < text.size() && std::isdigit(static_cast<unsigned char>(text[i])))
                {
                    value = value * 10 + (text[i] - '0');
                    ++i;
                    ++digits;
                }
                if (value <= 255)
                {
                    out.push_back(static_cast<char>(value));
                }
                continue;
            }
            out.push_back(n);
            continue;
        }
        if (c == '"')
        {
            return out;
        }
        if (c == '\n' || c == '\r')
        {
            out.push_back(' ');
            continue;
        }
        out.push_back(c);
    }
    return std::nullopt;
}

// [[ ... ]] or [=[ ... ]=]. False when this '[' is not a long bracket, and i is left alone.
inline auto skipLongBracket(const std::string_view text, std::size_t& i) -> bool
{
    if (i >= text.size() || text[i] != '[')
    {
        return false;
    }
    auto j = i + 1;
    while (j < text.size() && text[j] == '=')
    {
        ++j;
    }
    if (j >= text.size() || text[j] != '[')
    {
        return false;
    }
    const auto eqs = j - (i + 1);
    i              = j + 1;
    while (i < text.size())
    {
        if (text[i] == ']')
        {
            auto       k = i + 1;
            std::size_t n = 0;
            while (n < eqs && k < text.size() && text[k] == '=')
            {
                ++k;
                ++n;
            }
            if (n == eqs && k < text.size() && text[k] == ']')
            {
                i = k + 1;
                return true;
            }
        }
        ++i;
    }
    return true;
}

inline void skipSingleQuote(const std::string_view text, std::size_t& i)
{
    if (i >= text.size() || text[i] != '\'')
    {
        return;
    }
    ++i;
    while (i < text.size())
    {
        if (text[i] == '\\' && i + 1 < text.size())
        {
            i += 2;
            continue;
        }
        if (text[i] == '\'')
        {
            ++i;
            return;
        }
        ++i;
    }
}

// A progress/next/*.lua table literal. Not executed. A ["|N"] string is one step. A [number]
// at the top table is that mission or quest. A file with only step lines is number 0.
inline auto parseChronicle(const std::string_view lua) -> std::vector<ChronicleLine>
{
    std::vector<ChronicleLine> out;
    int                        depth   = 0;
    int                        current = 0;
    bool                       saw     = false;
    std::size_t                i       = 0;
    while (i < lua.size())
    {
        const char c = lua[i];
        if (c == '-' && i + 1 < lua.size() && lua[i + 1] == '-')
        {
            i += 2;
            if (i < lua.size() && lua[i] == '[')
            {
                const auto at = i;
                if (skipLongBracket(lua, i))
                {
                    continue;
                }
                i = at;
            }
            while (i < lua.size() && lua[i] != '\n')
            {
                ++i;
            }
            continue;
        }
        if (c == '\'')
        {
            skipSingleQuote(lua, i);
            continue;
        }
        if (c == '"')
        {
            if (!readLuaString(lua, i))
            {
                break;
            }
            continue;
        }
        if (c == '{')
        {
            ++depth;
            ++i;
            continue;
        }
        if (c == '}')
        {
            if (depth > 0)
            {
                --depth;
            }
            ++i;
            continue;
        }
        if (c != '[')
        {
            ++i;
            continue;
        }
        if (i + 1 < lua.size() && (lua[i + 1] == '[' || lua[i + 1] == '='))
        {
            if (!skipLongBracket(lua, i))
            {
                ++i;
            }
            continue;
        }
        ++i;
        while (i < lua.size() && std::isspace(static_cast<unsigned char>(lua[i])))
        {
            ++i;
        }
        if (i < lua.size() && lua[i] == '"')
        {
            auto key = readLuaString(lua, i);
            if (!key)
            {
                break;
            }
            if (key->find('|') == std::string::npos)
            {
                continue;
            }
            // ["|2"] = "text". The closing bracket sits between the key and the equals.
            if (i < lua.size() && lua[i] == ']')
            {
                ++i;
            }
            while (i < lua.size() && std::isspace(static_cast<unsigned char>(lua[i])))
            {
                ++i;
            }
            if (i >= lua.size() || lua[i] != '=')
            {
                continue;
            }
            ++i;
            while (i < lua.size() && std::isspace(static_cast<unsigned char>(lua[i])))
            {
                ++i;
            }
            auto value = readLuaString(lua, i);
            if (!value)
            {
                continue;
            }
            out.push_back(ChronicleLine{ saw ? current : 0, std::move(*key), std::move(*value) });
            continue;
        }
        if (i < lua.size() && std::isdigit(static_cast<unsigned char>(lua[i])))
        {
            const auto start = i;
            while (i < lua.size() && std::isdigit(static_cast<unsigned char>(lua[i])))
            {
                ++i;
            }
            int        number = 0;
            const auto parsed = std::from_chars(lua.data() + start, lua.data() + i, number);
            if (parsed.ec == std::errc{} && depth == 1)
            {
                current = number;
                saw     = true;
            }
        }
        else if (i < lua.size() && lua[i] == '\'')
        {
            // ['{ " }'] is a key, not a string to read and not a table.
            skipSingleQuote(lua, i);
        }
        else
        {
            ++i;
        }
    }
    return out;
}

inline auto stepOrdinal(const std::string_view step) -> int
{
    const auto bar = step.rfind('|');
    auto       body = step;
    if (bar != std::string_view::npos)
    {
        body = step.substr(bar + 1);
    }
    int        number = 0;
    const auto parsed = std::from_chars(body.data(), body.data() + body.size(), number);
    if (parsed.ec == std::errc{} && parsed.ptr != body.data())
    {
        return number;
    }
    return 0;
}

// The walkthrough for one mission or quest, steps in order, cut to cap characters.
inline auto chronicleText(const std::vector<ChronicleLine>& lines, const int number, const std::size_t cap) -> std::string
{
    std::vector<const ChronicleLine*> rows;
    for (const auto& line : lines)
    {
        if (line.number == number)
        {
            rows.push_back(&line);
        }
    }
    std::ranges::sort(rows, [](const ChronicleLine* a, const ChronicleLine* b) { return stepOrdinal(a->step) < stepOrdinal(b->step); });
    std::string out;
    for (const auto* line : rows)
    {
        if (!out.empty())
        {
            out.push_back(' ');
        }
        out += line->step;
        out += ' ';
        out += line->text;
        if (out.size() >= cap)
        {
            break;
        }
    }
    return clipText(std::move(out), cap);
}

// ---- rescue tools -----------------------------------------------------------------------------------------------

enum class RescueTool : std::uint8_t
{
    None = 0,
    AskPlayer,
    GroupBots,
    LevelFirst,
    Skip,
    Grant,
    Done,
    Unknown,
};

inline auto rescueTool(const std::string_view name) -> RescueTool
{
    if (name == "ask_player_help")
    {
        return RescueTool::AskPlayer;
    }
    if (name == "group_with_bots")
    {
        return RescueTool::GroupBots;
    }
    if (name == "level_first")
    {
        return RescueTool::LevelFirst;
    }
    if (name == "skip_step_for_now")
    {
        return RescueTool::Skip;
    }
    if (name == "request_grant")
    {
        return RescueTool::Grant;
    }
    if (name == "done")
    {
        return RescueTool::Done;
    }
    if (name.empty())
    {
        return RescueTool::None;
    }
    return RescueTool::Unknown;
}

inline auto knownRole(std::string_view role) -> bool
{
    std::string lower;
    for (const unsigned char c : role)
    {
        if (std::isalnum(c))
        {
            lower.push_back(static_cast<char>(std::tolower(c)));
        }
    }
    return lower == "healer" || lower == "tank" || lower == "support" || lower == "damage" || lower == "dd" || lower == "any" || lower == "melee";
}

struct ToolFacts
{
    RescueTool tool{ RescueTool::None };
    bool       reasonOk{};
    bool       hasPlayer{}; // a real player, online, in the zone or the level band
    AskVerdict ask{ AskVerdict::Ok };
    bool       monster{};
    bool       alreadyAsked{};
    bool       questGroups{};
    bool       hasGate{};
    bool       partyInBand{};
    bool       roleOk{};
    int        untilLevel{};
    int        botLevel{};
    int        levelCap{ 99 };
    int        skipMinutes{ -1 };
    bool       grantsOn{};
    bool       grantWordOk{};  // what names an item, not a key or a warp
    bool       grantStepOk{};  // this step is short an item the grant path can give
    bool       grantAllowed{}; // this what is one of those items
    bool       askOffered{ true }; // false: ask_player_help was not on this think's list, so it does not block
};

struct ToolResult
{
    bool        ok{};
    const char* refuse{};
};

inline auto checkTool(const ToolFacts& facts) -> ToolResult
{
    if (facts.tool == RescueTool::None || facts.tool == RescueTool::Unknown)
    {
        return { false, "not allowed" };
    }
    if (!facts.reasonOk && facts.tool != RescueTool::Done)
    {
        return { false, "no reason" };
    }
    // A monster is asked of a real player before any other plan, when that tool was on the list.
    const bool mustAsk = facts.askOffered && facts.monster && !facts.alreadyAsked && facts.hasPlayer && facts.ask == AskVerdict::Ok;
    if (mustAsk && facts.tool != RescueTool::AskPlayer)
    {
        return { false, "ask a player first" };
    }
    switch (facts.tool)
    {
        case RescueTool::AskPlayer:
            if (!facts.hasPlayer)
            {
                return { false, "no player" };
            }
            if (facts.ask == AskVerdict::TooSoon)
            {
                return { false, "asked lately" };
            }
            if (facts.ask == AskVerdict::BannedToday)
            {
                return { false, "declined today" };
            }
            return { true, nullptr };
        case RescueTool::GroupBots:
            if (!facts.roleOk)
            {
                return { false, "no role" };
            }
            if (!facts.questGroups)
            {
                return { false, "QUEST_GROUPS is off" };
            }
            if (!facts.hasGate)
            {
                return { false, "no quest gate" };
            }
            if (!facts.partyInBand)
            {
                return { false, "level range" };
            }
            return { true, nullptr };
        case RescueTool::LevelFirst:
            if (facts.untilLevel <= 0 || facts.untilLevel > facts.levelCap)
            {
                return { false, "bad level" };
            }
            if (facts.untilLevel <= facts.botLevel)
            {
                // A higher until still works while the bot is under the cap. Only the cap itself is permanent.
                if (facts.botLevel < facts.levelCap)
                {
                    return { false, "bad level" };
                }
                return { false, "already that level" };
            }
            return { true, nullptr };
        case RescueTool::Skip:
            if (facts.skipMinutes < 1 || facts.skipMinutes > kSkipMinutesMax)
            {
                return { false, "bad minutes" };
            }
            return { true, nullptr };
        case RescueTool::Grant:
            if (!facts.grantsOn)
            {
                return { false, "UNBLOCK_GRANTS is off" };
            }
            // An empty step removes the tool, including a bad word. A wrong word on a real shortfall can be retried.
            if (!facts.grantStepOk)
            {
                return { false, "not a grant this step allows" };
            }
            if (!facts.grantWordOk || !facts.grantAllowed)
            {
                return { false, "bad grant" };
            }
            return { true, nullptr };
        case RescueTool::Done:
            return { true, nullptr };
        default:
            return { false, "not allowed" };
    }
}

// A quest-death-guard line ("died N times"). Other monster blocks ("too hard") are not this.
inline auto deathGuardText(const std::string_view text) -> bool
{
    std::string lower;
    lower.reserve(text.size());
    for (const unsigned char c : text)
    {
        lower.push_back(static_cast<char>(std::tolower(c)));
    }
    return lower.find("death guard") != std::string::npos;
}

inline auto toolName(const RescueTool tool) -> std::string_view
{
    switch (tool)
    {
        case RescueTool::AskPlayer:
            return "ask_player_help";
        case RescueTool::GroupBots:
            return "group_with_bots";
        case RescueTool::LevelFirst:
            return "level_first";
        case RescueTool::Skip:
            return "skip_step_for_now";
        case RescueTool::Grant:
            return "request_grant";
        case RescueTool::Done:
            return "done";
        default:
            return "reply";
    }
}

// jsonl tools entry. Ran: "level_first:ok" or "skip_step_for_now:fallback".
// Refused: "ask_player_help:refused:no player". A fallback that did not start: "level_first:fallback-refused:no camp".
inline auto toolTried(const std::string_view name, const std::string_view result, const std::string_view detail) -> std::string
{
    std::string out;
    out.reserve(name.size() + result.size() + detail.size() + 2);
    out.append(name);
    out.push_back(':');
    out.append(result);
    if (!detail.empty())
    {
        out.push_back(':');
        out.append(detail);
    }
    return out;
}

// What this think can see. The model is offered only the tools these facts leave standing.
struct OfferFacts
{
    bool deathGuard{};
    bool monster{};
    bool alreadyAsked{};
    int  players{};  // real players online in the zone or the level band
    int  askable{};  // of those, not throttled and not declined today
    int  throttled{};
    int  declined{};
    bool grantsOn{};
    bool grantStepOk{}; // the step is short a farm drop the grant path can give
    bool questGroups{};
    bool hasGate{};
    bool inBand{};  // this bot is within the gate's level slack
    bool freeBot{}; // pickGroup would invite at least one other bot
    bool groupOk{}; // switch, gate, slack, and a real invite
    bool skipOk{ true };
    int         botLevel{};
    int         levelCap{ 99 }; // lower of the server cap and genkai (0 counts as 50)
    int         gateNeed{};
    const char* moveBlock{}; // pilotMoveBlock; null when the bot can leave for a camp
};

// Null when ask_player_help can be called. Otherwise the state-message reason.
inline auto playerAskWhy(const OfferFacts& facts) -> const char*
{
    if (facts.askable > 0)
    {
        return nullptr;
    }
    if (facts.players <= 0)
    {
        return "no player";
    }
    if (facts.declined > 0 && facts.throttled <= 0)
    {
        return "declined today";
    }
    if (facts.throttled > 0 && facts.declined <= 0)
    {
        return "asked lately";
    }
    return "no player can be asked";
}

inline auto levelWorkable(int botLevel, int levelCap, int gateNeed) -> bool;

// Null when the tool may be listed. A listed tool is one this attach can run.
inline auto dropWhy(const RescueTool tool, const OfferFacts& facts) -> const char*
{
    if (tool == RescueTool::AskPlayer)
    {
        return playerAskWhy(facts);
    }
    if (tool == RescueTool::Grant)
    {
        if (!facts.grantsOn)
        {
            return "UNBLOCK_GRANTS is off";
        }
        if (!facts.grantStepOk)
        {
            return "not a grant this step allows";
        }
    }
    if (tool == RescueTool::LevelFirst)
    {
        if (facts.moveBlock != nullptr)
        {
            return facts.moveBlock;
        }
        if (!levelWorkable(facts.botLevel, facts.levelCap, facts.gateNeed))
        {
            return "already that level";
        }
    }
    if (tool == RescueTool::GroupBots && !facts.groupOk)
    {
        if (!facts.questGroups)
        {
            return "QUEST_GROUPS is off";
        }
        if (!facts.hasGate)
        {
            return "no quest gate";
        }
        if (!facts.inBand)
        {
            return "level range";
        }
        return "no free bot";
    }
    return nullptr;
}

// Ask leads only when a monster blocks the step and a player can actually be asked.
inline auto askLeads(const OfferFacts& facts) -> bool
{
    return facts.monster && !facts.alreadyAsked && facts.askable > 0;
}

// Death guard: level_first, then group_with_bots. Otherwise the original tool order.
inline auto baseOrder(const OfferFacts& facts) -> std::vector<RescueTool>
{
    if (facts.deathGuard)
    {
        if (askLeads(facts))
        {
            return { RescueTool::AskPlayer, RescueTool::LevelFirst, RescueTool::GroupBots, RescueTool::Skip, RescueTool::Grant, RescueTool::Done };
        }
        return { RescueTool::LevelFirst, RescueTool::GroupBots, RescueTool::AskPlayer, RescueTool::Skip, RescueTool::Grant, RescueTool::Done };
    }
    if (askLeads(facts))
    {
        return { RescueTool::AskPlayer, RescueTool::GroupBots, RescueTool::LevelFirst, RescueTool::Skip, RescueTool::Grant, RescueTool::Done };
    }
    return { RescueTool::GroupBots, RescueTool::LevelFirst, RescueTool::Skip, RescueTool::Grant, RescueTool::Done, RescueTool::AskPlayer };
}

inline auto offerTools(const OfferFacts& facts, const std::vector<RescueTool>& removed) -> std::vector<RescueTool>
{
    std::vector<RescueTool> offered;
    for (const auto tool : baseOrder(facts))
    {
        if (dropWhy(tool, facts) != nullptr)
        {
            continue;
        }
        if (std::ranges::find(removed, tool) != removed.end())
        {
            continue;
        }
        offered.push_back(tool);
    }
    return offered;
}

// done alone does not keep the attach. Empty, or only done, is nothing the shard can still do.
inline auto nothingUseful(const std::vector<RescueTool>& offered) -> bool
{
    for (const auto tool : offered)
    {
        if (tool != RescueTool::Done)
        {
            return false;
        }
    }
    return true;
}

// Nothing useful left, or the refusal cap. Either one ends the attach.
inline auto leaveAfterRefusal(const std::vector<RescueTool>& offered, const int refusals) -> bool
{
    return nothingUseful(offered) || refusals >= kRefusalCap;
}

// True when this attach cannot run the tool again. A situation that can change is rechecked next think:
// no player, declined today, level range, no free bot, no quest gate, a bad argument, an ordering refusal, a missing camp.
inline auto refusalRemoves(const std::string_view why) -> bool
{
    return why == "QUEST_GROUPS is off" || why == "UNBLOCK_GRANTS is off" || why == "not a grant this step allows" ||
           why == "already that level" || why == "not allowed";
}

inline auto suggestionLine(const std::vector<RescueTool>& offered) -> std::string
{
    std::string out = "Suggest:";
    for (const auto tool : offered)
    {
        out.push_back(' ');
        out.append(toolName(tool));
    }
    out.push_back('.');
    return out;
}

inline auto unavailableLine(const OfferFacts& facts) -> std::string
{
    std::string out;
    const RescueTool watched[] = { RescueTool::AskPlayer, RescueTool::GroupBots, RescueTool::LevelFirst, RescueTool::Grant };
    for (const auto tool : watched)
    {
        const char* why = dropWhy(tool, facts);
        if (why == nullptr)
        {
            continue;
        }
        if (!out.empty())
        {
            out.push_back(' ');
        }
        out.append(toolName(tool));
        out += " (";
        out.append(why);
        out += ").";
    }
    if (out.empty())
    {
        return {};
    }
    return std::string("Unavailable: ") + out;
}

// The level the bot can actually gain. The server stops a level-up at genkai, whatever LIMIT_BREAKS says.
// A genkai of 0 is 50. Never above the server cap.
inline auto reachableCap(const int serverCap, const int genkai) -> int
{
    auto own = genkai;
    if (own <= 0)
    {
        own = 50;
    }
    if (own < serverCap)
    {
        return own;
    }
    return serverCap;
}

inline constexpr int kFallbackSkipMinutes = 60;
inline constexpr int kFallbackLevelSteps  = 5;
inline constexpr int kBlankCap            = 2; // two unusable replies, then the rule code picks

inline auto blankDue(const int blanks) -> bool
{
    return blanks >= kBlankCap;
}

// until for a rule-code level_first. The gate's need when it is above the bot, else a few levels up, never over the cap.
inline auto fallbackUntil(const int botLevel, const int levelCap, const int gateNeed) -> int
{
    auto until = botLevel + kFallbackLevelSteps;
    if (gateNeed > botLevel)
    {
        until = gateNeed;
    }
    if (until > levelCap)
    {
        until = levelCap;
    }
    if (until < 1)
    {
        return 0;
    }
    return until;
}

inline auto levelWorkable(const int botLevel, const int levelCap, const int gateNeed) -> bool
{
    const auto until = fallbackUntil(botLevel, levelCap, gateNeed);
    return until > botLevel && until <= levelCap;
}

// Death guard tries level_first, then a party, then a skip. Anything else tries the skip first.
inline auto fallbackOrder(const bool deathGuard) -> std::vector<RescueTool>
{
    if (deathGuard)
    {
        return { RescueTool::LevelFirst, RescueTool::GroupBots, RescueTool::Skip };
    }
    return { RescueTool::Skip, RescueTool::LevelFirst, RescueTool::GroupBots };
}

inline auto fallbackWorkable(const RescueTool tool, const OfferFacts& facts, const std::vector<RescueTool>& removed) -> bool
{
    if (std::ranges::find(removed, tool) != removed.end())
    {
        return false;
    }
    if (dropWhy(tool, facts) != nullptr)
    {
        return false;
    }
    if (tool == RescueTool::LevelFirst)
    {
        return levelWorkable(facts.botLevel, facts.levelCap, facts.gateNeed);
    }
    if (tool == RescueTool::GroupBots)
    {
        return facts.groupOk;
    }
    if (tool == RescueTool::Skip)
    {
        return facts.skipOk;
    }
    return false;
}

// None when nothing the rule code can run is left. removed includes tools already tried and refused this attach.
inline auto pickFallback(const OfferFacts& facts, const std::vector<RescueTool>& removed) -> RescueTool
{
    for (const auto tool : fallbackOrder(facts.deathGuard))
    {
        if (fallbackWorkable(tool, facts, removed))
        {
            return tool;
        }
    }
    return RescueTool::None;
}

// Every fallback this call would try, in order. A tool that fails is appended to the skip list and the next one runs.
inline auto fallbackChain(const OfferFacts& facts, const std::vector<RescueTool>& skip) -> std::vector<RescueTool>
{
    std::vector<RescueTool> chain;
    auto tried = skip;
    for (const auto tool : fallbackOrder(facts.deathGuard))
    {
        if (!fallbackWorkable(tool, facts, tried))
        {
            continue;
        }
        chain.push_back(tool);
        tried.push_back(tool);
    }
    return chain;
}

inline auto toolSchema(const RescueTool tool) -> std::string_view
{
    switch (tool)
    {
        case RescueTool::AskPlayer:
            return R"({"type":"function","function":{"name":"ask_player_help","description":"Ask one nearby real player for help with this step.","parameters":{"type":"object","properties":{"reason":{"type":"string"}},"required":["reason"]}}})";
        case RescueTool::GroupBots:
            return R"({"type":"function","function":{"name":"group_with_bots","description":"Ask other bots near this level to party for this step, through the quest group.","parameters":{"type":"object","properties":{"role_needed":{"type":"string"},"reason":{"type":"string"}},"required":["role_needed","reason"]}}})";
        case RescueTool::LevelFirst:
            return R"({"type":"function","function":{"name":"level_first","description":"Level at a camp until the until level, then retry the step.","parameters":{"type":"object","properties":{"until":{"type":"integer"},"reason":{"type":"string"}},"required":["until","reason"]}}})";
        case RescueTool::Skip:
            return R"({"type":"function","function":{"name":"skip_step_for_now","description":"Park this step for minutes and do the next goal on the card.","parameters":{"type":"object","properties":{"minutes":{"type":"integer"},"reason":{"type":"string"}},"required":["minutes","reason"]}}})";
        case RescueTool::Grant:
            return R"({"type":"function","function":{"name":"request_grant","description":"Last resort. Grant a farm drop this step is already short.","parameters":{"type":"object","properties":{"what":{"type":"string"},"why":{"type":"string"},"reason":{"type":"string"}},"required":["what","why","reason"]}}})";
        case RescueTool::Done:
            return R"({"type":"function","function":{"name":"done","description":"Leave. outcome is one short line.","parameters":{"type":"object","properties":{"outcome":{"type":"string"},"reason":{"type":"string"}},"required":["outcome"]}}})";
        default:
            return {};
    }
}

inline auto toolsJson(const std::vector<RescueTool>& offered) -> std::string
{
    std::string out = "[";
    for (std::size_t i = 0; i < offered.size(); ++i)
    {
        if (i != 0)
        {
            out.push_back(',');
        }
        out.append(toolSchema(offered[i]));
    }
    out.push_back(']');
    return out;
}

// ---- outcome record ---------------------------------------------------------------------------------------------

struct ShardRecord
{
    std::string              bot;
    std::string              reason;
    std::string              step;
    std::int64_t             start{};
    std::int64_t             end{};
    int                      calls{};
    std::vector<std::string> tools;
    std::string              outcome;
    std::vector<std::string> stuck;
};

inline void appendJsonString(std::string& out, const std::string_view text)
{
    out.push_back('"');
    for (const unsigned char c : text)
    {
        if (c == '"' || c == '\\')
        {
            out.push_back('\\');
            out.push_back(static_cast<char>(c));
        }
        else if (c < 0x20)
        {
            out.push_back(' ');
        }
        else
        {
            out.push_back(static_cast<char>(c));
        }
    }
    out.push_back('"');
}

inline auto recordLine(const ShardRecord& row) -> std::string
{
    std::string out;
    out.reserve(256);
    out += "{\"bot\":";
    appendJsonString(out, row.bot);
    out += ",\"reason\":";
    appendJsonString(out, row.reason);
    out += ",\"step\":";
    appendJsonString(out, row.step);
    out += ",\"start\":";
    out += std::to_string(row.start);
    out += ",\"end\":";
    out += std::to_string(row.end);
    out += ",\"calls\":";
    out += std::to_string(row.calls);
    out += ",\"tools\":[";
    for (std::size_t i = 0; i < row.tools.size(); ++i)
    {
        if (i != 0)
        {
            out.push_back(',');
        }
        appendJsonString(out, row.tools[i]);
    }
    out += "],\"outcome\":";
    appendJsonString(out, row.outcome);
    out += ",\"stuck\":[";
    for (std::size_t i = 0; i < row.stuck.size(); ++i)
    {
        if (i != 0)
        {
            out.push_back(',');
        }
        appendJsonString(out, row.stuck[i]);
    }
    out += "]}";
    return out;
}

} // namespace bots::shard
