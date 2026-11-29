//
// Weekly event nights for the endgame groups.
//
//   EVENT_SCHEDULE false: this file's tick returns, and every gate that asks it
//   leaves the start path as it was. The slot is worked out once a minute per group.
//
//   The clock is the map host's local time. A bad schedule string is logged once
//   and that group's built-in week is used. Dynamis is never started twice inside
//   72 hours for the same group. About one night in ten is skipped or moved a day,
//   and about one member in six sits that night out.
//

#include "bots.h"

#include "common/earth_time.h"
#include "common/logging.h"
#include "common/settings.h"

#include "map/utils/serverutils.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <ctime>
#include <map>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

namespace
{

enum class Kind : uint8
{
    None,
    Sky,
    Sea,
    Dynamis,
    Nm,
    Farm,
};

enum class Phase : uint8
{
    Idle,
    Gather,
    Run,
};

enum class Call : uint8
{
    Go,
    Skip,
    Move,
    Hours,
};

// Sky and Sea are about two hours plus the meet. Dynamis is its hour plus one extension.
// A hunt night and a farm night run about three hours.
constexpr int kSkyMinutes      = 120;
constexpr int kDynamisMinutes  = 120;
constexpr int kHuntMinutes     = 180;
constexpr int kDynamisLock     = 72 * 60 * 60;
constexpr int kAbsentPercent   = 15;

// Shape of an era endgame shell: evenings at 20:00, weekends earlier, three nights,
// and the three shells on different nights. Yamato's 08:00 is 22:00 in Japan when the
// host clock is US Eastern; JP_SCHEDULE moves it. Dynamis stays at least three days apart.
// Harem nights sit in the gaps. The farm nights are the pool party, not a cohort.
constexpr const char* kDefaultKey   = "sat 14:00 dynamis; tue 20:00 sky; thu 20:00 sky";
constexpr const char* kDefaultJp    = "sun 08:00 dynamis; wed 08:00 sea; fri 08:00 sky";
constexpr const char* kDefaultWindy = "mon 20:00 sky; wed 20:00 dynamis; sat 19:00 sea";
constexpr const char* kDefaultHarem = "wed 14:00 nm; fri 20:00 nm; sun 19:00 nm";
constexpr const char* kDefaultFarm  = "tue 20:00 farm; thu 20:00 farm; sat 20:00 farm";

constexpr const char* kDayName[] = { "Sunday", "Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday" };

struct Date
{
    int year{};
    int yday{};
    int wday{};
    int minute{};
};

struct Slot
{
    int  wday{};
    int  start{};
    Kind kind{};
    int  duration{};
};

struct Occur
{
    int  year{};
    int  yday{};
    int  wday{};
    int  start{};
    Kind kind{};
    int  duration{};
    bool movedIn{};
};

struct Live
{
    Phase phase{ Phase::Idle };
    Kind  kind{ Kind::None };
    int   start{};
    int   duration{};
    int   year{}; // the occurrence's own date: attendance does not change at midnight
    int   yday{};
};

struct Decided
{
    int  year{};
    int  yday{};
    uint8 cohort{};
    int  start{};
    Kind kind{};
    Call call{ Call::Go };
    bool logged{};
};

struct Extra
{
    int  year{};
    int  yday{};
    int  wday{};
    int  start{};
    Kind kind{};
    int  duration{};
    uint8 cohort{};
};

struct Book
{
    uint64            gen{};
    std::string       raw;
    std::string       loggedBad;
    std::vector<Slot> slots;
};

Date                    gToday{};
Live                    gLive[6]{};
Live                    gWas[6]{};
int64                   gLastDynamis[6]{};
Book                    gBook[6]{};
std::vector<Decided>    gDecided;
std::vector<Extra>      gMoved;
timer::time_point       gNext{};
bool                    gLockLoaded{};

// The 72-hour lock survives a restart in a server var per group.
auto lockVar(const uint8 cohort) -> std::string
{
    return fmt::format("[BOTS]LastDynamis{}", cohort);
}

void loadLocks()
{
    if (gLockLoaded)
    {
        return;
    }
    gLockLoaded = true;
    for (uint8 cohort = 1; cohort <= 5; ++cohort)
    {
        const auto stored = serverutils::GetServerVar(lockVar(cohort));
        if (stored > 0)
        {
            gLastDynamis[cohort] = stored;
        }
    }
}

auto hostDate() -> Date
{
    const auto now = std::time(nullptr);
    std::tm    tm{};
    localtime_r(&now, &tm);
    return Date{ tm.tm_year + 1900, tm.tm_yday, tm.tm_wday, tm.tm_hour * 60 + tm.tm_min };
}

auto shiftDate(Date date, const int days) -> Date
{
    std::tm tm{};
    tm.tm_year  = date.year - 1900;
    tm.tm_mon   = 0;
    tm.tm_mday  = date.yday + 1 + days;
    tm.tm_hour  = 12;
    tm.tm_isdst = -1;
    if (std::mktime(&tm) == static_cast<std::time_t>(-1))
    {
        return date;
    }
    date.year = tm.tm_year + 1900;
    date.yday = tm.tm_yday;
    date.wday = tm.tm_wday;
    return date;
}

// Days since 1970, so Dec 31 to Jan 1 is one day.
auto dayNumber(const int year, const int yday) -> int
{
    const int y = year - 1;
    return 365 * (year - 1970) + (y / 4 - y / 100 + y / 400) - (1969 / 4 - 1969 / 100 + 1969 / 400) + yday;
}

auto trim(std::string_view text) -> std::string_view
{
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front())) != 0)
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())) != 0)
    {
        text.remove_suffix(1);
    }
    return text;
}

