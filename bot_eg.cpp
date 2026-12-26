//
// One endgame farm party (up to three) of level-75 bots.
//
//   They form with the same invites and job changes as any other party, camp on a
//   named list in Halvung, then Mount Zhayolm, then Aydeewa, lot what a bazaar can
//   sell, and sit the Lower Jeuno row. EG_FARM false leaves every hook dormant.
//

#include "bots.h"

#include "common/logging.h"
#include "common/utils.h"

#include "data/enums/item_flag.h"
#include "data/enums/job.h"

#include "map/ai/ai_container.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/items/item.h"
#include "map/lua/luautils.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/party.h"
#include "map/treasure_pool.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <chrono>
#include <functional>
#include <iterator>
#include <map>
#include <ranges>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace bots
{

// Shared with passLoot. A bazaar lists this. Currency, gear, rare, ex, and the three medicines do not.
auto canSellItem(CCharEntity* PChar, const CItem* PItem) -> bool
{
    if (PItem == nullptr || PItem->isType(ITEM_CURRENCY) || PItem->isType(ITEM_EQUIPMENT) || PItem->isType(ITEM_WEAPON) || PItem->isType(ITEM_LINKSHELL))
    {
        return false;
    }
    if (PItem->hasFlag(xi::ItemFlag::Exclusive) || PItem->hasFlag(xi::ItemFlag::Rare))
    {
        return false;
    }
    const auto id = PItem->getID();
    if (foodKept(PChar, PItem))
    {
        return false;
    }
    return id != kEchoDrops && id != kSilentOil && id != kPrismPowder;
}

auto canSellId(const uint16 id) -> bool
{
    return id != 0 && canSellItem(nullptr, luautils::GetItemByID(id));
}

namespace
{

constexpr float kYieldYalms = 30.0f; // a real player fighting this close to camp: leave it
constexpr float kFarmLink   = 10.0f; // the server links at 10; a farm target with a neighbor inside this is refused
constexpr float kCluster    = 40.0f;
constexpr int   kBagLeave   = 3; // fewer free slots than this, and something a bazaar can list: go to Jeuno
constexpr auto  kSellCap    = std::chrono::minutes(180); // a sit that never finishes still goes back out

struct Target
{
    const char* token;
    const char* label;
    uint8       ceiling; // 0: the puller's own window. Otherwise the mob's level may not be higher than this.
};

struct FarmZone
{
    uint16      id;
    const char* name;
    const Target* targets;
    std::size_t count;
};

constexpr Target kHalvung[] = {
    { "Antares_H", "Antares", 0 },
};

constexpr Target kZhayolm[] = {
    { "Zhayolm_Apkallu", "Apkallu", 0 },
    { "Volcanic_Leech", "Volcanic Leech", 0 },
    { "Wamoura_Prince", "Wamoura Prince", 80 },
    { "Phasma", "Phasma", 0 },
    { "Fire_Elemental", "Fire Elemental", 0 },
    { "Earth_Elemental", "Earth Elemental", 0 },
};

constexpr Target kAydeewa[] = {
    { "Cave_Tiger", "Cave Tiger", 0 },
};

constexpr FarmZone kZones[] = {
    { 62, "Halvung", kHalvung, std::size(kHalvung) },
    { 61, "Mount Zhayolm", kZhayolm, std::size(kZhayolm) },
    { 68, "Aydeewa Subterrane", kAydeewa, std::size(kAydeewa) },
};

struct Pin
{
    position_t  pos{};
    const char* label{};
    bool        up{};
};

struct EgRun
{
    uint32            leaderId{};
    uint8             slot{};     // which party this is; the first zone is slot % 3
    uint8             zoneSlot{}; // index into kZones for the run they are on
    uint16            campZone{};
    position_t        campMid{}; // S415 R37c: the picked cluster's center (the camp clock's dropped spot)
    std::string       campName;
    std::string       formLine;
    bool              logged{};
    bool              selling{};
    bool              clock{};
    bool              notedDry{};
    timer::time_point since{};
    timer::time_point runUntil{};
    timer::time_point sellSince{};
    std::vector<uint32> roster;
    std::set<uint32>    lotted;   // pool slot and item, so the lot line is once
    std::set<uint32>    finished; // sit done, or nothing to stand there with
};

std::vector<EgRun> gRuns;

auto egOn() -> bool
{
    return settingOr<bool>("bots.EG_FARM", false);
}

auto partyCap() -> int
{
    auto count = settingOr<uint32>("bots.EG_PARTIES", 1);
    if (count > 3)
    {
        count = 3;
    }
    return static_cast<int>(count);
}

auto farmMinutes() -> uint32
{
    const auto minutes = settingOr<uint32>("bots.EG_FARM_MINUTES", 90);
    return minutes == 0 ? 90u : minutes;
}

auto jobAbbr(const uint8 job) -> const char*
{
    static constexpr std::array<const char*, 23> names = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    return job < names.size() && names[job][0] != '\0' ? names[job] : "??";
}

auto findRun(const uint32 charId) -> EgRun*
{
    for (auto& run : gRuns)
    {
        if (run.leaderId == charId || std::ranges::find(run.roster, charId) != run.roster.end())
        {
            return &run;
        }
    }
    return nullptr;
}

auto findRun(const CCharEntity* PChar) -> EgRun*
{
    return PChar != nullptr ? findRun(PChar->id) : nullptr;
}

auto partyNumber(const CCharEntity* PChar) -> uint32
{
    return PChar != nullptr && PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
}

auto itemLabel(const uint16 id) -> std::string
{
    const auto* PItem = luautils::GetItemByID(id);
    if (PItem == nullptr || PItem->getName().empty())
    {
        return std::to_string(id);
    }
    return prettyName(PItem->getName());
}

// A real player in this party, or in any party of its alliance. Farm bots pass the pool while one is there.
auto realCompany(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto person = [](const CBattleEntity* PMember)
    {
        return PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id);
    };
    if (std::ranges::any_of(PChar->PParty->members, person))
    {
        return true;
    }
    const auto* PAlliance = PChar->PParty->m_PAlliance;
    if (PAlliance == nullptr)
    {
        return false;
    }
    for (const auto* PAlly : PAlliance->partyList)
    {
        if (PAlly != nullptr && std::ranges::any_of(PAlly->members, person))
        {
            return true;
        }
    }
    return false;
}

// Exact name, a longer variant (Wamoura_Prince_Eclosion), or a short template mark (Antares_H against Antares).
// A short mark only: Wamoura_Prince must not claim a plain Wamoura.
auto named(const CMobEntity* PMob, const char* token) -> bool
{
    if (PMob == nullptr || token == nullptr)
    {
        return false;
    }
    const std::string_view key = token;
    const auto             one = [&](const std::string_view text)
    {
        if (text.empty())
        {
            return false;
        }
        if (text == key)
        {
            return true;
        }
        return text.size() > key.size() && text.starts_with(key) && text[key.size()] == '_';
    };
    const std::string_view packet = PMob->packetName;
    const std::string_view script = PMob->getName();
    if (one(packet) || one(script))
    {
        return true;
    }
    if (packet.empty() || packet != script || key.size() <= packet.size() + 1 || !key.starts_with(packet) || key[packet.size()] != '_')
    {
        return false;
    }
    const auto rest = key.substr(packet.size() + 1);
    return rest.size() <= 2 && rest.find('_') == std::string_view::npos;
}

auto targetOf(const uint16 zone, const CMobEntity* PMob) -> const Target*
{
    for (const auto& row : kZones)
    {
        if (row.id != zone)
        {
            continue;
        }
        for (std::size_t i = 0; i < row.count; ++i)
        {
            if (named(PMob, row.targets[i].token))
            {
                return &row.targets[i];
            }
        }
    }
    return nullptr;
}

auto sellableDrop(const CMobEntity* PMob) -> bool
{
    const auto* drops = PMob->dropList();
    if (drops == nullptr)
    {
        return false;
    }
    const auto useful = [](const DropItem_t& item)
    {
        return item.ItemID != 0 && item.DropRate != 0 && (item.DropType == DROP_NORMAL || item.DropType == DROP_GROUPED) && canSellId(item.ItemID);
    };
    for (const auto& item : drops->Items)
    {
        if (useful(item))
        {
            return true;
        }
    }
    for (const auto& group : drops->Groups)
    {
        if (group.GroupRate == 0)
        {
            continue;
        }
        for (const auto& item : group.Items)
        {
            if (useful(item))
            {
                return true;
            }
        }
    }
    return false;
}

auto standPos(const CMobEntity* PMob) -> std::optional<position_t>
{
    if (PMob->m_SpawnPoint.x != 0.0f || PMob->m_SpawnPoint.z != 0.0f)
    {
        return PMob->m_SpawnPoint;
    }
    if (PMob->PAI != nullptr && PMob->PAI->IsSpawned() && (PMob->loc.p.x != 0.0f || PMob->loc.p.z != 0.0f))
    {
        return PMob->loc.p;
    }
    return std::nullopt;
}

auto zoneText(const uint16 id, const char* fallback) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(id)))
    {
        return prettyName(PZone->getName());
    }
    return fallback;
}

