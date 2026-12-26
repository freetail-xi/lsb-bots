#pragma once

// S415 R27 item 4 (logging only, no switch): why a bot-led party has not pulled. No server types:
// tests/idle_party_test.cc compiles this header alone.
//
// Once a minute per party idle kIdleMs or more (no "is going for" since the party was first seen or since its last
// pull), bot_pull.cpp watchIdleParty prints
//   bots: idle party: <leader> (<n> members, <k> at camp|in zone, camp <zone|none|heading to ...>, idle <m> min): <state> - <reason>
// and once an hour a summary by state and by reason category. The facts are the pull/hold state the code already
// keeps (Pull's last wait key, the "nothing to pull" stamp, the skip flags, the head-out notes); nothing is recomputed
// except the cap level for a "nothing pullable" line.

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace bots::idleparty
{

inline constexpr std::int64_t kIdleMs    = 10 * 60 * 1000; // idle this long before a line
inline constexpr std::int64_t kLineMs    = 60 * 1000;      // at most one line per party per minute
inline constexpr std::int64_t kFreshMs   = 90 * 1000;      // a wait key / "nothing" stamp older than this is stale
inline constexpr std::int64_t kNoteMs    = 5 * 60 * 1000;  // a head-out note (no camp, no healer) this long
inline constexpr std::int64_t kSummaryMs = 60 * 60 * 1000;

enum class State
{
    Forming,   // recruiting, no camp picked yet
    Heading,   // walking out to the camp (or back to it)
    Gathering, // camp held, the party has not gathered there yet
    AtCamp,
    Arrived, // camp zone reached, camp claimed, no Pull yet
    NoCamp,  // in town (or a field) with no camp
    Subhelp, // a subjob-help farm, not a camp party
};

inline auto stateName(const State s, const bool town) -> std::string
{
    switch (s)
    {
        case State::Forming:
            return "forming (recruiting)";
        case State::Heading:
            return "heading out / walking";
        case State::Gathering:
            return "gathering at camp";
        case State::AtCamp:
            return "at camp";
        case State::Arrived:
            return "arrived, waiting for members";
        case State::NoCamp:
            return town ? "in town with no camp" : "in the field with no camp";
        case State::Subhelp:
            return "subjob help farm";
    }
    return "unknown";
}

struct Facts
{
    bool        recruiting{}; // a recruit row with no camp picked (campAvg 0, not at camp)
    bool        heading{};    // headingOut or a walk back (returnUntil)
    bool        hasCamp{};    // a Pull is held for this leader
    bool        gathering{};  // camp held, not gathered there yet (gather gate open / ready's campAtMs unset)
    bool        arrived{};    // in the camp zone, camp claimed, no Pull yet (label only, not a switch)
    bool        town{};
    int         members{};
    int         here{}; // members in the leader's zone. No Pull: the line says "in zone". A Pull says "at camp".
    std::string busy;      // the leader's own errand: "mission", "shop", "afk", "dead", ... (empty: none)
    std::string away;      // a member alive in another zone (or zoning), empty: none
    int         awayZone{}; // its zone (0: zoning)
    std::string waitKey;   // Pull's last wait key, when fresh (waitingOn / waitSay / the gather wait "gather:k/N")
    bool        nothing{}; // fresh: the puller found nothing to pull
    int         capTop{ -1 }; // the highest pull level now (only read with nothing)
    bool        shortCap{}; // the short cap refused a mob since the last pull
    bool        compCap{};  // the composition cap is in force / refused a mob
    bool        linkCap{};  // the link rule refused a mob
    std::string note;       // a fresh head-out note: "no camp to head to", "no healer / recruiting"
    std::string noLook;     // why no puller is in a Waiting look: "dead", "missing", "no Waiting look", ...
    bool        subhelp{}; // this leader is running a subjob-help farm
    bool        splitWalk{};     // PARTY_CAMP_WALK_FIX on, and the head-out has a camp to go to
    int         hopsLeft{ -1 }; // zone lines left to that camp (-1 unknown; only read with splitWalk)
};

struct Verdict
{
    State       state{};
    std::string reason;   // the line's text
    std::string category; // the summary's bucket (no names or numbers)
};

inline auto startsWith(const std::string& s, const char* prefix) -> bool
{
    return s.rfind(prefix, 0) == 0;
}

inline auto stateOf(const Facts& f) -> State
{
    if (f.subhelp)
    {
        return State::Subhelp;
    }
    if (f.hasCamp)
    {
        return f.gathering ? State::Gathering : State::AtCamp;
    }
    if (f.heading)
    {
        return State::Heading;
    }
    if (f.arrived)
    {
        return State::Arrived;
    }
    if (f.recruiting)
    {
        return State::Forming;
    }
    return State::NoCamp;
}

inline auto awayReason(const Facts& f) -> Verdict
{
    return { {}, "waiting for " + f.away + " to arrive (" + (f.awayZone != 0 ? "zone " + std::to_string(f.awayZone) : std::string("zoning")) + ")",
             "waiting for a member" };
}

inline auto nothingReason(const Facts& f) -> Verdict
{
    std::string kinds;
    const auto  add = [&](const bool on, const char* what)
    {
        if (on)
        {
            kinds += kinds.empty() ? what : std::string("/") + what;
        }
    };
    add(f.shortCap, "short");
    add(f.compCap, "comp");
    add(f.linkCap, "link");
    std::string text = "nothing pullable (";
    text += f.capTop >= 0 ? "cap lv" + std::to_string(f.capTop) : std::string("no cap level");
    text += kinds.empty() ? std::string(")") : ", " + kinds + ")";
    return { {}, text, "nothing pullable" };
}

// The concrete blocker, from the facts the code keeps. "unknown" when none applies.
inline auto classify(const Facts& f) -> Verdict
{
    const auto state = stateOf(f);
    const auto out   = [&](Verdict r)
    {
        r.state = state;
        return r;
    };
    if (!f.busy.empty())
    {
        return out({ {}, "leader busy (" + f.busy + ")", "leader busy" });
    }
    if (f.subhelp)
    {
        return out({ {}, "subjob help farm", "subjob help farm" });
    }
    if (state == State::Arrived)
    {
        return out({ {}, "arrived, waiting for members (" + std::to_string(f.here) + " here)", "arrived waiting" });
    }
    if (state == State::AtCamp || state == State::Gathering)
    {
        const auto& k = f.waitKey;
        if (startsWith(k, "toofew:"))
        {
            return out({ {}, "too few here (" + k.substr(7) + ")", "too few here" });
        }
        if (k == "rest full")
        {
            return out({ {}, "rest to full", "rest to full" });
        }
        if (startsWith(k, "away:"))
        {
            if (!f.away.empty())
            {
                return out(awayReason(f));
            }
            return out({ {}, "waiting for " + k.substr(5) + " to arrive", "waiting for a member" });
        }
        if (k == "away")
        {
            return out({ {}, "leader away from camp", "leader away from camp" });
        }
        if (startsWith(k, "gather:"))
        {
            return out({ {}, "waiting for the party (" + k.substr(7) + " at camp)", "gathering" });
        }
        if (k == "fight" || k == "busy" || k == "trouble")
        {
            return out({ {}, "fighting", "fighting" });
        }
        if (k == "nothing" || k == "none at all" || (k.empty() && f.nothing))
        {
            return out(nothingReason(f));
        }
        if (!k.empty())
        {
            return out({ {}, "ready hold " + k, "ready hold" });
        }
        if (f.nothing)
        {
            return out(nothingReason(f));
        }
        if (!f.away.empty())
        {
            return out(awayReason(f));
        }
        if (!f.noLook.empty())
        {
            return out({ {}, "no puller look (" + f.noLook + ")", "no puller look" });
        }
        return out({ {}, "unknown", "unknown" });
    }
    if (!f.note.empty())
    {
        return out({ {}, f.note, f.note });
    }
    if (!f.away.empty())
    {
        // No pull in progress: the party has no camp yet. "waiting for X to arrive" is the at-camp line.
        if (!f.hasCamp && f.splitWalk && state == State::Heading)
        {
            const auto left = f.hopsLeft < 0 ? std::string("hops unknown") : std::to_string(f.hopsLeft) + (f.hopsLeft == 1 ? " hop left" : " hops left");
            return out({ {}, "on the way, party split over zones (" + left + ")", "on the way, party split" });
        }
        if (!f.hasCamp)
        {
            return out({ {}, "no camp yet (" + stateName(state, f.town) + ")", "no camp yet" });
        }
        return out(awayReason(f));
    }
    if (state == State::Heading)
    {
        return out({ {}, "on the way to camp", "on the way to camp" });
    }
    if (state == State::Forming)
    {
        return out({ {}, "recruiting (" + std::to_string(f.members) + " members)", "recruiting" });
    }
    return out({ {}, "unknown", "unknown" });
}

// The idle line's camp field. A Pull prints its zone. No Pull and no head-out prints "none": that is the only text
// that makes the idle line say "camp none", so a heading party is not counted as a party with no target. A head-out
// that has not made a Pull yet (the walk to camp, longer than kIdleMs) prints "heading to <zone>, in it" when the
// leader's current zone is that zone, and "heading to <zone>, from <stand zone>" while still on the road.
// standZone is the leader's zone. No stored target prints "heading".
inline auto campField(const bool hasPull, const int pullZone, const bool heading, const int headZone, const int standZone) -> std::string
{
    if (hasPull)
    {
        return std::to_string(pullZone);
    }
    if (!heading)
    {
        return "none";
    }
    if (headZone <= 0)
    {
        return "heading";
    }
    if (standZone == headZone)
    {
        return "heading to " + std::to_string(headZone) + ", in it";
    }
    return "heading to " + std::to_string(headZone) + ", from " + std::to_string(standZone);
}

// IDLEPARTY item 4 (text only): "idle N min" runs from the later of first seen and the last pull, across states (41.5.77
// Fatira's 63 min were mostly recruiting and walking). The coarse phase (gathering counts as at camp) is sampled on every
// look; the line adds the minutes in the phase it is in now, reset when the phase changes. The old total is kept.
inline auto phaseOf(const Facts& f) -> State
{
    Facts coarse     = f;
    coarse.gathering = false;
    return stateOf(coarse);
}

struct PhaseClock
{
    int          phase{ -1 }; // -1: not sampled yet
    std::int64_t sinceMs{};
    std::int64_t jobKey{}; // SMALLFIX: the subhelp job this phase belongs to (its start stamp), 0 none
};

// SMALLFIX: jobKey names the leader's live subhelp job (0 none). A job that ends or a new one that starts restarts the
// clock even when the phase stays "subjob help farm" (41.5.79 Grak: back-to-back jobs showed "72 min in state").
inline auto stepPhase(const PhaseClock& c, const State phase, const std::int64_t idleSinceMs, const std::int64_t nowMs, const std::int64_t jobKey = 0)
    -> PhaseClock
{
    const int p = static_cast<int>(phase);
    if (c.phase != p || c.jobKey != jobKey)
    {
        return { p, nowMs, jobKey };
    }
    return { p, std::max(c.sinceMs, idleSinceMs), jobKey };
}

inline auto phaseMinutes(const PhaseClock& c, const std::int64_t nowMs) -> std::int64_t
{
    return c.phase >= 0 && nowMs > c.sinceMs ? (nowMs - c.sinceMs) / 60'000 : 0;
}

// Idle since: the later of first seen and the last pull. A line is due when idle kIdleMs+ and the last line is a minute old.
inline auto lineDue(const std::int64_t idleSince, const std::int64_t lastLine, const std::int64_t now) -> bool
{
    return now - idleSince >= kIdleMs && (lastLine == 0 || now - lastLine >= kLineMs);
}

// PARTY_CAMP_WALK_FIX: the time one idle line stands for in the hourly census: since this leader's last line, or one line's
// minute for the first line and after a gap (the party pulled, or was not looked at).
inline auto censusMs(const std::int64_t lastLine, const std::int64_t now) -> std::int64_t
{
    const auto gap = now - lastLine;
    return lastLine == 0 || gap < 0 || gap > 2 * kLineMs ? kLineMs : gap;
}

inline auto wholeMinutes(const std::map<std::string, std::int64_t>& ms) -> std::map<std::string, int>
{
    std::map<std::string, int> out;
    for (const auto& [key, n] : ms)
    {
        out[key] = static_cast<int>((n + 30'000) / 60'000);
    }
    return out;
}

// "a 2, b 1" from a count map, largest first (ties by name).
inline auto countsText(const std::map<std::string, int>& counts) -> std::string
{
    std::multimap<int, std::string, std::greater<>> byCount;
    for (const auto& [k, n] : counts)
    {
        byCount.emplace(n, k);
    }
    std::string text;
    for (const auto& [n, k] : byCount)
    {
        text += (text.empty() ? "" : ", ") + k + " " + std::to_string(n);
    }
    return text.empty() ? std::string("none") : text;
}

// ---- S415 R32 (PARTY_LOCAL_FIRST): a leader's shop trip ----
// A member's trip ends when it joins a party ("stops shopping: joined a party"); a leader kept its own, and its party sat
// "at camp - leader busy (shop)". A bot that leads (a recruit row, or a party of two or more it leads) drops its shop trip
// ("stops shopping: leads a party") when the trip began before the lead (its recruit row), or the party holds a camp, is
// heading out or walking back, or the trip's vendor is in another zone. A trip begun while recruiting in the same town
// (a weapon buy beside the party) may finish. The same rule refuses a new trip while leading.
struct LeadShopFacts
{
    bool on{};          // PARTY_LOCAL_FIRST
    bool leads{};       // a recruit row, or leader of a party of 2+
    bool tripBefore{};  // the trip began before the recruit row
    bool campOrOut{};   // the party holds a camp (recruit campAvg / atCamp), heads out, or walks back
    bool otherZone{};   // the vendor is not in the leader's zone
    bool errand{};      // S415 R33: the first-spell party errand (a healer's first Cure): never dropped or refused
};

inline auto leadDropsShop(const LeadShopFacts& f) -> bool
{
    return f.on && f.leads && !f.errand && (f.tripBefore || f.campOrOut || f.otherZone);
}

} // namespace bots::idleparty