auto readInt(const std::string_view text, int& out) -> bool
{
    if (text.empty())
    {
        return false;
    }
    int value = 0;
    for (const char c : text)
    {
        if (c < '0' || c > '9')
        {
            return false;
        }
        value = value * 10 + (c - '0');
    }
    out = value;
    return true;
}

auto parseDay(const std::string& word) -> int
{
    if (word == "sun" || word == "sunday")
    {
        return 0;
    }
    if (word == "mon" || word == "monday")
    {
        return 1;
    }
    if (word == "tue" || word == "tues" || word == "tuesday")
    {
        return 2;
    }
    if (word == "wed" || word == "wednesday")
    {
        return 3;
    }
    if (word == "thu" || word == "thur" || word == "thurs" || word == "thursday")
    {
        return 4;
    }
    if (word == "fri" || word == "friday")
    {
        return 5;
    }
    if (word == "sat" || word == "saturday")
    {
        return 6;
    }
    return -1;
}

auto parseClock(const std::string& word, int& minute) -> bool
{
    const auto colon = word.find(':');
    if (colon == std::string::npos || colon == 0 || colon + 1 >= word.size())
    {
        return false;
    }
    int hour = 0;
    int min  = 0;
    if (!readInt(word.substr(0, colon), hour) || !readInt(word.substr(colon + 1), min))
    {
        return false;
    }
    if (hour > 23 || min > 59)
    {
        return false;
    }
    minute = hour * 60 + min;
    return true;
}

auto parseKind(const std::string& word) -> Kind
{
    if (word == "sky")
    {
        return Kind::Sky;
    }
    if (word == "sea")
    {
        return Kind::Sea;
    }
    if (word == "dynamis")
    {
        return Kind::Dynamis;
    }
    if (word == "nm" || word == "hunt")
    {
        return Kind::Nm;
    }
    if (word == "farm")
    {
        return Kind::Farm;
    }
    return Kind::None;
}

auto kindWord(const Kind kind) -> const char*
{
    switch (kind)
    {
        case Kind::Sky:
            return "sky";
        case Kind::Sea:
            return "sea";
        case Kind::Dynamis:
            return "dynamis";
        case Kind::Nm:
            return "nm";
        case Kind::Farm:
            return "farm";
        default:
            return nullptr;
    }
}

