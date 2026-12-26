//
// LVL18 round 3. Level 18 is in two meet bands; partyMeetFor keeps Lower Jeuno.
// On the meet walk an unpartied bot may hunt, but not Tough, not above its own
// level, and not again in a zone that just killed it on that hunt.
// tests/lvl18_test.cc compiles this header on its own.
//

#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace bots
{

// The level that sits in both the Selbina band (10-18) and the Lower Jeuno band (18-31).
inline constexpr int kLvl18Level = 18;

// kLvl18BarHp matches kHuntHPP. bot_ai.cpp static_asserts that. The road pick uses
// kLvl18WeakHp (70). kLvl18BarMp is the 50% line for a job that has an MP pool.
// The road hunt uses the 70 line in the kneel, the pick, and the rest drop. The 80
// line is the ordinary hunt. Using it on the road left 70-79% neither resting nor hunting.
inline constexpr int kLvl18BarHp  = 80;
inline constexpr int kLvl18WeakHp = 70;
inline constexpr int kLvl18BarMp  = 50;
// Round 4 (41.5.53 +1 h: 34 Carpenters deaths/h): a road hunter picks a new fight only near full HP. Bots rested to 71%
// after an 11% fight and chained into an Even Match Poison Funguar. The rest drop and kneel use the same bar.
inline constexpr int kLvl18RoadPickHp = 90;

// How long one road-hunt death keeps that zone off that bot's meet route.
inline constexpr std::int64_t kLvl18DeathSec = 60 * 60;

// Two cooled zones must both stay closed. One row per bot let them take turns.
inline constexpr std::size_t kLvl18ZonesPerBot = 4;

// Expired rows are dropped when a death is remembered. This caps what is left.
inline constexpr std::size_t kLvl18DeathBookCap = 256;

// True when this bot should hunt on the meet walk instead of letting the walk own the tick.
// partyHere: a recruit row or a pull already in this zone. field: outdoors or a dungeon.
// stepping: a hop list is in hand (a ship stand is not). huntOn: bots.HUNT, the same switch the solo hunt uses.
// A party, a city, no hops, HUNT off, or a party already here keeps the walk.
inline auto lvl18RoadHunt(const bool fixOn, const bool inParty, const bool partyHere, const int level, const bool field, const bool stepping,
                          const bool huntOn) -> bool
{
    return fixOn && !inParty && !partyHere && level == kLvl18Level && field && stepping && huntOn;
}

// What an unpartied level-18 bot does on that walk. Engaged is never Rest and never Hunt:
// the caller yields the tick so the fight runs, and does not walk.
enum class Lvl18Road : std::uint8_t
{
    Walk = 0,
    Hunt,
    Rest,
};

// hasPool: max MP is above 0. HP is 70 either way. MP is a bar only with a pool.
struct Lvl18Bars
{
    int  hp{};
    int  mp{};
    bool mpIgnored{};
};

inline auto lvl18Bars(const bool hasPool) -> Lvl18Bars
{
    Lvl18Bars bars;
    bars.hp        = kLvl18RoadPickHp;
    bars.mp        = kLvl18BarMp;
    bars.mpIgnored = !hasPool;
    return bars;
}

// Under the hunt bar, kneel. Over it, hunt. Otherwise the meet walk continues.
inline auto lvl18OnRoad(const bool mayHunt, const bool engaged, const int hp, const int mp, const Lvl18Bars& bars) -> Lvl18Road
{
    if (!mayHunt || engaged)
    {
        return Lvl18Road::Walk;
    }
    if (hp < bars.hp || (!bars.mpIgnored && mp < bars.mp))
    {
        return Lvl18Road::Rest;
    }
    return Lvl18Road::Hunt;
}

// The road pick and the road rest-drop. Same line as lvl18OnRoad's Hunt, so 70-79% hunts.
inline auto lvl18RoadBarReady(const int hp, const int mp, const bool hasPool) -> bool
{
    return lvl18OnRoad(true, false, hp, mp, lvl18Bars(hasPool)) == Lvl18Road::Hunt;
}

// True when a party-meet search must not enter zone. The goal stays open. Switch off,
// a different zone, or a cooldown that has ended: the old road.
inline auto lvl18SkipZone(const bool fixOn, const std::uint16_t cooled, const std::int64_t untilSec, const std::uint16_t zone, const std::uint16_t goal,
                          const std::int64_t nowSec) -> bool
{
    if (!fixOn || cooled == 0 || zone == 0 || zone == goal || nowSec >= untilSec)
    {
        return false;
    }
    return zone == cooled;
}

// An exit, a warp, or a stable into a cooled zone. Party walks only, and only an unpartied level 18.
inline auto lvl18SkipRoad(const bool fixOn, const bool inParty, const int level, const bool partyWalk, const bool blocked) -> bool
{
    return fixOn && partyWalk && !inParty && level == kLvl18Level && blocked;
}

// A road hunt does not use the crowd pick.
inline auto lvl18SkipCrowd(const int toughFloor) -> bool
{
    return toughFloor >= 0;
}

// onPartyMeet yielded and the focus was dropped later in the tick. Do not start an uncapped
// hunt, an activity, or gather/fish/craft. A trip still owns the bot: partyMeet stays set on purpose.
inline auto lvl18HoldMeetTick(const bool fixOn, const bool inParty, const int level, const bool hasMeet, const bool onTrip) -> bool
{
    return fixOn && !inParty && level == kLvl18Level && hasMeet && !onTrip;
}

// A death cools a zone only while the road hunt is actually in hand. The caller sets markedHere
// from the zone the meet walk stored. A trip, a help call, an order, a ship stand, or HUNT off does not.
struct Lvl18DeathFacts
{
    bool fixOn{};
    bool markedHere{};
    bool inParty{};
    int  level{};
    bool field{};
    bool huntOn{};
    bool stepping{};
    bool shipHeld{};
    bool partyHere{};
    bool onTrip{};
    bool helping{};
    bool ordered{};
    bool meetSet{};
};

inline auto lvl18RecordDeath(const Lvl18DeathFacts& f) -> bool
{
    if (!f.fixOn || !f.markedHere || f.inParty || f.level != kLvl18Level)
    {
        return false;
    }
    if (!f.field || !f.meetSet || !f.huntOn || !f.stepping || f.shipHeld || f.partyHere || f.onTrip || f.helping || f.ordered)
    {
        return false;
    }
    return true;
}

// No walking route left while a zone is cooling: park until that cooldown ends. Do not travel().
enum class Lvl18MeetMiss : std::uint8_t
{
    AsBefore = 0,
    Park,
};

inline auto lvl18MeetOnFail(const bool fixOn, const bool unpartied18, const bool cooling) -> Lvl18MeetMiss
{
    if (fixOn && unpartied18 && cooling)
    {
        return Lvl18MeetMiss::Park;
    }
    return Lvl18MeetMiss::AsBefore;
}

// Whole minutes left, rounded up, at least one. The wait log's "<n> min".
inline auto lvl18WaitMinutes(const std::int64_t until, const std::int64_t nowSec) -> int
{
    std::int64_t left = 0;
    if (until > nowSec)
    {
        left = until - nowSec;
    }
    const auto mins = (left + 59) / 60;
    if (mins < 1)
    {
        return 1;
    }
    return static_cast<int>(mins);
}

// The soonest cooled zone still on this bot. zone 0 is none.
struct Lvl18Cool
{
    std::uint16_t zone{};
    std::int64_t  until{};
};

// Up to four zones per bot, each with its own hour. Looked up for that bot only.
class Lvl18DeathBook
{
public:
    void remember(const std::uint32_t charId, const std::uint16_t zone, const std::int64_t nowSec)
    {
        if (charId == 0 || zone == 0)
        {
            return;
        }
        pruneExpired(nowSec);
        auto& zones = rows_[charId];
        const auto until = nowSec + kLvl18DeathSec;
        const auto it    = std::find_if(zones.begin(), zones.end(), [&](const ZoneRow& row) { return row.zone == zone; });
        if (it != zones.end())
        {
            it->until = until;
            it->told  = false;
        }
        else
        {
            if (zones.size() >= kLvl18ZonesPerBot)
            {
                const auto oldest = std::min_element(zones.begin(), zones.end(), [](const ZoneRow& a, const ZoneRow& b) { return a.until < b.until; });
                zones.erase(oldest);
            }
            zones.push_back(ZoneRow{ zone, until, false });
        }
        trim(charId, zone);
    }

    auto blocks(const std::uint32_t charId, const std::uint16_t zone, const std::uint16_t goal, const std::int64_t nowSec) -> bool
    {
        const auto it = rows_.find(charId);
        if (it == rows_.end())
        {
            return false;
        }
        dropExpired(it->second, nowSec);
        if (it->second.empty())
        {
            rows_.erase(it);
            return false;
        }
        for (const auto& row : it->second)
        {
            if (lvl18SkipZone(true, row.zone, row.until, zone, goal, nowSec))
            {
                return true;
            }
        }
        return false;
    }

    // The first time this zone is named in a route log. Later edges into it stay quiet.
    auto takeTell(const std::uint32_t charId, const std::uint16_t zone) -> bool
    {
        const auto it = rows_.find(charId);
        if (it == rows_.end())
        {
            return false;
        }
        for (auto& row : it->second)
        {
            if (row.zone != zone || row.told)
            {
                continue;
            }
            row.told = true;
            return true;
        }
        return false;
    }

    auto earliest(const std::uint32_t charId, const std::int64_t nowSec) -> std::optional<Lvl18Cool>
    {
        const auto it = rows_.find(charId);
        if (it == rows_.end())
        {
            return std::nullopt;
        }
        dropExpired(it->second, nowSec);
        if (it->second.empty())
        {
            rows_.erase(it);
            return std::nullopt;
        }
        const auto best = std::min_element(it->second.begin(), it->second.end(), [](const ZoneRow& a, const ZoneRow& b) { return a.until < b.until; });
        return Lvl18Cool{ best->zone, best->until };
    }

    void forget(const std::uint32_t charId)
    {
        rows_.erase(charId);
    }

    auto count(const std::uint32_t charId) const -> std::size_t
    {
        const auto it = rows_.find(charId);
        if (it == rows_.end())
        {
            return 0;
        }
        return it->second.size();
    }

    auto zones() const -> std::size_t
    {
        std::size_t n = 0;
        for (const auto& entry : rows_)
        {
            n += entry.second.size();
        }
        return n;
    }

private:
    struct ZoneRow
    {
        std::uint16_t zone{};
        std::int64_t  until{};
        bool          told{};
    };

    static void dropExpired(std::vector<ZoneRow>& zones, const std::int64_t nowSec)
    {
        std::erase_if(zones, [&](const ZoneRow& row) { return nowSec >= row.until; });
    }

    void pruneExpired(const std::int64_t nowSec)
    {
        for (auto it = rows_.begin(); it != rows_.end();)
        {
            dropExpired(it->second, nowSec);
            if (it->second.empty())
            {
                it = rows_.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    void trim(const std::uint32_t keepId, const std::uint16_t keepZone)
    {
        while (zones() > kLvl18DeathBookCap)
        {
            const bool spareKeep = zones() > 1;
            std::uint32_t victimId = 0;
            std::size_t   victimAt = 0;
            bool          found    = false;
            std::int64_t  bestUntil = 0;
            std::uint32_t bestId    = 0;
            for (const auto& entry : rows_)
            {
                for (std::size_t i = 0; i < entry.second.size(); ++i)
                {
                    const auto& row  = entry.second[i];
                    const bool  keep = spareKeep && entry.first == keepId && row.zone == keepZone;
                    if (keep)
                    {
                        continue;
                    }
                    if (!found || row.until < bestUntil || (row.until == bestUntil && entry.first < bestId))
                    {
                        found     = true;
                        bestUntil = row.until;
                        bestId    = entry.first;
                        victimId  = entry.first;
                        victimAt  = i;
                    }
                }
            }
            if (!found)
            {
                return;
            }
            const auto it = rows_.find(victimId);
            if (it == rows_.end() || victimAt >= it->second.size())
            {
                return;
            }
            it->second.erase(it->second.begin() + static_cast<std::ptrdiff_t>(victimAt));
            if (it->second.empty())
            {
                rows_.erase(it);
            }
        }
    }

    std::unordered_map<std::uint32_t, std::vector<ZoneRow>> rows_;
};

inline auto lvl18DeathBook() -> Lvl18DeathBook&
{
    static Lvl18DeathBook book;
    return book;
}

} // namespace bots
