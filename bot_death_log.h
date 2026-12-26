#pragma once

// DEATH_LOG (default false). One line per bot death, two facts more on each wipe line, and an hourly count. The Dec 22
// study could place only 32% of 420 deaths: the log named a killer or an activity for wipes and farms alone.
// Work only at a death: nothing is kept per tick, so the hour's line is written by the first death after the hour is up.
// No server types: tests/deathlog_test.cc compiles this header alone.

#include <algorithm>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bots::deathlog
{

// What the bot was doing, read before the death ends its activity.
struct DoingFacts
{
    bool        partied{};
    bool        errand{};    // a mission, hourglass or bag trip
    bool        atCamp{};    // the party has a camp in this zone and the bot was not walking to one
    bool        heading{};   // walking to a camp
    bool        farmParty{}; // an endgame farm party
    bool        farm{};      // the solo farm activity
    bool        farmZone{};  // in the farm's own zone
    bool        fighting{};  // a solo fight was on
    const char* other{ "idle" }; // the activity's own name
};

inline auto doing(const DoingFacts& f) -> std::string
{
    if (f.errand)
    {
        return "mission";
    }
    if (f.partied)
    {
        return f.farmParty ? "farm party" : f.atCamp ? "party camp" : f.heading ? "party walk" : "party other";
    }
    if (f.farm)
    {
        return f.farmZone ? "farm" : "farm walk";
    }
    const std::string name = f.other;
    return name == "idle" && f.fighting ? "solo" : name;
}

// The monster a killer nobody pulled linked from. The server keeps no record of it: this is an engaged monster that would
// call the killer and stands within its link range as the bot dies (bot_pull.cpp deathScene).
enum class PulledBy : std::uint8_t
{
    Party,
    Other,
    Nobody,
};

struct LinkFrom
{
    std::string name;
    int         level{};
    PulledBy    by{ PulledBy::Nobody };
};

struct Death
{
    std::string          bot;
    int                  level{};
    std::string          zone;
    float                x{};
    float                y{};
    float                z{};
    std::string          doing;
    std::string          leader; // empty: no party
    int                  avg{};
    int                  size{};
    std::optional<float> campYalms;
    std::string          killer; // empty: unknown
    int                  killerLevel{};
    bool                 guess{}; // no killing blow on record: the mob the bot was fighting
    std::optional<bool>  pulled;  // nullopt: no camp pull to judge by
    std::optional<LinkFrom> link; // asked when it was not pulled; empty: unknown
    int                  mobs{};  // monsters on the party (or the solo bot), the killer included
};

inline auto linkText(const std::optional<LinkFrom>& link) -> std::string
{
    if (!link)
    {
        return ", link unknown";
    }
    const char* by = link->by == PulledBy::Party ? "this party's pull" : link->by == PulledBy::Other ? "another party's pull" : "nobody's pull";
    return ", probably linked from " + link->name + " lv" + std::to_string(link->level) + " (" + by + ")";
}

inline auto whole(const float v) -> std::string
{
    return std::to_string(static_cast<int>(v < 0.0f ? v - 0.5f : v + 0.5f));
}

inline auto line(const Death& d) -> std::string
{
    std::string out = "bots: death: " + d.bot + " lv" + std::to_string(d.level) + " in " + d.zone + " at " + whole(d.x) + "," + whole(d.y) + "," + whole(d.z) +
                      ", doing " + d.doing;
    out += d.leader.empty() ? std::string(", no party")
                            : ", party of " + d.leader + " (" + std::to_string(d.size) + ", avg " + std::to_string(d.avg) + ")";
    out += d.campYalms ? ", " + whole(*d.campYalms) + " yalms from camp" : std::string(", no camp here");
    if (d.killer.empty())
    {
        out += ", killer unknown";
    }
    else
    {
        out += std::string(d.guess ? ", was fighting " : ", killed by ") + d.killer + " lv" + std::to_string(d.killerLevel);
        out += !d.pulled ? std::string() : *d.pulled ? std::string(" (pulled)") : " (not pulled)" + linkText(d.link);
    }
    return out + ", monsters on it " + std::to_string(d.mobs);
}

// The wipe line's tail. where: "spot 132579", "cell ..." or empty (no camp). hot / capped: nullopt when that switch is off.
inline auto wipeTail(const std::string& where, const std::optional<bool> hot, const std::string& family, const std::optional<bool> capped) -> std::string
{
    const auto say = [](const std::optional<bool> v) { return std::string(!v ? "n/a" : *v ? "yes" : "no"); };
    return "; " + (where.empty() ? std::string("no camp spot") : where) + ", hot " + say(hot) + ", killer family " + (family.empty() ? "unknown" : family) +
           ", capped " + say(capped);
}

// ---- Sleep: who could have slept the extra monster, and what came of it ----
// Sleeps are noted as they are cast (a few a minute on the whole server); the rest is read at a death. Everything of a
// party is dropped kFightMs after it happened.
inline constexpr std::int64_t kFightMs = 15LL * 60 * 1000; // the spread wipe's window
inline constexpr std::int64_t kLandMs  = 90LL * 1000;      // a monster seen asleep this long after a cast: the cast landed

struct SleepTry
{
    std::uint32_t party{}; // the leader's id
    std::uint32_t mob{};
    std::int64_t  at{};
    bool          landed{};
};

struct MobSeen
{
    std::uint32_t id{};
    bool          worm{};
};

// The monsters on a party when one of its members died, two or more of them.
struct Crowd
{
    std::uint32_t        party{};
    std::int64_t         at{};
    std::vector<MobSeen> extra; // all but the one the puller was sent for (none known: all but the first)
};

struct FightBook
{
    std::vector<SleepTry>                                         tries;
    std::vector<Crowd>                                            crowds;
    std::map<std::uint32_t, std::pair<std::int64_t, int>>         diedMp; // bot -> when, MP% (a home point refills it)
    int                                                           hourTries{};
    int                                                           hourLanded{};
};

inline void prune(FightBook& b, const std::int64_t now)
{
    std::erase_if(b.tries, [&](const SleepTry& t) { return now - t.at > kFightMs; });
    std::erase_if(b.crowds, [&](const Crowd& c) { return now - c.at > kFightMs; });
    std::erase_if(b.diedMp, [&](const auto& row) { return now - row.second.first > kFightMs; });
}

inline void noteSleepTry(FightBook& b, const std::uint32_t party, const std::uint32_t mob, const std::int64_t now)
{
    prune(b, now);
    b.tries.push_back(SleepTry{ party, mob, now });
    ++b.hourTries;
}

// The monster was seen asleep: the newest cast on it landed. Earlier ones on it did not.
inline void noteAsleep(FightBook& b, const std::uint32_t mob, const std::int64_t now)
{
    for (auto it = b.tries.rbegin(); it != b.tries.rend(); ++it)
    {
        if (it->mob == mob)
        {
            if (!it->landed && now - it->at <= kLandMs)
            {
                it->landed = true;
                ++b.hourLanded;
            }
            return;
        }
    }
}

// At a death. onIt: the monsters on the party. sentFor: the one the puller last went for (0: none).
inline void noteFight(FightBook& b, const std::uint32_t party, const std::int64_t now, const std::uint32_t bot, const int mpp, std::vector<MobSeen> onIt,
                      const std::uint32_t sentFor)
{
    prune(b, now);
    b.diedMp[bot] = { now, mpp };
    if (party == 0 || onIt.size() < 2)
    {
        return;
    }
    const auto main = std::ranges::find(onIt, sentFor, &MobSeen::id);
    onIt.erase(main != onIt.end() ? main : onIt.begin());
    b.crowds.push_back(Crowd{ party, now, std::move(onIt) });
}

struct Sleeper
{
    std::string name;
    std::string job; // "RDM26", or "WHM30/BLM15"
    int         mpp{};
    bool        scroll{ true }; // false: old enough for a sleep, and has not learned one
    int         skill{};        // enfeebling magic, or singing for a bard
    int         cap{};
};

struct SleepFacts
{
    std::vector<Sleeper> sleepers;
    int                  tries{};
    int                  landed{};
    int                  extra{};
    int                  worms{};
};

// The party's tries and extra monsters over the last windowMs (sleepers: filled by the caller).
inline auto sleepFacts(const FightBook& b, const std::uint32_t party, const std::int64_t now, const std::int64_t windowMs) -> SleepFacts
{
    SleepFacts out;
    for (const auto& t : b.tries)
    {
        if (t.party == party && now - t.at <= windowMs)
        {
            ++out.tries;
            out.landed += t.landed ? 1 : 0;
        }
    }
    std::set<std::uint32_t> seen;
    for (const auto& c : b.crowds)
    {
        if (c.party != party || now - c.at > windowMs)
        {
            continue;
        }
        for (const auto& mob : c.extra)
        {
            if (seen.insert(mob.id).second)
            {
                ++out.extra;
                out.worms += mob.worm ? 1 : 0;
            }
        }
    }
    return out;
}

// A bot's MP at its death in this fight, else its MP now.
inline auto mpAt(const FightBook& b, const std::uint32_t bot, const std::int64_t now, const int mppNow) -> int
{
    const auto it = b.diedMp.find(bot);
    return it != b.diedMp.end() && now - it->second.first <= kFightMs ? it->second.second : mppNow;
}

inline auto sleepText(const SleepFacts& f) -> std::string
{
    std::string who;
    for (const auto& s : f.sleepers)
    {
        who += (who.empty() ? "" : ", ") + s.name + " " + s.job + " MP " + std::to_string(s.mpp) + "% " +
               (s.scroll ? "skill " + std::to_string(s.skill) + "/" + std::to_string(s.cap) : std::string("no scroll"));
    }
    return "; could sleep: " + (who.empty() ? std::string("nobody") : who) + "; sleeps cast " + std::to_string(f.tries) + ", landed " +
           std::to_string(f.landed) + "; extra monsters " + std::to_string(f.extra) + ", worms " + std::to_string(f.worms);
}

inline auto fights() -> FightBook&
{
    static FightBook b;
    return b;
}

// ---- The hour ----
inline constexpr std::int64_t kHourMs = 60LL * 60 * 1000;
inline constexpr std::size_t  kTop    = 5;

struct Census
{
    std::int64_t               startMs{};
    bool                       started{};
    int                        total{};
    std::map<std::string, int> byDoing;
    std::map<std::string, int> byKiller; // "<killer> in <zone>"
    int                        wipes{};
    int                        wipesCrowd{};   // with an extra monster
    int                        wipesSleeper{}; // of those, with a member who could sleep it
    int                        wipesTried{};   // of those, with a sleep cast
    int                        wipesLanded{};  // of those, with one landed
    int                        extra{};
    int                        worms{};
};

// The most frequent first; equal counts by name.
inline auto ranked(const std::map<std::string, int>& counts, const std::size_t most) -> std::string
{
    std::vector<std::pair<std::string, int>> rows(counts.begin(), counts.end());
    std::ranges::stable_sort(rows, [](const auto& a, const auto& b) { return a.second > b.second; });
    std::string out;
    for (std::size_t i = 0; i < rows.size() && i < most; ++i)
    {
        out += (out.empty() ? "" : ", ") + rows[i].first + " " + std::to_string(rows[i].second);
    }
    return out.empty() ? std::string("none") : out;
}

inline auto text(const Census& c, const std::int64_t now) -> std::string
{
    return "bots: death hour: " + std::to_string(c.total) + " deaths in " + std::to_string((now - c.startMs) / 60'000) + " min; doing " +
           ranked(c.byDoing, c.byDoing.size()) + "; top killers " + ranked(c.byKiller, kTop) + "; wipes " + std::to_string(c.wipes) + ", with extra monsters " +
           std::to_string(c.wipesCrowd) + " (" + std::to_string(c.extra) + ", worms " + std::to_string(c.worms) + "), of those a sleeper there " +
           std::to_string(c.wipesSleeper) + ", sleep cast " + std::to_string(c.wipesTried) + ", landed " + std::to_string(c.wipesLanded);
}

// Every sleep cast on an extra monster this hour, wipe or not: the usual rate to hold the wipes against.
inline auto sleepRate(const FightBook& b) -> std::string
{
    return "; all sleeps cast " + std::to_string(b.hourTries) + ", landed " + std::to_string(b.hourLanded);
}

inline void noteWipe(Census& c, const SleepFacts& f)
{
    ++c.wipes;
    c.extra += f.extra;
    c.worms += f.worms;
    if (f.extra == 0)
    {
        return;
    }
    ++c.wipesCrowd;
    c.wipesSleeper += std::ranges::any_of(f.sleepers, &Sleeper::scroll) ? 1 : 0;
    c.wipesTried += f.tries > 0 ? 1 : 0;
    c.wipesLanded += f.landed > 0 ? 1 : 0;
}

// Counts one death. Returns the finished hour's line when this death is the first one after it; that death opens the next.
// firstMs: when counting began (the process start), so the first hour is not counted from the first death.
inline auto note(Census& c, const Death& d, const std::int64_t now, const std::int64_t firstMs) -> std::optional<std::string>
{
    std::optional<std::string> out;
    if (!c.started)
    {
        c.started = true;
        c.startMs = std::min(firstMs, now);
    }
    else if (now - c.startMs >= kHourMs)
    {
        out       = text(c, now);
        c         = {};
        c.started = true;
        c.startMs = now;
    }
    ++c.total;
    ++c.byDoing[d.doing];
    ++c.byKiller[(d.killer.empty() ? "unknown" : d.killer) + " in " + d.zone];
    return out;
}

inline auto census() -> Census&
{
    static Census c;
    return c;
}

} // namespace bots::deathlog