auto kindTitle(const Kind kind) -> const char*
{
    switch (kind)
    {
        case Kind::Sky:
            return "Sky";
        case Kind::Sea:
            return "Sea";
        case Kind::Dynamis:
            return "Dynamis";
        case Kind::Nm:
            return "NM hunt";
        case Kind::Farm:
            return "farm";
        default:
            return "event";
    }
}

auto durationOf(const Kind kind) -> int
{
    switch (kind)
    {
        case Kind::Dynamis:
            return kDynamisMinutes;
        case Kind::Nm:
        case Kind::Farm:
            return kHuntMinutes;
        default:
            return kSkyMinutes;
    }
}

auto groupLabel(const uint8 cohort) -> const char*
{
    switch (cohort)
    {
        case 1:
            return "keystone";
        case 2:
            return "yamato";
        case 3:
            return "famiglia";
        case 4:
            return "harem";
        default:
            return "eg";
    }
}

auto clockWords(const int minute) -> std::string
{
    int hour = minute / 60;
    const int min = minute % 60;
    const char* suffix = "am";
    if (hour >= 12)
    {
        suffix = "pm";
        hour -= 12;
    }
    if (hour == 0)
    {
        hour = 12;
    }
    if (min == 0)
    {
        return fmt::format("{}{}", hour, suffix);
    }
    return fmt::format("{}:{:02d}{}", hour, min, suffix);
}

auto meetCity(const uint8 cohort) -> const char*
{
    const auto name = cohortHomeName(cohort);
    if (name == "sandoria")
    {
        return "San d'Oria";
    }
    if (name == "bastok")
    {
        return "Bastok";
    }
    if (name == "windurst")
    {
        return "Windurst";
    }
    if (name == "jeuno")
    {
        return "Jeuno";
    }
    return "town";
}

auto defaultText(const uint8 cohort) -> const char*
{
    switch (cohort)
    {
        case 1:
            return kDefaultKey;
        case 2:
            return kDefaultJp;
        case 3:
            return kDefaultWindy;
        case 4:
            return kDefaultHarem;
        default:
            return kDefaultFarm;
    }
}

// The kinds each group can actually run. Keystone, Yamato and Famiglia: sky, sea, dynamis.
// The Harem: nm. The farm parties: farm.
auto kindFits(const uint8 cohort, const Kind kind) -> bool
{
    if (cohort >= 1 && cohort <= 3)
    {
        return kind == Kind::Sky || kind == Kind::Sea || kind == Kind::Dynamis;
    }
    if (cohort == 4)
    {
        return kind == Kind::Nm;
    }
    return kind == Kind::Farm;
}

// Empty pieces are ignored. One bad piece fails the whole string.
auto parseSchedule(const std::string& text) -> std::pair<bool, std::vector<Slot>>
{
    std::vector<Slot> slots;
    std::size_t       from = 0;
    const auto        body = std::string_view(text);
    while (from <= body.size())
    {
        const auto semi = body.find(';', from);
        const auto end  = semi == std::string_view::npos ? body.size() : semi;
        const auto piece = trim(body.substr(from, end - from));
        from = end + 1;
        if (piece.empty())
        {
            if (semi == std::string_view::npos)
            {
                break;
            }
            continue;
        }
        std::string tokens[3];
        int         count = 0;
        std::size_t at    = 0;
        bool        bad   = false;
        while (at < piece.size())
        {
            while (at < piece.size() && std::isspace(static_cast<unsigned char>(piece[at])) != 0)
            {
                ++at;
            }
            if (at >= piece.size())
            {
                break;
            }
            const auto stop = piece.find_first_of(" \t", at);
            const auto word = piece.substr(at, stop == std::string_view::npos ? std::string_view::npos : stop - at);
            if (count >= 3)
            {
                bad = true;
                break;
            }
            tokens[count++] = lowerCase(std::string(word));
            if (stop == std::string_view::npos)
            {
                break;
            }
            at = stop;
        }
        int minute = 0;
        const auto day  = count == 3 ? parseDay(tokens[0]) : -1;
        const auto kind = count == 3 ? parseKind(tokens[2]) : Kind::None;
        if (bad || count != 3 || day < 0 || kind == Kind::None || !parseClock(tokens[1], minute))
        {
            return { false, {} };
        }
        slots.push_back(Slot{ day, minute, kind, durationOf(kind) });
        if (semi == std::string_view::npos)
        {
            break;
        }
    }
    return { !slots.empty(), std::move(slots) };
}