auto fighterNear(CZone* PZone, const position_t& pos) -> CCharEntity*
{
    if (PZone == nullptr)
    {
        return nullptr;
    }
    CCharEntity* found = nullptr;
    PZone->ForEachChar(
        [&](CCharEntity* PChar)
        {
            if (found != nullptr || PChar == nullptr || isPoolChar(PChar->id) || PChar->isDead() || PChar->PAI == nullptr || !PChar->PAI->IsEngaged())
            {
                return;
            }
            if (distance(PChar->loc.p, pos) <= kYieldYalms)
            {
                found = PChar;
            }
        });
    return found;
}

auto crowded(CZone* PZone, const CMobEntity* PMob) -> bool
{
    if (PZone == nullptr || PMob == nullptr)
    {
        return false;
    }
    if (!mobTargetsReady(PZone))
    {
        snapshotMobs(PZone, [](CMobEntity*) {});
    }
    for (auto* POther : zoneMobList(PZone))
    {
        if (POther == nullptr || POther == PMob || POther->PMaster != nullptr || !POther->isAlive() || POther->PAI == nullptr || !POther->PAI->IsSpawned())
        {
            continue;
        }
        if (distance(POther->loc.p, PMob->loc.p) < kFarmLink)
        {
            return true;
        }
    }
    return false;
}

