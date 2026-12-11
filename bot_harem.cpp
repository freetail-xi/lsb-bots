//
// Vanadiel's Harem. Cohort 4 hunts the NM table. Before a party leaves, the leader
// tells eligible real players and waits two minutes. A yes, or a join request, is
// invited. Silence or a no: the bots hunt. A mob a real player already claimed is
// left alone. Kings are scheduled from the era module; item-pop kings are skipped.
//

#include "bots.h"

#include "bot_harem_data.h"

#include "common/earth_time.h"
#include "common/logging.h"
#include "common/timer.h"
#include "common/utils.h"
#include "common/vana_time.h"

#include "map/ai/ai_container.h"
#include "map/spawn_handler.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/party.h"
#include "map/utils/serverutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <string>
#include <unordered_map>
#include <unordered_set>

namespace bots
{

namespace
{

constexpr auto kAskWait    = std::chrono::minutes(2);
constexpr auto kSoon       = std::chrono::seconds(30 * 60);
constexpr auto kHuntMargin = std::chrono::minutes(15); // after the due window, still at the spot with no NM
constexpr auto kRoomWait   = std::chrono::seconds(10); // kick is in flight; the invite waits for five members
constexpr auto kEraProbe   = std::chrono::minutes(1);  // zones not on this map: don't compile the probe every tick
constexpr int  kEraGiveUp  = 5;                        // then log the skip and stop
constexpr int  kLevelCap   = 75;

struct Ask
{
    uint32            charId{};
    std::string       name;
    int               answer{}; // 0 waiting, 1 yes, 2 no
    bool              queued{};
};

struct Hunt
{
    uint16            index{ 0xFFFF };
    position_t        spot{};
    bool              going{};
    bool              logged{}; // the hunt line was printed; the walk itself repeats every tick
    bool              allied{};
    bool              camp{}; // HNM_CAMP: one party, no alliance, and they leave if a player is waiting
    bool              sawNm{};
    uint32            focusId{};
    timer::time_point goAt{};
    timer::time_point deadline{}; // window plus margin; release if the NM was never seen
    std::string       roomName;   // kick sent for this player; invite waits
    timer::time_point roomSince{};
    std::vector<Ask>  asks;
};

std::map<uint32, Hunt>             hunts;

// char id -> asks that are not a no. Folded name -> first leader still waiting on that ask.
bool                                    askShapeDirty = true;
std::unordered_map<uint32, int>         expectOpen;
std::unordered_map<std::string, uint32> pendingLeader;

void noteAsks()
{
    askShapeDirty = true;
}
std::map<std::string, uint32>      held;     // nm name -> leader
std::map<std::string, timer::time_point> resting;
std::map<std::string, uint32>      windowGen;
std::set<std::string>              told;
std::set<std::string>              nmWasLive; // named mobs alive last tick, so any death advances the window
bool                               eraRead{};
bool                               eraOn{};
bool                               kingLogged{};
timer::time_point                  eraProbeAt{};
int                                eraTries{};

auto fold(std::string text) -> std::string
{
    for (auto& c : text)
    {
        if (c == '_')
        {
            c = ' ';
        }
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

void ensureAsks()
{
    if (!askShapeDirty)
    {
        return;
    }
    expectOpen.clear();
    pendingLeader.clear();
    for (const auto& [leader, hunt] : hunts)
    {
        for (const auto& ask : hunt.asks)
        {
            if (ask.answer != 2)
            {
                ++expectOpen[ask.charId];
            }
            if (ask.answer == 0)
            {
                pendingLeader.emplace(fold(ask.name), leader);
            }
        }
    }
    askShapeDirty = false;
}

auto apart(const position_t& a, const position_t& b) -> float
{
    const auto dx = a.x - b.x;
    const auto dz = a.z - b.z;
    return std::sqrt(dx * dx + dz * dz);
}

auto spotReal(const position_t& pos) -> bool
{
    return pos.x != 0.0f || pos.z != 0.0f;
}

auto hoursOpen(const harem::Nm& nm) -> bool
{
    if (nm.hourStart == 255)
    {
        return true;
    }
    const auto hour = static_cast<uint8>(vanadiel_time::get_hour());
    if (nm.hourStart < nm.hourEnd)
    {
        return hour >= nm.hourStart && hour < nm.hourEnd;
    }
    return hour >= nm.hourStart || hour < nm.hourEnd;
}

auto ours(const CCharEntity* PChar, const uint32 id) -> bool
{
    if (PChar == nullptr || id == 0)
    {
        return false;
    }
    if (PChar->id == id)
    {
        return true;
    }
    const auto* party = PChar->PParty;
    if (party == nullptr)
    {
        return false;
    }
    if (std::ranges::any_of(party->members, [&](const CBattleEntity* member) { return member != nullptr && member->id == id; }))
    {
        return true;
    }
    if (party->m_PAlliance == nullptr)
    {
        return false;
    }
    for (const auto* other : party->m_PAlliance->partyList)
    {
        if (other == nullptr)
        {
            continue;
        }
        if (std::ranges::any_of(other->members, [&](const CBattleEntity* member) { return member != nullptr && member->id == id; }))
        {
            return true;
        }
    }
    return false;
}

auto foreignClaim(const CCharEntity* PChar, const CMobEntity* mob) -> bool
{
    if (mob == nullptr || !mob->m_OwnerID.isSet())
    {
        return false;
    }
    const auto id = mob->m_OwnerID.UniqueNo;
    return id != 0 && !ours(PChar, id) && !isPoolChar(id);
}

auto live(const CMobEntity* mob) -> bool
{
    return mob != nullptr && mob->isAlive() && mob->PAI != nullptr && mob->PAI->IsSpawned();
}

struct Sight
{
    position_t spot{};
    uint32     liveId{};
    bool       nm{};
    bool       claimed{};
    bool       placed{};
};

auto namesOf(const harem::Nm& nm) -> std::vector<std::string>
{
    std::vector<std::string> names;
    names.push_back(fold(nm.name));
    std::string holder;
    const auto push = [&]()
    {
        const auto at  = holder.find_first_not_of(' ');
        const auto end = holder.find_last_not_of(' ');
        if (at != std::string::npos && end != std::string::npos)
        {
            names.push_back(fold(holder.substr(at, end - at + 1)));
        }
        holder.clear();
    };
    for (const char c : std::string(nm.placeholders))
    {
        if (c == ',')
        {
            push();
        }
        else
        {
            holder.push_back(c);
        }
    }
    push();
    return names;
}

// Underscore and case don't count. Defined here so a sight can use it; noteDeaths uses the same compare.
auto foldedEqual(const std::string& mobName, const std::string& folded) -> bool
{
    if (mobName.size() != folded.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < mobName.size(); ++i)
    {
        auto c = static_cast<unsigned char>(mobName[i]);
        if (c == '_')
        {
            c = ' ';
        }
        if (std::tolower(c) != static_cast<unsigned char>(folded[i]))
        {
            return false;
        }
    }
    return true;
}

// Live sight. A hunt reads this every tick. pickIndex uses sightCached.
// The internal name is the script (often the template key). The packet name is what the table lists
// when the two differ. A region spawn sits at 0,0 until it is up; a live placeholder still has a spot.
auto sightOf(CCharEntity* PChar, const harem::Nm& nm) -> Sight
{
    Sight sight;
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone));
    if (zone == nullptr)
    {
        return sight;
    }
    const auto names = namesOf(nm);
    const auto nmName = names.empty() ? std::string{} : names.front();
    snapshotMobs(zone, [&](CMobEntity* mob)
                     {
                         if (mob == nullptr)
                         {
                             return;
                         }
                         const auto listed = [&](const std::string& mobName)
                         {
                             for (const auto& want : names)
                             {
                                 if (foldedEqual(mobName, want))
                                 {
                                     return true;
                                 }
                             }
                             return false;
                         };
                         const auto& internal = mob->getName();
                         const auto& shown    = mob->getPacketName();
                         if (!listed(internal) && (shown.empty() || shown == internal || !listed(shown)))
                         {
                             return;
                         }
                         // A shared template keeps the placeholder's internal name. The packet name is the NM.
                         const bool isNm = foldedEqual(internal, nmName) || (!shown.empty() && foldedEqual(shown, nmName));
                         const auto pos  = spotReal(mob->m_SpawnPoint) ? mob->m_SpawnPoint : mob->loc.p;
                         if (!sight.placed && spotReal(pos))
                         {
                             sight.spot   = pos;
                             sight.placed = true;
                         }
                         if (isNm && spotReal(pos))
                         {
                             sight.spot   = pos;
                             sight.placed = true;
                         }
                         if (!live(mob))
                         {
                             return;
                         }
                         if (isNm)
                         {
                             sight.nm     = true;
                             sight.liveId = mob->id;
                             if (foreignClaim(PChar, mob))
                             {
                                 sight.claimed = true;
                             }
                         }
                         else if (sight.liveId == 0 && !foreignClaim(PChar, mob))
                         {
                             sight.liveId = mob->id;
                         }
                     });
    return sight;
}

// Claim depends on whose party is looking. Two leaders do not share one answer.
// Only a pick uses this. A hunt has to see a kill, a pop, or a claim on the same tick.
auto sightCached(CCharEntity* PChar, const harem::Nm& nm) -> Sight
{
    const auto now = timer::now();
    const auto key = std::pair<const harem::Nm*, uint32>{ &nm, PChar != nullptr ? PChar->id : 0u };
    static std::map<std::pair<const harem::Nm*, uint32>, std::pair<timer::time_point, Sight>> cached;
    static timer::time_point                                                                  swept;
    if (swept == timer::time_point{} || now >= swept + std::chrono::seconds(2))
    {
        swept = now;
        for (auto it = cached.begin(); it != cached.end();)
        {
            if (now >= it->second.first + std::chrono::seconds(2))
            {
                it = cached.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    if (const auto it = cached.find(key); it != cached.end())
    {
        return it->second.second;
    }
    // An unloaded zone is not an answer. Caching it would hide the mobs when the zone loads.
    if (zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone)) == nullptr)
    {
        return {};
    }
    const auto sight = sightOf(PChar, nm);
    cached[key] = { now, sight };
    return sight;
}

auto soon(CMobEntity* mob) -> bool
{
    if (mob == nullptr || mob->loc.zone == nullptr)
    {
        return false;
    }
    if (const auto remaining = mob->loc.zone->spawnHandler().getRemainingRespawnTime(mob))
    {
        return timer::count_seconds(*remaining) <= static_cast<int64>(kSoon.count());
    }
    return false;
}

auto namedUp(const harem::Nm& nm) -> bool
{
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone));
    if (zone == nullptr)
    {
        return false;
    }
    const auto want = fold(nm.name);
    if (!mobTargetsReady(zone))
    {
        snapshotMobs(zone, [](CMobEntity*) {});
    }
    for (auto* mob : zoneMobList(zone))
    {
        if (live(mob) && fold(mob->getName()) == want)
        {
            return true;
        }
    }
    return false;
}

// The NQ and HQ rows share one server var. A live HQ is not a reason to walk to the NQ spot.
auto otherFormUp(const harem::Nm& nm) -> bool
{
    if (nm.serverVar == nullptr)
    {
        return false;
    }
    const auto var = std::string_view(nm.serverVar);
    for (const auto& other : harem::kNms)
    {
        if (other.kind != 2 || other.which == nm.which || other.serverVar == nullptr || std::string_view(other.serverVar) != var)
        {
            continue;
        }
        if (namedUp(other))
        {
            return true;
        }
    }
    return false;
}

auto kingDue(const harem::Nm& nm, const Sight& sight) -> bool
{
    if (!eraOn || nm.serverVar == nullptr)
    {
        return false;
    }
    // A king that is already up is the hunt. The 1-in-5 HQ roll is not stored, so the streak cannot veto a live mob.
    if (sight.nm)
    {
        return !sight.claimed;
    }
    // The other form took this window. Don't stand on the empty placeholder the streak predicted.
    if (otherFormUp(nm))
    {
        return false;
    }
    const auto streak = serverutils::GetServerVar(std::string(nm.serverVar) + "_C");
    if (nm.which == 0 && streak > 6)
    {
        return false;
    }
    if (nm.which == 1 && streak <= 6)
    {
        return false;
    }
    const auto pop = serverutils::GetServerVar(nm.serverVar);
    if (pop == 0)
    {
        return false;
    }
    const auto now = earth_time::timestamp();
    return pop <= now + static_cast<uint32>(kSoon.count());
}

auto longDue(const harem::Nm& nm, const Sight& sight) -> bool
{
    if (sight.claimed)
    {
        return false;
    }
    if (sight.nm)
    {
        return true;
    }
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone));
    if (zone == nullptr)
    {
        return false;
    }
    const auto want = fold(nm.name);
    if (!mobTargetsReady(zone))
    {
        snapshotMobs(zone, [](CMobEntity*) {});
    }
    for (auto* mob : zoneMobList(zone))
    {
        if (mob != nullptr && fold(mob->getName()) == want && soon(mob))
        {
            return true;
        }
    }
    return false;
}