auto loadBook(const uint8 cohort) -> const std::vector<Slot>&
{
    auto& book = gBook[cohort];
    const auto gen = settings::detail::generation.load();
    std::string raw;
    if (cohort >= 1 && cohort <= 4)
    {
        const char* key = "bots.KEY_SCHEDULE";
        if (cohort == 2)
        {
            key = "bots.JP_SCHEDULE";
        }
        else if (cohort == 3)
        {
            key = "bots.WINDY_SCHEDULE";
        }
        else if (cohort == 4)
        {
            key = "bots.HAREM_SCHEDULE";
        }
        raw = settingOr<std::string>(key, std::string{});
    }
    if (book.gen == gen && book.raw == raw && !book.slots.empty())
    {
        return book.slots;
    }
    book.gen = gen;
    book.raw = raw;
    auto parsed = parseSchedule(raw);
    for (const auto& slot : parsed.second)
    {
        if (!kindFits(cohort, slot.kind))
        {
            parsed.first = false;
        }
    }
    if (raw.empty() || !parsed.first)
    {
        if (!raw.empty() && book.loggedBad != raw)
        {
            book.loggedBad = raw;
            ShowWarningFmt("bots: {} schedule '{}' is not valid; using the default", groupLabel(cohort), raw);
        }
        book.slots = parseSchedule(defaultText(cohort)).second;
    }
    else
    {
        book.loggedBad.clear();
        book.slots = parsed.second;
    }
    return book.slots;
}

auto findDecided(const uint8 cohort, const Occur& occur) -> Decided*
{
    for (auto& row : gDecided)
    {
        if (row.cohort == cohort && row.year == occur.year && row.yday == occur.yday && row.start == occur.start && row.kind == occur.kind)
        {
            return &row;
        }
    }
    return nullptr;
}

auto roll(const uint8 cohort, const Occur& occur) -> uint32
{
    uint32 hash = static_cast<uint32>(occur.year) * 10007u;
    hash ^= static_cast<uint32>(occur.yday) * 131u;
    hash ^= static_cast<uint32>(cohort) * 0x9E3779B9u;
    hash ^= static_cast<uint32>(occur.start) * 17u;
    hash ^= static_cast<uint32>(occur.kind) * 0x85EBCA6Bu;
    return hash * 0xCC9E2D51u;
}

// An earlier Dynamis started less than 72 hours before this one. The run that set gLastDynamis
// started at or after its own slot time, so it never locks itself.
auto withinLock(const uint8 cohort, const int64 when) -> bool
{
    const auto last = gLastDynamis[cohort];
    return when != 0 && last != 0 && last < when && when < last + kDynamisLock;
}

// Unix time of this occurrence's start, for the 72-hour check. Local noon of that day, plus the clock.
auto occurUnix(const Occur& occur) -> int64
{
    std::tm tm{};
    tm.tm_year  = occur.year - 1900;
    tm.tm_mon   = 0;
    tm.tm_mday  = occur.yday + 1;
    tm.tm_hour  = occur.start / 60;
    tm.tm_min   = occur.start % 60;
    tm.tm_isdst = -1;
    const auto stamp = std::mktime(&tm);
    if (stamp == static_cast<std::time_t>(-1))
    {
        return 0;
    }
    return static_cast<int64>(stamp);
}