auto pinsIn(const FarmZone& row) -> std::vector<Pin>
{
    auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(row.id));
    if (PZone == nullptr)
    {
        return {};
    }
    std::vector<Pin> pins;
    snapshotMobs(PZone, 
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr || PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr)
            {
                return;
            }
            const auto* target = targetOf(row.id, PMob);
            if (target == nullptr || !sellableDrop(PMob))
            {
                return;
            }
            if (target->ceiling != 0 && PMob->m_minLevel > target->ceiling)
            {
                return;
            }
            const bool up = PMob->isAlive() && PMob->PAI != nullptr && PMob->PAI->IsSpawned();
            if (target->ceiling != 0 && up && PMob->GetMLevel() > target->ceiling)
            {
                return;
            }
            const auto pos = standPos(PMob);
            if (!pos)
            {
                return;
            }
            pins.push_back(Pin{ *pos, target->label, up });
        });
    return pins;
}

auto clusterLabel(const std::vector<Pin>& pins) -> const char*
{
    const char* best      = pins.empty() ? "" : pins.front().label;
    int         bestUp    = -1;
    int         bestCount = -1;
    for (const auto& pin : pins)
    {
        int up    = 0;
        int count = 0;
        for (const auto& other : pins)
        {
            if (std::string_view(other.label) == pin.label)
            {
                ++count;
                up += other.up ? 1 : 0;
            }
        }
        if (up > bestUp || (up == bestUp && count > bestCount))
        {
            best      = pin.label;
            bestUp    = up;
            bestCount = count;
        }
    }
    return best;
}

// S415 R37c: skip (optional): a cluster whose center it returns true for is left out (the camp clock's dropped spots), so the
// zone's next cluster is tried. midOut (optional): the picked cluster's center.
auto pickCluster(const FarmZone& row, const std::function<bool(const position_t&)>& skip = {}, position_t* midOut = nullptr)
    -> std::optional<std::pair<position_t, const char*>>
{
    const auto pins = pinsIn(row);
    if (pins.empty())
    {
        return std::nullopt;
    }
    std::vector<std::vector<Pin>> clusters;
    for (const auto& pin : pins)
    {
        bool placed = false;
        for (auto& cluster : clusters)
        {
            if (distance(cluster.front().pos, pin.pos) <= kCluster)
            {
                cluster.push_back(pin);
                placed = true;
                break;
            }
        }
        if (!placed)
        {
            clusters.push_back({ pin });
        }
    }

    auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(row.id));
    int   bestScore = -1;
    const std::vector<Pin>* best = nullptr;
    for (const auto& cluster : clusters)
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        int   up = 0;
        for (const auto& pin : cluster)
        {
            x += pin.pos.x;
            y += pin.pos.y;
            z += pin.pos.z;
            up += pin.up ? 1 : 0;
        }
        const auto n = static_cast<float>(cluster.size());
        position_t mid{};
        mid.x = x / n;
        mid.y = y / n;
        mid.z = z / n;
        if (fighterNear(PZone, mid) != nullptr || (skip && skip(mid)))
        {
            continue;
        }
        const int score = up * 1000 + static_cast<int>(cluster.size());
        if (score > bestScore)
        {
            bestScore = score;
            best      = &cluster;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
    for (const auto& pin : *best)
    {
        x += pin.pos.x;
        y += pin.pos.y;
        z += pin.pos.z;
    }
    const auto n = static_cast<float>(best->size());
    position_t mid{};
    mid.x        = x / n;
    mid.y        = y / n;
    mid.z        = z / n;
    if (midOut != nullptr)
    {
        *midOut = mid;
    }
    auto stood   = spotNear(static_cast<xi::ZoneId>(row.id), mid, 5.0f, 25.0f, true).point;
    if (stood.x == 0.0f && stood.z == 0.0f)
    {
        stood = mid;
    }
    if (stood.x == 0.0f && stood.z == 0.0f)
    {
        return std::nullopt;
    }
    return std::pair<position_t, const char*>{ stood, clusterLabel(*best) };
}

auto zoneTaken(const uint16 zone, const EgRun& self) -> bool
{
    for (const auto& run : gRuns)
    {
        if (&run == &self || run.selling)
        {
            continue;
        }
        if (run.campZone == zone)
        {
            return true;
        }
        // Not camped yet: the starting slot is still theirs, so the parties do not all fall into Halvung.
        if (run.campZone == 0 && kZones[run.zoneSlot % std::size(kZones)].id == zone)
        {
            return true;
        }
    }
    return false;
}

auto holdingLoot(CCharEntity* PChar) -> bool
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (PBag == nullptr)
    {
        return false;
    }
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        if (canSellItem(PChar, PBag->GetItem(slot)))
        {
            return true;
        }
    }
    return false;
}

auto bagsTight(const CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC)
        {
            continue;
        }
        auto* PWho = static_cast<CCharEntity*>(PMember);
        auto* PBag = PWho->getStorage(xi::Container::Inventory);
        if (PBag != nullptr && static_cast<int>(PBag->GetFreeSlotsCount()) < kBagLeave && holdingLoot(PWho))
        {
            return true;
        }
    }
    return false;
}

auto healRank(const xi::Job job) -> int
{
    if (job == xi::Job::WHM)
    {
        return 2;
    }
    return job == xi::Job::RDM || job == xi::Job::SCH ? 1 : 0;
}