auto averageOf(const CCharEntity* PChar) -> int
{
    if (PChar->PParty == nullptr)
    {
        return static_cast<int>(PChar->GetMLevel());
    }
    int sum = 0;
    int n   = 0;
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member->objtype != TYPE_PC)
        {
            continue;
        }
        sum += static_cast<int>(member->GetMLevel());
        ++n;
    }
    return n > 0 ? sum / n : static_cast<int>(PChar->GetMLevel());
}

// Fafnir and Nidhogg share one pop window (the server var). Field rows use the name.
auto windowName(const harem::Nm& nm) -> std::string
{
    if (nm.serverVar != nullptr && nm.serverVar[0] != '\0')
    {
        return nm.serverVar;
    }
    return nm.name;
}

auto windowKey(const uint32 charId, const harem::Nm& nm) -> std::string
{
    const auto name = windowName(nm);
    return fmt::format("{}|{}|{}", charId, name, windowGen[name]);
}

// Defined below. The ask uses the same band as the hunt pick.
auto fitsLevel(int avg, const harem::Nm& nm) -> bool;

auto askPlayers(Bot& bot, Hunt& hunt, const harem::Nm& nm, const Sight& sight)
{
    // Below 10, or standing anywhere but the band's gathering zone or camp, the party does not tell strangers.
    auto* PLead = bot.entity();
    if (PLead == nullptr || PLead->loc.zone == nullptr || (!partyStrangerZone(PLead, PLead->getZone()) && !partyAtOwnCamp(PLead)))
    {
        return;
    }
    const auto  now  = earth_time::timestamp();
    std::string when = "about now";
    if (nm.kind == 2 && nm.serverVar != nullptr)
    {
        const auto pop = serverutils::GetServerVar(nm.serverVar);
        if (pop > now)
        {
            const auto mins = std::max<uint32>(1, (pop - now + 59) / 60);
            when = fmt::format("in about {} minutes", mins);
        }
    }
    else if (!sight.nm)
    {
        when = "soon";
    }
    const auto line = fmt::format("{} is {} in {}, {}. Want in on the claim?", nm.name, sight.nm ? "up" : "due", nm.zoneName, when);

    zoneutils::ForEachZone([&](CZone* PZone)
                           {
                               if (PZone == nullptr)
                               {
                                   return;
                               }
                               PZone->ForEachChar([&](CCharEntity* PChar)
                                                  {
                                                      if (PChar == nullptr || isPoolChar(PChar->id) || PChar->PParty != nullptr || invitesRefused(PChar->id))
                                                      {
                                                          return;
                                                      }
                                                      if (!fitsLevel(static_cast<int>(PChar->GetMLevel()), nm))
                                                      {
                                                          return;
                                                      }
                                                      // Only a player standing in this band's gathering zone or camp.
                                                      if (!partyStrangerZone(PLead, PChar->getZone()))
                                                      {
                                                          return;
                                                      }
                                                      const auto key = windowKey(PChar->id, nm);
                                                      if (!told.insert(key).second)
                                                      {
                                                          return;
                                                      }
                                                      tell(bot, PChar->getName(), line);
                                                      hunt.asks.push_back(Ask{ PChar->id, PChar->getName(), 0 });
                                                      noteAsks();
                                                      ShowInfoFmt("bots: harem {} asks {} in on {} ({})", bot.name, PChar->getName(), nm.name, nm.zoneName);
                                                  });
                           });
    if (hunt.asks.empty())
    {
        hunt.going = true;
    }
    else
    {
        hunt.goAt = timer::now() + kAskWait;
    }
}