auto logCall(const uint8 cohort, const Occur& occur, const Call call)
{
    const auto* group = groupLabel(cohort);
    const auto* kind  = kindWord(occur.kind);
    if (call == Call::Hours)
    {
        ShowInfoFmt("bots: {} dynamis waits (72 hours)", group);
        return;
    }
    if (call == Call::Skip)
    {
        ShowInfoFmt("bots: {} event {} skipped (not enough people)", group, kind);
        return;
    }
    const auto next = shiftDate(Date{ occur.year, occur.yday, occur.wday, 0 }, 1);
    ShowInfoFmt("bots: {} event {} moved to {} {}", group, kind, kDayName[next.wday], clockWords(occur.start));
}

auto addMoved(const uint8 cohort, const Occur& occur)
{
    const auto next = shiftDate(Date{ occur.year, occur.yday, occur.wday, 0 }, 1);
    for (const auto& extra : gMoved)
    {
        if (extra.cohort == cohort && extra.year == next.year && extra.yday == next.yday && extra.start == occur.start && extra.kind == occur.kind)
        {
            return;
        }
    }
    gMoved.push_back(Extra{ next.year, next.yday, next.wday, occur.start, occur.kind, occur.duration, cohort });
    Occur landed = occur;
    landed.year    = next.year;
    landed.yday    = next.yday;
    landed.wday    = next.wday;
    landed.movedIn = true;
    if (findDecided(cohort, landed) == nullptr)
    {
        gDecided.push_back(Decided{ landed.year, landed.yday, cohort, landed.start, landed.kind, Call::Go, true });
    }
}

// The same date and slot always get the same call, so a restart does not re-roll the night.
auto decide(const uint8 cohort, const Occur& occur, const bool mayLog) -> Call
{
    if (auto* row = findDecided(cohort, occur); row != nullptr)
    {
        const auto call = row->call;
        if (mayLog && !row->logged && call != Call::Go)
        {
            row->logged = true;
            logCall(cohort, occur, call);
        }
        if (call == Call::Move)
        {
            addMoved(cohort, occur);
        }
        return call;
    }

    Call call = Call::Go;
    if (occur.movedIn)
    {
        call = Call::Go;
    }
    else if (occur.kind == Kind::Dynamis && withinLock(cohort, occurUnix(occur)))
    {
        call = Call::Hours;
    }
    else if (roll(cohort, occur) % 100 < eventSkipChance())
    {
        const auto next = shiftDate(Date{ occur.year, occur.yday, occur.wday, 0 }, 1);
        Occur tomorrow = occur;
        tomorrow.year = next.year;
        tomorrow.yday = next.yday;
        const bool move = (roll(cohort, occur) / 100) % 2 == 0;
        if (move && !(occur.kind == Kind::Dynamis && withinLock(cohort, occurUnix(tomorrow))))
        {
            call = Call::Move;
        }
        else
        {
            call = Call::Skip;
        }
    }

    const bool logged = mayLog && call != Call::Go;
    gDecided.push_back(Decided{ occur.year, occur.yday, cohort, occur.start, occur.kind, call, logged });
    if (logged)
    {
        logCall(cohort, occur, call);
    }
    if (call == Call::Move)
    {
        addMoved(cohort, occur);
    }
    return call;
}

auto gatherStart(const int start) -> int
{
    const auto gather = static_cast<int>(eventGatherMinutes());
    if (start < gather)
    {
        return 0;
    }
    return start - gather;
}

auto phaseAt(const int minute, const Occur& occur) -> Phase
{
    const int end = occur.start + occur.duration;
    if (minute >= occur.start && minute < end)
    {
        return Phase::Run;
    }
    // A run that crosses midnight is yesterday's slot, applied in consider(). Doing it here
    // would start Friday's 23:00 sky again at Friday 00:00.
    const int meet = gatherStart(occur.start);
    if (minute >= meet && minute < occur.start)
    {
        return Phase::Gather;
    }
    return Phase::Idle;
}