auto tankRank(const xi::Job job) -> int
{
    switch (job)
    {
        case xi::Job::PLD: return 3;
        case xi::Job::NIN:
        case xi::Job::RUN: return 2;
        case xi::Job::WAR: return 1;
        default: return 0;
    }
}

auto supportJob(const xi::Job job) -> bool
{
    return job == xi::Job::RDM || job == xi::Job::BRD || job == xi::Job::COR || job == xi::Job::GEO;
}

auto free75(const Bot& bot) -> bool
{
    // Key bots party through formParties, not the farm roster. The Harem hunts its own table.
    if (bot.leaving || endgameBot(bot) || (haremOn() && bot.haremBot) || kazhamRideBusy(bot.charId))
    {
        return false;
    }
    auto* PChar = bot.entity();
    return PChar != nullptr && !bot.citizen && !bot.egFarm && !bot.withPlayer && PChar->PParty == nullptr && PChar->loc.zone != nullptr &&
           !PChar->isDead() && PChar->status == xi::Status::Normal && !PChar->isInEvent() && PChar->GetMLevel() == 75 &&
           recruitByLeader(bot.charId) == nullptr && findRun(bot.charId) == nullptr;
}

auto already(const std::vector<Bot*>& chosen, const Bot* bot) -> bool
{
    return std::ranges::find(chosen, bot) != chosen.end();
}

// Role 0 tank, 1 healer, 2 support. The same partyJob / takeJob a normal party uses, and only a job that is already 75.
auto changeTo(Bot& bot, const uint8 role) -> bool
{
    const auto job = partyJob(bot, role, 75, 75, 75);
    auto*      PChar = bot.entity();
    if (job == 0 || PChar == nullptr || PChar->jobs.job[job] != 75)
    {
        return false;
    }
    return takeJob(bot, job, "party");
}

auto pickExisting(std::vector<Bot*>& pool, std::vector<Bot*>& chosen, const auto& fits, const auto& rankOf) -> Bot*
{
    Bot* best = nullptr;
    int  rank = -1;
    for (auto* bot : pool)
    {
        if (already(chosen, bot) || bot->entity() == nullptr || !fits(bot->entity()->GetMJob()))
        {
            continue;
        }
        const int score = rankOf(bot->entity()->GetMJob());
        if (best == nullptr || score > rank)
        {
            best = bot;
            rank = score;
        }
    }
    return best;
}

auto pickChanged(std::vector<Bot*>& pool, std::vector<Bot*>& chosen, const int role) -> Bot*
{
    for (auto* bot : pool)
    {
        if (!already(chosen, bot) && changeTo(*bot, static_cast<uint8>(role)))
        {
            return bot;
        }
    }
    return nullptr;
}

auto formOne(std::vector<Bot>& online, const timer::time_point now) -> bool
{
    if (!eventFarmOpen())
    {
        return false;
    }
    std::vector<Bot*> pool;
    for (auto& bot : online)
    {
        if (free75(bot))
        {
            pool.push_back(&bot);
        }
    }
    if (pool.size() < 6)
    {
        return false;
    }

    std::vector<Bot*> chosen;
    const auto take = [&](Bot* bot)
    {
        if (bot != nullptr)
        {
            chosen.push_back(bot);
        }
    };
    const auto have = [&](const auto& fits)
    {
        return std::ranges::any_of(chosen, [&](const Bot* bot) { return bot->entity() != nullptr && fits(bot->entity()->GetMJob()); });
    };
    // Current jobs first, so the only white mage is not turned into the tank. Job changes fill what is missing.
    take(pickExisting(pool, chosen, [](const xi::Job job) { return isTank(job); }, [](const xi::Job job) { return tankRank(job); }));
    take(pickExisting(pool, chosen, [](const xi::Job job) { return healRank(job) > 0; }, [](const xi::Job job) { return healRank(job); }));
    take(pickExisting(pool, chosen, [](const xi::Job job) { return job == xi::Job::THF; }, [](const xi::Job) { return 0; }));
    take(pickExisting(pool, chosen, [](const xi::Job job) { return supportJob(job); }, [](const xi::Job) { return 0; }));
    if (!have([](const xi::Job job) { return isTank(job); }))
    {
        if (auto* tank = pickChanged(pool, chosen, 0))
        {
            chosen.insert(chosen.begin(), tank);
        }
    }
    if (!have([](const xi::Job job) { return healRank(job) > 0; }))
    {
        take(pickChanged(pool, chosen, 1));
    }
    if (!have([](const xi::Job job) { return supportJob(job); }))
    {
        take(pickChanged(pool, chosen, 2));
    }
    for (auto* bot : pool)
    {
        if (chosen.size() >= 6)
        {
            break;
        }
        if (!already(chosen, bot))
        {
            chosen.push_back(bot);
        }
    }
    if (chosen.size() < 6 || chosen.front() == nullptr || chosen.front()->entity() == nullptr)
    {
        return false;
    }

    auto* leader = chosen.front();
    beginRecruit(leader->entity(), now);
    auto* rec = recruitByLeader(leader->charId);
    if (rec == nullptr)
    {
        return false;
    }
    rec->farm = true;

    EgRun run;
    run.leaderId = leader->charId;
    run.slot     = static_cast<uint8>(gRuns.size() % 3);
    run.zoneSlot = run.slot;
    run.since    = now;
    std::string line;
    for (auto* bot : chosen)
    {
        if (run.roster.size() == 6)
        {
            break;
        }
        bot->egFarm = true;
        run.roster.push_back(bot->charId);
        if (bot != leader)
        {
            leader->invites.push_back(bot->name);
            noteInvitesChanged();
        }
        auto* PChar = bot->entity();
        const auto job = PChar != nullptr ? static_cast<uint8>(PChar->GetMJob()) : bot->job;
        if (!line.empty())
        {
            line += ", ";
        }
        line += bot->name;
        line += ' ';
        line += jobAbbr(job);
        if (run.roster.size() == 6)
        {
            break;
        }
    }
    run.formLine = std::move(line);
    gRuns.push_back(std::move(run));
    return true;
}