auto pointHome(const uint32 leader)
{
    auto* rec = recruitByLeader(leader);
    if (rec == nullptr)
    {
        return;
    }
    if (const auto place = cohortLoginPlace(4))
    {
        if (rec->zone != place->zone)
        {
            rec->zone = place->zone;
            noteRecruitChanged();
        }
        rec->spot   = place->pos;
        rec->atCamp = false;
    }
}

auto release(const uint32 leader, const bool killed, const bool home = true)
{
    const auto it = hunts.find(leader);
    if (it == hunts.end() || it->second.index >= harem::kNms.size())
    {
        hunts.erase(leader);
        noteAsks();
        return;
    }
    const auto& nm = harem::kNms[it->second.index];
    if (held[nm.name] == leader)
    {
        held.erase(nm.name);
    }
    if (killed && nm.outMin > 0)
    {
        resting[nm.name] = timer::now() + std::chrono::minutes(nm.outMin);
    }
    // An off-band drop at 10+ leaves the recruit zone alone. pointHome would send the party to Jeuno,
    // and the recruit yank would walk them there even when a real player is in the party.
    if (home)
    {
        pointHome(leader);
    }
    hunts.erase(it);
    noteAsks();
}

auto answersIn(const Hunt& hunt) -> bool
{
    return std::ranges::all_of(hunt.asks, [](const Ask& ask) { return ask.answer != 0; });
}

// The party's level through five above it has to meet the NM's own lo..hi.
// A party at the 75 cap may also take an HNM or king above that reach.
// Adamantoise, Behemoth, and Serket are 70: a 71-75 average is past their hi, and they are not above avg+5.
auto fitsLevel(const int avg, const harem::Nm& nm) -> bool
{
    const int lo = static_cast<int>(nm.lo);
    const int hi = static_cast<int>(nm.hi);
    if (hi >= avg && lo <= avg + 5)
    {
        return true;
    }
    if (avg >= kLevelCap && lo > avg + 5 && nm.kind != 0)
    {
        return true;
    }
    return nm.kind != 0 && avg >= lo && avg >= kLevelCap - 5 && lo >= kLevelCap - 5;
}

// Lowest party average fitsLevel accepts. Field NMs are not asked; the caller skips kind 0.
auto huntFloor(const harem::Nm& nm) -> int
{
    for (int avg = 1; avg <= 99; ++avg)
    {
        if (fitsLevel(avg, nm))
        {
            return avg;
        }
    }
    return static_cast<int>(nm.lo);
}

auto dutyWord(const char* name) -> std::string
{
    return fold(name != nullptr ? name : "hnm");
}

// Once a minute, each HNM and king logs asleep or wakes. Field lotteries are not duties.
void noteEndgameHunts(const timer::time_point tick)
{
    if (!endgameWakeOn())
    {
        return;
    }
    static timer::time_point next{};
    if (next != timer::time_point{} && tick < next)
    {
        return;
    }
    next = tick + std::chrono::minutes(1);
    for (const auto& nm : harem::kNms)
    {
        if (nm.kind == 0)
        {
            continue;
        }
        const auto floor = static_cast<uint8>(std::min(huntFloor(nm), 99));
        endgameDutyReady(4, dutyWord(nm.name), floor);
    }
}

auto wordsOf(const std::string& text) -> std::vector<std::string>
{
    std::vector<std::string> words;
    std::string              word;
    const auto push = [&]()
    {
        if (!word.empty())
        {
            words.push_back(word);
            word.clear();
        }
    };
    for (const unsigned char c : text)
    {
        if (std::isalnum(c) != 0 || c == '\'')
        {
            word.push_back(static_cast<char>(c));
        }
        else
        {
            push();
        }
    }
    push();
    return words;
}

auto nextWord(const std::vector<std::string>& words, const std::size_t i) -> std::string
{
    return i + 1 < words.size() ? words[i + 1] : std::string{};
}

// A decline, with the idioms that are not one. "no" wins over a yes later in the line.
auto saysNo(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (word == "nah" || word == "nope")
        {
            return true;
        }
        if (word == "no")
        {
            const auto next = nextWord(words, i);
            if (next != "problem" && next != "problems" && next != "worry" && next != "worries" && next != "issue" && next != "issues" && next != "prob")
            {
                return true;
            }
        }
        if (word == "pass")
        {
            const auto next = nextWord(words, i);
            if (next != "by" && next != "through")
            {
                return true;
            }
        }
        if (word == "not" && nextWord(words, i) == "today")
        {
            return true;
        }
        if ((word == "i'm" || word == "im") && nextWord(words, i) == "out")
        {
            return true;
        }
    }
    return false;
}

auto negated(const std::vector<std::string>& words, const std::size_t i) -> bool
{
    if (i == 0)
    {
        return false;
    }
    const auto& prev = words[i - 1];
    return prev == "not" || prev == "no" || prev == "never" || prev == "dont" || prev == "don't" || prev == "cannot" || prev == "can't" || prev == "cant";
}