auto windowStarted(const int minute, const Occur& occur) -> bool
{
    return minute >= gatherStart(occur.start);
}

auto consider(const uint8 cohort, const Occur& occur, const int minute, const bool today, Live& best)
{
    const bool mayLog = today && windowStarted(minute, occur);
    if (decide(cohort, occur, mayLog) != Call::Go)
    {
        return;
    }
    // The cached call may have been made days ahead, or the night was moved in. The lock is
    // checked again when the night itself comes round.
    if (occur.kind == Kind::Dynamis && withinLock(cohort, occurUnix(occur)))
    {
        if (auto* row = findDecided(cohort, occur); row != nullptr)
        {
            row->call = Call::Hours;
            if (mayLog && !row->logged)
            {
                row->logged = true;
                logCall(cohort, occur, Call::Hours);
            }
        }
        return;
    }
    Phase phase = Phase::Idle;
    if (today)
    {
        phase = phaseAt(minute, occur);
    }
    else
    {
        const int end = occur.start + occur.duration;
        if (end > 24 * 60 && minute < end - 24 * 60)
        {
            phase = Phase::Run;
        }
    }
    if (static_cast<uint8>(phase) > static_cast<uint8>(best.phase))
    {
        best.phase    = phase;
        best.kind     = occur.kind;
        best.start    = occur.start;
        best.duration = occur.duration;
        best.year     = occur.year;
        best.yday     = occur.yday;
    }
}

auto weekly(const uint8 cohort, const Date& date) -> std::vector<Occur>
{
    std::vector<Occur> rows;
    for (const auto& slot : loadBook(cohort))
    {
        if (slot.wday != date.wday)
        {
            continue;
        }
        rows.push_back(Occur{ date.year, date.yday, date.wday, slot.start, slot.kind, slot.duration, false });
    }
    for (const auto& extra : gMoved)
    {
        if (extra.cohort == cohort && extra.year == date.year && extra.yday == date.yday)
        {
            rows.push_back(Occur{ extra.year, extra.yday, extra.wday, extra.start, extra.kind, extra.duration, true });
        }
    }
    return rows;
}

void prune(const Date& today)
{
    const int now = dayNumber(today.year, today.yday);
    std::erase_if(gDecided, [&](const Decided& row) { return now - dayNumber(row.year, row.yday) > 3; });
    std::erase_if(gMoved, [&](const Extra& row) { return now - dayNumber(row.year, row.yday) > 2; });
}

void noteEdges(const uint8 cohort, const Live& now)
{
    const auto was = gWas[cohort];
    const bool runChanged = now.phase != Phase::Run || now.kind != was.kind || now.start != was.start;
    if (was.phase == Phase::Run && runChanged)
    {
        ShowInfoFmt("bots: {} event {} ends", groupLabel(cohort), kindWord(was.kind));
    }
    if (now.phase == Phase::Run && (was.phase != Phase::Run || now.kind != was.kind || now.start != was.start))
    {
        ShowInfoFmt("bots: {} event {} starts", groupLabel(cohort), kindWord(now.kind));
        if (now.kind == Kind::Dynamis)
        {
            gLastDynamis[cohort] = static_cast<int64>(earth_time::timestamp());
            serverutils::SetServerVar(lockVar(cohort), static_cast<int32>(gLastDynamis[cohort]));
        }
    }
    else if (now.phase == Phase::Gather && (was.phase != Phase::Gather || now.kind != was.kind || now.start != was.start))
    {
        if (cohort == 5)
        {
            ShowInfoFmt("bots: eg gathering for the farm (starts {})", clockWords(now.start));
        }
        else
        {
            ShowInfoFmt("bots: {} gathering for {} in {} (starts {})", groupLabel(cohort), kindWord(now.kind), meetCity(cohort), clockWords(now.start));
        }
    }
}