auto recruitRow(const EgRun& run, std::vector<Bot>& online) -> PartyRecruit*
{
    for (auto& bot : online)
    {
        if (std::ranges::find(run.roster, bot.charId) == run.roster.end() || bot.leaving || bot.entity() == nullptr)
        {
            continue;
        }
        if (auto* rec = recruitFor(bot.entity()); rec != nullptr)
        {
            rec->farm = true;
            return rec;
        }
    }
    for (auto& bot : online)
    {
        if (bot.charId == run.leaderId && !bot.leaving && bot.entity() != nullptr)
        {
            beginRecruit(bot.entity(), timer::now());
            if (auto* rec = recruitByLeader(bot.charId))
            {
                rec->farm = true;
                return rec;
            }
        }
    }
    return nullptr;
}

void releaseRun(EgRun& run, std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    uint32            recruitId = 0;
    Bot*              breaker   = nullptr;
    std::vector<Bot*> members;
    for (auto& bot : online)
    {
        if (std::ranges::find(run.roster, bot.charId) == run.roster.end())
        {
            continue;
        }
        bot.egFarm = false;
        bot.egSit  = false;
        bot.invites.clear();
        noteInvitesChanged();
        bot.bazaar.reset();
        bot.activitySpot.reset();
        bot.headingOut  = false;
        bot.returnUntil = {};
        clearPartyArrivalGrace(bot.entity());
        bot.returnCamp.reset();
        bazaarRelease(bot.charId);
        dropOuting(bot.charId);
        members.push_back(&bot);
        if (bot.entity() != nullptr && bot.entity()->PParty != nullptr && bot.entity()->PParty->GetLeader() == bot.entity())
        {
            breaker = &bot;
        }
        if (bot.entity() != nullptr)
        {
            if (auto* rec = recruitFor(bot.entity()); rec != nullptr && rec->farm)
            {
                recruitId = rec->leaderId;
            }
        }
    }
    if (breaker != nullptr)
    {
        disbandParty(*breaker, packets);
    }
    else
    {
        for (auto* bot : members)
        {
            if (bot->entity() != nullptr && bot->entity()->PParty != nullptr)
            {
                disbandParty(*bot, packets);
            }
        }
    }
    if (recruitId == 0)
    {
        for (const auto id : recruitLeaderIds())
        {
            const auto* rec = recruitByLeader(id);
            if (rec != nullptr && rec->farm && (id == run.leaderId || std::ranges::find(run.roster, id) != run.roster.end()))
            {
                recruitId = id;
                break;
            }
        }
    }
    if (recruitId != 0)
    {
        endRecruit(recruitId, now);
    }
}

void refill(EgRun& run, std::vector<Bot>& online)
{
    Bot* leader = nullptr;
    for (auto& bot : online)
    {
        if (bot.charId == run.leaderId)
        {
            leader = &bot;
            break;
        }
    }
    if (leader == nullptr || leader->leaving || leader->entity() == nullptr || !leader->invites.empty())
    {
        return;
    }
    auto* PLead = leader->entity();
    if (PLead->PParty != nullptr && (PLead->PParty->IsFull() || PLead->PParty->members.size() >= 6))
    {
        return;
    }
    if (PLead->PParty != nullptr && PLead->PParty->GetLeader() != nullptr && PLead->PParty->GetLeader()->id != leader->charId)
    {
        return;
    }
    for (const auto id : run.roster)
    {
        if (id == leader->charId)
        {
            continue;
        }
        for (auto& bot : online)
        {
            if (bot.charId != id || bot.leaving || bot.entity() == nullptr || bot.entity()->PParty != nullptr)
            {
                continue;
            }
            leader->invites.push_back(bot.name);
            noteInvitesChanged();
        }
    }
}

void noteFormed(EgRun& run, std::vector<Bot>& online)
{
    if (run.logged || run.formLine.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        if (std::ranges::find(run.roster, bot.charId) == run.roster.end() || bot.entity() == nullptr || bot.entity()->PParty == nullptr)
        {
            continue;
        }
        int count = 0;
        for (const auto* PMember : bot.entity()->PParty->members)
        {
            if (PMember != nullptr && PMember->objtype == TYPE_PC && std::ranges::find(run.roster, PMember->id) != run.roster.end())
            {
                ++count;
            }
        }
        if (count >= 6)
        {
            ShowInfoFmt("bots: eg party {} forms ({})", bot.entity()->PParty->GetPartyID(), run.formLine);
            run.logged = true;
            return;
        }
    }
}