auto saysYes(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (negated(words, i))
        {
            continue;
        }
        const auto& word = words[i];
        if (word == "yes" || word == "yeah" || word == "yep" || word == "yup" || word == "sure" || word == "ok" || word == "okay")
        {
            return true;
        }
        const auto two = [&](const char* a, const char* b)
        {
            return word == a && nextWord(words, i) == b;
        };
        if (two("i'm", "in") || two("im", "in") || two("i'll", "come") || two("ill", "come"))
        {
            return true;
        }
        if (word == "count" && nextWord(words, i) == "me" && i + 2 < words.size() && words[i + 2] == "in")
        {
            return true;
        }
    }
    return false;
}

// 0 unclear, 1 yes, 2 no. Negations are applied before a yes word, and no wins when both match.
auto replyKind(const std::string& said) -> int
{
    const auto words = wordsOf(said);
    if (saysNo(words))
    {
        return 2;
    }
    if (saysYes(words))
    {
        return 1;
    }
    return 0;
}

auto stillLeads(const uint32 leader) -> bool
{
    auto* PChar = zoneutils::GetChar(leader);
    // removeCharFromZone takes the character off every zone list before enterZone
    // loads the next one. The session still has the old entity, and its party.
    const bool betweenZones = PChar == nullptr;
    if (PChar == nullptr)
    {
        if (const auto* zoning = missionBot(leader); zoning != nullptr)
        {
            PChar = zoning->entity();
        }
    }
    // Shutdown is a deferred logout. The hunt ends with them; haremTick drops it on the next pass.
    if (PChar == nullptr || PChar->status == xi::Status::Shutdown)
    {
        return false;
    }
    // Zone-in drops PParty until the row is read back. Releasing on that tick
    // pointHome's the recruit and the next steer walks the party back to Jeuno.
    // A leftover row is not a party, and a member row is not this character leading.
    if (PChar->PParty == nullptr)
    {
        if (!betweenZones && !partyGapOpen(leader))
        {
            return false;
        }
        return partyRowLeads(leader);
    }
    if (PChar->PParty->GetLeader() != PChar)
    {
        return false;
    }
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        const auto* main = PChar->PParty->m_PAlliance->getMainParty();
        if (main != nullptr && main != PChar->PParty)
        {
            return false;
        }
    }
    return true;
}

// Folded NM names in each zone, built once. The death scan matches these and does not copy every mob name.
auto wantedByZone() -> const std::map<uint16, std::vector<std::string>>&
{
    static const auto held = []
    {
        std::map<uint16, std::vector<std::string>> out;
        for (const auto& nm : harem::kNms)
        {
            auto&          list = out[nm.zone];
            const auto     name = fold(nm.name);
            if (std::ranges::find(list, name) == list.end())
            {
                list.push_back(name);
            }
        }
        return out;
    }();
    return held;
}

// Any death of a named mob, including one a real player landed, opens the next ask window.
// One pass of the loaded NM zones every few seconds. A death opens the window a moment later.
void noteDeaths()
{
    static timer::time_point                    scannedAt{};
    static std::map<uint16, std::set<std::string>> liveNames;
    const auto now = timer::now();
    // Between scans liveNames is unchanged and nmWasLive (written only below) already equals the
    // live set this pass would rebuild, so the pass would bump nothing. Only a rescan can.
    if (scannedAt != timer::time_point{} && now < scannedAt + std::chrono::seconds(3))
    {
        return;
    }
    {
        scannedAt = now;
        liveNames.clear();
        for (const auto& [zoneId, wanted] : wantedByZone())
        {
            auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(zoneId));
            if (zone == nullptr)
            {
                continue;
            }
            auto& names = liveNames[zoneId];
            snapshotMobs(zone, [&](CMobEntity* mob)
                             {
                                 if (!live(mob))
                                 {
                                     return;
                                 }
                                 const auto& mobName = mob->getName();
                                 for (const auto& want : wanted)
                                 {
                                     if (foldedEqual(mobName, want))
                                     {
                                         names.insert(want);
                                         break;
                                     }
                                 }
                             });
        }
    }

    std::map<std::string, bool> up;
    std::map<std::string, bool> loaded;
    for (const auto& nm : harem::kNms)
    {
        if (!liveNames.contains(nm.zone))
        {
            continue;
        }
        loaded[nm.name] = true;
        if (liveNames[nm.zone].contains(fold(nm.name)))
        {
            up[nm.name] = true;
        }
    }

    std::set<std::string> nowLive;
    std::set<std::string> bumped;
    for (const auto& nm : harem::kNms)
    {
        if (!loaded.contains(nm.name))
        {
            continue;
        }
        if (up[nm.name])
        {
            nowLive.insert(nm.name);
            continue;
        }
        if (!nmWasLive.contains(nm.name))
        {
            continue;
        }
        // One generation per pop window, so an NQ death and the HQ row do not each open a new tell.
        if (bumped.insert(windowName(nm)).second)
        {
            const auto window = windowName(nm);
            windowGen[window]++;
            // The old generation's keys can never match again; drop them so told stays bounded.
            std::erase_if(told, [&](const std::string& key)
                          {
                              const auto first = key.find('|');
                              const auto last  = key.rfind('|');
                              return first != last && key.compare(first + 1, last - first - 1, window) == 0;
                          });
        }
    }
    nmWasLive = std::move(nowLive);
}

void releaseStale()
{
    std::vector<uint32> drop;
    for (const auto& [leader, hunt] : hunts)
    {
        (void)hunt;
        if (!stillLeads(leader))
        {
            drop.push_back(leader);
        }
    }
    for (const auto leader : drop)
    {
        release(leader, false);
    }
    std::vector<std::string> names;
    for (const auto& [name, leader] : held)
    {
        if (!stillLeads(leader))
        {
            names.push_back(name);
        }
    }
    for (const auto& name : names)
    {
        held.erase(name);
    }
}

struct PickResult
{
    std::optional<uint16> index;
    const char*           why{ "level" };
};

// The reason a leader logged. The biggest pile of level-fitting rows that were skipped wins.
auto pickWhy(const int hoursN, const int zoneN, const int spotN, const int claimN, const int restN, const int heldN, const int wakeN, const int dueN) -> const char*
{
    struct Item
    {
        int         n;
        const char* why;
    };
    const Item items[] = {
        { spotN, "no spot" },
        { zoneN, "zone" },
        { claimN, "claimed" },
        { restN, "resting" },
        { heldN, "held" },
        { hoursN, "hours" },
        { wakeN, "asleep" },
        { dueN, "not due" },
    };
    const char* why  = "level";
    int         best = 0;
    for (const auto& item : items)
    {
        if (item.n > best)
        {
            best = item.n;
            why  = item.why;
        }
    }
    return why;
}

// The leader or anyone in their party or alliance is fighting. A king the crew is on is not walked away from.
auto crewEngaged(CCharEntity* leader) -> bool
{
    if (leader == nullptr)
    {
        return false;
    }
    const auto engaged = [](CBattleEntity* member)
    {
        return member != nullptr && member->PAI != nullptr && member->PAI->IsEngaged();
    };
    if (engaged(leader))
    {
        return true;
    }
    if (leader->PParty == nullptr)
    {
        return false;
    }
    if (auto* PAlliance = leader->PParty->m_PAlliance; PAlliance != nullptr)
    {
        for (auto* PParty : PAlliance->partyList)
        {
            if (PParty != nullptr && std::ranges::any_of(PParty->members, engaged))
            {
                return true;
            }
        }
        return false;
    }
    return std::ranges::any_of(leader->PParty->members, engaged);
}