// Tomorrow's slot early enough that its meet starts before midnight tonight (00:15 with a 30-minute meet).
void considerTomorrow(const uint8 cohort, const Occur& occur, const int minute, Live& best)
{
    const auto gather = static_cast<int>(eventGatherMinutes());
    if (occur.start >= gather || minute < 24 * 60 + occur.start - gather)
    {
        return;
    }
    if (decide(cohort, occur, false) != Call::Go || static_cast<uint8>(Phase::Gather) <= static_cast<uint8>(best.phase))
    {
        return;
    }
    best.phase    = Phase::Gather;
    best.kind     = occur.kind;
    best.start    = occur.start;
    best.duration = occur.duration;
    best.year     = occur.year;
    best.yday     = occur.yday;
}

void refresh()
{
    loadLocks();
    gToday = hostDate();
    prune(gToday);
    const auto yesterday = shiftDate(gToday, -1);
    const auto tomorrow  = shiftDate(gToday, 1);
    for (uint8 cohort = 1; cohort <= 5; ++cohort)
    {
        Live best;
        for (const auto& occur : weekly(cohort, gToday))
        {
            consider(cohort, occur, gToday.minute, true, best);
        }
        for (const auto& occur : weekly(cohort, yesterday))
        {
            consider(cohort, occur, gToday.minute, false, best);
        }
        for (const auto& occur : weekly(cohort, tomorrow))
        {
            considerTomorrow(cohort, occur, gToday.minute, best);
        }
        noteEdges(cohort, best);
        gWas[cohort]  = best;
        gLive[cohort] = best;
    }
}

auto sameKind(const Kind kind, const char* word) -> bool
{
    return word != nullptr && parseKind(word) == kind && kind != Kind::None;
}

} // namespace

void eventScheduleTick(const timer::time_point tick)
{
    if (!eventScheduleOn())
    {
        gNext = {};
        return;
    }
    const auto gen = settings::detail::generation.load();
    const bool due = gNext == timer::time_point{} || tick >= gNext;
    bool       fresh = false;
    for (uint8 cohort = 1; cohort <= 4; ++cohort)
    {
        if (gBook[cohort].gen != gen)
        {
            fresh = true;
        }
    }
    if (!due && !fresh)
    {
        return;
    }
    gNext = tick + std::chrono::minutes(1);
    refresh();
}

auto eventGathering(const uint8 cohort) -> bool
{
    return eventScheduleOn() && cohort < 6 && gLive[cohort].phase == Phase::Gather;
}

auto eventRunning(const uint8 cohort, const char* kind) -> bool
{
    return eventScheduleOn() && cohort < 6 && gLive[cohort].phase == Phase::Run && sameKind(gLive[cohort].kind, kind);
}

auto eventWindow(const uint8 cohort, const char* kind) -> bool
{
    if (!eventScheduleOn())
    {
        return true;
    }
    if (cohort >= 6 || gLive[cohort].phase == Phase::Idle)
    {
        return false;
    }
    return sameKind(gLive[cohort].kind, kind);
}

auto eventSlotOpen(const uint8 cohort) -> bool
{
    if (!eventScheduleOn() || cohort >= 6 || gLive[cohort].phase == Phase::Idle)
    {
        return false;
    }
    const auto kind = gLive[cohort].kind;
    return kind == Kind::Sky || kind == Kind::Sea || kind == Kind::Dynamis;
}

auto eventKindWord(const uint8 cohort) -> const char*
{
    if (!eventScheduleOn() || cohort >= 6 || gLive[cohort].phase == Phase::Idle)
    {
        return nullptr;
    }
    return kindWord(gLive[cohort].kind);
}