void finishSell(EgRun& run, CCharEntity* PChar)
{
    run.selling  = false;
    run.clock    = false;
    run.campZone = 0;
    run.campName.clear();
    run.finished.clear();
    run.lotted.clear();
    run.zoneSlot = static_cast<uint8>((run.zoneSlot + 1) % std::size(kZones));
    if (auto* rec = PChar != nullptr ? recruitFor(PChar) : nullptr; rec != nullptr)
    {
        rec->atCamp  = false;
        rec->depart  = false;
        rec->campAvg = 0;
    }
}

void endMemberSit(Bot& bot)
{
    bot.egSit = false;
    bot.bazaar.reset();
    bot.activitySpot.reset();
    bazaarRelease(bot.charId);
}

void driveSell(EgRun& run, Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (!run.finished.contains(bot.charId))
    {
        // A town-life sit shares bot.bazaar. It closes first, or the farm sit waits a tick.
        if (!bot.bazaar && !bot.egSit && townBazaarYield(bot, packets, PChar))
        {
            beginFarmSit(bot, PChar, tick);
        }
        if (bot.egSit && bot.bazaar)
        {
            if (!onBazaarSit(bot, packets, PChar, tick))
            {
                endMemberSit(bot);
                run.finished.insert(bot.charId);
            }
        }
        else if (tick >= run.sellSince + kSellCap)
        {
            endMemberSit(bot);
            run.finished.insert(bot.charId);
        }
    }

    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return;
    }
    bool waiting = false;
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && isPoolChar(PMember->id) && std::ranges::find(run.roster, PMember->id) != run.roster.end() &&
            !run.finished.contains(PMember->id))
        {
            waiting = true;
            break;
        }
    }
    if (!waiting || tick >= run.sellSince + kSellCap)
    {
        finishSell(run, PChar);
        bot.nextHeadOut = tick;
    }
}

void lotPool(EgRun& run, Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    auto* PPool = PChar->PTreasurePool;
    if (PPool == nullptr || PChar->isInEvent() || PChar->isDead())
    {
        return;
    }
    const bool passAll = realCompany(PChar);
    const auto& items  = PPool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || PPool->hasLottedItem(PChar, slot) || PPool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        const bool sell = !passAll && canSellId(id);
        if (sell)
        {
            auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
            auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
            lot->TrophyItemIndex   = slot;
            lot->PropertyItemIndex = 0;
            send(bot, packets, *packet);
            const auto key = (static_cast<uint32>(slot) << 16) | id;
            if (run.lotted.insert(key).second)
            {
                ShowInfoFmt("bots: eg party {} lots {}", partyNumber(PChar), itemLabel(id));
            }
        }
        else
        {
            auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
            packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
            send(bot, packets, *packet);
        }
        return;
    }
}

void startSell(EgRun& run, Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    run.selling   = true;
    run.sellSince = tick;
    run.clock     = false;
    run.campZone  = 0;
    run.finished.clear();
    breakCamp(PChar);
    if (auto* rec = recruitFor(PChar))
    {
        rec->depart = false;
        rec->atCamp = false;
    }
    // Holds startHeadOut if this tick still falls through. The sit itself returns before that walk.
    bot.nextHeadOut = tick + kSellCap;
    ShowInfoFmt("bots: eg party {} heads to Jeuno", partyNumber(PChar));
}

void tendCamp(EgRun& run, Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || realCompany(PChar))
    {
        return;
    }
    const auto camp = campSpot(PChar);
    if (!run.clock)
    {
        if (!camp)
        {
            return;
        }
        run.clock    = true;
        run.runUntil = tick + std::chrono::minutes(farmMinutes());
    }
    if (tick >= run.runUntil || bagsTight(PChar))
    {
        startSell(run, bot, PChar, tick);
        return;
    }
    if (camp && PChar->loc.zone != nullptr)
    {
        if (auto* PPlayer = fighterNear(PChar->loc.zone, *camp))
        {
            auto* rec = recruitFor(PChar);
            if (rec == nullptr || !rec->depart)
            {
                ShowInfoFmt("bots: eg party {} yields camp to {}", partyNumber(PChar), PPlayer->getName());
            }
            breakCamp(PChar);
            if (rec != nullptr)
            {
                rec->depart = true;
                rec->atCamp = false;
                noteDepartAsked(PChar->id);
            }
            bot.nextHeadOut = tick;
            run.notedDry    = false;
        }
    }
}

void egCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (next == timer::time_point{} || tick < next)
    {
        if (next == timer::time_point{})
        {
            next = tick + std::chrono::minutes(10);
        }
        return;
    }
    next = tick + std::chrono::minutes(10);
    std::string farming;
    int         selling = 0;
    for (const auto& run : gRuns)
    {
        if (run.selling)
        {
            ++selling;
        }
        else if (run.campZone != 0)
        {
            if (!farming.empty())
            {
                farming += ", ";
            }
            farming += run.campName.empty() ? zoneText(run.campZone, "a camp") : run.campName;
        }
    }
    if (farming.empty())
    {
        farming = "0";
    }
    ShowInfoFmt("bots: eg: parties {}, farming {}, selling {}", gRuns.size(), farming, selling);
}

} // namespace