// A real player standing on the pop. Claim is separate; this is someone waiting for it.
auto withTheLeader(CCharEntity* leader, CCharEntity* other) -> bool
{
    if (leader == nullptr || other == nullptr)
    {
        return false;
    }
    if (other == leader)
    {
        return true;
    }
    if (leader->PParty == nullptr || other->PParty == nullptr)
    {
        return false;
    }
    if (other->PParty == leader->PParty)
    {
        return true;
    }
    auto* leadAlliance  = leader->PParty->m_PAlliance;
    auto* otherAlliance = other->PParty->m_PAlliance;
    return leadAlliance != nullptr && leadAlliance == otherAlliance;
}

// A real player standing on the pop, and not one the crew already brought. Claim is separate.
auto playerNearSpot(const harem::Nm& nm, const position_t& spot, CCharEntity* leader) -> bool
{
    if (!spotReal(spot))
    {
        return false;
    }
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone));
    if (zone == nullptr)
    {
        return false;
    }
    bool near = false;
    zone->ForEachChar([&](CCharEntity* other)
                      {
                          if (near || other == nullptr || other->PAI == nullptr || isPoolChar(other->id) || withTheLeader(leader, other) || other->isDead() || other->status != xi::Status::Normal)
                          {
                              return;
                          }
                          if (distance(other->loc.p, spot) <= 40.0f)
                          {
                              near = true;
                          }
                      });
    return near;
}

auto pickIndex(CCharEntity* PChar, const uint32 leader, const bool kingsOnly) -> PickResult
{
    const int  avg    = averageOf(PChar);
    const bool banded = partyBandCenter(PChar) >= 10;
    std::optional<uint16> field;
    std::optional<uint16> windowed;
    int                   hoursN = 0;
    int                   zoneN  = 0;
    int                   spotN  = 0;
    int                   claimN = 0;
    int                   restN  = 0;
    int                   heldN  = 0;
    int                   wakeN  = 0;
    int                   dueN   = 0;
    for (uint16 i = 0; i < harem::kNms.size(); ++i)
    {
        const auto& nm = harem::kNms[i];
        if (!fitsLevel(avg, nm))
        {
            continue;
        }
        // From band 10 the party camps on its table. A starter-zone NM, or one outside that band, is not this hunt.
        // partyBandCenter rounds the way the recruit gate does. averageOf would still call this party 9.
        if (banded && !partyStrangerZone(PChar, static_cast<xi::ZoneId>(nm.zone)))
        {
            continue;
        }
        // HNM and king hunts wait until six Harem members are at this hunt's level. The leader has to be one of them.
        if (nm.kind != 0 && endgameWakeOn())
        {
            const auto floor = huntFloor(nm);
            if (PChar->GetMLevel() < floor || !endgameDutyReady(4, dutyWord(nm.name), static_cast<uint8>(std::min(floor, 99))))
            {
                ++wakeN;
                continue;
            }
        }
        // Off a hunt night the only start is a king whose window is open.
        if (kingsOnly && nm.kind != 2)
        {
            continue;
        }
        if (!hoursOpen(nm))
        {
            ++hoursN;
            continue;
        }
        if (const auto rest = resting.find(nm.name); rest != resting.end() && timer::now() < rest->second)
        {
            ++restN;
            continue;
        }
        if (const auto who = held.find(nm.name); who != held.end() && who->second != leader)
        {
            ++heldN;
            continue;
        }
        // Not on this process. sightCached would walk nothing and cache a miss.
        if (zoneutils::GetZone(static_cast<xi::ZoneId>(nm.zone)) == nullptr)
        {
            ++zoneN;
            continue;
        }
        const auto sight = sightCached(PChar, nm);
        if (!sight.placed)
        {
            ++spotN;
            continue;
        }
        if (sight.claimed)
        {
            ++claimN;
            continue;
        }
        if (nm.kind == 2)
        {
            // HNM_CAMP leaves a window a real player is already standing on.
            if ((kingsOnly || hnmCampOn()) && playerNearSpot(nm, sight.spot, PChar))
            {
                ++claimN;
                continue;
            }
            if (kingDue(nm, sight))
            {
                return PickResult{ i, nullptr };
            }
            ++dueN;
            continue;
        }
        if (nm.kind == 1)
        {
            const bool due = longDue(nm, sight);
            if (due && !windowed)
            {
                windowed = i;
            }
            else if (!due)
            {
                ++dueN;
            }
            continue;
        }
        if (!field)
        {
            field = i;
        }
    }
    if (windowed)
    {
        return PickResult{ *windowed, nullptr };
    }
    if (field)
    {
        return PickResult{ *field, nullptr };
    }
    return PickResult{ std::nullopt, pickWhy(hoursN, zoneN, spotN, claimN, restN, heldN, wakeN, dueN) };
}

// Once per leader per 10 minutes. A leader who logged out ages out the next time someone misses.
void noteNoPick(const Bot& bot, const timer::time_point tick, const char* why)
{
    static std::map<uint32, timer::time_point> noted;
    auto&                                      at = noted[bot.charId];
    if (at != timer::time_point{} && tick < at + std::chrono::minutes(10))
    {
        return;
    }
    at = tick;
    for (auto it = noted.begin(); it != noted.end();)
    {
        if (it->first != bot.charId && tick >= it->second + std::chrono::minutes(10))
        {
            it = noted.erase(it);
        }
        else
        {
            ++it;
        }
    }
    ShowInfoFmt("bots: harem {} no pick ({})", bot.name, why != nullptr ? why : "level");
}

auto findAsk(const std::string& name) -> std::pair<uint32, Ask*>
{
    const auto want = fold(name);
    ensureAsks();
    const auto at = pendingLeader.find(want);
    if (at == pendingLeader.end())
    {
        return { 0, nullptr };
    }
    const auto hunt = hunts.find(at->second);
    if (hunt == hunts.end())
    {
        return { 0, nullptr };
    }
    for (auto& ask : hunt->second.asks)
    {
        if (ask.answer == 0 && fold(ask.name) == want)
        {
            return { at->second, &ask };
        }
    }
    return { 0, nullptr };
}

auto queueYes(std::vector<Bot>& online, const uint32 leader, const std::string& name)
{
    const auto bot = std::ranges::find(online, leader, &Bot::charId);
    if (bot == online.end() || bot->leaving)
    {
        return;
    }
    if (std::ranges::find(bot->invites, name) == bot->invites.end())
    {
        bot->invites.push_back(name);
        noteInvitesChanged();
    }
    for (auto& ask : hunts[leader].asks)
    {
        if (ask.name == name)
        {
            ask.queued = true;
        }
    }
    const auto& hunt = hunts[leader];
    const char* nm   = hunt.index < harem::kNms.size() ? harem::kNms[hunt.index].name : "the nm";
    ShowInfoFmt("bots: harem {} invites {} on {}", bot->name, name, nm);
}

} // namespace

auto haremLeading(const uint32 charId) -> bool
{
    if (!haremNmOn())
    {
        return false;
    }
    const auto it = hunts.find(charId);
    return it != hunts.end() && it->second.index < harem::kNms.size();
}