auto eventAttends(const uint32 charId, const uint8 cohort) -> bool
{
    if (!eventScheduleOn() || cohort >= 6 || gLive[cohort].phase == Phase::Idle)
    {
        return true;
    }
    uint32 hash = charId * 16777619u;
    hash ^= static_cast<uint32>(cohort) * 0x9E3779B9u;
    hash ^= static_cast<uint32>(gLive[cohort].year);
    hash ^= static_cast<uint32>(gLive[cohort].yday) * 131u;
    hash ^= static_cast<uint32>(gLive[cohort].kind) * 17u;
    hash ^= static_cast<uint32>(gLive[cohort].start);
    return hash % 100 >= static_cast<uint32>(kAbsentPercent);
}

auto eventBusy(const uint8 cohort) -> bool
{
    return eventScheduleOn() && cohort < 6 && gLive[cohort].phase != Phase::Idle;
}

auto eventSitsOut(const Bot& bot) -> bool
{
    const auto cohort = botCohort(bot);
    return eventScheduleOn() && cohort != 0 && cohort < 6 && gLive[cohort].phase != Phase::Idle && !eventAttends(bot.charId, cohort);
}

auto eventFarmOpen() -> bool
{
    if (!eventScheduleOn())
    {
        return true;
    }
    return gLive[5].phase != Phase::Idle;
}

auto eventNextLine(const uint8 cohort) -> std::string
{
    if (!eventScheduleOn() || cohort < 1 || cohort > 4)
    {
        return {};
    }
    const auto today = hostDate();
    int        bestDay = 8;
    int        bestStart = 0;
    Kind       bestKind = Kind::None;
    int        bestWday = 0;
    for (int offset = 0; offset < 8; ++offset)
    {
        const auto date = offset == 0 ? today : shiftDate(today, offset);
        for (const auto& occur : weekly(cohort, date))
        {
            if (decide(cohort, occur, false) != Call::Go)
            {
                continue;
            }
            const int end = occur.start + occur.duration;
            if (offset == 0 && today.minute >= end && end <= 24 * 60)
            {
                continue;
            }
            if (offset < bestDay || (offset == bestDay && occur.start < bestStart))
            {
                bestDay   = offset;
                bestStart = occur.start;
                bestKind  = occur.kind;
                bestWday  = date.wday;
            }
        }
    }
    if (bestKind == Kind::None || bestWday < 0 || bestWday > 6)
    {
        return "Nothing on the schedule.";
    }
    return fmt::format("{} {} {}, meet in {}", kindTitle(bestKind), kDayName[bestWday], clockWords(bestStart), meetCity(cohort));
}

auto eventAsk(const std::string& text) -> bool
{
    if (!eventScheduleOn() || text.empty())
    {
        return false;
    }
    const auto lower = lowerCase(text);
    // A join, invite or follow line goes on to those handlers. Kings are the pop-notice path.
    if (saysPhrase(lower, { "join", "invite", "inv", "party", "pt", "follow", "come", "bring", "take me", "can i", "let me", "reserve", "notify",
                            "fafnir", "nidhogg", "behemoth", "king behemoth", "adamantoise", "aspidochelone", "kings" }))
    {
        return false;
    }
    const bool asks = lower.find('?') != std::string::npos || lower.rfind("when", 0) == 0 || lower.rfind("what time", 0) == 0;
    if (saysPhrase(lower, { "schedule" }) && (asks || saysPhrase(lower, { "what", "whats", "what's" })))
    {
        return true;
    }
    const bool when = saysPhrase(lower, { "when", "next", "what time" });
    const bool noun = saysPhrase(lower, { "event", "events", "dynamis", "sky", "sea", "hunt", "hunts", "hnm" });
    if (asks && when && noun)
    {
        return true;
    }
    const bool jpWhen = text.find("いつ") != std::string::npos || text.find("次") != std::string::npos;
    const bool jpNoun = text.find("イベント") != std::string::npos || text.find("ダイナミス") != std::string::npos || text.find("スカイ") != std::string::npos ||
                        text.find("狩") != std::string::npos;
    return jpWhen && (jpNoun || noun);
}

} // namespace bots