void egMaintain(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    if (!egOn())
    {
        if (!gRuns.empty())
        {
            auto runs = gRuns;
            gRuns.clear();
            for (auto& run : runs)
            {
                releaseRun(run, online, packets, now);
            }
        }
        return;
    }

    const auto minutes = settingOr<uint32>("bots.PARTY_RECRUIT_MINUTES", 20);
    std::erase_if(gRuns,
                  [&](EgRun& run)
                  {
                      int onlineCount = 0;
                      int inParty     = 0;
                      for (auto& bot : online)
                      {
                          if (std::ranges::find(run.roster, bot.charId) == run.roster.end())
                          {
                              continue;
                          }
                          ++onlineCount;
                          bot.egFarm = true;
                          if (bot.entity() != nullptr && bot.entity()->PParty != nullptr)
                          {
                              ++inParty;
                          }
                      }
                      if (onlineCount == 0)
                      {
                          releaseRun(run, online, packets, now);
                          return true;
                      }
                      if (!run.logged && minutes > 0 && inParty < 6 && now - run.since >= std::chrono::minutes(minutes))
                      {
                          ShowInfoFmt("bots: eg party {} disbands: short for {} minutes", run.leaderId, minutes);
                          releaseRun(run, online, packets, now);
                          return true;
                      }
                      recruitRow(run, online);
                      refill(run, online);
                      noteFormed(run, online);
                      return false;
                  });

    if (static_cast<int>(gRuns.size()) < partyCap())
    {
        formOne(online, now);
    }
    egCensus(now);
}

auto egAct(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!egOn() || !bot.egFarm || PChar == nullptr)
    {
        return false;
    }
    auto* run = findRun(bot.charId);
    if (run == nullptr)
    {
        bot.egFarm = false;
        bot.egSit  = false;
        return false;
    }

    // A real player in the party or the alliance: pass loot, pull nothing new, and follow the fight
    // the party already has. No new camp and no Jeuno until that player is gone.
    if (PChar->PParty != nullptr && realCompany(PChar))
    {
        bot.headingOut  = false;
        bot.returnUntil = {};
        clearPartyArrivalGrace(PChar);
        bot.returnCamp.reset();
        dropOuting(bot.charId);
        if (bot.egSit || bot.bazaar)
        {
            endMemberSit(bot);
        }
        if (run->selling && PChar->PParty->GetLeader() == PChar)
        {
            run->selling = false;
            run->finished.clear();
            run->clock    = true;
            run->runUntil = tick;
        }
        lotPool(*run, bot, packets, PChar);
        return false;
    }

    if (PChar->PParty != nullptr && !run->selling)
    {
        lotPool(*run, bot, packets, PChar);
        tendCamp(*run, bot, PChar, tick);
    }
    if (run->selling)
    {
        // A head-out still on the books would walk them back to the camp they just left.
        bot.headingOut  = false;
        bot.returnUntil = {};
        clearPartyArrivalGrace(PChar);
        bot.returnCamp.reset();
        dropOuting(bot.charId);
        driveSell(*run, bot, packets, PChar, tick);
        if (run->selling)
        {
            return true;
        }
    }
    if (PChar->PParty == nullptr)
    {
        return true;
    }
    return false;
}

auto egAllowsPull(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    if (!egOn() || PChar == nullptr || PMob == nullptr)
    {
        return true;
    }
    const auto* run = findRun(PChar);
    if (run == nullptr)
    {
        return true;
    }
    if (realCompany(PChar) || run->selling || run->campZone == 0 || static_cast<uint16>(PMob->getZone()) != run->campZone)
    {
        return false;
    }
    const auto* target = targetOf(run->campZone, PMob);
    if (target == nullptr)
    {
        return false;
    }
    if (target->ceiling != 0 && PMob->GetMLevel() > target->ceiling)
    {
        return false;
    }
    return PMob->loc.zone == nullptr || !crowded(PMob->loc.zone, PMob);
}

auto egCampCenter(const CCharEntity* PLeader) -> std::optional<Place>
{
    if (!egOn() || PLeader == nullptr)
    {
        return std::nullopt;
    }
    const auto* run = findRun(PLeader);
    if (run == nullptr || run->campZone == 0 || (run->campMid.x == 0.0f && run->campMid.z == 0.0f))
    {
        return std::nullopt;
    }
    return Place{ static_cast<xi::ZoneId>(run->campZone), run->campMid };
}

auto egPlace(CCharEntity* PLeader, const timer::time_point tick) -> std::optional<Place>
{
    if (!egOn() || PLeader == nullptr)
    {
        return std::nullopt;
    }
    auto* run = findRun(PLeader);
    if (run == nullptr || run->selling || realCompany(PLeader))
    {
        return std::nullopt;
    }

    // S415 R37b/c: clusters the camp clock dropped for this party (30 min, by center) are skipped inside
    // pickCluster, so the zone's other clusters are tried; the first one skipped is kept for the hold line.
    std::optional<Place> held;
    for (std::size_t step = 0; step < std::size(kZones); ++step)
    {
        const auto& row = kZones[(run->zoneSlot + step) % std::size(kZones)];
        if (zoneTaken(row.id, *run))
        {
            continue;
        }
        const auto zone = static_cast<xi::ZoneId>(row.id);
        const auto skip = [&](const position_t& mid)
        {
            const bool out = clockDropHeld(PLeader, zone, mid, tick, false);
            if (out && !held)
            {
                held = Place{ zone, mid };
            }
            return out;
        };
        position_t mid{};
        if (const auto camp = pickCluster(row, skip, &mid))
        {
            run->campMid  = mid;
            run->campZone = row.id;
            run->campName = zoneText(row.id, row.name);
            run->zoneSlot = static_cast<uint8>((run->zoneSlot + step) % std::size(kZones));
            run->notedDry = false;
            ShowInfoFmt("bots: eg party {} farms {} at {}", partyNumber(PLeader), camp->second, run->campName);
            return Place{ static_cast<xi::ZoneId>(row.id), camp->first };
        }
    }
    if (held)
    {
        clockDropHeld(PLeader, held->zone, held->pos, tick, true); // no other camp: holding (said once)
        return std::nullopt;
    }
    if (!run->notedDry)
    {
        run->notedDry = true;
        ShowInfoFmt("bots: eg party {} has no open camp", partyNumber(PLeader) != 0 ? partyNumber(PLeader) : run->leaderId);
    }
    return std::nullopt;
}