auto haremFocus(const uint32 charId) -> uint32
{
    const auto it = hunts.find(charId);
    if (it == hunts.end() || it->second.index >= harem::kNms.size())
    {
        return 0;
    }
    return it->second.focusId;
}

// S415 R52c HAREM_ERRANDS. How a Harem hunt runs: a Harem party's leader picks an NM (haremSteer -> pickIndex, hunts[leader])
// and the party walks it; with EVENT_SCHEDULE the picks are only on the cohort's "nm" nights (eventRunning(4, "nm")),
// after a half-hour meet in Jeuno (eventWindow), and HNM_CAMP's king camps run off the night by one party. So a Harem
// bot is on a hunt, or due at one, when its cohort's scheduled meet or run is on and it attends (eventBusy /
// eventAttends; EVENT_SCHEDULE off: never by the clock), or when it is in a party (2+) led by a Harem bot, the party
// every hunt, king camp and meet party is. A solo Harem bot, or one in a pool / real player's party, is free.
auto haremHuntBusy(const Bot& bot) -> bool
{
    if (!haremErrandsOn() || !bot.haremBot)
    {
        return false;
    }
    if (eventBusy(4) && eventAttends(bot.charId, 4))
    {
        return true;
    }
    const auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() < 2)
    {
        return false;
    }
    const auto* lead = PChar->PParty->GetLeader();
    return lead != nullptr && (isHaremChar(lead->id) || haremLeading(lead->id));
}

void haremErrandRecall(Bot& bot, CCharEntity* PChar)
{
    if (!haremErrandsOn() || !bot.haremBot || PChar == nullptr)
    {
        return;
    }
    static std::set<uint32> said; // one line per hunt: cleared once the bot is free again
    const bool errand = bot.mission || bot.bag || bot.bagSeek != 0;
    if (!errand || !haremHuntBusy(bot))
    {
        if (!errand)
        {
            said.erase(bot.charId);
        }
        return;
    }
    // A cutscene or a zone change already under way finishes first (the trip is dropped on a later tick).
    if (PChar->isInEvent() || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
    {
        return;
    }
    const char* what = bot.mission ? (bot.mission->af ? "artifact quest" : bot.mission->lb ? "limit break" : bot.mission->job ? "job quest" : bot.mission->subjob ? "subjob quest" : "mission")
                                   : "Gobbiebag";
    if (said.insert(bot.charId).second)
    {
        ShowInfoFmt("bots: harem {} drops its {} errand for the hunt", bot.name, what);
    }
    if (bot.mission)
    {
        dropMissionTrip(bot);
    }
    if (bot.bag || bot.bagSeek != 0)
    {
        dropBagErrand(bot);
    }
}

void haremTick(sol::state& lua, const timer::time_point tick)
{
    if (!haremNmOn())
    {
        return;
    }
    tickprof::Span span(tickprof::Part::Harem);
    noteEndgameHunts(tick);
    // The loader empties xi.module.registry after each file, so the module's enabled flag is gone.
    // The era script is on when its onMobDespawn override is the live function, or when it has
    // written a pop time. 2: era override, 1: the stock despawns are in place, 0: zones not loaded yet.
    // Split mode leaves those three zones on another process, so 0 would otherwise recompile this every tick.
    if (!eraRead && (eraProbeAt == timer::time_point{} || tick >= eraProbeAt + kEraProbe))
    {
        eraProbeAt = tick;
        const auto result = lua.safe_script(
            R"lua(local function walk(path)
  local cur = _G
  for part in string.gmatch(path, '[^%.]+') do
    if type(cur) ~= 'table' then return nil end
    cur = cur[part]
  end
  return cur
end
local function fromEra(fn)
  if type(fn) ~= 'function' then return false end
  local info = debug.getinfo(fn, 'S')
  local src = info and info.source or ''
  return string.find(src, 'era_hnm_system', 1, true) ~= nil
end
local paths = {
  'xi.zones.Dragons_Aery.mobs.Fafnir.onMobDespawn',
  'xi.zones.Valley_of_Sorrows.mobs.Adamantoise.onMobDespawn',
  'xi.zones.Behemoths_Dominion.mobs.Behemoth.onMobDespawn',
}
local seen = 0
for _, path in ipairs(paths) do
  local fn = walk(path)
  if type(fn) == 'function' then
    seen = seen + 1
    if fromEra(fn) then return 2 end
  end
end
if seen == #paths then return 1 end
return 0)lua",
            sol::script_pass_on_error);
        int code = 0;
        if (result.valid())
        {
            code = result.get<int>();
        }
        const bool varOn = serverutils::GetServerVar("[HNM]Fafnir") != 0;
        if (code == 2 || varOn)
        {
            eraOn   = true;
            eraRead = true;
        }
        else if (code == 1)
        {
            eraOn   = false;
            eraRead = true;
        }
        else if (++eraTries >= kEraGiveUp)
        {
            // Still 0 after a minute between tries: the king zones are not on this process. Stop probing.
            eraOn   = false;
            eraRead = true;
        }
        if (eraRead && !eraOn && !kingLogged)
        {
            kingLogged = true;
            ShowInfo("bots: harem skips kings (item-pop only; era_HNM_System is off)");
        }
    }
    noteDeaths();
    releaseStale();
}

auto haremHear(std::vector<Bot>& online, const uint32 hearer, const std::string& from, const std::string& text) -> HaremHear
{
    if (!haremNmOn())
    {
        return HaremHear::Miss;
    }
    auto [leader, ask] = findAsk(from);
    if (ask == nullptr || hearer != leader)
    {
        return HaremHear::Miss;
    }
    const auto kind = replyKind(fold(text));
    if (kind == 2)
    {
        ask->answer = 2;
        noteAsks();
        return HaremHear::Taken;
    }
    if (kind == 1)
    {
        ask->answer = 1;
        noteAsks();
        queueYes(online, leader, ask->name);
        return HaremHear::Taken;
    }
    // Unclear stays pending for the two minutes, and the tell is still a pearl or a chat line.
    // It is not a make-room ask: "inv" in that reply must not start a second invite.
    askHuntReply(from, text);
    return HaremHear::Queued;
}

void haremJudge(const std::string& from, const bool yes)
{
    auto [leader, ask] = findAsk(from);
    if (ask == nullptr)
    {
        return;
    }
    ask->answer = yes ? 1 : 2;
    if (yes)
    {
        // The invite is queued on the next chat pass, which has the online list.
        // Stash the name on the hunt; haremSteer flushes yeses that are not invited yet.
        ask->answer = 1;
    }
    noteAsks();
}

auto haremAccepted(const uint32 leader, const std::string& name) -> bool
{
    const auto it = hunts.find(leader);
    if (it == hunts.end())
    {
        return false;
    }
    const auto want = fold(name);
    return std::ranges::any_of(it->second.asks, [&](const Ask& ask) { return ask.answer == 1 && fold(ask.name) == want; });
}

auto haremExpects(const uint32 charId) -> bool
{
    if (invitesRefused(charId))
    {
        return false;
    }
    ensureAsks();
    const auto it = expectOpen.find(charId);
    return it != expectOpen.end() && it->second > 0;
}