namespace
{

constexpr auto kLevelCache = std::chrono::seconds(60);

struct LevelCache
{
    timer::time_point  at{};
    std::vector<uint8> levels;
};

struct DutyState
{
    bool asleep{};
    bool woke{};
};

std::map<uint8, LevelCache>  gLevels;
std::map<std::string, DutyState> gDuty;
timer::time_point            gWakeTick{};

auto dutyKey(const uint8 cohort, const std::string_view duty) -> std::string
{
    std::string key;
    key.push_back(static_cast<char>('0' + cohort));
    key.push_back(' ');
    key.append(duty);
    return key;
}

// The current main: char_stats.mlvl, or the loaded GetMLevel() when this process has the body.
// That is the number the entry gates check. char_jobs, bot_pool.level, and the card are not read.
auto levelsOf(const uint8 cohort) -> const std::vector<uint8>&
{
    auto& cache = gLevels[cohort];
    const auto now = timer::now();
    if (cache.at != timer::time_point{} && now < cache.at + kLevelCache)
    {
        return cache.levels;
    }

    std::vector<uint8> levels;
    bool               ok = false;
    if (const auto rset = ([&] {
            BotDbTimer t;
            return db::preparedStmt(
                "SELECT b.charid, s.mlvl "
                "FROM bot_pool b "
                "JOIN char_stats s ON s.charid = b.charid "
                "WHERE b.enabled = 1 AND b.key_bot = ?",
                cohort);
        }()))
    {
        ok = true;
        while (rset->next())
        {
            int level = rset->get<uint8>("mlvl");
            if (auto* PChar = zoneutils::GetChar(rset->get<uint32>("charid")))
            {
                level = static_cast<int>(PChar->GetMLevel());
            }
            levels.push_back(static_cast<uint8>(std::clamp(level, 0, 255)));
        }
    }
    // A failed read keeps the levels already cached and still waits out the minute.
    if (ok)
    {
        cache.levels = std::move(levels);
    }
    cache.at = now;
    return cache.levels;
}

auto membersAtLevel(const uint8 cohort, const uint8 level) -> int
{
    int n = 0;
    for (const auto have : levelsOf(cohort))
    {
        if (have >= level)
        {
            ++n;
        }
    }
    return n;
}

} // namespace

auto endgameDutyReady(const uint8 cohort, const std::string_view duty, const uint8 level) -> bool
{
    if (!endgameWakeOn())
    {
        return true;
    }
    const char* word = cohortWord(cohort);
    if (word == nullptr || duty.empty() || level == 0)
    {
        return false;
    }

    const int  n     = membersAtLevel(cohort, level);
    const bool awake = n >= kEndgameNeed;
    auto&      state = gDuty[dutyKey(cohort, duty)];
    if (!awake)
    {
        if (!state.asleep)
        {
            ShowInfoFmt("bots: {} {} asleep ({}/{} at {})", word, duty, n, kEndgameNeed, static_cast<int>(level));
            state.asleep = true;
            state.woke   = false;
        }
        return false;
    }
    if (!state.woke)
    {
        // The first ready call is not a wake. Log only when this duty had been asleep.
        if (state.asleep)
        {
            ShowInfoFmt("bots: {} {} wakes", word, duty);
        }
        state.woke   = true;
        state.asleep = false;
    }
    return true;
}

void endgameWakeTick(const timer::time_point tick)
{
    if (!endgameWakeOn())
    {
        return;
    }
    if (gWakeTick != timer::time_point{} && tick < gWakeTick)
    {
        return;
    }
    gWakeTick = tick + std::chrono::minutes(1);

    for (const auto& row : cohortRows())
    {
        if (!row.on || row.id == 4)
        {
            continue;
        }
        if (skyOn())
        {
            endgameDutyReady(row.id, "sky", kEndgameLevel);
        }
        if (seaOn())
        {
            endgameDutyReady(row.id, "sea", kEndgameLevel);
        }
        if (dynamisOn())
        {
            endgameDutyReady(row.id, "dynamis", kEndgameLevel);
        }
        if (hourglassOn())
        {
            endgameDutyReady(row.id, "hourglass", kEndgameLevel);
        }
        if (keyAllianceOn())
        {
            endgameDutyReady(row.id, "alliance", kEndgameLevel);
        }
    }
}

} // namespace bots