void haremMarkYes(const uint32 leader, const uint32 charId)
{
    const auto it = hunts.find(leader);
    if (it == hunts.end())
    {
        return;
    }
    for (auto& ask : it->second.asks)
    {
        if (ask.charId == charId && ask.answer == 0)
        {
            ask.answer = 1;
            ask.queued = true;
            noteAsks();
        }
    }
}

void haremHoldRoom(const uint32 charId, const std::string& name)
{
    const auto it = hunts.find(charId);
    if (it == hunts.end())
    {
        return;
    }
    it->second.roomName  = name;
    it->second.roomSince = timer::now();
}

auto haremRoomWaiting(const uint32 charId, const std::string& name) -> bool
{
    const auto it = hunts.find(charId);
    return it != hunts.end() && it->second.roomSince != timer::time_point{} && it->second.roomName == name;
}

auto haremRoomWaitOver(const uint32 charId) -> bool
{
    const auto it = hunts.find(charId);
    return it != hunts.end() && it->second.roomSince != timer::time_point{} && timer::now() - it->second.roomSince >= kRoomWait;
}

void haremClearRoom(const uint32 charId)
{
    const auto it = hunts.find(charId);
    if (it == hunts.end())
    {
        return;
    }
    it->second.roomName.clear();
    it->second.roomSince = {};
}

auto haremSteer(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool attacked) -> bool
{
    if (!haremNmOn() || PChar == nullptr)
    {
        return false;
    }
    tickprof::Span span(tickprof::Part::Harem);
    // Logout, disband, or a new party leader. The hold would otherwise last until restart.
    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        release(bot.charId, false);
        return false;
    }
    // An allied party follows the hunt leader. Only her party picks the NM.
    if (PChar->PParty->m_PAlliance != nullptr)
    {
        const auto* PMain = PChar->PParty->m_PAlliance->getMainParty();
        if (PMain != nullptr && PMain != PChar->PParty)
        {
            release(bot.charId, false);
            return false;
        }
    }
    // A mob already swinging at the party: think() engages. This tick does not walk away.
    // Zoning or walking owns the tick. Standing, waiting, and idling return false so think() can rest, cast, and follow.

    // A yes the party brain judged between ticks still needs an invite.
    if (const auto it = hunts.find(bot.charId); it != hunts.end())
    {
        for (auto& ask : it->second.asks)
        {
            if (ask.answer != 1 || ask.queued)
            {
                continue;
            }
            ask.queued = true;
            if (std::ranges::find(bot.invites, ask.name) == bot.invites.end())
            {
                bot.invites.push_back(ask.name);
                noteInvitesChanged();
            }
            const char* nm = it->second.index < harem::kNms.size() ? harem::kNms[it->second.index].name : "the nm";
            ShowInfoFmt("bots: harem {} invites {} on {}", bot.name, ask.name, nm);
        }
    }

    // Off the hunt night there is no new NM. HNM_CAMP is the one exception, and it is kings only.
    const bool schedule = eventScheduleOn();
    const bool night    = schedule && eventRunning(4, "nm") && eventAttends(bot.charId, 4);
    // The half hour before a hunt is a meet in Jeuno, not a king camp.
    const bool kings    = schedule && hnmCampOn() && !eventWindow(4, "nm");
    // The HNM_CAMP rules (one party, leave a player's camp), with or without the schedule.
    const bool campRules = hnmCampOn() && (!schedule || !eventWindow(4, "nm"));
    if (schedule && !night)
    {
        // HNM_CAMP stays up after the hunt night. A field NM picked during the slot does not,
        // unless the crew is already fighting it: the slot's end does not walk out of a fight.
        bool kept = false;
        if (const auto it = hunts.find(bot.charId); it != hunts.end() && it->second.index < harem::kNms.size())
        {
            const bool keepCamp = kings && it->second.camp && harem::kNms[it->second.index].kind == 2;
            kept                = keepCamp || (it->second.going && crewEngaged(PChar));
            if (!kept)
            {
                release(bot.charId, false);
            }
        }
        if (!kings && !kept)
        {
            return false;
        }
    }

    auto& hunt = hunts[bot.charId];
    if (hunt.index >= harem::kNms.size())
    {
        // A miss used to walk every fitting NM's zone on the next tick. The home walk still runs.
        static std::map<uint32, timer::time_point> nextPick;
        // A due time already in the past is the same as a missing entry: the next steer picks.
        // Drop those so a leader who logged out does not stay in the map.
        static timer::time_point swept;
        if (swept == timer::time_point{} || tick >= swept + std::chrono::seconds(3))
        {
            swept = tick;
            for (auto it = nextPick.begin(); it != nextPick.end();)
            {
                if (it->second <= tick)
                {
                    it = nextPick.erase(it);
                }
                else
                {
                    ++it;
                }
            }
        }
        auto&      at  = nextPick[bot.charId];
        const bool due = at == timer::time_point{} || tick >= at;
        if (due)
        {
            at = tick + std::chrono::seconds(3);
            const auto picked = pickIndex(PChar, bot.charId, kings);
            if (picked.index)
            {
                hunt           = Hunt{};
                noteAsks();
                hunt.index     = *picked.index;
                hunt.camp      = campRules && harem::kNms[*picked.index].kind == 2;
                hunt.deadline  = timer::now() + kSoon + kHuntMargin;
                held[harem::kNms[*picked.index].name] = bot.charId;
                const auto sight = sightOf(PChar, harem::kNms[*picked.index]);
                hunt.spot      = sight.spot;
                askPlayers(bot, hunt, harem::kNms[*picked.index], sight);
                ShowInfoFmt("bots: harem {} picks {} ({})", bot.name, harem::kNms[*picked.index].name, harem::kNms[*picked.index].zoneName);
            }
            else
            {
                noteNoPick(bot, tick, picked.why);
                hunts.erase(bot.charId);
                noteAsks();
                // From band 10 the gathering spot owns the walk. Home would put a dunes party back in Jeuno.
                if (partyBandCenter(PChar) >= 10)
                {
                    return false;
                }
                pointHome(bot.charId);
                if (!attacked)
                {
                    if (const auto place = cohortLoginPlace(4); place && PChar->getZone() != place->zone)
                    {
                        travel(PChar, place->zone, place->pos, "harem");
                        return true;
                    }
                }
                return false;
            }
        }
        else if (!attacked)
        {
            if (partyBandCenter(PChar) >= 10)
            {
                return false;
            }
            if (const auto place = cohortLoginPlace(4); place && PChar->getZone() != place->zone)
            {
                travel(PChar, place->zone, place->pos, "harem");
                return true;
            }
            return false;
        }
        else
        {
            return false;
        }
    }

    const auto& nm = harem::kNms[hunt.index];
    // A hunt already chosen in a starter zone, or off this band, is dropped. The recruit row stays
    // where it is; holdPartyToBand points a bot-only party at the gathering town.
    if (partyBandCenter(PChar) >= 10 && !partyStrangerZone(PChar, static_cast<xi::ZoneId>(nm.zone)))
    {
        release(bot.charId, false, false);
        return false;
    }
    const auto sight = sightOf(PChar, nm);
    // Only before the crew is on it: a passer-by near a fight the crew already has is not a camp.
    if (hunt.camp && !crewEngaged(PChar) && (sight.claimed || playerNearSpot(nm, sight.placed ? sight.spot : hunt.spot, PChar)))
    {
        ShowInfoFmt("bots: harem {} leaves {} (a player is camping)", bot.name, nm.name);
        release(bot.charId, false);
        return false;
    }
    if (sight.claimed || !hoursOpen(nm))
    {
        release(bot.charId, false);
        return false;
    }
    if (!hunt.going)
    {
        // Before the walk starts, a leader below the hunt's level does not take the party out,
        // and a cohort under six does not start. Once the walk has started, the fight is left alone.
        if (nm.kind != 0 && endgameWakeOn())
        {
            const auto floor = huntFloor(nm);
            if (PChar->GetMLevel() < floor || !endgameDutyReady(4, dutyWord(nm.name), static_cast<uint8>(std::min(floor, 99))))
            {
                release(bot.charId, false);
                return false;
            }
        }
        if (timer::now() >= hunt.goAt || answersIn(hunt))
        {
            hunt.going = true;
        }
        else
        {
            return false;
        }
    }

    if (auto* rec = recruitByLeader(bot.charId))
    {
        const auto campZone = static_cast<xi::ZoneId>(nm.zone);
        if (rec->zone != campZone)
        {
            rec->zone = campZone;
            noteRecruitChanged();
        }
        rec->spot    = hunt.spot;
        rec->campAvg = static_cast<uint8>(std::clamp(averageOf(PChar), 1, 75));
        rec->atCamp  = PChar->getZone() == rec->zone;
    }

    if (nm.kind != 0 && !hunt.allied && !hunt.camp && allianceOn())
    {
        hunt.allied = true;
        int sent    = 0;
        // Zones that currently hold a cohort-4 party leader with room for an alliance.
        // ForEachChar order inside those zones stays the same, so the first two invites do too.
        std::unordered_set<uint16> leaderZones;
        bool                       limitZones = false;
        if (auto* online = tickBots())
        {
            limitZones = true;
            for (const auto& other : *online)
            {
                auto* POther = other.entity();
                if (POther == nullptr || POther->loc.zone == nullptr || poolCohort(other.charId) != 4)
                {
                    continue;
                }
                if (POther->PParty == nullptr || POther->PParty->GetLeader() != POther || POther->PParty->m_PAlliance != nullptr ||
                    POther->PParty->members.size() < 5)
                {
                    continue;
                }
                leaderZones.insert(static_cast<uint16>(POther->getZone()));
            }
        }
        zoneutils::ForEachZone([&](CZone* PZone)
                               {
                                   if (PZone == nullptr || sent >= 2)
                                   {
                                       return;
                                   }
                                   if (limitZones && !leaderZones.contains(static_cast<uint16>(PZone->GetID())))
                                   {
                                       return;
                                   }
                                   PZone->ForEachChar([&](CCharEntity* other)
                                                      {
                                                          if (sent >= 2 || other == nullptr || other == PChar || !isPoolChar(other->id) || poolCohort(other->id) != 4)
                                                          {
                                                              return;
                                                          }
                                                          if (other->PParty == nullptr || other->PParty->GetLeader() != other || other->PParty->m_PAlliance != nullptr ||
                                                              other->PParty->members.size() < 5)
                                                          {
                                                              return;
                                                          }
                                                          if (!fitsLevel(averageOf(other), nm))
                                                          {
                                                              return;
                                                          }
                                                          if (endgameWakeOn() && nm.kind != 0 && other->GetMLevel() < huntFloor(nm))
                                                          {
                                                              return;
                                                          }
                                                          if (eventScheduleOn() && !eventAttends(other->id, 4))
                                                          {
                                                              return;
                                                          }
                                                          sendAllianceInvite(bot, packets, other->id, other->targid);
                                                          ShowInfoFmt("bots: harem alliance {} invites {}", bot.name, other->getName());
                                                          ++sent;
                                                      });
                               });
    }

    if (hunt.going && !hunt.logged)
    {
        hunt.logged = true;
        if (hunt.camp)
        {
            ShowInfoFmt("bots: harem {} camps {} (window open)", bot.name, nm.name);
        }
        else
        {
            ShowInfoFmt("bots: harem {} hunts {} in {}", bot.name, nm.name, nm.zoneName);
        }
    }

    if (PChar->getZone() != static_cast<xi::ZoneId>(nm.zone))
    {
        if (!attacked)
        {
            travel(PChar, static_cast<xi::ZoneId>(nm.zone), hunt.spot, "harem");
            return true;
        }
        return false;
    }
    if (!spotReal(hunt.spot) && sight.placed)
    {
        hunt.spot = sight.spot;
    }
    if (apart(PChar->loc.p, hunt.spot) > 20.0f)
    {
        if (!attacked)
        {
            moveToward(PChar, hunt.spot, 4.0f, tick);
            return true;
        }
        return false;
    }

    // The named mob died. A live placeholder is the next spawn, not this hunt.
    if (hunt.sawNm && !sight.nm)
    {
        release(bot.charId, true);
        return false;
    }
    if (sight.liveId != 0 && !sight.claimed)
    {
        bot.focusTarget = sight.liveId;
        hunt.focusId    = sight.liveId;
        if (sight.nm)
        {
            hunt.sawNm = true;
        }
        return false;
    }
    if (hunt.deadline != timer::time_point{} && timer::now() >= hunt.deadline)
    {
        // Not a kill, so the Out timer and the ask window stay. A short rest stops the same
        // leader taking this name again on the next tick (the NQ king while the HQ is up).
        resting[nm.name] = timer::now() + kHuntMargin;
        release(bot.charId, false);
        return false;
    }
    return false;
}

auto haremHuntGate(CCharEntity* PChar, const xi::ZoneId zone, const char* source) -> std::optional<HaremHuntGate>
{
    if (!endgameWakeOn() || !haremNmOn() || PChar == nullptr)
    {
        return std::nullopt;
    }

    uint32 partyLead    = 0;
    uint32 allianceLead = 0;
    if (PChar->PParty != nullptr)
    {
        if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()))
        {
            partyLead = PLead->id;
        }
        if (auto* PAlliance = PChar->PParty->m_PAlliance)
        {
            if (auto* PMain = PAlliance->getMainParty())
            {
                if (auto* PLead = dynamic_cast<CCharEntity*>(PMain->GetLeader()))
                {
                    allianceLead = PLead->id;
                }
            }
        }
    }

    const bool fromHunt = source != nullptr && std::strcmp(source, "harem") == 0;

    for (const auto& [leader, hunt] : hunts)
    {
        if (!hunt.going || hunt.index >= harem::kNms.size())
        {
            continue;
        }
        const auto& nm = harem::kNms[hunt.index];
        if (nm.kind == 0 || static_cast<xi::ZoneId>(nm.zone) != zone)
        {
            continue;
        }
        // A follow travels toward the party or alliance leader, so that leader owning the hunt
        // is a follow of it. A harem trip is the hunt leader's own walk. Another party's hunt
        // does not block a camp or a quest.
        const bool ownLeader = leader == partyLead || leader == allianceLead;
        const bool huntTrip  = fromHunt && leader == PChar->id;
        if (!ownLeader && !huntTrip)
        {
            continue;
        }
        return HaremHuntGate{ static_cast<uint8>(std::min(huntFloor(nm), 99)), dutyWord(nm.name) };
    }
    return std::nullopt;
}

} // namespace bots
