//
// Bots module: brings pooled bots online while real players are connected.
//
//   Settings are in settings/bots.lua, the pool in the bot_pool table.
//   Bot characters are created on startup for pool rows that don't have one yet.
//

#include "bots.h"
#include "bot_arrived.h"
#include "bot_ground.h"
#include "bot_recruit.h"
#include "bot_trust_walk.h"
#include "bot_route.h"
#include "bot_presence.h"
#include "bot_path_share.h"
#include "bot_travel_plan.h"

#include "map/lua/lua_base_entity.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/scheduler/scheduler.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/items/item_equipment.h"
#include "map/items/transactions/player_trade.h"
#include "map/ai/helpers/pathfind.h"
#include "map/alliance.h"
#include "map/enmity_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/pet_entity.h"
#include "map/enums/packet_s2c.h"
#include "map/packets/basic.h"
#include "map/party.h"
#include "map/map_constants.h"
#include "map/packet_system.h"
#include "map/enums/party_kind.h"
#include "map/packets/c2s/0x00a_login.h"
#include "map/packets/c2s/0x06e_group_solicit_req.h"
#include "map/packets/c2s/0x074_group_solicit_res.h"
#include "map/persist_batch.h"
#include "map/utils/charutils.h"
#include "map/utils/moduleutils.h"
#include "map/utils/petutils.h"
#include "map/utils/zoneutils.h"
#include "map/status_effect_container.h"
#include "map/map_engine.h"
#include "map/zone.h"

#include <cmath>
#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <map>
#include <optional>
#include <unordered_map>
#include <random>
#include <set>
#include <vector>

#include <fmt/ranges.h>

namespace bots
{

void noteRetiredSettings()
{
    for (const auto key : kRetiredKeys)
    {
        const auto full = std::string("bots.") + std::string(key);
        if (settings::settingsMap.find(std::string_view{ full }) != settings::settingsMap.end())
        {
            ShowInfoFmt("bots: setting {} is retired (always on)", key);
        }
    }
}

namespace
{
struct PrepareTally
{
    int runs{};
    int regear{};
    int level{};
    struct Row
    {
        const char* why{};
        int         n{};
    };
    // The reasons used today fill these rows. A later askRegear name counts as other, so it still shows.
    static constexpr int kRows = 8;
    Row rows[kRows]{};
    int other{};
};

PrepareTally gPrepare{};
} // namespace

void notePrepareRun(const bool fromRegear, const bool fromLevel, const char* why)
{
    ++gPrepare.runs;
    if (fromRegear)
    {
        ++gPrepare.regear;
    }
    else if (fromLevel)
    {
        ++gPrepare.level;
    }
    if (why == nullptr || why[0] == '\0')
    {
        why = fromRegear ? "regear" : "level";
    }
    for (auto& row : gPrepare.rows)
    {
        if (row.why == nullptr)
        {
            row.why = why;
            row.n   = 1;
            return;
        }
        if (std::string_view(row.why) == why)
        {
            ++row.n;
            return;
        }
    }
    ++gPrepare.other;
}

void reportPrepareRuns()
{
    struct Pick
    {
        const char* why{};
        int         n{};
    };
    Pick picks[PrepareTally::kRows + 1]{};
    int  nPicks = 0;
    for (const auto& row : gPrepare.rows)
    {
        if (row.why == nullptr || row.n <= 0)
        {
            continue;
        }
        picks[nPicks++] = { row.why, row.n };
    }
    if (gPrepare.other > 0 && nPicks < PrepareTally::kRows + 1)
    {
        picks[nPicks++] = { "other", gPrepare.other };
    }
    int first  = -1;
    int second = -1;
    int third  = -1;
    for (int i = 0; i < nPicks; ++i)
    {
        const auto ahead = [&](const int pick) { return pick < 0 || picks[i].n > picks[pick].n; };
        if (ahead(first))
        {
            third  = second;
            second = first;
            first  = i;
        }
        else if (ahead(second))
        {
            third  = second;
            second = i;
        }
        else if (ahead(third))
        {
            third = i;
        }
    }
    const auto piece = [&](const int pick) -> std::string
    {
        if (pick < 0)
        {
            return {};
        }
        return fmt::format(", {} {}", picks[pick].why, picks[pick].n);
    };
    ShowInfoFmt("bots: prepare: {} runs ({} regear, {} level){}{}{}", gPrepare.runs, gPrepare.regear, gPrepare.level, piece(first), piece(second),
                piece(third));
    gPrepare = {};
}

} // namespace bots

namespace
{

constexpr auto kPresenceInterval = std::chrono::seconds(5);
constexpr auto kHandoffInterval  = std::chrono::seconds(3); // arrivals and expired handoffs, not every tick
constexpr auto kHandoffBusyRetry = std::chrono::seconds(3); // zone pass may still hold them; try the row again after this
constexpr auto kBalanceInterval  = std::chrono::seconds(30);
constexpr auto kGroupingInterval = bots::kGroupingInterval; // one recruit step: an invite, or a new party
constexpr auto kSlowStep         = std::chrono::milliseconds(200);
constexpr auto kCrowdWait        = std::chrono::minutes(3); // over the nation cap: wait, then log in anyway

// A party fills by walking (and zoning) to the leader, not by already standing together. One invite each recruit pass.
constexpr uint8 kHealerLevel = 15; // at this level and up, a party wants a healer; below it, the healer slot is skipped

constexpr auto kSeekInviteDelay = std::chrono::seconds(5); // the tell, then the invite
constexpr auto kSeekerCooldown  = std::chrono::minutes(15);
constexpr auto kLeaderCooldown  = std::chrono::minutes(40);
// First-login prepares and sorts. Two per 400 ms tick finishes a thousand bots in about three
// minutes, which is inside the ramp, and a tick never runs the whole wave.
constexpr int  kLoginPrepareBudget = 2;
constexpr int  kLoginSortBudget    = 2;

// Same order partyHealer uses. It needs a party, and these bots are not in one yet.
auto healerRank(const xi::Job job) -> int
{
    return job == xi::Job::WHM ? 2 : job == xi::Job::RDM || job == xi::Job::SCH ? 1 : 0;
}

// One support after the healer: red mage, bard, corsair, geomancer. A red mage taken as the healer does not fill this.
auto isSupportJob(const xi::Job job) -> bool
{
    return job == xi::Job::RDM || job == xi::Job::BRD || job == xi::Job::COR || job == xi::Job::GEO;
}

// Same order mainTank uses, so the bot who leads is the one the party will treat as the tank.
auto tankScore(const xi::Job job) -> int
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

auto chooseLeader(const std::vector<bots::Bot*>& cluster) -> bots::Bot*
{
    bots::Bot* tank = nullptr;
    for (auto* bot : cluster)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr || !bots::isTank(PChar->GetMJob()))
        {
            continue;
        }
        const auto score = tankScore(PChar->GetMJob());
        if (tank == nullptr || score > tankScore(tank->entity()->GetMJob()) ||
            (score == tankScore(tank->entity()->GetMJob()) && PChar->GetMLevel() > tank->entity()->GetMLevel()))
        {
            tank = bot;
        }
    }
    if (tank != nullptr)
    {
        return tank;
    }

    bots::Bot* highest = nullptr;
    for (auto* bot : cluster)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr)
        {
            continue;
        }
        if (highest == nullptr || PChar->GetMLevel() > highest->entity()->GetMLevel())
        {
            highest = bot;
        }
    }
    return highest;
}

// In the party's band. `center` is the leader's level when recruiting started; lo and hi are the party as it is.
// lo > hi when the only member is the leader and the caller passes the leader's level as both.
auto nearLeader(bots::Bot* leader, const std::vector<bots::Bot*>& bots, const int center, const int lo, const int hi) -> std::vector<bots::Bot*>
{
    std::vector<bots::Bot*> near;
    if (leader->entity() == nullptr)
    {
        return near;
    }
    for (auto* bot : bots)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr)
        {
            continue;
        }
        if (bot == leader || bots::fitsBand(center, lo, hi, static_cast<int>(PChar->GetMLevel())))
        {
            near.push_back(bot);
        }
    }
    return near;
}

// What the party already has. A red mage counted as the healer does not also count as the support.
struct Roles
{
    bool tank{};
    bool healer{};
    bool support{};
    int  highest{};
};

// One member. healer is set as soon as that slot is taken, so a later red mage counts as support.
// The caller skips a null. This reads the job and the level.
void foldRole(Roles& roles, const CBattleEntity* PMember)
{
    const auto job = PMember->GetMJob();
    roles.highest  = std::max(roles.highest, static_cast<int>(PMember->GetMLevel()));
    if (bots::isTank(job))
    {
        roles.tank = true;
    }
    if (healerRank(job) > 0 && !roles.healer)
    {
        roles.healer = true;
    }
    else if (isSupportJob(job))
    {
        roles.support = true;
    }
}

auto rolesOf(const std::vector<bots::Bot*>& group) -> Roles
{
    Roles roles;
    for (const auto* bot : group)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr)
        {
            continue;
        }
        foldRole(roles, PChar);
    }
    return roles;
}

// Party members, or the character alone when they have no party.
// seedHighest keeps the leader's level when the member list is empty (the LFM line).
// A party fold that starts from 0 leaves an empty member list at 0.
auto rolesOfChar(const CCharEntity* PChar, const bool seedHighest) -> Roles
{
    Roles roles;
    if (seedHighest)
    {
        roles.highest = static_cast<int>(PChar->GetMLevel());
    }
    if (PChar->PParty == nullptr)
    {
        foldRole(roles, PChar);
    }
    else
    {
        for (const auto* PMember : PChar->PParty->members)
        {
            if (PMember != nullptr && bots::fillerBotsOn() && bots::isFillerChar(PMember->id))
            {
                continue;
            }
            foldRole(roles, PMember);
        }
    }
    return roles;
}

// Tank, then a healer from 15 up, then one support, then damage. Best of that slot: tank score, healer rank, puller rank.
auto pickRole(const Roles& roles, const std::vector<bots::Bot*>& candidates, const int center, const int lo, const int hi, const bool preferMeet = false,
              const xi::ZoneId meetTown = {}, const xi::ZoneId meetDoor = {}, const xi::ZoneId meetDoor2 = {}) -> bots::Bot*
{
    const bool wantHealer = roles.highest >= kHealerLevel && !roles.healer;
    enum class Slot : uint8
    {
        Tank,
        Healer,
        Support,
        Any
    };
    std::vector<Slot> slots;
    if (!roles.tank)
    {
        slots.push_back(Slot::Tank);
    }
    if (wantHealer)
    {
        slots.push_back(Slot::Healer);
    }
    if (!roles.support)
    {
        slots.push_back(Slot::Support);
    }
    slots.push_back(Slot::Any);

    // true when a is the better fill. Puller rank is lower-is-better, the same order fillParty used to sort by.
    // A bot already walking to this band's meet wins a tie of that rank when RECRUIT_NEAR asks.
    // A bot already waiting in one of those zones (no walk left) wins it too.
    const auto meetWalker = [&](const bots::Bot* one) -> bool
    {
        if (!preferMeet || one == nullptr)
        {
            return false;
        }
        const auto listed = [&](const xi::ZoneId zone)
        {
            return static_cast<uint16>(zone) != 0 && (zone == meetTown || zone == meetDoor || zone == meetDoor2);
        };
        const auto* POne    = one->entity();
        const bool  walking = one->partyMeet && listed(one->partyMeet->zone);
        const bool  waiting = !one->partyMeet && POne != nullptr && POne->loc.zone != nullptr && listed(POne->getZone());
        return bots::recruitToMeet(walking, waiting);
    };
    const auto better = [&](const bots::Bot* a, const bots::Bot* b, const Slot slot) -> bool
    {
        auto* PCharA = a->entity();
        auto* PCharB = b->entity();
        int   ra     = 0;
        int   rb     = 0;
        bool  lower  = false;
        if (slot == Slot::Healer)
        {
            ra = healerRank(PCharA->GetMJob());
            rb = healerRank(PCharB->GetMJob());
        }
        else if (slot == Slot::Tank)
        {
            ra = tankScore(PCharA->GetMJob());
            rb = tankScore(PCharB->GetMJob());
        }
        else
        {
            ra    = bots::pullerRank(PCharA->GetMJob(), PCharA->GetMLevel());
            rb    = bots::pullerRank(PCharB->GetMJob(), PCharB->GetMLevel());
            lower = true;
        }
        // Rank, then (RECRUIT_NEAR) heading to the meet, then level. meetWalker is only asked on a rank tie.
        const bool tie = ra == rb && preferMeet;
        return bots::recruitBetter(ra, rb, lower, preferMeet, tie && meetWalker(a), tie && meetWalker(b), static_cast<int>(PCharA->GetMLevel()),
                                   static_cast<int>(PCharB->GetMLevel()));
    };

    for (const auto slot : slots)
    {
        bots::Bot* best     = nullptr;
        bots::Bot* fallback = nullptr;
        for (auto* bot : candidates)
        {
            auto* PChar = bot->entity();
            if (PChar == nullptr)
            {
                continue;
            }
            const auto job   = PChar->GetMJob();
            const bool tank  = bots::isTank(job);
            const bool heal  = healerRank(job) > 0;
            const bool supp  = isSupportJob(job);
            const bool fills = slot == Slot::Tank ? tank : slot == Slot::Healer ? heal : slot == Slot::Support ? supp : !tank && !heal && !supp;
            if (fills && (best == nullptr || better(bot, best, slot)))
            {
                best = bot;
            }
            if (slot == Slot::Any && (fallback == nullptr || better(bot, fallback, slot)))
            {
                fallback = bot;
            }
        }
        if (slot != Slot::Any)
        {
            if (best != nullptr)
            {
                return best;
            }
            // Nobody here is that role. A bot in town may change to a job it already has, if that level fits the band.
            if (bots::settingOr<bool>("bots.JOB_CHANGE", false))
            {
                bots::Bot* bestChange = nullptr;
                uint8      changeJob  = 0;
                int        bestRank   = -1;
                int        bestLevel  = -1;
                const auto role       = slot == Slot::Tank ? static_cast<uint8>(0) : slot == Slot::Healer ? static_cast<uint8>(1) : static_cast<uint8>(2);
                for (auto* candidate : candidates)
                {
                    const auto job = bots::partyJob(*candidate, role, center, lo, hi);
                    if (job == 0 || candidate->entity() == nullptr)
                    {
                        continue;
                    }
                    const auto level = static_cast<int>(candidate->entity()->jobs.job[job]);
                    const int  rank  = slot == Slot::Healer ? healerRank(static_cast<xi::Job>(job))
                                       : slot == Slot::Tank ? tankScore(static_cast<xi::Job>(job))
                                                            : 0;
                    if (bestChange == nullptr || rank > bestRank || (rank == bestRank && level > bestLevel))
                    {
                        bestChange = candidate;
                        changeJob  = job;
                        bestRank   = rank;
                        bestLevel  = level;
                    }
                }
                if (bestChange != nullptr && bots::takeJob(*bestChange, changeJob, "party"))
                {
                    return bestChange;
                }
            }
        }
        else
        {
            return best != nullptr ? best : fallback;
        }
    }
    return nullptr;
}

// S415 R25 (PARTY_LOCAL_FIRST): the best healer among candidates already in the band: a main job that casts Cure at its
// level (bot_party_comp.h; WHM, then RDM/SCH, then PLD), then the higher level. nullptr: none. Candidates come in char
// id order, which breaks what is left. S415 R42: only candidates partycomp::healerWanted takes for this party (a party
// whose healers are all low takes only one that is not low).
auto pickHealer(const std::vector<bots::Bot*>& candidates, const bots::partycomp::Comp& comp) -> bots::Bot*
{
    const auto rank = [](const xi::Job job) { return job == xi::Job::WHM ? 3 : job == xi::Job::RDM || job == xi::Job::SCH ? 2 : job == xi::Job::PLD ? 1 : 0; };
    bots::Bot* best = nullptr;
    for (auto* bot : candidates)
    {
        const auto* PChar = bot != nullptr ? bot->entity() : nullptr;
        if (PChar == nullptr || !bots::partycomp::healerWanted(comp, static_cast<std::uint8_t>(PChar->GetMJob()), static_cast<int>(PChar->GetMLevel())))
        {
            continue;
        }
        const auto* PBest = best != nullptr ? best->entity() : nullptr;
        if (PBest == nullptr || rank(PChar->GetMJob()) > rank(PBest->GetMJob()) ||
            (rank(PChar->GetMJob()) == rank(PBest->GetMJob()) && PChar->GetMLevel() > PBest->GetMLevel()))
        {
            best = bot;
        }
    }
    return best;
}

// Tank, then one healer (from 15 up), then one support, then damage dealers, up to 6.
// A party of one is the leader on their own: recruiting invites the rest, it does not wait for a healer to already be standing there.
auto fillParty(const std::vector<bots::Bot*>& pool) -> std::vector<bots::Bot*>
{
    auto* leader = chooseLeader(pool);
    if (leader == nullptr || leader->entity() == nullptr)
    {
        return {};
    }

    const int  center = static_cast<int>(leader->entity()->GetMLevel());
    const auto near   = nearLeader(leader, pool, center, center, center);

    std::vector<bots::Bot*> group{ leader };
    std::vector<bots::Bot*> rest;
    for (auto* bot : near)
    {
        if (bot != leader)
        {
            rest.push_back(bot);
        }
    }
    while (group.size() < 6)
    {
        int lo = center;
        int hi = center;
        for (const auto* member : group)
        {
            if (member->entity() == nullptr)
            {
                continue;
            }
            lo = std::min(lo, static_cast<int>(member->entity()->GetMLevel()));
            hi = std::max(hi, static_cast<int>(member->entity()->GetMLevel()));
        }
        auto* next = pickRole(rolesOf(group), rest, center, lo, hi);
        if (next == nullptr)
        {
            break;
        }
        group.push_back(next);
        std::erase(rest, next);
    }
    return group;
}

auto partyFrom(bots::Bot* seed, const std::vector<bots::Bot*>& zoneBots) -> std::vector<bots::Bot*>
{
    if (seed->entity() == nullptr)
    {
        return {};
    }
    const int  center = static_cast<int>(seed->entity()->GetMLevel());
    const auto around = nearLeader(seed, zoneBots, center, center, center);
    return fillParty(around);
}

auto jobAbbr(const xi::Job job) -> std::string
{
    static constexpr std::array<const char*, 23> jobs = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    const auto index = static_cast<std::size_t>(job);
    const auto abbr  = index < jobs.size() && jobs[index][0] != '\0' ? std::string(jobs[index]) : std::string("DD");
    return bots::lowerCase(abbr);
}

// chars.nation, readable before the character is loaded. 0 San d'Oria, 1 Bastok, 2 Windurst. 255: not known.
auto charNation(const uint32 charId) -> uint8
{
    if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT nation FROM chars WHERE charid = ?", charId);
    }()); rset && rset->next() && !rset->isNull("nation"))
    {
        const auto nation = rset->get<uint8>("nation");
        if (nation < 3)
        {
            return nation;
        }
    }
    return 255;
}

auto zoneText(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return bots::prettyName(PZone->getName());
    }
    return fmt::format("{}", static_cast<uint16>(zone));
}

// A cutscene, or a gather trade that has not opened one yet. Destroying the character here, or zoning it,
// leaves the event (or the trade that is about to open one) pointing at a character that is gone.
auto inCutscene(const bots::Bot& bot) -> bool
{
    const auto* PChar = bot.entity();
    return PChar != nullptr && (PChar->isInEvent() || (bot.gather && bot.gather->waiting));
}

// The logout branch of removeCharFromZone. The zone pass skips it when a zone change already
// in flight finishes as Disappear instead of Shutdown.
void releaseParty(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }

    if (PChar->PParty->m_PAlliance != nullptr)
    {
        if (PChar->PParty->GetLeader() == PChar)
        {
            if (PChar->PParty->HasOnlyOneMember())
            {
                if (PChar->PParty->m_PAlliance->hasOnlyOneParty())
                {
                    PChar->PParty->m_PAlliance->dissolveAlliance();
                }
                else
                {
                    PChar->PParty->m_PAlliance->removeParty(PChar->PParty);
                }
            }
            else
            {
                PChar->PParty->RemoveMember(PChar);
            }
        }
        else
        {
            PChar->PParty->RemoveMember(PChar);
        }
    }
    else
    {
        PChar->PParty->RemoveMember(PChar);
    }
}

struct RecruitKeep
{
    bool   keep{ false };
    uint32 partyId{ 0 };
};

// Read before removeCharFromZone. That call's Shutdown branch clears PParty, so a later read is always false.
auto recruitKeep(const CCharEntity* PChar, const uint32 charId) -> RecruitKeep
{
    RecruitKeep out;
    if (PChar == nullptr || PChar->PParty == nullptr || bots::recruitByLeader(charId) == nullptr)
    {
        return out;
    }

    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != PChar && PMember->objtype == TYPE_PC && bots::isPoolChar(PMember->id))
        {
            out.keep = true;
            break;
        }
    }
    if (out.keep)
    {
        if (const auto* rec = bots::recruitByLeader(charId); rec != nullptr && rec->partyId == 0)
        {
            out.partyId = PChar->PParty->GetPartyID();
        }
    }
    return out;
}

// writeZero is the handoff path: it still stores party id 0 and notes the change.
// Logout leaves a 0 id untouched.
void applyRecruit(const bots::Bot& bot, const bool keep, const uint32 partyId, const bool writeZero)
{
    // Logout noted the stay member while this bot still led. Shutdown has since passed the lead (or repairZonedLogout
    // has). The rows move here, before the next think, including when the recruit row is kept.
    bots::takeLeadDryStay(bot.charId, true);
    if (keep)
    {
        if (auto* rec = bots::recruitByLeader(bot.charId); rec != nullptr && rec->partyId == 0 && (partyId != 0 || writeZero))
        {
            rec->partyId = partyId;
            bots::noteRecruitChanged();
        }
    }
    else
    {
        bots::dropRecruit(bot.charId);
    }
}

// Allies are not in the mob list DecreaseZoneCounter walks, so a logout does not clear them.
// Another character's event can also still name this one. Both are raw pointers.
// PZone is the zone they were in: loc.zone is null by the time a deferred free runs.
void clearOutsideRefs(CCharEntity* PChar, CZone* PZone)
{
    if (PChar == nullptr || PZone == nullptr)
    {
        return;
    }

    const auto dropAlly = [PChar](CMobEntity* PAlly)
    {
        if (PAlly == nullptr || PAlly->PEnmityContainer == nullptr)
        {
            return;
        }
        PAlly->PEnmityContainer->LogoutReset(PChar->id);
        if (PAlly->battleTarget() == PChar)
        {
            PAlly->setBattleTarget(std::nullopt);
        }
    };

    const auto forget = [PChar](auto* info)
    {
        if (info != nullptr && info->targetEntity == PChar)
        {
            info->targetEntity = nullptr;
        }
    };
    const auto dropEvents = [&](CCharEntity* POther)
    {
        if (POther == nullptr || POther == PChar)
        {
            return;
        }
        forget(POther->currentEvent);
        forget(POther->eventPreparation);
        for (auto* info : POther->eventQueue)
        {
            forget(info);
        }
    };

    if (PChar->PInstance != nullptr)
    {
        PZone->ForEachAllyInstance(PChar, dropAlly);
        PZone->ForEachCharInstance(PChar, dropEvents);
    }
    else
    {
        PZone->ForEachAlly(dropAlly);
        PZone->ForEachChar(dropEvents);
    }
}

// DecreaseZoneCounter's pet block, run before the pet tick can delete a Disappear pet.
// The zone pass then sees PPet null and does not despawn a pet that is already gone.
void quietFollowers(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }

    if (PChar->PPet != nullptr && PChar->PPet->objtype != TYPE_PET)
    {
        petutils::DespawnPet(PChar);
    }

    if (PChar->PPet != nullptr)
    {
        auto* PPet = static_cast<CPetEntity*>(PChar->PPet);
        charutils::BuildingCharPetAbilityTable(PChar, PPet, 0);

        if (PChar->PPet->isCharmed)
        {
            petutils::DespawnPet(PChar);
        }
        else
        {
            PChar->PPet->status = xi::Status::Disappear;
            if (PPet->getPetType() == PET_TYPE::AVATAR)
            {
                PChar->setModifier(xi::Mod::AVATAR_PERPETUATION, 0);
            }
        }

        if (PChar->shouldPetPersistThroughZoning())
        {
            PChar->setPetZoningInfo();
        }

        if (PChar->PPet != nullptr)
        {
            if (PChar->PPet->PAI != nullptr)
            {
                PChar->PPet->PAI->Disengage();
            }
            PChar->PPet->PMaster = nullptr;

            const auto petId = PChar->PPet->id;
            auto*      PLive = PChar->PPet;
            const auto clearMob = [petId](CMobEntity* PMob)
            {
                if (PMob != nullptr && PMob->PEnmityContainer != nullptr)
                {
                    PMob->PEnmityContainer->Clear(petId);
                }
            };
            const auto despawn = [PLive](CCharEntity* POther)
            {
                if (POther == nullptr)
                {
                    return;
                }
                auto itr = POther->SpawnPETList.find(PLive->id);
                if (itr != POther->SpawnPETList.end())
                {
                    POther->SpawnPETList.erase(itr);
                    POther->updateEntityPacket(PLive, ENTITY_DESPAWN, UPDATE_NONE);
                }
            };

            if (PChar->PInstance != nullptr)
            {
                PChar->loc.zone->ForEachMobInstance(PChar, clearMob);
                PChar->loc.zone->ForEachCharInstance(PChar, despawn);
            }
            else
            {
                PChar->loc.zone->ForEachMob(clearMob);
                PChar->loc.zone->ForEachChar(despawn);
            }

            PChar->PPet->PMaster = nullptr;
            PChar->PPet          = nullptr;
        }
    }

    if (!PChar->PTrusts.empty())
    {
        PChar->ClearTrusts();
    }
}

} // namespace

// "LFM 18-24, need WHM + 2 DD". Empty when the party is already full. Role names are the job that slot is usually filled by.
auto bots::lfmLine(const CCharEntity* PChar, const uint8 center) -> std::string
{
    if (PChar == nullptr)
    {
        return {};
    }

    const auto roles = rolesOfChar(PChar, true);
    const int  count = PChar->PParty == nullptr ? 1 : static_cast<int>(PChar->PParty->members.size());
    if (count >= 6)
    {
        return {};
    }

    const auto [lo, hi] = bots::partyBandRange(static_cast<int>(center));
    const bool wantHealer = roles.highest >= kHealerLevel && !roles.healer;

    std::vector<std::string> need;
    if (!roles.tank)
    {
        need.emplace_back("PLD");
    }
    if (wantHealer)
    {
        need.emplace_back("WHM");
    }
    if (!roles.support)
    {
        need.emplace_back("BRD");
    }
    const int open     = 6 - count;
    const int reserved = (!roles.tank ? 1 : 0) + (wantHealer ? 1 : 0) + (!roles.support ? 1 : 0);
    const int dd = std::max(0, open - reserved);
    if (dd == 1)
    {
        need.emplace_back("1 DD");
    }
    else if (dd > 1)
    {
        need.emplace_back(fmt::format("{} DD", dd));
    }
    if (need.empty())
    {
        return {};
    }

    std::string listed;
    for (std::size_t i = 0; i < need.size(); ++i)
    {
        if (i != 0)
        {
            listed += " + ";
        }
        listed += need[i];
    }
    return fmt::format("LFM {}-{}, need {}", lo, hi, listed);
}

class BotModule;

namespace
{
BotModule* gModule = nullptr;

// Zones the cut ran in, and SpawnPCList entries dropped on a first clear, since the last minute line.
std::set<uint16> quietZoneIds;
uint64           quietSpawnDropped = 0;

// think() reads these four off the bot's own list. Everything else on that list is for a client.
auto quietKeep(const uint16 type) -> bool
{
    switch (static_cast<PacketS2C>(type))
    {
        case PacketS2C::GP_SERV_COMMAND_CHAT_STD:
        case PacketS2C::GP_SERV_COMMAND_MOTIONMES:
        case PacketS2C::GP_SERV_COMMAND_PARTYREQ:
        case PacketS2C::GP_SERV_COMMAND_BATTLE_MESSAGE:
            return true;
        default:
            return false;
    }
}

// Drop position, appearance, and action packets already queued, when think() will not run
// this tick. think() pops the list itself and keeps the same four types. popPacket clears
// the entity-update map and a pending 0x5B. Kept packets go back through pushPacket; those
// four are not ITEM_MAX, so the wardrobe hook does not run again.
void quietDrain(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->isPacketListEmpty())
    {
        return;
    }

    std::vector<std::unique_ptr<CBasicPacket>> keep;
    while (!PChar->isPacketListEmpty())
    {
        auto packet = PChar->popPacket();
        if (packet == nullptr)
        {
            continue;
        }
        if (quietKeep(packet->getType()))
        {
            keep.push_back(std::move(packet));
        }
    }
    for (auto& packet : keep)
    {
        PChar->pushPacket(std::move(packet));
    }
}

// SpawnPCList is who this bot would be shown updates for. Empty, UpdateEntityPacket's
// hasEntitySpawned check and the 0x028 spawn-list check do not copy those onto this bot.
// PushPacket still walks the zone. SpawnMOBList stays: aggro and mob AoE read it.
// No despawn packet, because a bot has no client. The list is full on the first clear
// and empty after that, until a zone-in runs TryAdd, so that size is the minute line.
// Only UPDATE_POS is cleared. PostTick sends GP_SERV_COMMAND_GROUP_ATTR to the alliance
// when UPDATE_HP is set, including a real player in another zone on this map. A
// movement-only mask becomes 0, so the spatial walk does not run for a bot that only moved.
void quietRelease(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (const auto listed = PChar->SpawnPCList.size(); listed != 0)
    {
        quietSpawnDropped += static_cast<uint64>(listed);
    }
    PChar->SpawnPCList.clear();
    PChar->updatemask &= static_cast<uint8>(~UPDATE_POS);
    if (PChar->loc.zone != nullptr)
    {
        quietZoneIds.insert(static_cast<uint16>(PChar->getZone()));
    }
}

auto takeQuietReport() -> std::pair<uint32, uint64>
{
    const auto report = std::make_pair(static_cast<uint32>(quietZoneIds.size()), quietSpawnDropped);
    quietZoneIds.clear();
    quietSpawnDropped = 0;
    return report;
}

} // namespace

class BotModule : public CPPModule
{
    friend auto bots::zonePassHolds(uint32 charId) -> bool;

    // Why a bot is waiting to log out. The save runs in drainLogouts, not at the moment it was decided.
    enum class LogoutWhy : uint8
    {
        OverCap,  // one free bot a second while real players are on and the cap is exceeded
        Empty,    // no real players left: everyone, after LOGOUT_GRACE
        Session,
        Rotate,
        ZoneFail, // enterZone failed; force, and do not try to zone in again
    };

    struct LogoutRequest
    {
        uint32    charId{};
        LogoutWhy why{};
        bool      force{};
    };

    // Saved at defer time. loc.zone is null by the time the free runs.
    struct HeldLogout
    {
        CZone*     zone{ nullptr };
        xi::ZoneId zoneId{};
        xi::ZoneId prevZone{};
        position_t pos{};
        uint16     boundary{};
        bool       keepRecruit{ false };
        uint32     partyId{ 0 };
    };

    void OnInit() override
    {
        gModule = this;
        bots::noteRetiredSettings();
        enabled_ = bots::settingOr<bool>("bots.ENABLED", false);
        if (!enabled_)
        {
            ShowInfo("bots: disabled (settings/bots.lua)");
            return;
        }

        packets_ = std::make_unique<PacketSystem>();

        bots::ensureSchema();
        const auto split = bots::prepareSplit();
        bots::clearStaleState(split.port, split.split);
        pool_ = bots::loadPool();
        bots::notePilotPool(pool_);
        // SG: before Harem and Keystone, which skip a Sage row. Off, nothing is read or flagged.
        bots::flagSages(pool_);
        bots::flagCrafters(pool_);
        bots::flagFillers(pool_);
        bots::flagSubhelpers(pool_);
        if (bots::haremOn())
        {
            bots::flagHarem(pool_);
        }
        if (bots::keyBotsOn())
        {
            bots::flagKeyBots(pool_);
        }
        bots::ensureLinkshell();
        bots::noteShellLeaders(pool_);

        std::array<std::size_t, 5> flagged{};
        poolAt_.clear();
        std::size_t poolIndex = 0;
        for (const auto& entry : pool_)
        {
            poolIds_.insert(entry.charId);
            poolAt_.emplace(entry.charId, poolIndex);
            ++poolIndex;
            bots::registerPoolChar(entry.charId);
            if (entry.keyBot)
            {
                bots::registerKeyChar(entry.charId);
                ++flagged[1];
            }
            if (entry.cohort == 2)
            {
                ++flagged[2];
                if (bots::jpBotsOn())
                {
                    bots::registerJpChar(entry.charId);
                }
            }
            if (entry.cohort == 3)
            {
                ++flagged[3];
                if (bots::windyBotsOn())
                {
                    bots::registerWindyChar(entry.charId);
                }
            }
            if (entry.cohort == 4)
            {
                ++flagged[4];
                if (bots::haremOn())
                {
                    bots::registerHaremChar(entry.charId);
                }
            }
            poolNames_.insert(entry.name);
        }

        bots::startChat();
        bots::loadTradeData();
        bots::loadShopData();
        bots::warmFootReach();
        if (bots::campTableWikiOn())
        {
            bots::warmWikiCampReach();
        }
        if (bots::zonePresenceOn())
        {
            bots::presenceWarm();
        }
        bots::buildCampSpots();
        bots::loadCampMarks();

        // SG: the server module player_linkshell.lua asks this so a pool bot is not given the players' pearl.
        lua.set_function("BotsIsPoolChar",
                         [](const uint32 charId)
                         {
                             return bots::isPoolChar(charId);
                         });

        // For the !bots and !rotatebots commands (bot_commands.lua).
        lua.set_function("BotsStatus",
                         [this]()
                         {
                             return sol::as_table(status());
                         });
        lua.set_function("BotsInspect",
                         [this](const std::string& name)
                         {
                             const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& b) { return bots::lowerCase(b.name) == bots::lowerCase(name); });
                             return sol::as_table(bot != online_.end() ? bots::inspect(*bot) : std::vector<std::string>{ fmt::format("No bot called {} is online.", name) });
                         });
        lua.set_function("BotsRotate",
                         [this](const sol::optional<uint32> count)
                         {
                             return sol::as_table(rotate(count.value_or(0)));
                         });
        // !botcamp. The character name is all this keeps. The account is not read.
        lua.set_function("BotsCamp",
                         [](CLuaBaseEntity* player, const sol::optional<std::string>& line)
                         {
                             if (player == nullptr || player->GetBaseEntity() == nullptr || player->GetBaseEntity()->objtype != TYPE_PC)
                             {
                                 return sol::as_table(std::vector<std::string>{ "!botcamp needs a character." });
                             }
                             auto* PChar = static_cast<CCharEntity*>(player->GetBaseEntity());
                             return sol::as_table(bots::botCampLines(PChar->getName(), static_cast<uint16>(PChar->getZone()),
                                                                     PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z, line.value_or("")));
                         });

        ShowInfoFmt("bots: map {} serves {} zones, owns bots in {} of them", split.port, split.zones, split.botZones);
        if (split.split)
        {
            ShowInfoFmt("bots: split mode: {} map processes share the pool", split.processes);
        }
        ShowInfoFmt("bots: {} in the pool, up to {} online", pool_.size(), bots::localOnlineCap());
        for (const auto& row : bots::cohortRows())
        {
            if (row.on)
            {
                ShowInfoFmt("bots: {}: 0/{} online, {} 0 wearing", row.census, flagged[row.id], row.word);
            }
        }
    }

    // One interval. A later zone-in does not schedule a second. The time-server tick does not
    // start it: that path has no player session, and the scheduler is not read from layout.
    void startTick(Scheduler* scheduler)
    {
        if (!enabled_ || tickToken_ || scheduler == nullptr)
        {
            return;
        }
        scheduler_ = scheduler;
        ShowInfo("bots: tick started (player zone-in)");
        tickToken_.emplace(scheduler_->intervalOnMainThread(kLogicUpdateInterval,
                                                            [this]()
                                                            {
                                                                tick();
                                                            }));
    }

    // Split: stamp this port on the time-server tick, which runs with no player here.
    // The bot tick does not, so a quiet map would otherwise look dead.
    void OnTimeServerTick() override
    {
        if (!enabled_)
        {
            return;
        }
        bots::noteMapBeat();
    }

    // The engine's scheduler is only reachable through a real player's session: LSB keeps CZone's and
    // MapEngine's out of a module's reach, and reading them by layout would break on any LSB update.
    // So the pool starts at the first real zone-in (on the test server, the VanaCams camera character).
    void OnCharZoneIn(CCharEntity* PChar) override
    {
        if (!enabled_ || tickToken_ || PChar == nullptr || poolIds_.contains(PChar->id) || !PChar->PSession || !PChar->PSession->scheduler)
        {
            return;
        }
        startTick(PChar->PSession->scheduler);
    }

    // Records pushes while a panel GM command is in call(), so a reused packet address is not an old reply.
    void OnPushPacket(CCharEntity* PChar, const std::unique_ptr<CBasicPacket>& packet) override
    {
        bots::notePanelPush(PChar, packet.get());
        bots::noteCrafterTrade(PChar, packet.get());
    }

    // A real player's party invite pulls the bot out of whatever party it's in, so the invite can land.
    // An alliance invite is left alone when ALLIANCE is on and this bot already leads a party.
    auto OnIncomingPacket(MapSession* PSession, CCharEntity* PChar, CBasicPacket& packet) -> bool override
    {
        // S415 R36 (bug fix, no switch): a real player's accept of a pool bot's party invite is checked first; one that
        // would insert the bot's accounts_parties row twice is held (bots::holdPlayerAccept).
        if (enabled_ && PChar != nullptr && !poolIds_.contains(PChar->id) &&
            packet.getType() == static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_SOLICIT_RES) &&
            packet.as<GP_CLI_COMMAND_GROUP_SOLICIT_RES>()->Res == static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_SOLICIT_RES_RES::Accept) &&
            bots::holdPlayerAccept(PChar))
        {
            return true;
        }
        if (!enabled_ || packet.getType() != static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_SOLICIT_REQ) || poolIds_.contains(PChar->id))
        {
            return false;
        }

        auto*      invite = packet.as<GP_CLI_COMMAND_GROUP_SOLICIT_REQ>();
        const auto it     = std::ranges::find_if(online_,
                                                 [&](const auto& bot)
                                                 {
                                                     return bot.charId == invite->UniqueNo;
                                                 });

        if (it == online_.end() || it->entity() == nullptr)
        {
            return false;
        }

        // Shutdown is set and think will not accept. Leaving now would break the party for an invite that never lands.
        if (leaving(*it))
        {
            return false;
        }

        if (it->citizen || bots::subhelpBot(*it))
        {
            return false;
        }

        // An invite from a search result goes out as an alliance invite when the target leads a party.
        // ALLIANCE off: that is still rewritten to a party invite. On: a bot who leads its party keeps it,
        // when the inviter is a real player or their party has one. A full alliance loses one bot party first.
        if (invite->Kind == PartyKind::Alliance)
        {
            // Left as an alliance invite. think() declines it once for a bot who is not Keystone or JP.
            if (bots::keyBotsOn() && !bots::endgameBot(*it))
            {
                return false;
            }
            auto*      PBot  = it->entity();
            const bool leads = PBot->PParty != nullptr && PBot->PParty->GetLeader() == PBot;
            const auto realMember = [](const CBattleEntity* PMember)
            {
                return PMember != nullptr && PMember->objtype == TYPE_PC && !bots::isPoolChar(PMember->id);
            };
            const bool realSide = !bots::isPoolChar(PChar->id) || (PChar->PParty != nullptr && std::ranges::any_of(PChar->PParty->members, realMember));
            if (bots::allianceOn() && leads && realSide)
            {
                if (PBot->PParty->m_PAlliance == nullptr && PChar->PParty != nullptr && PChar->PParty->m_PAlliance != nullptr && PChar->PParty->m_PAlliance->isFull())
                {
                    bots::Bot* leaving = nullptr;
                    for (auto* PParty : PChar->PParty->m_PAlliance->partyList)
                    {
                        if (PParty == nullptr || PParty == PChar->PParty || std::ranges::any_of(PParty->members, realMember))
                        {
                            continue;
                        }
                        auto* PLeader = dynamic_cast<CCharEntity*>(PParty->GetLeader());
                        if (PLeader == nullptr)
                        {
                            continue;
                        }
                        const auto leader = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == PLeader->id; });
                        if (leader == online_.end())
                        {
                            continue;
                        }
                        leaving = &*leader;
                        break;
                    }
                    if (leaving != nullptr)
                    {
                        ShowInfoFmt("bots: {} makes room for {}", leaving->name, PChar->getName());
                        bots::leaveAlliance(*leaving, *packets_);
                    }
                }
                return false;
            }

            // KEY_ALLIANCE: a bot leader's alliance invite stays an alliance invite. think() accepts it only
            // when the inviter is the same cohort, and declines the other cohort.
            if (bots::keyAllianceOn() && leads && PBot->PParty->m_PAlliance == nullptr && bots::isPoolChar(PChar->id) && bots::endgameBot(*it))
            {
                return false;
            }

            // ALLIANCE off: the player asked for an alliance. Do not rewrite it into a party
            // invite and do not pull this bot out of the party it already leads. think() declines.
            if (!bots::allianceOn())
            {
                return false;
            }

            ShowInfoFmt("bots: {}'s alliance invite to {} is taken as a party invite", PChar->getName(), it->name);
            invite->Kind = PartyKind::Party;
        }

        if (invite->Kind != PartyKind::Party)
        {
            return false;
        }

        if (it->entity()->PParty != nullptr && it->entity()->PParty != PChar->PParty)
        {
            // Synced on a call: stay. The server refuses the invite while the party and Level Sync are still there.
            if (bots::fillerSyncedCall(*it) || bots::subhelpBot(*it))
            {
                return false;
            }
            ShowInfoFmt("bots: {} leaves its party for {}'s invite", it->name, PChar->getName());
            bots::leaveParty(*it, *packets_);
        }

        return false;
    }

    // AWAY_THINK_EVERY 1 thinks every tick, which is today's loop. Near a player, in a player's
    // party, helping, a Sage, or a pilot with a decision waiting also thinks every tick. An
    // engaged bot away from players uses min(N, 2) so a fight still takes a turn every 800 ms.
    auto thinkThisTick(const bots::Bot& bot, CCharEntity* PChar, const bool nearZone) const -> bool
    {
        const auto every = bots::awayThinkEvery();
        if (every <= 1 || nearZone || PChar == nullptr)
        {
            return true;
        }
        if (bot.withPlayer || bot.playerFollowParty != 0 ||
            (PChar->PParty != nullptr && bots::partyHasRealPlayer(PChar->PParty)))
        {
            return true;
        }
        if (bot.helpMob != 0 || bots::huntHelpActive(bot.charId) || bots::raiseCallPending(bot))
        {
            return true;
        }
        if (bots::sageBot(bot) || bots::crafterBot(bot) || bots::fillerBot(bot) || bots::subhelpBot(bot) || bots::pilotDecisionPending(bot))
        {
            return true;
        }
        // A zone-out (no zone, Disappear, Shutdown, or requestedZoneChange) is finished inside
        // think(), before its early return. A cutscene or a charm is repaired there too.
        // A fishing bite or minigame (phase 1 and 2) is a short wall-clock window; the walk and the pause can wait.
        if (bots::charZoning(PChar) || PChar->PAI == nullptr || PChar->isCharmed || PChar->isInEvent())
        {
            return true;
        }
        if (bot.fishing.has_value() && (bot.fishing->phase == 1 || bot.fishing->phase == 2))
        {
            return true;
        }
        const auto pace = PChar->PAI->IsEngaged() ? std::min<uint32>(every, 2u) : every;
        if (pace <= 1)
        {
            return true;
        }
        return (bot.charId % pace) == (logicTick_ % pace);
    }

    void tick()
    {
        ++logicTick_;
        bots::tickprof::setOn(bots::settingOr<bool>("bots.TICK_PROFILE", false));
        bots::beginSettingTick();
        struct SettingTickEnd
        {
            ~SettingTickEnd()
            {
                bots::endSettingTick();
            }
        };
        [[maybe_unused]] SettingTickEnd settingTickEnd;
        bots::pathbudget::begin();
        bots::clearMobTargets();
        const auto now = timer::now();

        // How long the bots take each tick, logged once a minute; the server watchdog fires at 2 s.
        struct Timing
        {
            BotModule&        module;
            timer::time_point start;
            ~Timing()
            {
                const auto took = timer::now() - start;
                module.tickCount_++;
                module.tickTotal_ += took;
                module.tickWorst_ = std::max(module.tickWorst_, took);
                if (timer::now() - module.tickReported_ >= std::chrono::minutes(1))
                {
                    const auto ms    = [](const timer::duration d) { return std::chrono::duration_cast<std::chrono::microseconds>(d).count() / 1000.0; };
                    const auto ticks = module.tickCount_;
                    const auto avg   = ms(module.tickTotal_ / std::max<int64>(1, ticks));
                    const auto worst     = ms(module.tickWorst_);
                    const auto pilotNote = bots::pilotMinuteNote();
                    if (bots::tickprof::on)
                    {
                        const auto p = bots::tickprof::takeMs(ticks);
                        ShowInfoFmt("bots: tick {:.1f} ms average, {:.1f} ms worst over {} ticks, {} bots online, profile{}{}",
                                    avg, worst, ticks, module.online_.size(), bots::tickprof::minuteClause(p), pilotNote);
                    }
                    else
                    {
                        bots::tickprof::reset();
                        ShowInfoFmt("bots: tick {:.1f} ms average, {:.1f} ms worst over {} ticks, {} bots online{}", avg, worst, ticks, module.online_.size(), pilotNote);
                    }
                    // S415 R15: party fights per minute and per hour (logging only). noteSoloFight's "engages" is solo only.
                    {
                        int partied = 0;
                        for (const auto& one : module.online_)
                        {
                            if (const auto* POne = one.entity(); POne != nullptr && POne->PParty != nullptr && !bots::fillerBot(one))
                            {
                                ++partied;
                            }
                        }
                        const auto fights = bots::partylocal::takeMinute(bots::partylocal::partyFights(), partied);
                        // S415 R17: the meet fight is gone, so are its fields.
                        ShowInfoFmt("bots: party fights: pulls {}, kills {}, parties fighting {} (partied bots {})", fights.minute.pulls, fights.minute.kills,
                                    fights.minute.parties.size(), partied);
                        if (fights.hourDue)
                        {
                            ShowInfoFmt("bots: party fights hour: pulls {}, kills {}, parties fighting {}, partied bot-hours {:.1f}, "
                                        "pulls per partied bot-hour {:.2f}, kills per partied bot-hour {:.2f}",
                                        fights.hour.pulls, fights.hour.kills, fights.hour.parties.size(), fights.partiedBotHours,
                                        bots::partylocal::perBotHour(fights.hour.pulls, fights.partiedBotHours),
                                        bots::partylocal::perBotHour(fights.hour.kills, fights.partiedBotHours));
                        }
                        bots::fillerHour(timer::now(), module.online_);
                        bots::soloPreyHour(timer::now());
                        bots::campAnchorHour(timer::now()); // CAMP_ANCHORS
                        bots::cohesionHour(timer::now());   // PARTY_COHESION
                        // S415 R16: PARTY_LOCAL_FIRST's tables, every leader, once a minute (rows kept either way, so pruned either way).
                        bots::prunePartyLocal(timer::now());
                        bots::pruneFarmRouteHolds(timer::now()); // S415 R51e
                        if (const auto local = bots::partylocal::takeLocalStats(); bots::partyLocalFirstOn() || local.any())
                        {
                            ShowInfoFmt("bots: party local: invites local {} far {}, far refused: at cap {}, bots with a stalled walk {}, bots on a blocked road {}; "
                                        "head-outs with who's here {}, can't-reach drops {}",
                                        local.localInvites, local.farInvites, local.farCapped, local.farStalled.size(), local.farRoad.size(), local.headOuts, local.drops);
                        }
                    }
                    if (bots::quietZonesOn())
                    {
                        const auto [zones, dropped] = takeQuietReport();
                        ShowInfoFmt("bots: quiet zones: {} zones, {} spawn entries dropped", zones, dropped);
                    }
                    else
                    {
                        (void)takeQuietReport();
                    }
                    const auto budget = bots::pathbudget::takeMinute();
                    if (bots::pathbudget::on || budget.queries > 0 || budget.deferred > 0)
                    {
                        ShowInfoFmt("bots: path budget: {} queries, {} deferred", budget.queries, budget.deferred);
                    }
                    // S415 R8: where the budget went: navmesh in real-player zones, navmesh elsewhere, the route planner,
                    // and the far slice (kept out of the shared budget). Per-tick averages, and ticks that ended spent.
                    if (bots::pathbudget::on || budget.playerNs + budget.awayNs + budget.plannerNs + budget.farNs > 0)
                    {
                        const auto perTick = [&](const int64 ns) { return static_cast<double>(ns) / 1e6 / static_cast<double>(std::max<int64>(1, ticks)); };
                        ShowInfoFmt("bots: path budget spent: player-zone {:.2f} ms, away navmesh {:.2f} ms, planner {:.2f} ms, far {:.2f} ms per tick "
                                    "(limit {} ms, spent in {} of {} ticks)",
                                    perTick(budget.playerNs), perTick(budget.awayNs), perTick(budget.plannerNs), perTick(budget.farNs),
                                    bots::pathBudgetMs(), budget.ticksOver, budget.ticks);
                    }
                    // S415 R5: how the route planner, the far zone-line slice and the meet's search queue fared.
                    {
                        const auto share = bots::takePathShareMinute();
                        ShowInfoFmt("bots: path budget: planner waited {}, far searches {} (deferred {}, waiting {}), meet queue {}, plans started {}, "
                                    "finished {}, slices {}, in progress {}, queued {}, oldest waiter {}s, abandoned {}, reserved slices {}, "
                                    "slice avg {} us, max {} us, nodes {}, files {}{}{}",
                                    share.plannerWaited, share.farRun, share.farDeferred, share.farWaiting, share.meetQueue, share.plansStarted,
                                    share.plansFinished, share.planSlices, share.plansInProgress, share.plansQueued, share.oldestWaitSec,
                                    share.plansAbandoned, share.reservedSlices, share.sliceAvgUs, share.sliceMaxUs, share.sliceNodes, share.sliceFiles,
                                    share.oldestWho.empty() ? "" : ", oldest ", share.oldestWho);
                        // S415 R9: what one settled zone node costs, split by phase (us per node), and the zone files read
                        // for the mount flag (first use of a zone only; 0 on a warm server).
                        if (share.sliceNodes > 0 || share.miscFiles > 0)
                        {
                            ShowInfoFmt("bots: planner node cost: {:.1f} us per node (pick {:.1f}, load {:.1f}, warps {:.1f}, rides {:.1f}, services {:.1f}, "
                                        "lines {:.1f}), misc files {}",
                                        share.usPerNode, share.pickUs, share.loadUs, share.warpsUs, share.ridesUs, share.servicesUs, share.linesUs,
                                        share.miscFiles);
                        }
                        // S415 R10: the adaptive far slice (searches above one a tick, searches by a bot behind the head)
                        // and the far route cache (plans that needed no search).
                        if (share.farRun > 0 || share.farWaiting > 0 || share.farCacheHits + share.farCacheMisses + share.farCacheStores > 0)
                        {
                            // S415 R11: head held (window asks held for a long-waiting head), the longest head wait
                            // before its grant, and cache entries evicted to make room.
                            ShowInfoFmt("bots: far routes: searches {} (extra {}, behind head {}, window {}, head held {}, head wait max {} ms), "
                                        "cache hits {}, misses {}, refused {}, stored {}, evicted {}, entries {}",
                                        share.farRun, share.farExtra, share.farBehind, share.farWindow, share.farHeld, share.farHeadWaitMs,
                                        share.farCacheHits, share.farCacheMisses, share.farCacheRefused, share.farCacheStores, share.farCacheEvicted,
                                        share.farCacheSize);
                        }
                    }
                    // S415 R10: settle's floor searches (bot_ground.h floorBisect): rays cast per search (13 before R10)
                    // and how often the bot's own height bracketed the floor.
                    // S415 R11: settle runs groundNearest (bot_ground.h nearestFloor): its point
                    // queries per search (4 before R11) go on the same line.
                    if (const auto ground = std::exchange(bots::ground::gMinute, {}); ground.searches > 0 || ground.nearSearches > 0)
                    {
                        const auto per = [](const std::int64_t n, const std::int64_t of)
                        {
                            return of > 0 ? static_cast<double>(n) / static_cast<double>(of) : 0.0;
                        };
                        ShowInfoFmt("bots: settle: {} floor searches, {} rays ({:.1f} per search, 13 before R10), guess held {}; "
                                    "nearest {} searches, {} queries ({:.2f} per search, 4 before R11)",
                                    ground.searches, ground.rays, per(ground.rays, ground.searches), ground.held, ground.nearSearches,
                                    ground.nearQueries, per(ground.nearQueries, ground.nearSearches));
                    }
                    bots::reportPrepareRuns();
                    bots::townMinuteLine();
                    module.tickReported_ = timer::now();
                    module.tickCount_    = 0;
                    module.tickTotal_    = {};
                    module.tickWorst_    = {};
                }
            }
        } timing{ *this, now };

        // Free anyone the zone pass has already dropped, then drop the null entities, before census and parties.
        releaseFinishedLogouts();

        // Commands can log bots out between ticks.
        std::erase_if(online_,
                      [](auto& bot)
                      {
                          // Grok merge fix round (Claude #7, #9): a character gone without logout() still drops its queue.
                          if (bot.entity() != nullptr)
                          {
                              return false;
                          }
                          bots::crafterForget(bot);
                          bots::fillerForget(bot.charId);
                          bots::forgetQuestLog(bot.charId);
                          bots::shardOnLogout(bot);
                          bots::subjobOnLogout(bot);
                          bots::forgetRideTrip(bot.charId);
                          return true;
                      });
        onlineAtStale_ = true;

        if (now >= nextPresenceCheck_)
        {
            nextPresenceCheck_ = now + kPresenceInterval;
            if (bots::countRealPlayers() > 0)
            {
                lastRealPlayer_ = now;
            }
        }

        const auto grace  = std::chrono::seconds(bots::settingOr<uint32>("bots.LOGOUT_GRACE", 180));
        // KEEP_ONLINE (test servers): the pool stays logged in with no real player on, so overnight watches keep running.
        static const bool keepOnline = bots::settingOr<bool>("bots.KEEP_ONLINE", false);
        const bool        seenPlayer = lastRealPlayer_ != timer::time_point{};
        const bool        playerOn   = seenPlayer && now - lastRealPlayer_ <= kPresenceInterval + grace;
        const bool        wanted     = keepOnline || playerOn;
        // Past LOGOUT_GRACE, not merely "no player yet". A cold start has not seen one, so the
        // cap stays MAX_ONLINE until a real player has been on and the grace has run out.
        // EMPTY_MAX_ONLINE 0 ignores the flag and localOnlineCap stays on MAX_ONLINE.
        bots::noteEmptyHold(keepOnline && seenPlayer && !playerOn);
        // Each cohort sits beside the normal cap. None of them is part of MAX_ONLINE or MAP_CAP, and none takes its slots.
        // Cohort 2 and 3 stay out of the pool even while their switch is off.
        // Cohort 4 does not: HAREM false leaves those rows in the pool.
        const bool keys = bots::keyBotsOn();
        std::size_t plain = 0;
        std::array<std::size_t, 5> rows{};
        // SG: Sages log in beside the pool cap, like a cohort, but stay side 0 for everything else.
        const bool  sagesOn  = bots::sageBotsOn();
        std::size_t sageRows = 0;
        const bool  craftersOn  = bots::crafterBotsOn();
        std::size_t crafterRows = 0;
        const bool  fillersOn   = bots::fillerBotsOn();
        std::size_t fillerRows  = 0;
        const bool  subhelpsOn  = bots::subjobHelpersOn();
        std::size_t subhelpRows = 0;
        for (const auto& entry : pool_)
        {
            if (sagesOn && entry.sage)
            {
                ++sageRows;
                continue;
            }
            if (craftersOn && entry.crafter != 0)
            {
                ++crafterRows;
                continue;
            }
            if (fillersOn && entry.filler)
            {
                ++fillerRows;
                continue;
            }
            if (subhelpsOn && entry.subhelp)
            {
                ++subhelpRows;
                continue;
            }
            if (entry.cohort >= 2 && entry.cohort < rows.size() && !(entry.cohort == 4 && !bots::haremOn()))
            {
                ++rows[entry.cohort];
                continue;
            }
            if (keys && entry.keyBot)
            {
                ++rows[1];
            }
            else
            {
                ++plain;
            }
        }
        // Split: a cohort this process does not host keeps whoever already arrived, and does not recruit.
        // The host's target is the ONLINE share minus sessions on other maps that are still running.
        // Those sessions are counted directly. Subtracting local online_ would miss bots still loading.
        std::array<std::size_t, 5> here{};
        if (bots::splitMode())
        {
            for (const auto& bot : online_)
            {
                const auto side = bots::botCohort(bot);
                if (side < here.size())
                {
                    ++here[side];
                }
            }
        }
        const auto cohortGoal = [&](const uint8 id, const std::size_t roster) -> std::size_t
        {
            if (!wanted || !bots::cohortOn(id))
            {
                return 0;
            }
            const auto cap = std::min<std::size_t>(bots::cohortOnlineCap(id), roster);
            if (!bots::splitMode())
            {
                return cap;
            }
            if (!bots::cohortServedHere(id))
            {
                return here[id];
            }
            const auto count = bots::cohortSessionCount(id);
            // No successful count yet: keep the previous target. 0 until the first one, not the full cap.
            if (!count)
            {
                return sideTarget_[id];
            }
            const auto elsewhere = static_cast<std::size_t>(*count);
            return elsewhere >= cap ? 0 : cap - elsewhere;
        };
        sideTarget_[0] = wanted ? std::min<std::size_t>(bots::localOnlineCap(), plain) : 0;
        std::size_t sagesHere = 0;
        if (sagesOn)
        {
            sagesHere = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bots::sageBot(bot); }));
            // Counted in side 0 by countSides, so the pool target carries them and no pool bot is dropped for them.
            if (wanted)
            {
                sideTarget_[0] += sagesHere;
            }
        }
        std::size_t craftersHere = 0;
        if (craftersOn)
        {
            craftersHere = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bots::crafterBot(bot); }));
            if (wanted)
            {
                sideTarget_[0] += craftersHere;
            }
        }
        std::size_t fillersHere = 0;
        if (fillersOn)
        {
            fillersHere = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bots::fillerBot(bot); }));
            if (wanted)
            {
                sideTarget_[0] += fillersHere;
            }
        }
        std::size_t subhelpsHere = 0;
        if (subhelpsOn)
        {
            subhelpsHere = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bots::subhelpBot(bot); }));
            if (wanted)
            {
                sideTarget_[0] += subhelpsHere;
            }
        }
        for (uint8 id = 1; id < rows.size(); ++id)
        {
            sideTarget_[id] = cohortGoal(id, rows[id]);
        }
        drainTarget_ = sideTarget_[0] + sideTarget_[1] + sideTarget_[2] + sideTarget_[3] + sideTarget_[4];
        sideRows_    = rows;

        // A player came back before an empty-server drain finished. Those bots stay.
        if (drainTarget_ != 0)
        {
            cancelLogoutKind(LogoutWhy::Empty);
        }

        if (bots::splitMode() && now >= nextHandoff_)
        {
            nextHandoff_ = now + kHandoffInterval;
            pollHandoffs();
        }

        // Every entry counts, including bots still logging in, exactly like the old online_.size() check
        // (reviewer change, laptop): counting only spawned entities would start extra logins while some load.
        const auto on     = countSides();
        if (!wanted)
        {
            // An empty server queues everyone. The saves themselves run later, under the logout budget.
            for (auto& bot : online_)
            {
                if (bot.entity() == nullptr || inCutscene(bot) || releaseAfterZone_.contains(bot.charId))
                {
                    continue;
                }
                // Let a zone change already in flight finish. Queuing here would skip enterZone.
                if (bot.session != nullptr && bot.session->blowfish.status == BLOWFISH_PENDING_ZONE)
                {
                    continue;
                }
                enqueueLogout(bot, LogoutWhy::Empty, false, false);
            }
        }
        else if (sideShort(on) && !sideOver(on) && now >= nextLogin_)
        {
            nextLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            loginNext();
        }
        else if (sideOver(on) && now >= nextLogout_)
        {
            // Over the cap with players still on: only bots outside a party go, one name a second.
            // A cohort bot is not dropped to make room for the normal pool, or for another cohort.
            nextLogout_    = now + std::chrono::seconds(1);
            const auto drop = [&](const bots::Bot& bot)
            {
                // A handoff just landed. Over the share, a free bot can wait.
                const bool justArrived = bot.arrivedAt != timer::time_point{} && now - bot.arrivedAt < std::chrono::seconds(60);
                return !justArrived && isFree(bot) && !releaseAfterZone_.contains(bot.charId) && !bots::sageBot(bot) && !bots::crafterBot(bot) && !bots::fillerBot(bot) && !bots::subhelpBot(bot) && !bots::pilotNamed(bot.name) && !bots::shellLeader(bot.charId);
            };
            auto it = online_.rend();
            for (uint8 id = 0; id < on.size() && it == online_.rend(); ++id)
            {
                if (on[id] <= sideTarget_[id])
                {
                    continue;
                }
                it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) {
                    return drop(bot) && bots::botCohort(bot) == id && (id != 0 || !bot.citizen) && !inCutscene(bot);
                });
                if (it == online_.rend() && id == 0)
                {
                    it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) {
                        return drop(bot) && bots::botCohort(bot) == 0 && !inCutscene(bot);
                    });
                }
            }
            if (it != online_.rend())
            {
                enqueueLogout(*it, LogoutWhy::OverCap, false, false);
            }
        }

        // SG: Sages are always on while a real player is: one login per LOGIN_INTERVAL until SAGE_BOTS_ONLINE.
        // Split: only the map that serves Lower Jeuno logs them in, so each process does not fill its own five.
        if (sagesOn && wanted && sagesHere < std::min<std::size_t>(bots::sageBotsOnline(), sageRows) && now >= nextSageLogin_ &&
            (!bots::splitMode() || bots::zoneLocal(static_cast<xi::ZoneId>(245))))
        {
            nextSageLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            loginSage();
        }

        // One crafter per craft, always on while a real player is, beside the pool cap. Split: only the map that has Lower Jeuno.
        if (craftersOn && wanted && craftersHere < crafterRows && now >= nextCrafterLogin_ &&
            (!bots::splitMode() || bots::zoneLocal(static_cast<xi::ZoneId>(245))))
        {
            nextCrafterLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            loginCrafter();
        }

        // Fillers stay on beside the pool cap, in Lower Jeuno, the same way the crafters do.
        if (fillersOn && wanted && fillersHere < std::min<std::size_t>(bots::fillerBotsOnline(), fillerRows) && now >= nextFillerLogin_ &&
            (!bots::splitMode() || bots::zoneLocal(static_cast<xi::ZoneId>(245))))
        {
            nextFillerLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            loginFiller();
        }

        // Subjob helpers stay on beside the pool cap, in Lower Jeuno, the same way the fillers do.
        if (subhelpsOn && wanted && subhelpsHere < std::min<std::size_t>(bots::subjobHelpersOnline(), subhelpRows) && now >= nextSubhelpLogin_ &&
            (!bots::splitMode() || bots::zoneLocal(static_cast<xi::ZoneId>(245))))
        {
            nextSubhelpLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            loginSubhelp();
        }

        // OP: a piloted bot stays on while a real player is, like a Sage, so the pilot is not left with nobody to
        // steer after every rotation. One login per LOGIN_INTERVAL; ordinary placement (it is a pool bot).
        if (bots::orbPilotOn() && wanted && now >= nextPilotLogin_)
        {
            nextPilotLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            for (const auto& entry : pool_)
            {
                if (entry.charId != 0 && bots::pilotNamed(entry.name) && available(entry) && placeAndLogin(entry))
                {
                    ShowInfoFmt("bots: pilot {} logs in", entry.name);
                    break;
                }
            }
        }

        // SG: each endgame shell's leader is in the players' shell, so it stays on too. Its own cohort placement.
        if (bots::sageBotsOn() && wanted && now >= nextLeaderLogin_)
        {
            nextLeaderLogin_ = now + std::chrono::seconds(bots::settingOr<uint32>("bots.LOGIN_INTERVAL", 8));
            for (const auto& entry : pool_)
            {
                if (entry.charId != 0 && bots::shellLeader(entry.charId) && available(entry) && placeAndLogin(entry))
                {
                    ShowInfoFmt("bots: shell leader {} logs in", entry.name);
                    break;
                }
            }
        }

        for (const auto& row : bots::cohortRows())
        {
            if (!row.on)
            {
                continue;
            }
            auto& due = nextCensus_[row.id];
            if (due == timer::time_point{})
            {
                due = now + std::chrono::minutes(10);
                continue;
            }
            if (now < due)
            {
                continue;
            }
            due = now + std::chrono::minutes(10);
            std::size_t wearing = 0;
            for (auto& bot : online_)
            {
                if (bots::botCohort(bot) != row.id || leaving(bot))
                {
                    continue;
                }
                bots::retryCohortPearl(bot, lua);
                if (bots::wearsCohortShell(bot.entity(), row.id))
                {
                    ++wearing;
                }
            }
            ShowInfoFmt("bots: {}: {}/{} online, {} {} wearing", row.census, on[row.id], sideRows_[row.id], row.word, wearing);
        }

        noteMapCensus(now);

        bots::noteCrowdCensus(now);

        if (wanted && now >= nextBalance_)
        {
            nextBalance_ = now + kBalanceInterval;
            balance();
        }

        if (wanted)
        {
            // Before formParties, so a slot just opened for a real player is not filled by a bot this pass.
            bots::partySwapMaintain(online_, *packets_, now);
        }

        if (wanted && bots::zonePresenceOn())
        {
            if (nextZonePresence_ == timer::time_point{})
            {
                nextZonePresence_ = now + std::chrono::seconds(xirand::GetRandomNumber<uint32>(61));
            }
            else if (now >= nextZonePresence_)
            {
                nextZonePresence_ = now + std::chrono::seconds(60 + xirand::GetRandomNumber<uint32>(61));
                bots::tickprof::Span presenceSpan(bots::tickprof::Part::Presence);
                bots::presenceMaintain(online_, now);
            }
        }

        // Before formParties and think, so a sync the server dropped is back before any band check.
        bots::fillerMaintain(online_, *packets_, now);
        bots::subhelpMaintain(online_, *packets_, now);

        if (wanted && now >= nextGrouping_)
        {
            nextGrouping_ = now + kGroupingInterval;
            bots::egMaintain(online_, *packets_, now);
            formParties();
        }

        if (wanted && now >= nextSeek_)
        {
            nextSeek_ = now + std::chrono::seconds(30 + xirand::GetRandomNumber<uint32>(31));
            askSeekers(now);
            bots::partySwapSeek(online_, now);
        }

        if (wanted)
        {
            sendDueInvites(now);
        }

        if (const auto minutes = bots::settingOr<uint32>("bots.ROTATE_MINUTES", 20); wanted && minutes > 0 && now >= nextRotate_)
        {
            if (nextRotate_ != timer::time_point{})
            {
                rotate(1);
            }
            nextRotate_ = now + std::chrono::minutes(minutes);
        }

        // passLoot picks one lotter from this list. Cleared before anyone erases a bot.
        // Also drops the real-player list; occupiedZones below rebuilds it once for the whole tick.
        bots::setLootBots(online_);
        const auto occupied = bots::occupiedZones();
        bots::noteTownWatch(occupied);
        // QUIET_ZONES off: this returns immediately, so quietRelease does not run.
        const auto forQuietBots = [&](auto&& step)
        {
            if (!bots::quietZonesOn())
            {
                return;
            }
            for (auto& bot : online_)
            {
                auto* PChar = bot.entity();
                if (PChar == nullptr || PChar->loc.zone == nullptr || occupied.contains(PChar->getZone()))
                {
                    continue;
                }
                step(PChar);
            }
        };
        // Once per tick, not once per bot. SOLO_BELOW 0 leaves the active line as it was.
        const auto soloBelow        = bots::settingOr<uint32>("bots.SOLO_BELOW", 10);
        const bool soloActive       = bots::settingOr<bool>("bots.SOLO_ACTIVE", false);
        const bool activeEverywhere = bots::settingOr<bool>("bots.ACTIVE_EVERYWHERE", false);
        const bool crowd            = bots::crowdOn();
        const bool jobChange        = bots::settingOr<bool>("bots.JOB_CHANGE", false);

        // One pass per cohort per KEY_ALLIANCE_MINUTES. Invites are pending before think() accepts them.
        // The wake tick logs a duty that is still asleep before that pass tries to enter.
        bots::endgameWakeTick(now);
        bots::eventScheduleTick(now);
        bots::keyAllianceTick(online_, *packets_, now);
        bots::haremTick(lua, now);
        bots::hnmTick(online_, now);
        // One playtime UPDATE per logic tick. The day tick no longer writes every bot character
        // in one pass; this is what keeps the column current between logouts.
        if (!online_.empty())
        {
            const auto n = online_.size();
            for (std::size_t i = 0; i < n; ++i)
            {
                const auto at    = (playAt_ + i) % n;
                auto*      PChar = online_[at].entity();
                playAt_          = at + 1;
                if (PChar == nullptr || PChar->loc.zone == nullptr)
                {
                    continue;
                }
                charutils::SavePlayTime(PChar);
                break;
            }
        }
        // reviewJob, the starter check, sortBags, restock, and linkshellUpkeep are the same work every
        // tick. Each bot does them once every 2 seconds, on a tick chosen from its character id, so the
        // load is spread instead of landing on one tick. prepare stays on a level change or a regear.
        // wearOwned stays within a second of a fight or a party change. A login job review waits until
        // loginWorkAt, one tick after the character load, and the first prepare and sort share a budget
        // so a ramp cannot run every new bot's gear plan on one tick. A one-tick standstill in town, or
        // a gathering tool the trip is already waiting for, still runs on the tick.
        const auto routineDue = [&](bots::Bot& bot) -> bool
        {
            constexpr auto kGap   = std::chrono::seconds(2);
            constexpr auto kSlots = 5; // 2 seconds / the 400 ms logic tick
            if (bot.routineAt == timer::time_point{})
            {
                const auto slot = static_cast<int>(bot.charId % static_cast<uint32>(kSlots));
                bot.routineAt   = now + std::chrono::milliseconds(400 * slot);
            }
            if (now < bot.routineAt)
            {
                return false;
            }
            bot.routineAt += kGap;
            if (bot.routineAt <= now)
            {
                bot.routineAt = now + kGap;
            }
            return true;
        };
        // think() pops the list and keeps chat, an emote, a party request, and a call for help.
        // Drain only when this tick will not call think(), so a queued logout or a pending zone
        // does not keep every copy PushPacket already made. Draining a bot that thinks re-queues
        // those four through pushPacket and handles them twice.
        const auto drainIfQuiet = [&](CCharEntity* PChar)
        {
            if (!bots::quietZonesOn() || PChar == nullptr || PChar->loc.zone == nullptr)
            {
                return;
            }
            if (occupied.contains(PChar->getZone()))
            {
                return;
            }
            quietDrain(PChar);
        };
        // PATH_BUDGET_MS on: bots in a real player's zone run first, so their navmesh queries
        // spend the budget before away bots. Off: every bot is in the rotated order below.
        // The loop does not add or erase online_, so these indexes stay valid.
        const bool pathFirst = bots::pathbudget::on;
        std::vector<std::size_t> botOrder;
        botOrder.reserve(online_.size());
        const auto inPlayerZone = [&](const bots::Bot& one) -> bool
        {
            const auto* PHere = one.entity();
            return PHere != nullptr && PHere->loc.zone != nullptr && occupied.contains(PHere->getZone());
        };
        if (pathFirst)
        {
            for (std::size_t i = 0; i < online_.size(); ++i)
            {
                if (inPlayerZone(online_[i]))
                {
                    botOrder.push_back(i);
                }
            }
        }
        // S415 R5: the rest start at a point that moves every tick (bot_path_share.h rotatedStart). In login order every
        // tick, the same early bots took the plan slots and the shared budget first, and a late login's route plan
        // ("search queue", a presence walk) could wait behind them for good.
        // S415 R7: before them, the bots whose route search waits for a plan slot or holds an unfinished plan, oldest
        // wait first (bot_path_share.h planFirstOrder). The plan slots go to the first bots that ask in a tick, so this
        // is the planner's FIFO: a bot that waited goes first next tick, and a plan in progress keeps its turn until it
        // is done instead of losing it when the rotation moves past it.
        {
            const std::size_t count = online_.size();
            // S415 R9: the per-tick buffers are kept across ticks (cleared, not reallocated). The waiter map and the
            // online_ pass only run when someone waits.
            static std::vector<uint8>                placed;
            static std::unordered_map<uint32, int64> since;
            placed.assign(count, 0);
            since.clear();
            {
                const auto waiting = bots::routePlanWaiters(now);
                for (const auto& [id, at] : waiting)
                {
                    since.emplace(id, at);
                }
                std::vector<bots::pathshare::PlanWaiter> waiters;
                if (!since.empty())
                {
                    for (std::size_t i = 0; i < count; ++i)
                    {
                        if (pathFirst && inPlayerZone(online_[i]))
                        {
                            continue;
                        }
                        if (const auto it = since.find(online_[i].charId); it != since.end())
                        {
                            waiters.push_back(bots::pathshare::PlanWaiter{ i, it->second, online_[i].charId });
                        }
                    }
                }
                for (const auto i : bots::pathshare::planFirstOrder(std::move(waiters)))
                {
                    placed[i] = 1;
                    botOrder.push_back(i);
                }
            }
            const std::size_t start = bots::pathshare::rotatedStart(count, orderTurn_++);
            for (std::size_t k = 0; k < count; ++k)
            {
                const std::size_t i = (start + k) % count;
                if (placed[i] == 0 && (!pathFirst || !inPlayerZone(online_[i])))
                {
                    botOrder.push_back(i);
                }
            }
        }
        int loginPreparesLeft = kLoginPrepareBudget;
        int loginSortsLeft    = kLoginSortBudget;
        for (const auto index : botOrder)
        {
            auto& bot = online_[index];
            // Logged out this tick; a logout also leaves the session pending a zone, so check this first.
            if (bot.entity() == nullptr)
            {
                continue;
            }

            // Shutdown is set and the zone pass has not dropped them yet. enterZone would load a second character.
            if (leaving(bot))
            {
                drainIfQuiet(bot.entity());
                continue;
            }

            const auto queuedIt = logoutQueued_.find(bot.charId);
            const bool queued   = queuedIt != logoutQueued_.end();
            // A failed zone-in is already waiting to log out. enterZone again would load the character twice.
            if (queued && queuedIt->second.why == LogoutWhy::ZoneFail)
            {
                drainIfQuiet(bot.entity());
                continue;
            }

            if (bot.session->blowfish.status == BLOWFISH_PENDING_ZONE)
            {
                auto*      PPending = bot.entity();
                const auto dest     = PPending != nullptr ? PPending->loc.destination : xi::ZoneId{};
                // Split only: zonePort is a zone_settings query, and one map process never hands off.
                const auto toPort   = bots::splitMode() && !bots::zoneLocal(dest) ? bots::zonePort(dest) : uint16{};
                // The zone server already saved the move (a homepoint, or any zone change travel() did not catch).
                if (bots::splitMode() && PPending != nullptr && !bots::zoneLocal(dest) && toPort != 0 && toPort != bots::mapPort())
                {
                    handoff(bot, dest, PPending->loc.p);
                }
                else if (!enterZone(bot))
                {
                    enqueueLogout(bot, LogoutWhy::ZoneFail, true, true);
                }
                drainIfQuiet(bot.entity());
            }
            else if (queued)
            {
                // Already chosen. Skipping think keeps a mass drain from doing every bot's work and every save in one tick.
                drainIfQuiet(bot.entity());
                continue;
            }
            else if (auto* PChar = bot.entity(); PChar != nullptr)
            {
                // One path-budget deferral for this bot, however many gates its think and settle refuse.
                // S415 R8: and its navmesh time counts as player-zone or away on the minute's "path budget spent" line.
                [[maybe_unused]] const bots::pathbudget::BotScope budgetBot(bot.charId, inPlayerZone(bot));
                // Anything slow enough to worry the server watchdog gets named in the log.
                const auto timed = [&](const char* what, auto&& step)
                {
                    const auto start = timer::now();
                    step();
                    if (const auto took = timer::now() - start; took > kSlowStep)
                    {
                        ShowWarningFmt("bots: {} for {} took {} ms", what, bot.name, std::chrono::duration_cast<std::chrono::milliseconds>(took).count());
                    }
                };

                if (wanted && bot.sessionEnds != timer::time_point{} && now >= bot.sessionEnds && canEndSession(bot, PChar) &&
                    !sessionShipHeld(bot, PChar, now))
                {
                    // Parked when the save actually runs, or the next login often picks the same bot straight back (test, 2026-11-23).
                    if (enqueueLogout(bot, LogoutWhy::Session, false, false))
                    {
                        ShowInfoFmt("bots: {}'s session is over", bot.name);
                    }
                    drainIfQuiet(PChar);
                    continue;
                }

                // Noted on the first tick in a zone, not in login(): early logins had no zone yet and wrote no line.
                if (!bot.loginNoted && PChar->loc.zone != nullptr)
                {
                    bot.loginNoted = true;
                    // Sessions log bots in often: a login replaces a previous login line, so the diary keeps real events.
                    if (!bot.diary.empty() && bot.diary.back().text.starts_with("logged in at "))
                    {
                        bot.diary.pop_back();
                    }
                    bots::noteEvent(bot, fmt::format("logged in at {}", bots::prettyName(PChar->loc.zone->getName())));
                }

                {
                bots::tickprof::Span upkeep(bots::tickprof::Part::Upkeep);
                const bool           due = routineDue(bot);
                // The login tick already loaded the character. The job review waits one tick so it
                // does not share that tick. think() stays out of activities, parties, and fights
                // until this review and the first prepare have both run.
                const bool loginHold = bot.loginWorkAt != timer::time_point{} && now < bot.loginWorkAt;
                if (!loginHold && (due || (jobChange && (!bot.jobSeenLogin || bots::jobRollPending(bot)))))
                {
                    bots::tickprof::Span review(bots::tickprof::Part::Review);
                    bots::reviewJob(bot);
                }
                bool       prepared = false;
                const bool levelGap = PChar->GetMLevel() != bot.preparedLevel;
                const bool calmGear = !PChar->PAI->IsEngaged() && PChar->loc.zone != nullptr;
                // A fight keeps the ask. Clearing it here used to drop a same-level job change.
                // The first prepare of a login is budgeted. A level change or a regear is not.
                const bool firstPrepare = bot.loginPrepare && !loginHold && calmGear && loginPreparesLeft > 0;
                const bool laterPrepare = !bot.loginPrepare && calmGear && (levelGap || bot.regear);
                if (firstPrepare || laterPrepare)
                {
                    const bool  fromRegear = bot.regear;
                    const char* why        = firstPrepare ? "login" : fromRegear ? (bot.regearWhy != nullptr ? bot.regearWhy : "regear") : "level";
                    if (firstPrepare)
                    {
                        --loginPreparesLeft;
                        bots::tickprof::noteLogin();
                    }
                    bots::tickprof::Span loginSpan(bots::tickprof::Part::Login);
                    if (!firstPrepare)
                    {
                        // A level or regear prepare is not first-login work. drop() records no login time.
                        loginSpan.drop();
                    }
                    bots::notePrepareRun(fromRegear, levelGap, why);
                    bots::tickprof::Span prepare(bots::tickprof::Part::Prepare);
                    timed("prepare", [&] { bots::prepare(bot, lua); });
                    prepared         = true;
                    bot.loginPrepare = false;
                    // enterZone filled HP before the subjob and the gear plan raised the maximums.
                    if (firstPrepare && !PChar->isDead())
                    {
                        PChar->addHP(PChar->GetMaxHP());
                        PChar->addMP(PChar->GetMaxMP());
                    }
                    if (fromRegear)
                    {
                        if (const auto pooled = poolRow(bot.charId); pooled != pool_.end())
                        {
                            pooled->level = PChar->GetMLevel();
                        }
                    }
                    bot.regear = false;
                    // The weapon ask stays until the main hand is actually ready. A reason it
                    // replaced still gets its own prepare. Anything else may happen again.
                    if (bot.regearWhy == nullptr || std::string_view(bot.regearWhy) != "weapon")
                    {
                        bot.regearWhy     = bot.regearHeld;
                        bot.regearKey     = bot.regearHeldKey;
                        bot.regearHeld    = nullptr;
                        bot.regearHeldKey = 0;
                        if (bot.regearWhy != nullptr)
                        {
                            bot.regear = true;
                        }
                    }
                }
                if (bots::playerItemsOn())
                {
                    const bool inParty = PChar->PParty != nullptr;
                    const bool engaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
                    const bool calm    = PChar->loc.zone != nullptr && PChar->status == xi::Status::Normal && !PChar->isDead() && !PChar->isInEvent() && !engaged;
                    if ((!inParty && bot.wasInParty) || (!engaged && bot.wasEngaged))
                    {
                        bot.wearCheck = true;
                    }
                    bot.wasInParty = inParty;
                    bot.wasEngaged = engaged;
                    // prepare equips in its own script. wearOwned is the bag pass, and it has to stick
                    // if this tick cannot wear yet (a cutscene). The character id spreads a wave of
                    // fight endings across the second instead of equipping every bot on one tick.
                    // A prepare that can wear now does it this tick, before think() can pull a mob.
                    // wearAt is dropped while the bot is busy, and chosen again when it is calm, so a
                    // fight that starts before the scheduled tick does not dump every bot onto one tick.
                    if (prepared)
                    {
                        bot.wearCheck = true;
                    }
                    if (!calm)
                    {
                        bot.wearAt = {};
                    }
                    else if (bot.loginPrepare)
                    {
                        // The first wear follows the first prepare, once that prepare is allowed.
                    }
                    else if (bot.wearCheck)
                    {
                        if (prepared)
                        {
                            bot.wearAt = now;
                        }
                        else if (bot.wearAt == timer::time_point{})
                        {
                            bot.wearAt = now + std::chrono::milliseconds(400 * static_cast<int>(bot.charId % 3u));
                        }
                        if (now >= bot.wearAt)
                        {
                            if (bot.loginWear)
                            {
                                bots::tickprof::noteLogin();
                                bots::tickprof::Span loginSpan(bots::tickprof::Part::Login);
                                bots::tickprof::Span wear(bots::tickprof::Part::Wear);
                                timed("wear", [&] { bots::wearOwned(bot, *packets_, PChar); });
                                bot.loginWear = false;
                            }
                            else
                            {
                                bots::tickprof::Span wear(bots::tickprof::Part::Wear);
                                timed("wear", [&] { bots::wearOwned(bot, *packets_, PChar); });
                            }
                            bot.wearCheck = false;
                            bot.wearAt    = {};
                        }
                    }
                    // A party bot, or one outside town, never reaches the clear inside the weapon
                    // shop. Once the main hand is ready the weapon ask is done, wherever it is.
                    if (bots::mainWeaponReady(PChar))
                    {
                        bots::clearWeaponRegear(bot);
                    }
                }
                // Home nation sent a San d'Orian shopping in Windurst to East Ronfaure. Use the
                // starter area of the city the bot is in, or the home nation when that city has none.
                // Qualifying is cheap, so a flag that no longer applies drops this tick. soloPlace
                // walks camps and the navmesh, so the spot itself stays on the 2 second clock.
                // An errand does not pick the spot. It only asks whether a camp exists, and drops
                // the flag on the tick the answer is no, which is what the old every-tick call did.
                // MOVE_PARTY keeps the spot, walks the zone lines, then the last yards to that spot.
                struct StarterGoal
                {
                    xi::ZoneId zone{};
                    position_t pos{};
                };
                // Inside the goal zone, walkTo has no route stall. No gain for the fallback window gives the spot up.
                struct StarterNear
                {
                    timer::time_point since{};
                    timer::time_point check{};
                    float             dist{};
                };
                static std::map<uint32, StarterGoal> starterGoals;
                static std::map<uint32, StarterNear> starterNear;
                // The job the failed walk belonged to. A later job change drops the hold instead of the new flag.
                struct StarterRetry
                {
                    timer::time_point until{};
                    uint8             job{};
                };
                static std::map<uint32, StarterRetry> starterRetry;
                // A starter walk failed for a missing pass, permit, or fare. Every starting area is on the
                // same side of that crossing, so no other one is reachable either. Not re-raised while the
                // crossing is still denied; a pass, the fare, or a zone back on this side drops the hold.
                static std::set<uint32> starterShipHold;
                constexpr auto          kStarterProbeZone = static_cast<xi::ZoneId>(100); // West Ronfaure, same side as every starting area
                if (starterShipHold.contains(bot.charId) &&
                    (PChar->loc.zone == nullptr || bots::shipDenied(PChar->getZone(), kStarterProbeZone, PChar).empty()))
                {
                    starterShipHold.erase(bot.charId);
                }
                // The hold is read with the flag down. A town roll sets it while leveling the support job, and
                // a finished weapon buy sets it too. Neither runs again for a failed walk on this same job, so
                // the end of the hold is what puts the flag back. A job change drops the hold and leaves the
                // flag as gear set it.
                bool starterRetryNow = false;
                if (const auto hold = starterRetry.find(bot.charId); hold != starterRetry.end())
                {
                    if (now < hold->second.until)
                    {
                        if (static_cast<uint8>(PChar->GetMJob()) != hold->second.job)
                        {
                            starterRetry.erase(hold);
                        }
                        else
                        {
                            // Keep the flag down so skipHome and the shop cross-sell are not stuck for this hold.
                            bot.toStarter = false;
                        }
                    }
                    else
                    {
                        starterRetry.erase(hold);
                        bot.toStarter   = true;
                        starterRetryNow = true;
                    }
                }
                // A bag fallback used to drop a bot under SOLO_BELOW in a field SOLO_ACTIVE does not
                // count. The idle stand then never raised this flag again, so the walk home never
                // restarted. The hold above keeps the flag down for its window. armGear is the
                // weapon buy, which sets the flag itself once the piece is in hand.
                // Only a free bot: walkHome stops an activity, so an errand or a town activity is left alone.
                // A city is town life unless SOLO_FOCUS is on, which already skips those rolls under the band.
                const bool starterFree = !bots::errandBusy(bot) && bot.activity == bots::Activity::None;
                const bool inCity      = PChar->loc.zone != nullptr &&
                                    (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
                if (!bot.toStarter && starterFree && (!inCity || bots::soloFocusOn()) && !starterRetry.contains(bot.charId) &&
                    !starterShipHold.contains(bot.charId) && !bot.armGear &&
                    !bot.mission && !bot.citizen && !bot.withPlayer &&
                    !bot.bag && bot.bagSeek == 0 && !bot.hourglass && PChar->PParty == nullptr && PChar->loc.zone != nullptr &&
                    PChar->PAI != nullptr && !PChar->isDead() && !PChar->isInEvent() && PChar->status == xi::Status::Normal &&
                    !bots::charZoning(PChar) && soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelow &&
                    !bots::inStartingArea(PChar->getZone()))
                {
                    bot.toStarter = true;
                }
                // Drop the starter trip. The flag and the goal always go.
                // clearNear is off on the routeToZone failure: that branch already erased near on the zone line.
                // clearRetry is off when a hold is about to be written, and when the flag is already down,
                // so a hold that is still running stays.
                // IfNamed ends a route only when it is still named "starter". Always is the failed routeToZone path.
                enum class EndStarterRoute : uint8_t
                {
                    No,
                    IfNamed,
                    Always,
                };
                struct DropStarter
                {
                    bool            clearNear{};
                    bool            clearRetry{};
                    EndStarterRoute route{ EndStarterRoute::No };
                };
                const auto dropStarter = [&](const DropStarter drop)
                {
                    bot.toStarter = false;
                    starterGoals.erase(bot.charId);
                    if (drop.clearNear)
                    {
                        starterNear.erase(bot.charId);
                    }
                    if (drop.clearRetry)
                    {
                        starterRetry.erase(bot.charId);
                    }
                    if (drop.route == EndStarterRoute::IfNamed)
                    {
                        if (bots::routeNamed(bot.charId, "starter"))
                        {
                            bots::endRoute(bot.charId);
                        }
                    }
                    else if (drop.route == EndStarterRoute::Always)
                    {
                        bots::endRoute(bot.charId);
                    }
                };
                const auto holdStarter = [&]()
                {
                    starterRetry[bot.charId] = StarterRetry{
                        now + std::chrono::minutes(static_cast<std::chrono::minutes::rep>(bots::moveHopMinutes())),
                        static_cast<uint8>(PChar->GetMJob()),
                    };
                };
                // A job change clears toStarter on its own. Drop the old spot so the next trip looks the place up again.
                // The same clear drops a route the hold just turned off. think() still treats that route as not idle.
                // The flag is already down. clearRetry stays off so the hold above is not thrown away.
                if (!bot.toStarter)
                {
                    dropStarter({ .clearNear = true, .clearRetry = false, .route = EndStarterRoute::IfNamed });
                }
                if (bot.toStarter)
                {
                    // A held goal is the trip. The goal zone is itself a starting area, and the path may cross another
                    // one. Being in either is not a reason to drop the flag before the spot is reached.
                    // The tick the hold ends has no goal yet. In a starting area that would cancel the retry.
                    const bool started = bots::inStartingArea(PChar->getZone()) && !starterGoals.contains(bot.charId) && !starterRetryNow;
                    const bool qualify = !bot.mission && soloBelow > 0 && PChar->loc.zone != nullptr && PChar->status == xi::Status::Normal &&
                                         static_cast<uint32>(PChar->GetMLevel()) < soloBelow && !started;
                    if (!qualify)
                    {
                        dropStarter({ .clearNear = true, .clearRetry = true, .route = EndStarterRoute::IfNamed });
                    }
                    else if (bots::errandBusy(bot))
                    {
                        const auto home   = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
                        const auto nation = bots::starterNation(PChar->getZone(), home);
                        if (!bots::starterSpotExists(PChar->GetMLevel(), nation))
                        {
                            dropStarter({ .clearNear = true, .clearRetry = true, .route = EndStarterRoute::IfNamed });
                        }
                    }
                    else if (bots::movePartyOn())
                    {
                        // think() runs after this. A party follow, a solo hunt it already owns, or a fight
                        // would swap the path with this walk on the same tick. Between hunts the walk still goes.
                        // A solo activity owns that hunt only once the bot is in a starting area. Outside it, this
                        // walk is still the trip to that area.
                        const bool partyOwns = PChar->PParty != nullptr;
                        const bool soloHere  = PChar->loc.zone != nullptr && bots::inStartingArea(PChar->getZone());
                        // Outside the starting area a focus or a prey spot is the field this walk is leaving.
                        // Counting it here used to skip the walk on every tick once think() had swung at a mob.
                        const bool soloOwns  = soloHere && (bot.focusTarget != 0 || bot.preySpot.has_value() || bot.activity == bots::Activity::Solo);
                        if (!partyOwns && !soloOwns && !bots::underAttack(PChar) && !PChar->isDead() && !PChar->isInEvent() &&
                            PChar->status == xi::Status::Normal && !bots::charZoning(PChar))
                        {
                            if (!starterGoals.contains(bot.charId) && due)
                            {
                                bots::tickprof::Span starter(bots::tickprof::Part::Starter);
                                const auto home   = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
                                const auto nation = bots::starterNation(PChar->getZone(), home);
                                const auto place  = bots::soloPlace(PChar->GetMLevel(), nation);
                                if (!place)
                                {
                                    bot.toStarter = false;
                                }
                                else
                                {
                                    starterGoals[bot.charId] = StarterGoal{ place->zone, place->pos };
                                    ShowInfoFmt("bots: {} walks toward {} to level (level {})", bot.name, zoneText(place->zone), static_cast<int>(PChar->GetMLevel()));
                                }
                            }
                            if (const auto goal = starterGoals.find(bot.charId); goal != starterGoals.end() && bot.toStarter)
                            {
                                if (PChar->getZone() == goal->second.zone)
                                {
                                    constexpr float kStarterNear = 5.0f;
                                    if (bots::routeNamed(bot.charId, "starter"))
                                    {
                                        bots::endRoute(bot.charId);
                                    }
                                    const auto dist = distance(PChar->loc.p, goal->second.pos);
                                    if (dist > kStarterNear)
                                    {
                                        bool stalled = false;
                                        {
                                            auto&      approach = starterNear[bot.charId];
                                            const auto stallFor = std::chrono::seconds(bots::moveFallbackSeconds() > 0 ? bots::moveFallbackSeconds() : 60);
                                            // A gap means this walk was not running (dead, a cutscene, still on the zone line).
                                            const bool away = approach.check == timer::time_point{} || now - approach.check > std::chrono::seconds(2);
                                            if (away)
                                            {
                                                approach.since = now;
                                                approach.check = now;
                                                approach.dist  = dist;
                                            }
                                            else if (now - approach.check >= std::chrono::seconds(1))
                                            {
                                                approach.check = now;
                                                if (approach.dist - dist >= 5.0f)
                                                {
                                                    approach.since = now;
                                                    approach.dist  = dist;
                                                }
                                                else if (now - approach.since >= stallFor)
                                                {
                                                    stalled = true;
                                                }
                                            }
                                        }
                                        if (stalled)
                                        {
                                            ShowInfoFmt("bots: {} route failed (starter): no path", bot.name);
                                            dropStarter({ .clearNear = true, .clearRetry = false, .route = EndStarterRoute::No });
                                            holdStarter();
                                        }
                                        else if (packets_ != nullptr)
                                        {
                                            bots::walkTo(PChar, goal->second.pos, kStarterNear, now, "starter", &bot, packets_.get());
                                        }
                                    }
                                    else
                                    {
                                        dropStarter({ .clearNear = true, .clearRetry = true, .route = EndStarterRoute::No });
                                    }
                                }
                                else
                                {
                                    // Back on a zone line. The in-zone clock starts again after the next arrival.
                                    starterNear.erase(bot.charId);
                                    // Past, or no zone line: the same instant move as the switch off. Do not walk and retry.
                                    const bool shipBlock = PChar->loc.zone != nullptr &&
                                                           !bots::shipDenied(PChar->getZone(), goal->second.zone, PChar).empty();
                                    // A low-level bot stranded across a pass it does not hold goes home the instant way too
                                    // (owner, Dec 1): standing on the wrong continent for good is worse than one move home.
                                    const bool instant = PChar->loc.zone != nullptr &&
                                                         (shipBlock || bots::pastZone(PChar->getZone()) || bots::pastZone(goal->second.zone) ||
                                                          !bots::zoneReach(PChar->getZone(), goal->second.zone));
                                    if (instant)
                                    {
                                        if (!bots::moveSwapHeld(PChar, goal->second.zone, "starter"))
                                        {
                                            const auto zone    = goal->second.zone;
                                            const auto standAt = goal->second.pos;
                                            const auto moved   = bots::travel(PChar, zone, standAt, "starter");
                                            if (moved == bots::TravelResult::Moved)
                                            {
                                                dropStarter({ .clearNear = true, .clearRetry = true, .route = EndStarterRoute::No });
                                                ShowInfoFmt("bots: {} goes to {} to level (level {})", bot.name, zoneText(zone), static_cast<int>(PChar->GetMLevel()));
                                            }
                                            else
                                            {
                                                dropStarter({ .clearNear = true, .clearRetry = false, .route = EndStarterRoute::IfNamed });
                                                holdStarter();
                                            }
                                        }
                                    }
                                    else if (!bots::moveSwapHeld(PChar, goal->second.zone, "starter") && packets_ != nullptr)
                                    {
                                        const auto step = bots::routeToZone(PChar, goal->second.zone, now, "starter", &bot, packets_.get(), goal->second.pos);
                                        if (step == bots::RouteMove::Failed)
                                        {
                                            if (shipBlock)
                                            {
                                                starterShipHold.insert(bot.charId);
                                            }
                                            dropStarter({ .clearNear = false, .clearRetry = false, .route = EndStarterRoute::Always });
                                            holdStarter();
                                        }
                                    }
                                }
                            }
                        }
                    }
                    else if (due)
                    {
                        bots::tickprof::Span starter(bots::tickprof::Part::Starter);
                        const auto home   = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
                        const auto nation = bots::starterNation(PChar->getZone(), home);
                        const auto place  = bots::soloPlace(PChar->GetMLevel(), nation);
                        if (!place)
                        {
                            bot.toStarter = false;
                        }
                        else if (!bots::moveSwapHeld(PChar, place->zone, "starter"))
                        {
                            bot.toStarter = false;
                            ShowInfoFmt("bots: {} goes to {} to level (level {})", bot.name, zoneText(place->zone), static_cast<int>(PChar->GetMLevel()));
                            bots::travel(PChar, place->zone, place->pos, "starter");
                        }
                    }
                }
                // The first sort waits until the tick after the first prepare, and only a few run per tick.
                // Later sorts stay on the 2 second clock. A stamp that already matches returns immediately.
                if (bot.loginSort && !loginHold && !bot.loginPrepare && !prepared)
                {
                    if (loginSortsLeft > 0)
                    {
                        --loginSortsLeft;
                        bots::tickprof::noteLogin();
                        bots::tickprof::Span loginSpan(bots::tickprof::Part::Login);
                        bots::tickprof::Span sort(bots::tickprof::Part::Sort);
                        timed("sort", [&] { bots::sortBags(bot, *packets_, now); });
                        bot.loginSort = false;
                    }
                }
                else if (due && !bot.loginSort)
                {
                    bots::tickprof::Span sort(bots::tickprof::Part::Sort);
                    timed("sort", [&] { bots::sortBags(bot, *packets_, now); });
                }
                if (due)
                {
                    {
                        bots::tickprof::Span restock(bots::tickprof::Part::Restock);
                        timed("restock", [&] { bots::restock(bot, lua, now); });
                    }
                    {
                        bots::tickprof::Span linkshell(bots::tickprof::Part::LsUpkeep);
                        timed("linkshell", [&] { bots::linkshellUpkeep(bot, lua, now); });
                    }
                }
                else if (bot.gather && bot.gather->giveTool != 0)
                {
                    bots::tickprof::Span restock(bots::tickprof::Part::Restock);
                    timed("restock", [&] { bots::grantGatherTool(bot, lua); });
                }
                }
                // ACTIVE_EVERYWHERE (test): every bot plays as if a real player were in its zone, to measure what that costs.
                // SOLO_ACTIVE or CROWD: a bot below SOLO_BELOW, alone in a starting area, hunts with nobody else in the zone.
                const bool soloHere = (soloActive || crowd) && soloBelow > 0 && !bot.citizen && !bot.withPlayer && PChar->PParty == nullptr &&
                                      static_cast<uint32>(PChar->GetMLevel()) < soloBelow && bots::inStartingArea(PChar->getZone());
                const bool active = bot.withPlayer || occupied.contains(PChar->getZone()) || activeEverywhere || soloHere;
                // Before this tick's fights. The first read is a login (catch-up already applied), not a ding.
                // jobs.job, not GetMLevel: a level sync still plays the level-up, and GetMLevel stays capped.
                if (!bot.levelSeenSet)
                {
                    bot.levelSeenSet = true;
                    bot.levelJob     = static_cast<uint8>(PChar->GetMJob());
                    bot.levelSeen    = PChar->jobs.job[bot.levelJob];
                }
                const bool nearZone = PChar->loc.zone != nullptr && occupied.contains(PChar->getZone());
                if (bots::crafterBot(bot))
                {
                    timed("crafter", [&] { bots::crafterSupply(bot, lua, now); });
                }
                if (bots::fillerBot(bot))
                {
                    timed("filler", [&] { bots::fillerSupply(bot, lua, now); });
                }
                if (bots::subhelpBot(bot))
                {
                    timed("subhelp", [&] { bots::subhelpSupply(bot, lua, now); });
                }
                if (thinkThisTick(bot, PChar, nearZone))
                {
                    const auto thinkStart = bots::tickprof::clock();
                    timed("think", [&] { bots::think(bot, *packets_, poolIds_, active, now); });
                    bots::tickprof::addNearAway(nearZone, thinkStart);
                }
                else
                {
                    // Same drain a logout or a pending zone already uses. think() is what pops the list.
                    drainIfQuiet(PChar);
                }
                if (auto* PNow = bot.entity(); PNow != nullptr)
                {
                    timed("settle", [&] { bots::settle(bot); });
                    const auto jobNow   = static_cast<uint8>(PNow->GetMJob());
                    const auto levelNow = PNow->jobs.job[jobNow];
                    // A job change is a new level, not a ding.
                    if (jobNow != bot.levelJob)
                    {
                        bot.levelJob  = jobNow;
                        bot.levelSeen = levelNow;
                    }
                    else if (levelNow > bot.levelSeen)
                    {
                        bot.levelSeen = levelNow;
                        bot.leveledAt = now;
                        bots::retargetPartyMeet(bot);
                        bots::pilotOnLevel(bot);
                    }
                    else if (levelNow < bot.levelSeen)
                    {
                        bot.levelSeen = levelNow;
                    }
                }
            }
        }
        // FAR_PROBE: after this tick's walks have asked the far slice, so a probe search does not take their turn.
        bots::farProbeTick(now);
        bots::clearLootBots();

        // After this tick's enterZone, so a zone change just finished is visible to the hold check.
        noteZones(now);

        for (const auto& row : bots::takeHandoffs())
        {
            const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == row.charId; });
            if (bot == online_.end() || bot->entity() == nullptr)
            {
                handoffWait_.erase(row.charId);
                continue;
            }
            if (logoutQueued_.contains(bot->charId))
            {
                // Keep the request. A logout that does not run (player came back, budget spent) still needs it.
                bots::queueHandoff(row.charId, row.zone, row.pos);
                continue;
            }
            const auto wait = handoffWait_.find(bot->charId);
            if (wait != handoffWait_.end() && now < wait->second)
            {
                bots::queueHandoff(row.charId, row.zone, row.pos);
                continue;
            }
            if (zonePassHolds(*bot, now))
            {
                // Freeing a character the zone pass still has is the soak crash. Try again in a few seconds.
                handoffWait_[bot->charId] = now + kHandoffBusyRetry;
                bots::queueHandoff(row.charId, row.zone, row.pos);
                continue;
            }
            handoffWait_.erase(bot->charId);
            bots::fillerRelease(online_, *bot, *packets_, now);
            if (inCutscene(*bot) || !handoff(*bot, row.zone, row.pos))
            {
                bots::queueHandoff(row.charId, row.zone, row.pos);
            }
        }

        drainLogouts();

        std::erase_if(online_,
                      [](auto& bot)
                      {
                          // Grok merge fix round (Claude #7, #9): a character gone without logout() still drops its queue.
                          if (bot.entity() != nullptr)
                          {
                              return false;
                          }
                          bots::crafterForget(bot);
                          bots::fillerForget(bot.charId);
                          bots::forgetQuestLog(bot.charId);
                          bots::shardOnLogout(bot);
                          bots::subjobOnLogout(bot);
                          bots::forgetRideTrip(bot.charId);
                          return true;
                      });
        onlineAtStale_ = true;

        bots::kazhamRideSchedule(online_, now);
        bots::handleChat(online_, poolNames_);
        bots::chatter(online_, poolNames_, now);
        if (bots::panelChatOn() && now >= nextPanel_)
        {
            nextPanel_ = now + std::chrono::seconds(2);
            bots::pollPanelChat(online_, *packets_);
        }
        // Once a second while PANEL_GM is on. The poll itself does not read when the switch is off.
        if (bots::panelGmOn() && now >= nextPanelGm_)
        {
            nextPanelGm_ = now + std::chrono::seconds(1);
            bots::pollPanelGm();
        }
        // PANEL_PLAYERS. Off, this is the startup or switch-off DELETE only. No write when nobody is here.
        bots::writePanelPlayers();
        bots::deliverChat(online_, *packets_);

        // After settle, chat, and any zone-in this tick. The PC spawn list is cleared and the
        // position bit is dropped, so a move is not fanned out to other bots. HP stays set so
        // PostTick can still push the alliance group update.
        forQuietBots(quietRelease);

        std::erase_if(online_,
                      [](auto& bot)
                      {
                          // Grok merge fix round (Claude #7, #9): a character gone without logout() still drops its queue.
                          if (bot.entity() != nullptr)
                          {
                              return false;
                          }
                          bots::crafterForget(bot);
                          bots::fillerForget(bot.charId);
                          bots::forgetQuestLog(bot.charId);
                          bots::shardOnLogout(bot);
                          bots::subjobOnLogout(bot);
                          bots::forgetRideTrip(bot.charId);
                          return true;
                      });
        onlineAtStale_ = true;
    }

    // Claims, places, and logs this bot in. False when another map owns them or their zone is not here.
    auto placeAndLogin(const bots::PoolEntry& chosen) -> bool
    {
        if (!bots::claimBot(chosen.charId))
        {
            return false;
        }

        // A cohort member logs in inside its home city. Another map owns that city: leave the claim for it.
        if (chosen.cohort != 0 && bots::cohortOn(chosen.cohort))
        {
            if (const auto place = bots::cohortLoginPlace(chosen.cohort))
            {
                bots::placeAt(chosen.charId, *place);
                login(chosen);
                return true;
            }
            bots::releaseBot(chosen.charId);
            return false;
        }

        // SG: a full-helper Sage starts in a city, spread out. Under 75 it logs in like any pool bot and levels.
        if (chosen.sage && bots::sageBotsOn())
        {
            if (const auto place = bots::sageLoginPlace(online_, chosen.level))
            {
                bots::placeAt(chosen.charId, *place);
                ShowInfoFmt("bots: sage {} logs in at {}", chosen.name, zoneText(place->zone));
                login(chosen);
                return true;
            }
        }

        // A crafter stands at their spot in Lower Jeuno. Another map owns that zone: leave the claim for it.
        if (chosen.crafter != 0 && bots::crafterBotsOn())
        {
            if (const auto place = bots::crafterLoginPlace(chosen.crafter))
            {
                bots::placeAt(chosen.charId, *place);
                ShowInfoFmt("bots: crafter {} logs in at {}", chosen.name, zoneText(place->zone));
                login(chosen);
                return true;
            }
            bots::releaseBot(chosen.charId);
            return false;
        }

        // A filler stands in Lower Jeuno until a party calls it. Another map owns that zone: leave the claim.
        if (chosen.filler && bots::fillerBotsOn())
        {
            if (const auto place = bots::fillerLoginPlace(online_))
            {
                bots::placeAt(chosen.charId, *place);
                ShowInfoFmt("bots: filler {} logs in at {}", chosen.name, zoneText(place->zone));
                login(chosen);
                return true;
            }
            bots::releaseBot(chosen.charId);
            return false;
        }

        // A subjob helper stands in Lower Jeuno until a farm starts. Another map owns that zone: leave the claim.
        if (chosen.subhelp && bots::subjobHelpersOn())
        {
            if (const auto place = bots::subhelpLoginPlace(online_))
            {
                bots::placeAt(chosen.charId, *place);
                ShowInfoFmt("bots: subhelp {} logs in at {}", chosen.name, zoneText(place->zone));
                login(chosen);
                return true;
            }
            bots::releaseBot(chosen.charId);
            return false;
        }

        const auto soloBelow  = bots::settingOr<uint32>("bots.SOLO_BELOW", 10);
        // FRESH_START never places from the card level. A level under SOLO_BELOW still uses soloPlace below.
        const auto campChance = bots::freshStartOn() ? 0u : bots::settingOr<uint32>("bots.CAMP_CHANCE", 70);
        uint16     armZone    = 0;
        bool       armParty   = false;
        if (soloBelow > 0 && chosen.level < soloBelow)
        {
            const auto nation = bots::crowdOn() && chosen.nation < 3 ? chosen.nation : charNation(chosen.charId);
            if (const auto place = bots::soloPlace(chosen.level, nation))
            {
                bots::placeAt(chosen.charId, *place);
                ShowInfoFmt("bots: {} solos in {} (level {})", chosen.name, zoneText(place->zone), static_cast<int>(chosen.level));
            }
            else if (bots::splitMode() && !bots::zoneLocal(bots::charZone(chosen.charId)))
            {
                bots::releaseBot(chosen.charId);
                return false;
            }
            else
            {
                ShowWarningFmt("bots: no starting area for {} (level {}); left where they were", chosen.name, static_cast<int>(chosen.level));
            }
        }
        else
        {
            // Most go out to a camp for their level; the rest start at their pool home.
            // A home on another map is not a login zone: use a local camp, or leave them for that map.
            const auto camps    = bots::findCamps(chosen.level);
            const bool homeHere = !bots::splitMode() || bots::zoneLocal(bots::homeZone(chosen.charId));
            const bool campRoll = !camps.empty() && xirand::GetRandomNumber<uint32>(100) < campChance;
            // CAMP_CHANCE only. A home on another map still uses the camp list below.
            // A cohort bot (its switch on) is never a presence fill, so it is not placed as one.
            if (campRoll && bots::zonePresenceOn() &&
                bots::presence::entryCohort(chosen.cohort, chosen.keyBot, bots::jpBotsOn(), bots::keyBotsOn(), bots::windyBotsOn(), bots::haremOn()) == 0)
            {
                const auto nation = chosen.nation < 3 ? chosen.nation : charNation(chosen.charId);
                const auto picked = bots::presenceLogin(chosen.level, nation, chosen.charId, online_);
                if (picked.zone != 0)
                {
                    if (const auto place = bots::presencePlace(picked.zone, chosen.level, chosen.charId, picked.party))
                    {
                        bots::placeAt(chosen.charId, *place);
                        armZone  = picked.zone;
                        armParty = picked.party;
                    }
                }
            }
            if (armZone == 0 && (campRoll || !homeHere))
            {
                if (!camps.empty())
                {
                    const auto& camp = camps[xirand::GetRandomNumber<std::size_t>(camps.size())];
                    bots::placeAt(chosen.charId, { camp.zone, bots::spotNear(camp.zone, camp.pos, 5.0f, 25.0f, true).point });
                }
                else if (homeHere)
                {
                    bots::placeAtHome(chosen.charId);
                }
                else
                {
                    bots::releaseBot(chosen.charId);
                    return false;
                }
            }
            else if (armZone == 0)
            {
                bots::placeAtHome(chosen.charId);
            }
        }

        login(chosen);
        if (armZone != 0)
        {
            for (auto& bot : online_)
            {
                if (bot.charId != chosen.charId)
                {
                    continue;
                }
                if (auto* PChar = bot.entity())
                {
                    bots::presenceArmLogin(bot, PChar, armZone, armParty, timer::now());
                }
                break;
            }
        }
        return true;
    }

    // One count per side. Loading bots count, the same as the old online_.size() check.
    // With every cohort switch off, everyone is side 0.
    auto countSides() const -> std::array<std::size_t, 5>
    {
        std::array<std::size_t, 5> on{};
        for (const auto& bot : online_)
        {
            const auto side = bots::botCohort(bot);
            if (side < on.size())
            {
                ++on[side];
            }
        }
        return on;
    }

    auto sideShort(const std::array<std::size_t, 5>& on) const -> bool
    {
        for (uint8 id = 0; id < on.size(); ++id)
        {
            if (on[id] < sideTarget_[id])
            {
                return true;
            }
        }
        return false;
    }

    auto sideOver(const std::array<std::size_t, 5>& on) const -> bool
    {
        for (uint8 id = 0; id < on.size(); ++id)
        {
            if (sideTarget_[id] < on[id])
            {
                return true;
            }
        }
        return false;
    }

    // A cohort slot: the role furthest under the 4/5/5 mix, close in level to whoever is already on.
    auto loginGroup(const uint8 cohort) -> bool
    {
        std::array<std::size_t, 4> roles{};
        int                        levelSum = 0;
        int                        levelN   = 0;
        for (const auto& bot : online_)
        {
            if (bots::botCohort(bot) != cohort || bot.entity() == nullptr)
            {
                continue;
            }
            const auto role = bots::keyRole(static_cast<uint8>(bot.entity()->GetMJob()));
            if (role < roles.size())
            {
                roles[role]++;
            }
            levelSum += static_cast<int>(bot.entity()->GetMLevel());
            ++levelN;
        }

        // This process's share. The full ONLINE count would size the mix for bots that are on another map.
        const auto cap = static_cast<uint32>(sideTarget_[cohort]);
        int        bestRole = 3;
        int        bestDef  = 0;
        for (int role = 0; role < 3; ++role)
        {
            const int def = static_cast<int>(bots::keyQuota(cap, static_cast<uint8>(role))) - static_cast<int>(roles[static_cast<std::size_t>(role)]);
            if (def > bestDef)
            {
                bestDef  = def;
                bestRole = role;
            }
        }

        std::vector<int> order{ bestRole };
        for (int role = 0; role < 4; ++role)
        {
            if (role != bestRole)
            {
                order.push_back(role);
            }
        }

        const int center = levelN > 0 ? levelSum / levelN : -1;
        const int band   = bots::partySpread() * 2;
        for (const int role : order)
        {
            std::vector<const bots::PoolEntry*> inBand;
            std::vector<const bots::PoolEntry*> any;
            for (const auto& entry : pool_)
            {
                if (entry.cohort != cohort || !available(entry) || bots::keyRole(entry.job) != static_cast<uint8>(role))
                {
                    continue;
                }
                any.push_back(&entry);
                if (center < 0 || std::abs(static_cast<int>(entry.level) - center) <= band)
                {
                    inBand.push_back(&entry);
                }
            }
            auto& cands = inBand.empty() ? any : inBand;
            if (cands.empty())
            {
                continue;
            }
            uint8 top = 0;
            for (const auto* entry : cands)
            {
                top = std::max(top, entry->level);
            }
            std::erase_if(cands, [&](const bots::PoolEntry* entry) { return entry->level != top; });
            const auto* entry = cands[xirand::GetRandomNumber<std::size_t>(cands.size())];
            std::vector<const bots::PoolEntry*> rest;
            for (const auto* candidate : cands)
            {
                if (candidate != entry)
                {
                    rest.push_back(candidate);
                }
            }
            if (placeAndLogin(*entry))
            {
                return true;
            }
            for (const auto* candidate : rest)
            {
                if (placeAndLogin(*candidate))
                {
                    return true;
                }
            }
        }
        return false;
    }

    // SG: the next Sage who is not on yet, by name. placeAndLogin puts a level-75 one in a city no other Sage is in.
    void loginFiller()
    {
        std::vector<const bots::PoolEntry*> order;
        for (const auto& entry : pool_)
        {
            if (entry.filler && available(entry))
            {
                order.push_back(&entry);
            }
        }
        std::ranges::sort(order, [](const bots::PoolEntry* a, const bots::PoolEntry* b) { return a->name < b->name; });
        for (const auto* entry : order)
        {
            if (placeAndLogin(*entry))
            {
                return;
            }
        }
    }

    void loginSubhelp()
    {
        std::vector<const bots::PoolEntry*> order;
        for (const auto& entry : pool_)
        {
            if (entry.subhelp && available(entry))
            {
                order.push_back(&entry);
            }
        }
        std::ranges::sort(order, [](const bots::PoolEntry* a, const bots::PoolEntry* b) { return a->name < b->name; });
        for (const auto* entry : order)
        {
            if (placeAndLogin(*entry))
            {
                return;
            }
        }
    }

    void loginCrafter()
    {
        std::vector<const bots::PoolEntry*> order;
        for (const auto& entry : pool_)
        {
            if (entry.crafter != 0 && available(entry))
            {
                order.push_back(&entry);
            }
        }
        std::ranges::sort(order, [](const bots::PoolEntry* a, const bots::PoolEntry* b) { return a->crafter < b->crafter; });
        for (const auto* entry : order)
        {
            if (placeAndLogin(*entry))
            {
                return;
            }
        }
    }

    void loginSage()
    {
        std::vector<const bots::PoolEntry*> order;
        for (const auto& entry : pool_)
        {
            if (entry.sage && available(entry))
            {
                order.push_back(&entry);
            }
        }
        std::ranges::sort(order, [](const bots::PoolEntry* a, const bots::PoolEntry* b) { return a->name < b->name; });
        for (const auto* entry : order)
        {
            if (placeAndLogin(*entry))
            {
                return;
            }
        }
    }

    // Least-represented job first, so the online set stays mixed.
    // Citizens (lowest char ids) log in before anyone else, and never at a camp.
    void loginNext()
    {
        const auto on = countSides();
        // Yamato first, then Keystone, then Famiglia. One login per interval, same as before the third group.
        // A Keystone login that cannot run does not take a pool slot when the pool is already full.
        // That used to return before Famiglia and the Harem were tried.
        bool keystoneBlocksPool = false;
        for (const uint8 id : { static_cast<uint8>(2), static_cast<uint8>(1), static_cast<uint8>(3), static_cast<uint8>(4) })
        {
            if (!bots::cohortOn(id) || on[id] >= sideTarget_[id])
            {
                continue;
            }
            if (loginGroup(id))
            {
                return;
            }
            if (id == 1 && on[0] >= sideTarget_[0])
            {
                keystoneBlocksPool = true;
            }
        }
        if (keystoneBlocksPool)
        {
            return;
        }

        const auto& citizens = citizenSet();
        bindHomes();
        if (!citizens.empty())
        {
            const bots::PoolEntry* citizen = nullptr;
            for (const auto& entry : pool_)
            {
                if (citizens.contains(entry.charId) && available(entry) && bots::zoneLocal(bots::citizenHomeZone(entry.charId)) &&
                    (citizen == nullptr || entry.charId < citizen->charId))
                {
                    citizen = &entry;
                }
            }
            if (citizen != nullptr && bots::claimBot(citizen->charId))
            {
                bots::placeCitizen(citizen->charId);
                login(*citizen);
                return;
            }
        }

        std::map<uint8, std::size_t> jobsOnline;
        for (const auto& bot : online_)
        {
            jobsOnline[bot.job]++;
        }

        std::set<uint8> playerLevels;
        for (const auto& [zone, player] : bots::playerZones(poolIds_))
        {
            playerLevels.insert(player.level);
        }
        // Prefer a pool level within LEVEL_WINDOW of someone online. Balance uses the same window. Invites use PARTY_LEVEL_SPREAD.
        const auto window = static_cast<int>(bots::settingOr<uint32>("bots.LEVEL_WINDOW", 10));
        const auto nearPlayer = [&](const bots::PoolEntry& entry)
        {
            return std::ranges::any_of(playerLevels, [&](const uint8 level) { return std::abs(static_cast<int>(entry.level) - static_cast<int>(level)) <= window; });
        };

        // CROWD: level-1 bots already in one nation's starter zones. About a third of that total is the cap.
        const bool          crowd = bots::crowdOn();
        const auto          now   = timer::now();
        std::array<int, 3>  levelOnes{};
        int                 levelTotal = 0;
        if (crowd)
        {
            for (const auto& bot : online_)
            {
                const auto* PChar = bot.entity();
                if (PChar == nullptr || PChar->GetMLevel() != 1)
                {
                    continue;
                }
                // A login or a zone change that has not finished still belongs to the zone it is going to.
                auto       zone    = xi::ZoneId::Unknown;
                const bool pending = PChar->loc.zone == nullptr || PChar->requestedZoneChange || PChar->status == xi::Status::Disappear ||
                                     (bot.session != nullptr && bot.session->blowfish.status == BLOWFISH_PENDING_ZONE);
                if (pending && bots::inStartingArea(PChar->loc.destination))
                {
                    zone = PChar->loc.destination;
                }
                else if (PChar->loc.zone != nullptr && bots::inStartingArea(PChar->getZone()))
                {
                    zone = PChar->getZone();
                }
                else
                {
                    continue;
                }
                const auto nation = bots::regionNation(zone);
                if (!nation || *nation >= levelOnes.size())
                {
                    continue;
                }
                ++levelOnes[*nation];
                ++levelTotal;
            }
        }

        static constexpr std::array<const char*, 3> nationName{ "San d'Oria", "Bastok", "Windurst" };
        std::vector<const bots::PoolEntry*> candidates;
        std::size_t                         fewest   = std::numeric_limits<std::size_t>::max();
        bool                                bestNear = false;
        // Who would be logged in if the cap did not hold anyone. The wait starts for that one name.
        std::vector<const bots::PoolEntry*> would;
        std::size_t                         wouldFewest = std::numeric_limits<std::size_t>::max();
        bool                                wouldNear   = false;
        const auto take = [](std::vector<const bots::PoolEntry*>& into, std::size_t& few, bool& bestFlag, const bots::PoolEntry& entry, const bool near, const std::size_t count)
        {
            if ((near && !bestFlag) || (near == bestFlag && count < few))
            {
                few      = count;
                bestFlag = near;
                into.clear();
            }
            if (near == bestFlag && count == few)
            {
                into.push_back(&entry);
            }
        };
        const auto preferLight = [&](std::vector<const bots::PoolEntry*>& list)
        {
            if (!crowd || list.empty() ||
                !std::ranges::all_of(list, [](const bots::PoolEntry* entry) { return entry->level == 1 && entry->nation < 3; }))
            {
                return;
            }
            int light = levelOnes[list.front()->nation];
            for (const auto* entry : list)
            {
                light = std::min(light, levelOnes[entry->nation]);
            }
            std::erase_if(list, [&](const bots::PoolEntry* entry) { return levelOnes[entry->nation] > light; });
        };
        for (const auto& entry : pool_)
        {
            if (!available(entry) || citizens.contains(entry.charId) || (entry.sage && bots::sageBotsOn()) ||
                (entry.crafter != 0 && bots::crafterBotsOn()) || (entry.filler && bots::fillerBotsOn()) ||
                (entry.subhelp && bots::subjobHelpersOn()) ||
                (entry.cohort >= 2 && !(entry.cohort == 4 && !bots::haremOn())) || (bots::keyBotsOn() && entry.keyBot))
            {
                continue;
            }

            // Over the cap: this level 1 stays in the queue. The wait is not stamped here.
            // A nation that has room again drops any old stamp. An expired stamp may log in this pass.
            // With the switch off this block does not run.
            bool allowed = true;
            if (crowd && entry.level == 1 && entry.nation < 3)
            {
                const int  nationCount = levelOnes[entry.nation];
                const bool room        = (nationCount + 1) <= (levelTotal + 3) / 3;
                if (room)
                {
                    crowdWait_.erase(entry.charId);
                }
                else
                {
                    const auto it      = crowdWait_.find(entry.charId);
                    const bool expired = it != crowdWait_.end() && now >= it->second;
                    if (!expired)
                    {
                        allowed = false;
                        if (crowdNoted_[entry.nation] == timer::time_point{} || now >= crowdNoted_[entry.nation])
                        {
                            crowdNoted_[entry.nation] = now + kCrowdWait;
                            ShowInfoFmt("bots: {} level 1s wait ({} in starter zones, {} online)", nationName[entry.nation], nationCount, levelTotal);
                        }
                    }
                }
            }

            const bool near     = nearPlayer(entry);
            const auto jobCount = jobsOnline[entry.job];
            if (crowd)
            {
                take(would, wouldFewest, wouldNear, entry, near, jobCount);
            }
            if (!allowed)
            {
                continue;
            }
            take(candidates, fewest, bestNear, entry, near, jobCount);
        }

        // The name that would have been logged in this pass. Only that one starts the 3-minute wait.
        if (crowd)
        {
            if (!would.empty())
            {
                preferLight(would);
                // One new stamp per pass, from the tied set, so the names trickle in after the wait
                // instead of all becoming free together.
                const auto start = xirand::GetRandomNumber<std::size_t>(would.size());
                for (std::size_t n = 0; n < would.size(); ++n)
                {
                    const auto* pick = would[(start + n) % would.size()];
                    if (pick->level != 1 || pick->nation >= 3)
                    {
                        continue;
                    }
                    const int  nationCount = levelOnes[pick->nation];
                    const bool room        = (nationCount + 1) <= (levelTotal + 3) / 3;
                    if (room || crowdWait_.contains(pick->charId))
                    {
                        continue;
                    }
                    crowdWait_[pick->charId] = now + kCrowdWait;
                    break;
                }
            }
            // A stamp that has already run out does not skip the cap an hour later.
            std::erase_if(crowdWait_, [&](const auto& item) { return now >= item.second; });
        }

        // Among a level-1 shortlist, the nation with fewer level 1s already out.
        preferLight(candidates);

        if (candidates.empty())
        {
            return;
        }

        const auto* entry = candidates[xirand::GetRandomNumber<std::size_t>(candidates.size())];

        // The rolled candidate first. Another map may already own them; the rest of the shortlist is the fallback.
        std::vector<const bots::PoolEntry*> order{ entry };
        for (const auto* candidate : candidates)
        {
            if (candidate != entry)
            {
                order.push_back(candidate);
            }
        }

        for (const auto* chosen : order)
        {
            if (placeAndLogin(*chosen))
            {
                return;
            }
        }
    }

    // The pool is loaded once. Level is written in place, so the index stays valid.
    auto poolRow(const uint32 charId) -> std::vector<bots::PoolEntry>::iterator
    {
        const auto at = poolAt_.find(charId);
        if (at == poolAt_.end() || at->second >= pool_.size() || pool_[at->second].charId != charId)
        {
            return pool_.end();
        }
        return pool_.begin() + static_cast<std::ptrdiff_t>(at->second);
    }

    // A recruiting party invites one bot at a time: same zone first, then a bot in this band's gathering
    // zone or already walking there. Tank, then healer from 15, then one support, then damage.
    // The band is the leader's level at the start. A new party starts only at that gathering spot.
    void formParties()
    {
        bots::tickprof::Span span(bots::tickprof::Part::Meet);
        if (!bots::settingOr<bool>("bots.BOT_PARTIES", false))
        {
            return;
        }

        if (bots::anyCohortOn())
        {
            static std::set<std::pair<uint32, std::size_t>> noted;
            for (const auto& bot : online_)
            {
                const char* label = bots::cohortWord(bots::botCohort(bot));
                if (label == nullptr)
                {
                    continue;
                }
                auto* PChar = bot.entity();
                if (leaving(bot) || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->PParty->members.size() < 2)
                {
                    continue;
                }
                if (!noted.insert({ PChar->PParty->GetPartyID(), PChar->PParty->members.size() }).second)
                {
                    continue;
                }
                std::string names;
                for (const auto* PMember : PChar->PParty->members)
                {
                    if (PMember == nullptr || PMember->objtype != TYPE_PC)
                    {
                        continue;
                    }
                    if (!names.empty())
                    {
                        names += ", ";
                    }
                    names += PMember->getName();
                }
                ShowInfoFmt("bots: {} party {}: {}", label, bot.name, names);
            }
        }

        const auto now              = timer::now();
        const auto minutes          = bots::settingOr<uint32>("bots.PARTY_RECRUIT_MINUTES", 20);
        const auto occupied         = bots::occupiedZones();
        const bool activeEverywhere = bots::settingOr<bool>("bots.ACTIVE_EVERYWHERE", false);
        const auto soloBelow        = bots::settingOr<uint32>("bots.SOLO_BELOW", 10);

        // Owner rule: no bot parties (and no LFP) under 10. SOLO_BELOW can only raise that floor.
        const auto leveling = [&](const auto level) { return static_cast<uint32>(level) < std::max<uint32>(soloBelow, 10); };
        const auto idle     = [](const bots::Bot& bot)
        {
            auto* PChar = bot.entity();
            if (PChar == nullptr)
            {
                return false;
            }
            if (PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr))
            {
                return false;
            }
            if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
            {
                return false;
            }
            if (PChar->isInEvent() || bot.gather || bot.headingOut || bot.returnUntil != timer::time_point{})
            {
                return false;
            }
            return PChar->status == xi::Status::Normal && !PChar->isDead();
        };
        // A shop, fishing, crafting, auction, or bazaar trip, an activity, or an errand. formParties keeps the meet off
        // these; RECRUIT_NEAR does not pull them across zone lines.
        const auto busyBot = [](const bots::Bot& bot) -> bool
        {
            return bot.shop || bot.fishing || bot.crafting || bot.auction || bot.bazaar || bot.activity == bots::Activity::Farm ||
                   bot.activity == bots::Activity::Gather || bot.activity == bots::Activity::Fish || bot.activity == bots::Activity::Craft ||
                   bot.activity == bots::Activity::Bazaar || bot.activity == bots::Activity::Auction || bot.mission || bot.hourglass || bot.bag ||
                   bots::trustwalk::trustArmedBusy(bots::questTrustsOn(), bot.trustQuest) ||
                   // A ZONE_PRESENCE fill (only ever set with that switch on) holds its zone's floor: recruiting it away
                   // would drain the floor and the next presence check would send a replacement, churning the same bots.
                   bot.presenceZone != 0;
        };

        // char id, and the online_ order of bots standing in a zone or walking to one.
        // Pool parties only consider the camp zone and that party's meet zones.
        std::unordered_map<uint32, bots::Bot*>                  byId;
        std::unordered_map<uint16, std::vector<std::size_t>>    atZone;
        std::unordered_map<uint16, std::vector<std::size_t>>    atMeet;
        byId.reserve(online_.size());
        for (std::size_t i = 0; i < online_.size(); ++i)
        {
            byId.emplace(online_[i].charId, &online_[i]);
            if (auto* PHere = online_[i].entity(); PHere != nullptr && PHere->loc.zone != nullptr)
            {
                atZone[static_cast<uint16>(PHere->getZone())].push_back(i);
            }
            if (online_[i].partyMeet)
            {
                atMeet[static_cast<uint16>(online_[i].partyMeet->zone)].push_back(i);
            }
        }

        // An open party's current band. A full party is not still taking people.
        // Worked out once per leader per pass: held() asks this for every candidate, for every recruiting party.
        struct Band
        {
            bool open{};
            int  lo{};
            int  hi{};
        };
        std::map<uint32, Band> bands;
        const auto couldTake = [&](const bots::PartyRecruit& row, const int level) -> bool
        {
            auto found = bands.find(row.leaderId);
            if (found == bands.end())
            {
                Band       band{ true, static_cast<int>(row.center), static_cast<int>(row.center) };
                const auto leaderAt = byId.find(row.leaderId);
                auto*      leader   = leaderAt != byId.end() ? leaderAt->second : nullptr;
                if (leader != nullptr && leader->entity() != nullptr && leader->entity()->PParty != nullptr)
                {
                    auto* PParty = leader->entity()->PParty;
                    band.open    = !(PParty->IsFull() || PParty->members.size() >= 6);
                    band.lo      = 255;
                    band.hi      = 0;
                    int counted = 0;
                    for (const auto* PMember : PParty->members)
                    {
                        const auto level = bots::memberBandLevel(PMember);
                        if (!level.has_value())
                        {
                            continue;
                        }
                        band.lo = std::min(band.lo, *level);
                        band.hi = std::max(band.hi, *level);
                        ++counted;
                    }
                    if (counted == 0)
                    {
                        band.lo = static_cast<int>(row.center);
                        band.hi = band.lo;
                    }
                }
                found = bands.emplace(row.leaderId, band).first;
            }
            return found->second.open && bots::fitsBand(static_cast<int>(row.center), found->second.lo, found->second.hi, level);
        };
        // Key bots only party with key bots. JP bots only party with JP bots. Normal bots only party with normal bots.
        // A real player is none of those, so this filter does not apply to them.
        // Built once per pass. eligible() asks this for every candidate of every recruiting party.
        std::map<uint32, uint8> sideOf;
        if (bots::anyCohortOn())
        {
            for (const auto& one : online_)
            {
                sideOf.emplace(one.charId, bots::botCohort(one));
            }
        }
        const auto sameSide = [&](const bots::Bot& candidate, const uint32 leaderId) -> bool
        {
            if (!bots::anyCohortOn())
            {
                return true;
            }
            const auto leader = sideOf.find(leaderId);
            return leader != sideOf.end() && leader->second == bots::botCohort(candidate);
        };
        // Same zone as this bot, and that party would still invite them. Left for it, not pulled across zones.
        const auto held = [&](const bots::Bot& candidate, const uint32 exceptId) -> bool
        {
            auto* PCand = candidate.entity();
            if (PCand == nullptr || PCand->loc.zone == nullptr)
            {
                return false;
            }
            const int level = static_cast<int>(PCand->GetMLevel());
            for (const auto other : bots::recruitLeadersIn(PCand->getZone()))
            {
                if (other == exceptId || !sameSide(candidate, other))
                {
                    continue;
                }
                const auto* row = bots::recruitByLeader(other);
                if (row == nullptr || row->zone != PCand->getZone())
                {
                    continue;
                }
                if (couldTake(*row, level))
                {
                    return true;
                }
            }
            return false;
        };

        // RECRUIT_NEAR: whether a bot outside the camp zone can be pulled across zone lines at all. The leader-free
        // half of the gate, worked out once per pass per bot instead of once per leader: idle, not busy, not held by
        // a party recruiting in its own zone (that zone is not the asking camp, so the asking leader never counts).
        std::vector<int8> farMemo;
        const auto        farFree = [&](const std::size_t i) -> bool
        {
            if (farMemo.empty())
            {
                farMemo.assign(online_.size(), -1);
            }
            if (i >= farMemo.size())
            {
                return false;
            }
            if (farMemo[i] < 0)
            {
                const auto& candidate = online_[i];
                auto*       PCand     = candidate.entity();
                const bool  gone = PCand == nullptr || candidate.leaving || candidate.citizen || candidate.egFarm || candidate.withPlayer || PCand->PParty != nullptr ||
                                  PCand->loc.zone == nullptr || PCand->requestedZoneChange || PCand->isDead() || PCand->status != xi::Status::Normal ||
                                  bots::recruitByLeader(candidate.charId) != nullptr;
                farMemo[i] = !gone && bots::recruitFarOk(1, busyBot(candidate), idle(candidate), held(candidate, 0)) ? 1 : 0;
            }
            return farMemo[i] == 1;
        };

        std::set<std::string> pending;
        for (const auto id : bots::recruitLeaderIds())
        {
            if (const auto* rec = bots::recruitByLeader(id))
            {
                const auto bot = byId.find(rec->leaderId);
                if (bot != byId.end())
                {
                    for (const auto& name : bot->second->invites)
                    {
                        pending.insert(name);
                    }
                }
            }
        }

        // Existing parties first, so a new party doesn't take the bots they are about to invite.
        // The key stays on the bot who started it. When that bot has left, or logged out, move it to the bot who leads now.
        for (const auto id : bots::recruitLeaderIds())
        {
            auto* rec = bots::recruitByLeader(id);
            if (rec == nullptr || rec->farm)
            {
                continue;
            }

            const auto findBot = [&](const uint32 charId) -> std::vector<bots::Bot>::iterator
            {
                const auto at = byId.find(charId);
                if (at == byId.end())
                {
                    return online_.end();
                }
                return online_.begin() + static_cast<std::ptrdiff_t>(at->second - online_.data());
            };
            const auto leads = [](const bots::Bot& candidate)
            {
                auto* P = candidate.entity();
                return P != nullptr && !candidate.leaving && !candidate.citizen && P->PParty != nullptr && P->PParty->GetLeader() == P;
            };
            const auto solo = [&](const bots::Bot& candidate)
            {
                auto* P = candidate.entity();
                return P != nullptr && !candidate.leaving && !candidate.citizen && P->PParty == nullptr && rec->partyId == 0 && rec->campAvg == 0 && !rec->atCamp;
            };
            const auto inThisParty = [&](const bots::Bot& candidate)
            {
                auto* P = candidate.entity();
                if (P == nullptr || P->PParty == nullptr)
                {
                    return false;
                }
                if (rec->partyId != 0 && P->PParty->GetPartyID() == rec->partyId)
                {
                    return true;
                }
                const auto* PLeader = P->PParty->GetLeader();
                if (PLeader != nullptr && PLeader->id == id)
                {
                    return true;
                }
                // SetLeader replaced the party id. The bot who still holds the row is in this party.
                if (const auto owner = findBot(id); owner != online_.end())
                {
                    auto* POwner = owner->entity();
                    if (POwner != nullptr && POwner->PParty == P->PParty)
                    {
                        return true;
                    }
                }
                return false;
            };

            auto holder = findBot(id);
            if (holder == online_.end() || (!leads(*holder) && !solo(*holder)))
            {
                holder = online_.end();
                for (auto it = online_.begin(); it != online_.end(); ++it)
                {
                    if (leads(*it) && inThisParty(*it))
                    {
                        holder = it;
                        break;
                    }
                }
                if (holder == online_.end())
                {
                    bool member = false;
                    for (const auto& candidate : online_)
                    {
                        if (inThisParty(candidate))
                        {
                            member = true;
                            break;
                        }
                    }
                    if (!member)
                    {
                        bots::dropRecruit(id);
                    }
                    continue;
                }
                if (auto old = findBot(id); old != online_.end())
                {
                    old->invites.clear();
                    bots::noteInvitesChanged();
                }
                bots::recruitFor(holder->entity());
                rec = bots::recruitByLeader(holder->charId);
                if (rec == nullptr)
                {
                    continue;
                }
            }

            bots::Bot* bot   = &*holder;
            auto*      PChar = bot->entity();
            if (bots::bstSoloer(PChar))
            {
                bot->invites.clear();
                bots::noteInvitesChanged();
                continue;
            }
            if (PChar->PParty != nullptr && rec->partyId != PChar->PParty->GetPartyID())
            {
                // SetLeader already replaced the party id. recruitFor moves the camp key
                // with the row. Writing partyId alone left the stay under the id that just ended.
                bots::recruitFor(PChar);
                rec = bots::recruitByLeader(PChar->id);
                if (rec == nullptr)
                {
                    continue;
                }
            }

            const bool full = PChar->PParty != nullptr && (PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6);
            const bool heading = bot->headingOut || bot->returnUntil != timer::time_point{};
            const bool formingRow = !rec->atCamp && rec->campAvg == 0 && !heading;
            const auto age = now - rec->since;
            const bool recruitDue = formingRow && minutes > 0 && age >= std::chrono::minutes(minutes);
            // The forming phase has its own stamp. A camp or a head-out clears it, so losing the camp
            // starts FORM_CAMP_MIN again. The recruit row's `since` is the short-party timer only.
            const auto nowSec = std::chrono::duration_cast<std::chrono::seconds>(now.time_since_epoch()).count();
            bots::partytrip::FormStamp prior;
            prior.forming = rec->formingSince != timer::time_point{};
            if (prior.forming)
            {
                prior.sinceSec = std::chrono::duration_cast<std::chrono::seconds>(rec->formingSince.time_since_epoch()).count();
            }
            const auto next = bots::partytrip::stepFormingStamp(prior, formingRow, nowSec);
            if (!next.forming)
            {
                rec->formingSince = {};
                rec->formPick     = false;
                rec->formTried    = false;
            }
            else if (!prior.forming)
            {
                rec->formingSince = now;
            }
            const auto formAgeSec = bots::partytrip::formingAgeSec(next, nowSec);
            // PARTY_HOLDS_FORMING. Once the stamp is old, ask for one camp pick whether or not anyone
            // is apart. The next pass disbands if that pick found no camp, including a full party.
            bool formDue = false;
            if (formingRow && bots::partyHoldsTripsOn() && bots::partyHoldsFormingOn())
            {
                bots::partytrip::FormClock clock;
                clock.tripsOn      = true;
                clock.formingOn    = true;
                clock.forming      = true;
                clock.realPlayer   = PChar->PParty != nullptr && (bot->withPlayer || bots::partyHasRealPlayer(PChar->PParty));
                clock.remoteUnseen = PChar->PParty != nullptr && bots::missionRemoteUnseen(PChar, now);
                clock.pickAsked    = rec->formPick || rec->formTried;
                clock.ageSec       = formAgeSec;
                clock.limitSec     = static_cast<std::int64_t>(bots::formCampMin()) * 60;
                const auto act     = bots::partytrip::formingAct(clock);
                if (act == bots::partytrip::FormAct::Pick)
                {
                    rec->formPick = true;
                }
                // Disband only after the pick has run (formTried), or when it has not run within a second
                // FORM_CAMP_MIN, so a party is not broken up between the ask and the pick.
                else if (act == bots::partytrip::FormAct::Disband && (rec->formTried || formAgeSec >= 2 * clock.limitSec))
                {
                    formDue = true;
                }
            }
            // The slot is held for a real player who was just invited. Bots refill once that wait ends.
            // A full party still skips this pass unless the forming clock says it disbands.
            if (bots::partySwapHolds(PChar->id, now) || (full && !formDue))
            {
                continue;
            }

            if (recruitDue || formDue)
            {
                // A real player in this party, or its alliance, stays. Recruiting continues.
                if (PChar->PParty != nullptr && (bot->withPlayer || bots::partyHasRealPlayer(PChar->PParty)))
                {
                    bots::notePartyKeeps(PChar->PParty, "short");
                }
                // PARTY_HOLDS_FORMING: the camp pick already failed, so a healer filler on its way cannot
                // give this party a camp. formDue disbands without waiting on fillerConsider.
                else if (formDue ||
                         std::ranges::any_of(dueInvites_, [&](const DueInvite& due) { return due.charId == bot->charId && now < due.when; }) ||
                         !bots::fillerConsider(*bot, *packets_, now, false, true))
                {
                    if (formDue)
                    {
                        auto ageMin = formAgeSec / 60;
                        if (ageMin < 0)
                        {
                            ageMin = 0;
                        }
                        ShowInfoFmt("bots: {}'s party disbands: no camp after {} minutes forming", bot->name, static_cast<uint32>(ageMin));
                    }
                    else
                    {
                        ShowInfoFmt("bots: {}'s party disbands: short for {} minutes", bot->name, minutes);
                    }
                    bot->invites.clear();
                    bots::noteInvitesChanged();
                    if (PChar->PParty != nullptr)
                    {
                        bots::disbandParty(*bot, *packets_);
                    }
                    bots::endRecruit(PChar->id, now);
                    continue;
                }
            }
            // A full party does not invite. The forming clock is the only reason it reached here.
            if (full)
            {
                continue;
            }

            if (now < rec->nextInvite || !bot->invites.empty() || PChar->loc.zone == nullptr || PChar->isDead() || PChar->status != xi::Status::Normal || inCutscene(*bot))
            {
                continue;
            }

            int lo = static_cast<int>(PChar->GetMLevel());
            int hi = lo;
            if (PChar->PParty != nullptr)
            {
                lo = 255;
                hi = 0;
                int counted = 0;
                for (auto* PMember : PChar->PParty->members)
                {
                    const auto level = bots::memberBandLevel(PMember);
                    if (!level.has_value())
                    {
                        continue;
                    }
                    lo = std::min(lo, *level);
                    hi = std::max(hi, *level);
                    ++counted;
                }
                if (counted == 0)
                {
                    lo = static_cast<int>(PChar->GetMLevel());
                    hi = lo;
                }
            }

            // Shared gate. The zone test is separate so RECRUIT_NEAR can rank neighbours.
            const auto freeAgent = [&](bots::Bot& candidate) -> bool
            {
                auto* PCand = candidate.entity();
                // A cohort errand waits once two of them share a party. Skipping it here meant Famiglia
                // never got the invite, so the wait never started. Pool errands still stay out.
                // S415 R52c HAREM_ERRANDS: a Harem bot's errand between hunts stays out too.
                const bool poolErrand = (bots::botCohort(candidate) == 0 || bots::haremErrandFree(candidate)) && (candidate.mission || candidate.hourglass || candidate.bag);
                if (bots::trustwalk::trustArmedBusy(bots::questTrustsOn(), candidate.trustQuest))
                {
                    return false;
                }
                if (PCand == nullptr || candidate.leaving || &candidate == &*bot || candidate.citizen || candidate.egFarm || candidate.withPlayer || poolErrand ||
                    bots::bstSoloer(PCand) ||
                    bots::zoneLoopAvoids(candidate, PChar->id, rec->zone, now) || !sameSide(candidate, PChar->id) || bots::eventSitsOut(candidate) || bots::sageFull(candidate) || bots::huntHelpActive(candidate.charId) || bots::crafterBot(candidate) || bots::fillerBot(candidate) || bots::subhelpBot(candidate) || bots::subhelpTaken(candidate.charId) || bots::subhelpWindowOpen(candidate.charId) ||
                    bots::partySwapSkips(candidate.charId, PChar->id, now) || bots::inviteCooling(candidate.name, now) ||
                    PCand->PParty != nullptr || PCand->loc.zone == nullptr || PCand->requestedZoneChange || PCand->isDead() || PCand->status != xi::Status::Normal || leveling(PCand->GetMLevel()) ||
                    bots::recruitByLeader(candidate.charId) != nullptr || pending.contains(candidate.name) ||
                    !bots::fitsBand(rec->center, lo, hi, static_cast<int>(PCand->GetMLevel())))
                {
                    return false;
                }
                // S415 R16 PARTY_LOCAL_FIRST: a dropped member (can't reach, never reached) is not invited back for
                // 10 minutes, local or far: the kick sets no invite cooldown, so the same stuck bot came straight back.
                // S415 R17: by any leader (it cycled through every party of its band).
                if (bots::partyLocalFirstOn() && bots::partylocal::dropHeld(candidate.charId, bots::partyLocalMs(now)))
                {
                    return false;
                }
                // S415 R1 (ZONE_PRESENCE): a pinned fill (walking to its zone, or inside its stay there) is only taken by a
                // party whose camp is that zone, with the fill standing in it. busyBot covered the far bands only.
                if (const auto pin = bots::presencePinned(candidate, now);
                    pin != 0 && bots::presence::stayRefuses(pin, false, static_cast<uint16>(PCand->getZone()), static_cast<uint16>(rec->zone)))
                {
                    return false;
                }
                return true;
            };
            const auto eligible = [&](bots::Bot& candidate, const bool otherZone)
            {
                if (!freeAgent(candidate))
                {
                    return false;
                }
                auto* PCand = candidate.entity();
                if (!otherZone)
                {
                    return PCand->getZone() == rec->zone;
                }
                // Below 10 a cohort party only fills with group mates already here. No yank from another zone.
                if (bots::partyBandCenter(PChar) < 10)
                {
                    return false;
                }
                // The other gathering spot for this band, or a bot already walking to one of them.
                // City groups use the same spots as the pool. Not an idle bot standing in a starting zone.
                const auto zone   = PCand->getZone();
                const auto listed = [&](const xi::ZoneId meet)
                {
                    return static_cast<uint16>(meet) != 0 && (zone == meet || (candidate.partyMeet && candidate.partyMeet->zone == meet));
                };
                const bool toward = listed(rec->meetTown) || listed(rec->meetDoor) || listed(rec->meetDoor2);
                return zone != rec->zone && toward && idle(candidate) && !held(candidate, PChar->id);
            };

            // S415 R15 PARTY_LOCAL_FIRST: the leader's zone, the camp (recruit) zone and the band's meet zones are local.
            // A party takes local bots first and at most partylocal::kMaxFar members from anywhere else; a far bot whose
            // walk stalled in the last 10 minutes, or whose every line toward the party is penalised, is not invited.
            // Off: no change below.
            const bool localOn    = bots::partyLocalFirstOn();
            const auto leaderZone = static_cast<uint16>(PChar->getZone());
            const auto isLocal    = [&](const bots::Bot& candidate) -> bool
            {
                const auto* PCand = candidate.entity();
                return PCand != nullptr && PCand->loc.zone != nullptr &&
                       bots::partylocal::localRecruit(static_cast<uint16>(PCand->getZone()), leaderZone, static_cast<uint16>(rec->zone),
                                                      static_cast<uint16>(rec->meetTown), static_cast<uint16>(rec->meetDoor), static_cast<uint16>(rec->meetDoor2));
            };
            // S415 R16: far is decided at invite time (partylocal::inviteOrigins), so a far member crossing a zone line
            // (no zone now) or one that already arrived still holds its seat. A member with no row counts by where it is
            // now, and as far while zoning.
            int farMembers = 0;
            if (localOn && PChar->PParty != nullptr)
            {
                std::set<uint32> listed;
                for (const auto* PMember : PChar->PParty->members)
                {
                    if (PMember != nullptr)
                    {
                        listed.insert(PMember->id);
                    }
                    if (PMember == nullptr || PMember == PChar || PMember->objtype != TYPE_PC)
                    {
                        continue;
                    }
                    const bool zoning  = PMember->loc.zone == nullptr;
                    const bool localNw = !zoning && bots::partylocal::localRecruit(static_cast<uint16>(PMember->getZone()), leaderZone, static_cast<uint16>(rec->zone),
                                                                                  static_cast<uint16>(rec->meetTown), static_cast<uint16>(rec->meetDoor),
                                                                                  static_cast<uint16>(rec->meetDoor2));
                    if (bots::partylocal::memberFar(PChar->id, PMember->id, zoning, localNw))
                    {
                        ++farMembers;
                    }
                }
                // S415 R17: a far member crossing a zone line has no slot in members (PopMember) but still holds the party.
                // S415 R18 (4): only when its accounts_parties row carries this party's id (zoning alone is not enough).
                // One listed in another party, or with no row (an invite not answered yet, or gone), is not counted.
                for (const auto memberId : bots::partylocal::unlistedFarRows(PChar->id, listed))
                {
                    const auto* PWho            = zoneutils::GetChar(memberId);
                    const bool  listedElsewhere = PWho != nullptr && PWho->PParty != nullptr;
                    if (bots::partylocal::unlistedHolds(listedElsewhere, bots::partyRowIdRecent(memberId), PChar->PParty->GetPartyID()))
                    {
                        ++farMembers;
                    }
                }
            }
            const bool farSeat = !localOn || bots::partylocal::farSeatOpen(farMembers);
            const auto nowMs   = bots::partyLocalMs(now);
            // A far candidate this party may still invite. Local candidates never reach this.
            const auto farOk = [&](bots::Bot& candidate) -> bool
            {
                if (!localOn)
                {
                    return true;
                }
                if (!farSeat)
                {
                    return false;
                }
                auto& stats = bots::partylocal::localStats();
                if (bots::partylocal::walkTroubledRecently(candidate.charId, nowMs))
                {
                    stats.farStalled.insert(candidate.charId);
                    return false;
                }
                if (const auto why = bots::recruitRoadBlocked(candidate.entity(), rec->zone); !why.empty())
                {
                    stats.farRoad.insert(candidate.charId);
                    static std::map<uint32, timer::time_point> told;
                    // S415 R16: rows past their 30 minutes are pruned once a minute.
                    static timer::time_point toldPruned{};
                    if (now - toldPruned >= std::chrono::minutes(1))
                    {
                        toldPruned = now;
                        std::erase_if(told, [&](const auto& row) { return now - row.second >= std::chrono::minutes(30); });
                    }
                    if (auto& at = told[candidate.charId]; at == timer::time_point{} || now - at >= std::chrono::minutes(30))
                    {
                        at = now;
                        ShowInfoFmt("bots: {} not invited to {}'s party in {}: {}", candidate.name, bot->name, zoneText(rec->zone), why);
                    }
                    return false;
                }
                return true;
            };
            bool farCapNoted = false;
            const auto noteFarCap = [&]()
            {
                if (localOn && !farSeat && !farCapNoted)
                {
                    farCapNoted = true;
                    ++bots::partylocal::localStats().farCapped;
                }
            };

            std::vector<bots::Bot*> same;
            std::vector<bots::Bot*> far;
            // RECRUIT_NEAR: zones beyond the camp, nearest first. Their candidates are built only when the
            // nearer bands could not fill the seat.
            std::vector<bots::RecruitBand> nearBands;
            // S415 R30 (7): a candidate's own foot hops to the camp, from the North Gustaberg node it stands on.
            const auto candHops = [&](const bots::Bot& candidate) -> int
            {
                const auto* PCand = candidate.entity();
                return PCand == nullptr ? -1 : bots::recruitFootHops(rec->zone, PCand->getZone(), bots::ngStandY(PCand));
            };
            const auto ngBandOk = [&](const bots::Bot& candidate, const int hops) -> bool
            {
                const auto* PCand = candidate.entity();
                return PCand == nullptr || static_cast<uint16>(PCand->getZone()) != bots::partylocal::kNorthGustaberg || candHops(candidate) == hops;
            };
            const auto consider = [&](bots::Bot& candidate)
            {
                if (eligible(candidate, false))
                {
                    same.push_back(&candidate);
                }
                else if (eligible(candidate, true))
                {
                    far.push_back(&candidate);
                }
            };
            // Below 10 a cohort party only looks at bots already in its zone.
            // From 10 every party, city groups included, only needs the camp zone or its meet zones.
            // RECRUIT_NEAR ranks every zone with an on-foot walk to the camp inside MOVE_HOP_MINUTES (dungeons
            // included): camp, then one line, then two, then farther.
            const bool nearOn    = bots::recruitNearOn();
            const bool localOnly = bots::botCohort(*bot) != 0 && bots::partyBandCenter(PChar) < 10;
            if (nearOn && !localOnly)
            {
                // The camp band. It is also partyFrom's pool below when the leader has no party yet.
                if (const auto at = atZone.find(static_cast<uint16>(rec->zone)); at != atZone.end())
                {
                    for (const auto i : at->second)
                    {
                        if (i < online_.size() && freeAgent(online_[i]) && online_[i].entity()->getZone() == rec->zone)
                        {
                            same.push_back(&online_[i]);
                        }
                    }
                }
                // PARTY_LOCAL_FIRST: the leader's zone and the meet zones are local too, after the camp zone.
                if (localOn)
                {
                    std::set<uint16> extra;
                    for (const auto key : { leaderZone, static_cast<uint16>(rec->meetTown), static_cast<uint16>(rec->meetDoor), static_cast<uint16>(rec->meetDoor2) })
                    {
                        if (key != 0 && key != static_cast<uint16>(rec->zone))
                        {
                            extra.insert(key);
                        }
                    }
                    for (const auto key : extra)
                    {
                        if (const auto at = atZone.find(key); at != atZone.end())
                        {
                            for (const auto i : at->second)
                            {
                                // A local bot outside the camp zone is still pulled across a line: the far gate's idle/busy test applies.
                                if (i < online_.size() && freeAgent(online_[i]) && farFree(i) && static_cast<uint16>(online_[i].entity()->getZone()) == key)
                                {
                                    same.push_back(&online_[i]);
                                }
                            }
                        }
                    }
                }
                // Below 10 stays in the zone.
                if (bots::partyBandCenter(PChar) >= 10)
                {
                    std::vector<bots::RecruitZone> zones;
                    zones.reserve(atZone.size());
                    for (const auto& [key, idxs] : atZone)
                    {
                        const auto zone = static_cast<xi::ZoneId>(key);
                        // PARTY_LOCAL_FIRST: the local zones are already in the camp band above.
                        if (localOn && bots::partylocal::localRecruit(key, leaderZone, static_cast<uint16>(rec->zone), static_cast<uint16>(rec->meetTown),
                                                                      static_cast<uint16>(rec->meetDoor), static_cast<uint16>(rec->meetDoor2)))
                        {
                            continue;
                        }
                        if (zone != rec->zone && key != bots::partylocal::kNorthGustaberg)
                        {
                            zones.push_back(bots::RecruitZone{ key, bots::recruitFootHops(rec->zone, zone) });
                        }
                        // S415 R30 (7): North Gustaberg's lowland and terrace are separate planner nodes: each candidate
                        // there is banded by its own node (ngStandY), so the zone can sit in two bands; the band loops
                        // below take a North Gustaberg candidate only in its own band (ngBandOk).
                        else if (zone != rec->zone)
                        {
                            std::set<int> seen;
                            for (const auto i : idxs)
                            {
                                if (i < online_.size() && online_[i].entity() != nullptr && seen.insert(candHops(online_[i])).second)
                                {
                                    zones.push_back(bots::RecruitZone{ key, candHops(online_[i]) });
                                }
                            }
                        }
                    }
                    nearBands = bots::recruitBands(std::move(zones));
                }
            }
            else if (localOnly)
            {
                for (auto& candidate : online_)
                {
                    consider(candidate);
                }
            }
            else
            {
                std::vector<std::size_t> idx;
                const auto               addZone = [&](const xi::ZoneId zone, const bool meetToo)
                {
                    const auto key = static_cast<uint16>(zone);
                    if (const auto at = atZone.find(key); at != atZone.end())
                    {
                        idx.insert(idx.end(), at->second.begin(), at->second.end());
                    }
                    if (meetToo)
                    {
                        if (const auto at = atMeet.find(key); at != atMeet.end())
                        {
                            idx.insert(idx.end(), at->second.begin(), at->second.end());
                        }
                    }
                };
                addZone(rec->zone, false);
                if (static_cast<uint16>(rec->meetTown) != 0)
                {
                    addZone(rec->meetTown, true);
                }
                if (static_cast<uint16>(rec->meetDoor) != 0)
                {
                    addZone(rec->meetDoor, true);
                }
                if (static_cast<uint16>(rec->meetDoor2) != 0)
                {
                    addZone(rec->meetDoor2, true);
                }
                std::ranges::sort(idx);
                idx.erase(std::unique(idx.begin(), idx.end()), idx.end());
                for (const auto i : idx)
                {
                    consider(online_[i]);
                }
                // PARTY_LOCAL_FIRST: a bot standing in a meet zone or the leader's zone is local; one only walking to a
                // meet from elsewhere is far and passes farOk.
                if (localOn)
                {
                    std::vector<bots::Bot*> stillFar;
                    for (auto* one : far)
                    {
                        if (isLocal(*one))
                        {
                            same.push_back(one);
                        }
                        else if (farOk(*one))
                        {
                            stillFar.push_back(one);
                        }
                    }
                    far = std::move(stillFar);
                }
            }

            // S415 R17 PARTY_LOCAL_FIRST: a local candidate outside the leader's own zone (the camp zone, a meet zone) still
            // walks to the party. One whose walk stalled in the last 10 minutes (a bot stuck in a meet door) is skipped,
            // as a far one is.
            if (localOn)
            {
                std::erase_if(same,
                              [&](const bots::Bot* one)
                              {
                                  const auto* PCand = one->entity();
                                  if (PCand == nullptr || PCand->loc.zone == nullptr ||
                                      !bots::partylocal::localStallSkip(static_cast<uint16>(PCand->getZone()), leaderZone,
                                                                        bots::partylocal::walkTroubledRecently(one->charId, nowMs)))
                                  {
                                      return false;
                                  }
                                  bots::partylocal::localStats().farStalled.insert(one->charId);
                                  return true;
                              });
            }

            // After a head-out arrival (not an alliance refill, not a real player's party),
            // a replacement has to be in that zone, or on a walk inside the hop cap when parties walk.
            // MOVE_PARTY off warps, so the hop cap is not applied, and a same-zone candidate does not ask it.
            if (rec->atCamp && !rec->farm && rec->campAvg > 0 && PChar->PParty != nullptr &&
                !bots::partyHasRealPlayer(PChar->PParty))
            {
                const bool onFoot = bots::movePartyOn();
                const auto reaches = [&](const bots::Bot* one) -> bool
                {
                    if (one == nullptr)
                    {
                        return false;
                    }
                    const auto* PCand = one->entity();
                    if (PCand == nullptr || PCand->loc.zone == nullptr)
                    {
                        return false;
                    }
                    const bool sameZone = PCand->getZone() == rec->zone;
                    if (sameZone || !onFoot)
                    {
                        return bots::arrived::inviteOk(true, sameZone, onFoot, false);
                    }
                    const int hops = bots::recruitFootHops(rec->zone, PCand->getZone(), bots::ngStandY(PCand));
                    return bots::arrived::inviteOk(true, false, true, hops >= 0);
                };
                std::erase_if(same, [&](const bots::Bot* one) { return !reaches(one); });
                std::erase_if(far, [&](const bots::Bot* one) { return !reaches(one); });
            }

            // A band of 10 or higher that is not at its gathering spot or camp does not invite from where it is standing.
            // A party with a real player still fills. A farm or an errand is left on its spot, and still invites.
            // Walking out or back, or a Harem hunt leading: holdPartyToBand leaves those alone, so they keep inviting too.
            const bool ownSpot = bot->withPlayer || bots::partyHoldsPlayer(PChar) || bot->egFarm || bot->egSit || bot->mission ||
                                 bot->hourglass || bot->bag || rec->farm || bot->headingOut || bot->returnUntil != timer::time_point{} ||
                                 bots::haremLeading(PChar->id);
            if (!ownSpot && !bots::partyAtOwnCamp(PChar) && bots::partyBandCenter(PChar) >= 10 && !bots::partyStrangerZone(PChar, PChar->getZone()))
            {
                bots::holdPartyToBand(*bot, PChar);
                continue;
            }

            // Same zone first. Roles come from everyone in the party, players included.
            // Highest starts at 0, so an empty member list stays at 0.
            const auto folded = rolesOfChar(PChar, false);

            bots::Bot* pick = nullptr;
            // S415 R25 (PARTY_LOCAL_FIRST): a party with no healer (no member whose main job casts Cure at its level, trusts
            // included) looks for one before any other role: local first, then the far bands (the far cap and farOk
            // still apply). Its last open seat is kept for a healer. A farm is left as before.
            // S415 R44: a party with a real player too (owner, Valkurm 2026-12-06: a bot leader invited a THF player into a
            // no-healer party and its healer hunt stopped there).
            const bool compOn     = localOn && !rec->farm && !bot->egFarm;
            const auto comp       = bots::partyComp(PChar);
            const int  seats      = PChar->PParty != nullptr ? static_cast<int>(PChar->PParty->members.size()) : 1;
            // S415 R42b: a low-healer party skips the hunt when no candidate in its band could be a healer that is not low
            // (the band's top under partycomp::kFirstStrongHealer: fitsBand's centre + spread, at most lo + 2 x spread).
            const int  spread     = bots::partySpread();
            const int  bandTop    = bots::partycomp::healerBandTop(static_cast<int>(rec->center), lo, hi, spread);
            const bool healerHunt = compOn && bots::partycomp::healerFirst(comp) && bots::partycomp::healerHuntUseful(comp, bandTop);
            const bool seatHeld   = compOn && bots::partycomp::seatHeldForHealer(comp, seats);
            bool       healerPick = false;
            static std::set<uint32> huntSaid; // "no healer: recruiting one" said for this leader (until a healer is in)
            if (!healerHunt)
            {
                huntSaid.erase(PChar->id);
            }
            if (healerHunt)
            {
                const auto banded = [&](std::vector<bots::Bot*> band)
                {
                    bots::recruitSortById(band, [](const bots::Bot* one) { return one->charId; });
                    auto narrowed = nearLeader(&*bot, band, rec->center, lo, hi);
                    std::erase(narrowed, &*bot);
                    return narrowed;
                };
                pick = pickHealer(banded(same), comp);
                if (pick == nullptr && nearOn && !localOnly)
                {
                    (void)bots::recruitFirstBand(nearBands, [&](const bots::RecruitBand& band) -> bool
                    {
                        std::vector<bots::Bot*> cands;
                        for (const auto key : band.zones)
                        {
                            const auto at = atZone.find(key);
                            if (at == atZone.end())
                            {
                                continue;
                            }
                            for (const auto i : at->second)
                            {
                                if (i >= online_.size())
                                {
                                    continue;
                                }
                                const auto* PLevel = online_[i].entity();
                                if (PLevel == nullptr || !bots::fitsBand(rec->center, lo, hi, static_cast<int>(PLevel->GetMLevel())) ||
                                    !bots::partycomp::healerWanted(comp, static_cast<std::uint8_t>(PLevel->GetMJob()), static_cast<int>(PLevel->GetMLevel())))
                                {
                                    continue;
                                }
                                if (farFree(i) && freeAgent(online_[i]) && ngBandOk(online_[i], band.hops) && farOk(online_[i]))
                                {
                                    cands.push_back(&online_[i]);
                                }
                            }
                        }
                        pick = pickHealer(banded(std::move(cands)), comp);
                        return pick != nullptr;
                    });
                }
                else if (pick == nullptr && !localOnly)
                {
                    pick = pickHealer(banded(far), comp);
                }
                healerPick = pick != nullptr;
                bool fillerComing = false;
                if (!healerPick && comp.healer)
                {
                    const bool realDue = std::ranges::any_of(dueInvites_, [&](const DueInvite& due) { return due.charId == bot->charId && now < due.when; });
                    if (!realDue)
                    {
                        fillerComing = bots::fillerConsider(*bot, *packets_, now, true, false);
                    }
                }
                if (!healerPick && huntSaid.insert(PChar->id).second)
                {
                    if (comp.healer)
                    {
                        // S415 R42: every healer is low by its job (an RDM under 35): look for one that is not; no seat held.
                        // The line stays while a filler serves. It is the live proof the party is still short a healer.
                        ShowInfoFmt("bots: {}'s party has only a low healer ({}{}): recruiting a better one (none free in the band yet)", bot->name,
                                    bots::partycomp::healerName(comp.healerJob), comp.healerTop);
                    }
                    else
                    {
                        ShowInfoFmt("bots: {}'s party has no healer: recruiting one (none free in the band yet{})", bot->name,
                                    seatHeld ? "; last seat kept for one" : "");
                    }
                }
                if (fillerComing)
                {
                    continue;
                }
            }
            if (pick == nullptr && seatHeld)
            {
                // The last seat waits for a healer (the line above says so once).
                bots::recruitInvited(PChar->id, now);
                continue;
            }
            if (pick == nullptr && PChar->PParty == nullptr)
            {
                auto pool = same;
                pool.push_back(&*bot);
                auto group = partyFrom(&*bot, pool);
                if (group.size() >= 2 && group.front() == &*bot)
                {
                    pick = group[1];
                }
            }
            if (pick == nullptr && nearOn && !localOnly)
            {
                // Nearest band first: the camp, then one line, then two, then farther. Inside a band the job
                // mix, then a bot heading to the meet, then level; char id order breaks what is left.
                const auto pickFrom = [&](std::vector<bots::Bot*> band) -> bool
                {
                    bots::recruitSortById(band, [](const bots::Bot* one) { return one->charId; });
                    auto narrowed = nearLeader(&*bot, band, rec->center, lo, hi);
                    std::erase(narrowed, &*bot);
                    pick = pickRole(folded, narrowed, static_cast<int>(rec->center), lo, hi, true, rec->meetTown, rec->meetDoor, rec->meetDoor2);
                    return pick != nullptr;
                };
                // S415 R17: at the cap only when no local pick was made (the same on both paths).
                const bool localPick = pickFrom(same);
                if (bots::partylocal::farCapCounts(localPick, farSeat))
                {
                    noteFarCap();
                }
                else if (!localPick)
                {
                    (void)bots::recruitFirstBand(nearBands, [&](const bots::RecruitBand& band) -> bool
                    {
                        std::vector<bots::Bot*> cands;
                        for (const auto key : band.zones)
                        {
                            const auto at = atZone.find(key);
                            if (at == atZone.end())
                            {
                                continue;
                            }
                            for (const auto i : at->second)
                            {
                                // The level test first (most of a far zone is out of band), then the per-pass gate, then this leader's own.
                                if (i >= online_.size())
                                {
                                    continue;
                                }
                                const auto* PLevel = online_[i].entity();
                                if (PLevel == nullptr || !bots::fitsBand(rec->center, lo, hi, static_cast<int>(PLevel->GetMLevel())))
                                {
                                    continue;
                                }
                                if (farFree(i) && freeAgent(online_[i]) && ngBandOk(online_[i], band.hops) && farOk(online_[i]))
                                {
                                    cands.push_back(&online_[i]);
                                }
                            }
                        }
                        return pickFrom(std::move(cands));
                    });
                }
            }
            else if (pick == nullptr)
            {
                auto banded = nearLeader(&*bot, same, rec->center, lo, hi);
                std::erase(banded, &*bot);
                pick = pickRole(folded, banded, static_cast<int>(rec->center), lo, hi);
                // S415 R17: at the cap only when no local pick was made, as on the RECRUIT_NEAR path.
                if (bots::partylocal::farCapCounts(pick != nullptr, farSeat))
                {
                    noteFarCap();
                }
                if (pick == nullptr)
                {
                    auto away = nearLeader(&*bot, far, rec->center, lo, hi);
                    std::erase(away, &*bot);
                    pick = pickRole(folded, away, static_cast<int>(rec->center), lo, hi);
                }
            }
            if (pick != nullptr && (((pick->mission || pick->hourglass || pick->bag) && bots::botCohort(*pick) == 0) || bots::charZoning(pick->entity()) || bots::groupedWith(PChar, pick->charId)))
            {
                // Already in this party (including mid-zone, when PParty is null) or still on a trip.
                pick = nullptr;
            }
            if (pick != nullptr && healerPick)
            {
                const auto* PPick = pick->entity();
                if (comp.healer)
                {
                    // S415 R42b: a low-healer party's hunt found a better healer.
                    ShowInfoFmt("bots: {}'s party has only a low healer ({}{}): invites {} ({}{}, {}) first", bot->name,
                                bots::partycomp::healerName(comp.healerJob), comp.healerTop, pick->name, jobAbbr(PPick->GetMJob()),
                                static_cast<int>(PPick->GetMLevel()), isLocal(*pick) ? "local" : "far");
                }
                else
                {
                    ShowInfoFmt("bots: {}'s party has no healer: invites {} ({}{}, {}) first", bot->name, pick->name, jobAbbr(PPick->GetMJob()),
                                static_cast<int>(PPick->GetMLevel()), isLocal(*pick) ? "local" : "far");
                }
            }
            if (pick != nullptr)
            {
                bot->invites.push_back(pick->name);
                bots::noteInvitesChanged();
                pending.insert(pick->name);
                if (localOn)
                {
                    auto&      stats   = bots::partylocal::localStats();
                    const bool pickFar = !isLocal(*pick);
                    ++(pickFar ? stats.farInvites : stats.localInvites);
                    // S415 R16: where it was invited from decides its far seat until it leaves the party.
                    bots::partylocal::noteInviteOrigin(PChar->id, pick->charId, pickFar, nowMs);
                }
            }
            bots::recruitInvited(PChar->id, now);
        }

        // One new party per side per pass. The pool used to take the only seed, so a smaller cohort
        // standing in its own city never started. Bots a party in this zone can still take are left to it.
        // A lone bot waits if any open party on its side fits them.
        // Key bots are a separate cluster, so they never seed a party with the normal pool.
        std::map<std::pair<uint16, uint8>, std::vector<bots::Bot*>> byZone;
        for (auto& bot : online_)
        {
            auto* PChar = bot.entity();
            const uint8 side = bots::botCohort(bot);
            // An armed trust walk is not a party seed and not a meet. A party route is not that walk.
            if (bots::trustwalk::trustArmedBusy(bots::questTrustsOn(), bot.trustQuest))
            {
                bots::endPartyWalk(bot);
                bots::endOwnedWalk(bot.charId, bots::arbiter::PlanKind::Party);
                bot.partyMeet.reset();
                continue;
            }
            // Same as eligible: a Famiglia (or Keystone, or Yamato) bot on an errand can still start the party.
            const bool poolErrand = (side == 0 || bots::haremErrandFree(bot)) && (bot.mission || bot.hourglass || bot.bag); // S415 R52c HAREM_ERRANDS
            if (PChar == nullptr || bot.leaving || bot.citizen || bot.egFarm || bot.withPlayer || poolErrand || bots::bstSoloer(PChar) || bots::eventSitsOut(bot) || bots::sageFull(bot) || bots::huntHelpActive(bot.charId) || bots::crafterBot(bot) || bots::fillerBot(bot) || bots::subhelpBot(bot) || bots::subhelpTaken(bot.charId) || bots::subhelpWindowOpen(bot.charId) || PChar->PParty != nullptr || PChar->loc.zone == nullptr || PChar->isDead() ||
                PChar->requestedZoneChange || PChar->status != xi::Status::Normal || leveling(PChar->GetMLevel()) || bots::recruitByLeader(bot.charId) != nullptr || inCutscene(bot))
            {
                continue;
            }
            // The first prepare and the login job review have to finish before a party is seeded.
            // This pass runs before that review, and a prepare may still be waiting on the budget.
            if (!bots::loginSettled(bot))
            {
                continue;
            }
            // Every party at 10 or higher forms at the band's gathering spot, city groups included.
            // Below 10 a cohort still meets in its own city. A login job change has to land first
            // for the pool: formParties runs before reviewJob, and the meet would otherwise be the level they logged in on.
            if (side == 0)
            {
                bots::reviewJob(bot);
                // The leveling filter above ran at the old job. A switch under SOLO_BELOW would
                // walk to a meet the next pass skips without clearing.
                if (leveling(PChar->GetMLevel()))
                {
                    const bool busy = bot.shop || bot.fishing || bot.crafting || bot.auction || bot.bazaar || bot.activity == bots::Activity::Farm ||
                                      bot.activity == bots::Activity::Gather || bot.activity == bots::Activity::Fish || bot.activity == bots::Activity::Craft ||
                                      bot.activity == bots::Activity::Bazaar || bot.activity == bots::Activity::Auction;
                    // That trip owns the zone-line route. Drop the meet without endRoute.
                    // A walk still labelled party is not that trip. End it, or the hold keeps the ferry.
                    if (busy)
                    {
                        bots::endPartyWalk(bot);
                        bots::endOwnedWalk(bot.charId, bots::arbiter::PlanKind::Party);
                        bot.partyMeet.reset();
                    }
                    else
                    {
                        bots::clearPartyMeet(bot);
                    }
                    continue;
                }
            }
            if (side == 0 || static_cast<int>(PChar->GetMLevel()) >= 10)
            {
                // The fill is already walking to a short zone. A meet here would turn that walk around.
                // S415 R1: a fill that arrived and is inside its stay is left there too.
                if (bots::zonePresenceOn() && (bot.presenceZone != 0 || bots::presencePinned(bot, now) != 0))
                {
                    continue;
                }
                const auto level  = static_cast<uint8>(std::min(75, static_cast<int>(PChar->GetMLevel())));
                const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
                const auto meet   = bots::partyMeetFor(level, nation, PChar->getZone());
                if (!bots::partyMeetZone(PChar->getZone(), meet))
                {
                    const bool busy = busyBot(bot);
                    // This process does not run that town. travel() there would repeat every tick.
                    // An errand owns its route. Drop a meet a previous pass set, without endRoute.
                    // A walk still labelled party is not that errand. End it.
                    const bool remote = bots::splitMode() && !bots::zoneLocal(meet.spot.zone);
                    if (bot.mission || bot.hourglass || bot.bag)
                    {
                        bots::endPartyWalk(bot);
                        bots::endOwnedWalk(bot.charId, bots::arbiter::PlanKind::Party);
                        bot.partyMeet.reset();
                    }
                    else if (!busy && remote)
                    {
                        bots::clearPartyMeet(bot);
                    }
                    else if (!busy)
                    {
                        bots::setPartyMeet(bot, meet.spot);
                    }
                    continue;
                }
                // In the town, still walking from the zone line to the stand. Clearing here drops them on the boundary.
                if (bot.partyMeet && PChar->getZone() == bot.partyMeet->zone)
                {
                    continue;
                }
                bots::clearPartyMeet(bot);
            }
            byZone[{ static_cast<uint16>(PChar->getZone()), side }].push_back(&bot);
        }

        struct Best
        {
            std::pair<uint16, uint8> cluster{};
            int                      count{};
        };
        std::map<uint8, Best> bestOf;
        for (auto& [cluster, bots] : byZone)
        {
            const auto zone = static_cast<xi::ZoneId>(cluster.first);
            // Key bots group with each other even in a zone with no real player.
            // A pool gathering town or entrance does too: that is where the party forms.
            // Any other pool zone still waits for a real player.
            if (cluster.second == 0 && !activeEverywhere && !occupied.contains(zone))
            {
                const bool gathering = std::ranges::any_of(bots, [&](const bots::Bot* candidate)
                                                           {
                                                               const auto* PCand = candidate->entity();
                                                               if (PCand == nullptr)
                                                               {
                                                                   return false;
                                                               }
                                                               const auto candLevel  = static_cast<uint8>(std::min(75, static_cast<int>(PCand->GetMLevel())));
                                                               const auto candNation = static_cast<uint8>(static_cast<std::size_t>(PCand->profile.nation));
                                                               return bots::partyMeetZone(zone, bots::partyMeetFor(candLevel, candNation, zone));
                                                           });
                if (!gathering)
                {
                    continue;
                }
            }
            // Below 10, idle cohort members meet in their home city, and that is where a new party starts.
            // From 10 the gathering spot already filtered this cluster, so a home city that is not the band's town does not block it.
            if (cluster.second != 0 && !bots::cohortGathered(cluster.second, zone))
            {
                const bool band = std::ranges::any_of(bots, [](const bots::Bot* candidate)
                                                      {
                                                          const auto* PCand = candidate->entity();
                                                          return PCand != nullptr && static_cast<int>(PCand->GetMLevel()) >= 10;
                                                      });
                if (!band)
                {
                    continue;
                }
                // The level-10 bots are why this cluster was kept. A lower bot must not become the leader.
                std::erase_if(bots, [](const bots::Bot* candidate)
                              {
                                  const auto* PCand = candidate->entity();
                                  return PCand == nullptr || static_cast<int>(PCand->GetMLevel()) < 10;
                              });
            }
            std::erase_if(bots, [&](const bots::Bot* candidate) { return held(*candidate, 0) || bots::leaderCooling(candidate->charId, now); });
            if (bots.empty())
            {
                continue;
            }
            auto& best = bestOf[cluster.second];
            if (static_cast<int>(bots.size()) > best.count)
            {
                best.cluster = cluster;
                best.count   = static_cast<int>(bots.size());
            }
        }
        for (const auto& [side, best] : bestOf)
        {
            (void)side;
            if (best.count < 2)
            {
                auto*       only  = byZone[best.cluster].front();
                const auto* POnly = only->entity();
                if (POnly != nullptr)
                {
                    const int level = static_cast<int>(POnly->GetMLevel());
                    bool      wait  = false;
                    for (const auto other : bots::recruitLeaderIds())
                    {
                        if (!sameSide(*only, other))
                        {
                            continue;
                        }
                        if (const auto* row = bots::recruitByLeader(other); row != nullptr && couldTake(*row, level))
                        {
                            wait = true;
                            break;
                        }
                    }
                    if (wait)
                    {
                        continue;
                    }
                }
            }

            auto seeds = byZone[best.cluster];
            if (seeds.empty())
            {
                continue;
            }

            auto* leader = chooseLeader(seeds);
            if (leader == nullptr || leader->entity() == nullptr)
            {
                continue;
            }
            bots::beginRecruit(leader->entity(), now);
            const auto [bandLo, bandHi] = bots::partyBandRange(static_cast<int>(leader->entity()->GetMLevel()));
            ShowInfoFmt("bots: {} recruiting (band {}-{}) in zone {}", leader->name, bandLo, bandHi, zoneText(leader->entity()->getZone()));
        }
    }

    // One seeking player, told once, then invited a few seconds later. A recruiting party asks while it is short.
    // A party already at a camp, or in a fight, still asks too. The level check is the party band, not LEVEL_WINDOW.
    void askSeekers(const timer::time_point now)
    {
        if (!bots::settingOr<bool>("bots.INVITE_SEEKERS", false))
        {
            return;
        }

        struct Offer
        {
            bots::Bot* leader{};
            uint8      lo{};
            uint8      hi{};
            uint8      center{};
            bool       needTank{};
            bool       needHealer{};
            bool       needSupport{};
            bool       needDamage{};
            bool       recruiting{};
        };

        std::vector<Offer> offers;
        for (auto& bot : online_)
        {
            auto* PChar = bot.entity();
            if (PChar == nullptr || bot.leaving || bot.citizen || bot.egFarm || bots::botCohort(bot) == 2 || PChar->loc.zone == nullptr || !bot.invites.empty())
            {
                continue;
            }
            if (const auto* row = bots::recruitFor(PChar); row != nullptr && row->farm)
            {
                continue;
            }
            if (PChar->PParty != nullptr && (PChar->PParty->GetLeader() != PChar || PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6))
            {
                continue;
            }

            const bool recruiting = bots::recruitFor(PChar) != nullptr && (PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar);
            if (!recruiting)
            {
                if (PChar->PParty == nullptr)
                {
                    continue;
                }
                if (const auto asked = leaderAsked_.find(bot.charId); asked != leaderAsked_.end() && now < asked->second)
                {
                    continue;
                }
                const bool hunting = std::ranges::any_of(PChar->PParty->members, [](const CBattleEntity* PMember)
                                                         {
                                                             return PMember->PAI->IsEngaged() && PMember->GetBattleTarget() != nullptr && PMember->GetBattleTarget()->objtype == TYPE_MOB;
                                                         });
                if (!bots::campSpot(PChar) && !hunting)
                {
                    continue;
                }
            }

            // lo/hi stay here. An empty party resets them to 255 and 0, and wantHealer uses that span,
            // which is not the same as Roles::highest.
            Roles roles;
            uint8 lo = static_cast<uint8>(PChar->GetMLevel());
            uint8 hi = lo;
            if (PChar->PParty == nullptr)
            {
                foldRole(roles, PChar);
            }
            else
            {
                lo = 255;
                hi = 0;
                int counted = 0;
                for (auto* PMember : PChar->PParty->members)
                {
                    const auto level = bots::memberBandLevel(PMember);
                    if (level.has_value())
                    {
                        lo = std::min(lo, static_cast<uint8>(*level));
                        hi = std::max(hi, static_cast<uint8>(*level));
                        ++counted;
                    }
                    if (!(bots::fillerBotsOn() && bots::isFillerChar(PMember->id)))
                    {
                        foldRole(roles, PMember);
                    }
                }
                if (counted == 0)
                {
                    lo = static_cast<uint8>(PChar->GetMLevel());
                    hi = lo;
                }
            }

            // The stored centre can still be the level they formed at. The tell and this filter use the band the gate uses.
            const auto center     = static_cast<uint8>(std::min(75, bots::partyBandCenter(PChar)));
            const bool wantHealer = std::max(lo, hi) >= kHealerLevel && !roles.healer;
            offers.push_back(Offer{ &bot, lo, hi, center, !roles.tank, wantHealer, !roles.support, true, recruiting });
        }
        if (offers.empty())
        {
            return;
        }

        std::vector<CCharEntity*> seekers;
        for (auto& zone : g_PZoneList)
        {
            auto& PZone = zone.second;
            if (PZone == nullptr || (static_cast<uint16>(PZone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::Instanced)) != 0)
            {
                continue;
            }

            PZone->ForEachChar(
                [&](CCharEntity* PChar)
                {
                    if (bots::isPoolChar(PChar->id) || PChar->inMogHouse() || PChar->status != xi::Status::Normal || PChar->PParty != nullptr || PChar->isDead() ||
                        PChar->PAI->IsEngaged() || !PChar->isSeekingParty() || bots::invitesRefused(PChar->id))
                    {
                        return;
                    }
                    if (const auto asked = seekerAsked_.find(PChar->id); asked != seekerAsked_.end() && now < asked->second)
                    {
                        return;
                    }
                    seekers.push_back(PChar);
                });
        }
        if (seekers.empty())
        {
            return;
        }

        std::ranges::shuffle(offers, std::mt19937{ xirand::GetRandomNumber<uint32>(std::numeric_limits<uint32>::max()) });
        std::ranges::shuffle(seekers, std::mt19937{ xirand::GetRandomNumber<uint32>(std::numeric_limits<uint32>::max()) });

        for (const auto& offer : offers)
        {
            auto* PLeader = offer.leader->entity();
            if (PLeader == nullptr || PLeader->loc.zone == nullptr)
            {
                continue;
            }

            // One tell. A missing tank beats a missing healer, then a support, then another damage dealer.
            CCharEntity* picked = nullptr;
            int          place  = 4;
            for (auto* PPlayer : seekers)
            {
                const auto level = static_cast<int>(PPlayer->GetMLevel());
                if (!bots::fitsBand(offer.center, offer.lo, offer.hi, level))
                {
                    continue;
                }
                // The player's zone is this party's meet town, a door, or its camp. Another camp row
                // for the same band is not enough. A quiet zone and a band under 10 never qualify.
                // A player who asks in chat is invited apart from this.
                const auto zone = PPlayer->getZone();
                if (!bots::partySeekerZone(PLeader, zone))
                {
                    continue;
                }

                const auto job     = PPlayer->GetMJob();
                const bool tank    = bots::isTank(job);
                const bool healer  = healerRank(job) > 0;
                const bool support = isSupportJob(job);
                int        role    = 4;
                if (tank && offer.needTank)
                {
                    role = 0;
                }
                else if (healer && offer.needHealer)
                {
                    role = 1;
                }
                else if (support && offer.needSupport)
                {
                    role = 2;
                }
                else if (offer.needDamage)
                {
                    role = 3;
                }
                if (role < place)
                {
                    picked = PPlayer;
                    place  = role;
                }
            }
            if (picked == nullptr)
            {
                continue;
            }

            // Same band the gate used. The stored centre can still be the level the party formed at.
            // Zone 100 is West Ronfaure and 101 is East. The name comes from the leader's zone, not the seeker's.
            if (PLeader->loc.zone == nullptr)
            {
                continue;
            }
            const auto [bandLo, bandHi] = bots::partyBandRange(bots::partyBandCenter(PLeader));
            const auto band = bandLo == bandHi ? fmt::format("{}", bandLo) : fmt::format("{}-{}", bandLo, bandHi);
            const auto line = fmt::format("hi, need a {} for {} in {}, want to join?", jobAbbr(picked->GetMJob()), band,
                                          bots::lowerCase(bots::prettyName(PLeader->loc.zone->getName())));
            bots::tell(*offer.leader, picked->getName(), line);
            dueInvites_.push_back(DueInvite{ offer.leader->charId, picked->getName(), now + kSeekInviteDelay });
            seekerAsked_[picked->id] = now + kSeekerCooldown;
            // A party still filling can ask another player next time. Each player is still asked once per 15 minutes.
            if (!offer.recruiting)
            {
                leaderAsked_[offer.leader->charId] = now + kLeaderCooldown;
            }
            ShowInfoFmt("bots: {} asks {}: {}", offer.leader->name, picked->getName(), line);
            return;
        }
    }

    // The invite goes out a few seconds after the tell, through the same queue formParties uses.
    void sendDueInvites(const timer::time_point now)
    {
        std::erase_if(dueInvites_,
                      [&](const DueInvite& due)
                      {
                          if (now < due.when)
                          {
                              return false;
                          }

                          const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == due.charId; });
                          if (bot != online_.end() && !bot->leaving && !bot->citizen && bot->entity() != nullptr)
                          {
                              auto*       PLeader = bot->entity();
                              const auto* PPlayer = zoneutils::GetCharByName(due.name);
                              const bool  canLead = PLeader->PParty == nullptr || (PLeader->PParty->GetLeader() == PLeader && !PLeader->PParty->IsFull());
                              int       lo     = static_cast<int>(PLeader->GetMLevel());
                              int       hi     = lo;
                              const int center = std::min(75, bots::partyBandCenter(PLeader));
                              if (PLeader->PParty != nullptr)
                              {
                                  lo = 255;
                                  hi = 0;
                                  int counted = 0;
                                  for (const auto* PMember : PLeader->PParty->members)
                                  {
                                      const auto level = bots::memberBandLevel(PMember);
                                      if (!level.has_value())
                                      {
                                          continue;
                                      }
                                      lo = std::min(lo, *level);
                                      hi = std::max(hi, *level);
                                      ++counted;
                                  }
                                  if (counted == 0)
                                  {
                                      lo = static_cast<int>(PLeader->GetMLevel());
                                      hi = lo;
                                  }
                              }
                              const bool inBand = PPlayer != nullptr && bots::fitsBand(center, lo, hi, static_cast<int>(PPlayer->GetMLevel()));
                              const bool placed = PPlayer != nullptr && bots::partySeekerZone(PLeader, PPlayer->getZone());
                              if (PPlayer != nullptr && PPlayer->PParty == nullptr && !bots::invitesRefused(PPlayer->id) && canLead && inBand && placed &&
                                  !std::ranges::contains(bot->invites, due.name))
                              {
                                  bot->invites.push_back(due.name);
                                  bots::noteInvitesChanged();
                              }
                          }
                          return true;
                      });
    }

    // citizenIds(pool_), worked out again only when CITIZENS or the pool changes. The pool is loaded once in OnInit.
    auto citizenSet() -> const std::set<uint32>&
    {
        const std::tuple key{ bots::settingOr<uint32>("bots.CITIZENS", 0), pool_.size() };
        if (citizensKey_ != key)
        {
            citizens_    = bots::citizenIds(pool_);
            citizensKey_ = key;
        }
        return citizens_;
    }

    // bindCitizenHomes(pool_) is the only writer of the homes. It reads the pool and these three settings, so a
    // pass with the same values would write the same map. A reload that changes one binds again.
    void bindHomes()
    {
        const std::tuple key{ bots::settingOr<uint32>("bots.CITIZENS", 0), bots::settingOr<uint32>("bots.CITIZEN_ZONE", 230), bots::citizenJeuno(), pool_.size() };
        if (homesKey_ != key)
        {
            bots::bindCitizenHomes(pool_);
            homesKey_ = key;
        }
    }

    // Bots rotated out sit out a while, unless nobody else is left.
    auto available(const bots::PoolEntry& entry) const -> bool
    {
        if (isOnline(entry.charId))
        {
            return false;
        }

        const auto rested = resting_.find(entry.charId);
        return rested == resting_.end() || timer::now() >= rested->second || !hasUnrested(entry.keyBot);
    }

    // Hourly. The first line is the first tick this is on; the next is an hour later.
    // One map with MAP_CAP at 0 never enters. Cap is the pool ceiling (citizens count, cohorts do not).
    void noteMapCensus(const timer::time_point now)
    {
        if (!bots::mapCensusOn())
        {
            return;
        }
        if (nextMapCensus_ != timer::time_point{} && now < nextMapCensus_)
        {
            return;
        }
        nextMapCensus_ = now + std::chrono::hours(1);

        std::size_t pool     = 0;
        std::size_t cohort   = 0;
        std::size_t citizens = 0;
        for (const auto& bot : online_)
        {
            if (bots::botCohort(bot) != 0)
            {
                ++cohort;
            }
            else if (bot.citizen)
            {
                ++citizens;
            }
            else
            {
                ++pool;
            }
        }
        const auto port = bots::mapPort() != 0 ? bots::mapPort() : settings::get<uint16>("network.MAP_PORT");
        ShowInfoFmt("bots: map {} cap {}: {} online ({} pool, {} cohort, {} citizens)", port, bots::localOnlineCap(), pool + cohort + citizens, pool,
                    cohort, citizens);
    }

    // Keeps a few free bots in every zone a real player is in: log one in there, or bring one over from an empty zone.
    void balance()
    {
        const auto wantedPerZone = bots::settingOr<uint32>("bots.BOTS_PER_PLAYER_ZONE", 10);
        if (wantedPerZone == 0)
        {
            return;
        }

        const auto window   = static_cast<int>(bots::settingOr<uint32>("bots.LEVEL_WINDOW", 10));
        const auto leeway   = static_cast<float>(bots::settingOr<uint32>("bots.PLAYER_LEEWAY", 40));
        const auto zones    = bots::playerZones(poolIds_);
        const auto& citizens = citizenSet();
        const auto soloBelow = bots::settingOr<uint32>("bots.SOLO_BELOW", 10);
        // A bot under SOLO_BELOW is out leveling. Don't log it into a player's zone or haul it out of a starting area.
        const auto leveling = [&](const auto level) { return soloBelow > 0 && static_cast<uint32>(level) < soloBelow; };
        bindHomes();
        const bool citizenWaiting = std::ranges::any_of(pool_, [&](const auto& entry) {
            return citizens.contains(entry.charId) && available(entry) && bots::zoneLocal(bots::citizenHomeZone(entry.charId));
        });

        for (const auto& [zone, players] : zones)
        {
            const auto here = std::ranges::count_if(online_,
                                                    [&](const auto& bot)
                                                    {
                                                        auto* PChar = bot.entity();
                                                        return PChar != nullptr && !bot.citizen && !bots::crafterBot(bot) && !bots::fillerBot(bot) && !bots::subhelpBot(bot) && !bot.withPlayer && bots::botCohort(bot) == 0 &&
                                                               PChar->getZone() == zone && !leveling(PChar->GetMLevel());
                                                    });
            if (static_cast<uint32>(here) >= wantedPerZone)
            {
                continue;
            }

            // At least PLAYER_LEEWAY from the player this spot is anchored on, then reject a point that
            // still landed on another real player (or on the anchor, when no navmesh point turned up).
            const float minRadius = std::max<float>(25.0f, leeway);
            const float maxRadius = std::max<float>(70.0f, minRadius + 30.0f);
            bots::Place place{ zone, players.pos };
            bool        clear = false;
            for (int attempt = 0; attempt < 4 && !clear; ++attempt)
            {
                place.pos = bots::spotNear(zone, players.pos, minRadius, maxRadius, true).point;
                clear     = !bots::nearRealPlayer(zone, place.pos, leeway);
            }
            if (!clear)
            {
                continue;
            }

            const auto gap = [&](const uint8 level)
            {
                return std::abs(static_cast<int>(level) - static_cast<int>(players.level));
            };

            const auto poolOn = bots::anyCohortOn()
                                    ? static_cast<std::size_t>(std::ranges::count_if(online_,
                                                                                     [](const bots::Bot& bot)
                                                                                     {
                                                                                         return bots::botCohort(bot) == 0; // loading bots count too, see live
                                                                                     }))
                                    : static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bot.entity() != nullptr; }));
            if (!citizenWaiting && poolOn < (bots::anyCohortOn() ? sideTarget_[0] : bots::localOnlineCap()))
            {
                const bots::PoolEntry* best = nullptr;
                for (const auto& entry : pool_)
                {
                    if (available(entry) && !citizens.contains(entry.charId) && !(entry.crafter != 0 && bots::crafterBotsOn()) && !(entry.filler && bots::fillerBotsOn()) &&
                        (entry.cohort < 2 || (entry.cohort == 4 && !bots::haremOn())) && !(bots::keyBotsOn() && entry.keyBot) && !leveling(entry.level) &&
                        (best == nullptr || gap(entry.level) < gap(best->level)))
                    {
                        best = &entry;
                    }
                }

                // Closest pool level is still too far: leave the zone under-filled rather than send them.
                if (best != nullptr && gap(best->level) <= window && bots::claimBot(best->charId))
                {
                    bots::placeAt(best->charId, place);
                    login(*best);
                    continue;
                }
            }

            bots::Bot* best = nullptr;
            for (auto& bot : online_)
            {
                auto* PChar = bot.entity();
                if (isFree(bot) && !bot.mission && !bot.citizen && !bots::crafterBot(bot) && !bots::fillerBot(bot) && !bots::subhelpBot(bot) && bots::botCohort(bot) == 0 && !inCutscene(bot) && !leveling(PChar->GetMLevel()) && PChar->loc.zone != nullptr && PChar->status == xi::Status::Normal && !zones.contains(PChar->getZone()) &&
                    (best == nullptr || gap(PChar->GetMLevel()) < gap(best->entity()->GetMLevel())))
                {
                    best = &bot;
                }
            }

            if (best != nullptr && gap(best->entity()->GetMLevel()) <= window)
            {
                ShowInfoFmt("bots: {} heads to {}", best->name, zone);
                bots::travel(best->entity(), place.zone, place.pos, "balance");
            }
        }
    }

    void login(const bots::PoolEntry& entry_, const bool arriving = false)
    {
        const auto* entry = &entry_;

        if (!bots::claimBot(entry->charId))
        {
            return;
        }

        bots::Bot bot{
            .charId = entry->charId,
            .accId  = entry->accId,
            .name   = entry->name,
            .job    = entry->job,
        };
        bot.citizen = citizenSet().contains(entry->charId);
        if (const auto pooled = poolRow(entry->charId); pooled != pool_.end())
        {
            bot.cohort   = pooled->cohort;
            bot.keyBot   = pooled->keyBot;
            bot.jpBot    = pooled->cohort == 2;
            bot.windyBot = pooled->cohort == 3;
            bot.haremBot = bots::haremOn() && pooled->cohort == 4;
        }
        if (bot.citizen)
        {
            bots::noteCitizenLogin(bot.charId);
        }

        bot.session                   = std::make_unique<MapSession>();
        bot.session->scheduler        = scheduler_;
        bot.session->client_ipp       = IPP(0, static_cast<uint16>(entry->charId));
        bot.session->charID           = entry->charId;
        bot.session->accountID        = entry->accId;
        bot.session->blowfish.status  = BLOWFISH_WAITING;

        // The character load, the session row, and catch-up. The gear plan, the first sort, and the
        // first wear wait for a later tick so they do not share this one.
        bots::tickprof::noteLogin();
        bots::tickprof::Span loginSpan(bots::tickprof::Part::Login);
        bots::loadDiary(bot);
        if (!enterZone(bot, arriving))
        {
            // Failed zone-in. A handoff that did not finish arriving drops the session here (that cascade
            // is wanted) and releaseBot clears the claim (handoff_zone is already 0).
            {
                bots::BotDbTimer t;
                db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", bot.charId);
            }
            bots::releaseBot(bot.charId);
            return;
        }

        // After enterZone, never inside LoadChar. Another map may have written this row since loadPool.
        bots::refreshPoolRow(bot.charId);
        // A gain is geared by the deferred first prepare.
        // FRESH_START does not call catchUp. catchUpOn is false whatever bots.CATCH_UP says.
        if (bots::catchUpOn() && bots::catchUp(bot) > 0)
        {
            if (const auto pooled = poolRow(bot.charId); pooled != pool_.end())
            {
                if (auto* PChar = bot.entity())
                {
                    pooled->level = PChar->GetMLevel();
                }
            }
        }

        // Off this tick. The upkeep budget runs the first prepare, then the first sort on the tick after that.
        // A previous session's invite clock must not decline this login's invite on the first tick.
        bots::forgetPartyHolds(bot.charId);
        bot.loginPrepare = true;
        bot.loginSort    = true;
        bot.loginWear    = bots::playerItemsOn();
        bot.loginWorkAt  = timer::now() + std::chrono::milliseconds(400);
        bot.routineAt    = timer::now() + std::chrono::milliseconds(400 * (1 + static_cast<int>(bot.charId % 5u)));

        // Citizens, Yamato, and Famiglia stay up. Those two cohorts have no spare roster, so a session logout would leave the group short.
        const auto roster  = bot.jpBot ? static_cast<uint8>(2) : bot.windyBot ? static_cast<uint8>(3) : bot.haremBot ? static_cast<uint8>(4) : static_cast<uint8>(0);
        const auto minutes = bot.citizen || bots::cohortStaysUp(roster) || bots::sageBot(bot) || bots::crafterBot(bot) || bots::fillerBot(bot) || bots::subhelpBot(bot) || bots::pilotNamed(bot.name) || bots::shellLeader(bot.charId) ? std::optional<uint32>{} : sessionMinutes();
        if (minutes)
        {
            bot.sessionEnds = timer::now() + std::chrono::minutes(*minutes);
            ShowInfoFmt("bots: {} logged in for {} minutes ({} online)", bot.name, *minutes, online_.size() + 1);
        }
        else
        {
            ShowInfoFmt("bots: {} logged in ({} online)", bot.name, online_.size() + 1);
        }
        // Once per process. A pool that logs in and out would otherwise print this on every session.
        static bool capLogged = false;
        if (!capLogged)
        {
            capLogged = true;
            ShowInfoFmt("bots: level cap {} (server MAX_LEVEL {})", static_cast<unsigned>(bots::levelCap()),
                        static_cast<unsigned>(settings::get<uint8>("main.MAX_LEVEL")));
        }
        online_.push_back(std::move(bot));
        onlineAtStale_ = true;
        crowdWait_.erase(entry->charId);
    }

    // Loads the character and runs the client's zone-in, for the first login and for every zone change.
    // arriving is the claimArrival login: the handoff left the session row, so it is updated in place.
    auto enterZone(bots::Bot& bot, const bool arriving = false) -> bool
    {
        // The mob it reserved is in the zone it is leaving.
        bots::releaseCrowdHold(bot.charId);
        auto PChar = charutils::LoadChar(bot.charId);
        if (PChar == nullptr)
        {
            ShowErrorFmt("bots: could not load {}", bot.name);
            return false;
        }

        // A shop charge that the reload did not keep would leave the piece free. Drop it before the login packet.
        if (bots::playerItemsOn())
        {
            bots::settleCharge(bot, PChar.get());
            bot.wearCheck = true;
        }

        // LSB runs xi.player.charCreate on any login without the New Adventurer title. Its starter gear only covers
        // the six starting jobs, so a bot created as any other job errors there on every login and never gets the
        // title (issue #3). Those bots are marked set up before the login packet; starting jobs get the normal first login.
        // FRESH_START bodies are a starting job at level 1. This does not add the title for them, so charCreate
        // still grants the starter gear, the nation map, the job gestures, fame, and START_GIL.
        constexpr auto kNewAdventurer = xi::Title::NewAdventurer;
        const auto       mainJob        = PChar->GetMJob();
        const bool       startingJob    = mainJob == xi::Job::WAR || mainJob == xi::Job::MNK || mainJob == xi::Job::WHM || mainJob == xi::Job::BLM ||
                                 mainJob == xi::Job::RDM || mainJob == xi::Job::THF;
        if (!startingJob && !charutils::hasTitle(PChar.get(), kNewAdventurer))
        {
            charutils::addTitle(PChar.get(), kNewAdventurer);
            charutils::SaveTitles(PChar.get());
        }

        auto* PZone = zoneutils::GetZone(PChar->loc.destination);
        if (PZone == nullptr)
        {
            if (bots::splitMode())
            {
                // Split: that zone is another map's. Give the bot back to the pool so the map that serves
                // its zone can log it in, instead of holding it here offline.
                ShowInfoFmt("bots: {} is in zone {}, served by another map; released to the pool", bot.name, PChar->loc.destination);
                bots::releaseBot(bot.charId);
                return false;
            }
            ShowErrorFmt("bots: {} is in zone {}, which this map server doesn't run", bot.name, PChar->loc.destination);
            return false;
        }

        const bool loggingIn = bot.session->blowfish.status == BLOWFISH_WAITING;
        if (loggingIn)
        {
            std::array<uint8, 20> key{};
            for (auto& byte : key)
            {
                byte = xirand::GetRandomNumber<uint8>(255);
            }

            // Normal logins have no session (logout and clearStaleState delete it) and still replace one.
            // An arrival already has the row from handoff. Deleting it would cascade accounts_parties.
            if (arriving)
            {
                const auto existing = ([&]
                {
                    bots::BotDbTimer t;
                    return db::preparedStmt("SELECT charid FROM accounts_sessions WHERE charid = ? LIMIT 1", bot.charId);
                }());
                const bool kept     = existing && existing->rowsCount() != 0;
                if (kept)
                {
                    if (!([&]
                    {
                        bots::BotDbTimer t;
                        return db::preparedStmt("UPDATE accounts_sessions SET session_key = ?, server_addr = ?, server_port = ?, client_addr = 0, client_port = ? WHERE charid = ?",
                                                key, PZone->GetIP(), PZone->GetPort(), bot.session->client_ipp.getPort(), bot.charId);
                    }()))
                    {
                        ShowErrorFmt("bots: could not create a session for {}", bot.name);
                        return false;
                    }
                }
                else if (!([&]
                {
                    bots::BotDbTimer t;
                    return db::preparedStmt("INSERT INTO accounts_sessions (accid, charid, session_key, server_addr, server_port, client_addr, client_port) "
                                           "VALUES (?, ?, ?, ?, ?, 0, ?)",
                                           bot.accId, bot.charId, key, PZone->GetIP(), PZone->GetPort(), bot.session->client_ipp.getPort());
                }()))
                {
                    ShowErrorFmt("bots: could not create a session for {}", bot.name);
                    return false;
                }
            }
            else
            {
                {
                    bots::BotDbTimer t;
                    db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", bot.charId);
                }
                if (!([&]
                {
                    bots::BotDbTimer t;
                    return db::preparedStmt("INSERT INTO accounts_sessions (accid, charid, session_key, server_addr, server_port, client_addr, client_port) "
                                            "VALUES (?, ?, ?, ?, ?, 0, ?)",
                                            bot.accId, bot.charId, key, PZone->GetIP(), PZone->GetPort(), bot.session->client_ipp.getPort());
                }()))
                {
                    ShowErrorFmt("bots: could not create a session for {}", bot.name);
                    return false;
                }
            }
        }

        // A pool home or saved position at (0,0,0) is off the map. Stand near an NPC or spawn instead, and keep it as the new home.
        if (PChar->loc.p.x == 0.0f && PChar->loc.p.z == 0.0f)
        {
            if (const auto spot = bots::homeSpot(PChar->loc.destination))
            {
                if (!bots::charsPosOk(*spot))
                {
                    bots::noteSavePosition(bot.name, bot.charId, *spot, static_cast<uint16>(PChar->loc.destination), "home");
                }
                else
                {
                    PChar->loc.p = *spot;
                    {
                        bots::BotDbTimer t;
                        db::preparedStmt("UPDATE bot_pool SET pos_x = ?, pos_y = ?, pos_z = ? WHERE charid = ? AND pos_x = 0 AND pos_z = 0",
                                         spot->x, spot->y, spot->z, bot.charId);
                    }
                    // The homepoint too: createChar copied the pool's (0,0,0) into home_*, so every death sent the bot back to the origin.
                    {
                        bots::BotDbTimer t;
                        db::preparedStmt("UPDATE chars SET pos_x = ?, pos_y = ?, pos_z = ? WHERE charid = ?", spot->x, spot->y, spot->z, bot.charId);
                    }
                    {
                        bots::BotDbTimer t;
                        db::preparedStmt("UPDATE chars SET home_x = ?, home_y = ?, home_z = ? WHERE charid = ? AND home_zone = ? AND home_x = 0 AND home_z = 0",
                                         spot->x, spot->y, spot->z, bot.charId, static_cast<uint16>(PChar->loc.destination));
                    }
                    if (auto& home = PChar->profile.home_point; home.destination == PChar->loc.destination && home.p.x == 0.0f && home.p.z == 0.0f)
                    {
                        home.p.x = spot->x;
                        home.p.y = spot->y;
                        home.p.z = spot->z;
                    }
                    ShowInfoFmt("bots: {} was at the origin of zone {}; moved to {:.1f},{:.1f},{:.1f}", bot.name, static_cast<uint16>(PChar->loc.destination),
                                spot->x, spot->y, spot->z);
                }
            }
        }
        // HOMEPOINT_FIX: saved on a stone, a ledge or in a fenced corner the mesh does not join to the street. Not a zone arrival.
        else if (loggingIn && !arriving && bots::homepointFixOn() && !PChar->inMogHouse())
        {
            if (const auto floor = bots::floorBesideCutOff(PZone, PChar->loc.p, PChar->modelHitboxSize * 0.5f, bot.name))
            {
                ShowInfoFmt("bots: {} logs in at {:.1f},{:.1f},{:.1f} in {}, not on the cut-off spot {:.1f},{:.1f},{:.1f}", bot.name, floor->x, floor->y,
                            floor->z, bots::prettyName(PZone->getName()), PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z);
                PChar->loc.p = *floor;
                bots::BotDbTimer t;
                db::preparedStmt("UPDATE chars SET pos_x = ?, pos_y = ?, pos_z = ? WHERE charid = ?", floor->x, floor->y, floor->z, bot.charId);
            }
        }

        PChar->PSession       = bot.session.get();
        PChar->PAI->PathFind  = bots::makePathFind(PChar.get());
        bot.session->PChar    = std::move(PChar);
        // LoadChar's AddMember UPDATE misses on the first login (the session row does not exist yet).
        // On a zone change the previous character is destroyed by the move above, and its destructor
        // calls DelMember, which sets this session's linkshell ids back to 0. Write after that, even
        // when the pearls match the last write. The log is the later upkeep, once per bot.
        bots::syncSessionLinkshells(bot.session->PChar.get(), true);

        auto  packet          = bots::makePacket<GP_CLI_COMMAND_LOGIN>();
        packet->as<GP_CLI_COMMAND_LOGIN>()->UniqueNo = bot.charId;
        bots::send(bot, *packets_, *packet);

        auto* PEntity = bot.entity();
        if (PEntity->loc.zone == nullptr)
        {
            ShowErrorFmt("bots: {} did not get into zone {}", bot.name, PEntity->loc.destination);
            return false;
        }

        bot.home = PEntity->loc.p;
        // S415 R30 (1): the North Gustaberg level this bot landed on (a login records none).
        bots::noteZoneEntry(bot.charId, PEntity->getZone(), PEntity->loc.p, loggingIn);
        // SHIPHOLD2 (FERRY_RIDE_FIX): the last ride ashore, whatever the session end (after the origin snap above).
        if (bots::ferryRideFixOn() && !loggingIn && bots::onVoyageZone(static_cast<uint16>(PEntity->loc.prevzone)) &&
            !bots::onVoyageZone(static_cast<uint16>(PEntity->getZone())))
        {
            const auto landMs = std::chrono::duration_cast<std::chrono::milliseconds>(timer::now().time_since_epoch()).count();
            lastLanding_.insert_or_assign(bot.charId, bots::travelplan::LandStamp{ landMs, static_cast<uint16>(PEntity->getZone()), PEntity->loc.p.x,
                                                                                  PEntity->loc.p.y, PEntity->loc.p.z });
        }

        // A login used to prepare here, on the same tick as LoadChar. That prepare now waits
        // for the upkeep budget (bot.loginPrepare). A zone change still prepares on its own tick
        // when the level or the gear ask says so.

        // Rested while offline; also covers characters created at a level above their stored HP.
        if (loggingIn && !PEntity->isDead())
        {
            PEntity->addHP(PEntity->GetMaxHP());
            PEntity->addMP(PEntity->GetMaxMP());
        }

        // The character was just loaded; the next think sends the seeking flag again.
        bot.seekingApplied = false;

        // A party that zoned back into its home city. Citizens can mention it. A fresh login is not a return.
        if (!loggingIn)
        {
            bots::noteCohortReturn(bot, PEntity);
        }

        // ReloadParty may not have put PParty back yet. The home walk and stillLeads
        // trust a party row only for the short window this opens.
        bots::notePartyGap(bot.charId);

        return true;
    }

    // Zone id last seen, and when it last changed. The first sight is not a change.
    struct ZoneSeen
    {
        uint16            zone{};
        timer::time_point changed{};
    };

    // True when m_charsToChangeZone may still hold this character. handoff() frees in the same call,
    // so it waits until none of these are set. HomePoint can clear requestedWarp and leave the pointer
    // until the next zone pass, so a warp last seen within two ticks still holds, the same window as a zone change.
    auto zonePassHolds(const bots::Bot& bot, const timer::time_point now) const -> bool
    {
        if (bot.leaving || releaseAfterZone_.contains(bot.charId))
        {
            return true;
        }
        const auto* PChar = bot.entity();
        if (PChar == nullptr)
        {
            return true;
        }
        if (PChar->requestedZoneChange || PChar->requestedWarp != WarpRequest::None)
        {
            return true;
        }
        if (PChar->status == xi::Status::Disappear || PChar->status == xi::Status::Shutdown)
        {
            return true;
        }
        if (bot.session != nullptr && bot.session->blowfish.status == BLOWFISH_PENDING_ZONE)
        {
            return true;
        }
        const auto warp = warpAt_.find(bot.charId);
        if (warp != warpAt_.end() && now - warp->second <= 2 * kLogicUpdateInterval)
        {
            return true;
        }
        const auto seen = zoneSeen_.find(bot.charId);
        return seen != zoneSeen_.end() && seen->second.changed != timer::time_point{} &&
               now - seen->second.changed <= 2 * kLogicUpdateInterval;
    }

    void noteZones(const timer::time_point now)
    {
        std::set<uint32> live;
        for (const auto& bot : online_)
        {
            live.insert(bot.charId);
            auto* PChar = bot.entity();
            // Last tick the flag was set. After HomePoint clears it, zonePassHolds keeps the two-tick window.
            if (PChar != nullptr && PChar->requestedWarp != WarpRequest::None)
            {
                warpAt_[bot.charId] = now;
            }
            if (PChar == nullptr || PChar->loc.zone == nullptr)
            {
                continue;
            }
            const auto zone = static_cast<uint16>(PChar->getZone());
            auto       it   = zoneSeen_.find(bot.charId);
            if (it == zoneSeen_.end())
            {
                zoneSeen_.emplace(bot.charId, ZoneSeen{ zone, {} });
                continue;
            }
            if (it->second.zone != zone)
            {
                it->second.zone    = zone;
                it->second.changed = now;
            }
        }
        std::erase_if(zoneSeen_, [&](const auto& item) { return !live.contains(item.first); });
        std::erase_if(warpAt_, [&](const auto& item) { return !live.contains(item.first); });
    }

    // The destination map logs this bot back in. The session row stays, pointed at that map, so the
    // accounts_parties cascade does not fire. Status is not Shutdown, so removeCharFromZone does not
    // drop the party either, and destroying the character only pops the in-memory member.
    // takeHandoffs does not call this while the zone pass may still hold the character.
    auto handoff(bots::Bot& bot, const xi::ZoneId zone, const position_t& pos) -> bool
    {
        auto* PChar = bot.entity();
        if (PChar == nullptr)
        {
            return false;
        }
        bots::releaseCrowdHold(bot.charId);
        bots::townRelease(bot, packets_.get(), PChar);
        // Held or not, the entry does not follow the character to the other map. A stale /away is cleared at login.
        bots::townForget(bot.charId);

        auto       dest = zone;
        position_t at   = pos;
        if (!bots::keepPosition(PChar, at, dest, "handoff") || !bots::charsPosOk(at))
        {
            if (!bots::charsPosOk(at))
            {
                bots::noteSavePosition(bot.name, bot.charId, at, static_cast<uint16>(dest), "handoff");
            }
            ShowErrorFmt("bots: could not hand {} off (bad position)", bot.name);
            return false;
        }

        // Published only after this process has dropped the character, so the other map cannot load them twice.
        const auto toPort = bots::zonePort(dest);
        if (toPort == 0 || toPort == bots::mapPort())
        {
            ShowErrorFmt("bots: could not hand {} to map {} (zone {})", bot.name, toPort, static_cast<uint16>(dest));
            return false;
        }

        PChar->loc.p           = at;
        PChar->loc.destination = dest;
        PChar->m_moghouseID    = 0;
        if (PChar->status != xi::Status::Disappear)
        {
            bots::tickprof::Span save(bots::tickprof::Part::Db);
            charutils::SaveCharPosition(PChar);
        }

        if (const auto entry = poolRow(bot.charId); entry != pool_.end())
        {
            entry->level = PChar->GetMLevel();
        }

        if (PChar->PPet != nullptr && PChar->PPet->objtype == TYPE_MOB)
        {
            petutils::DespawnPet(PChar);
        }

        // Before the character leaves the zone. The marker does not follow a handoff.
        if (bot.woundsFarm)
        {
            bots::endWoundsFarm(bot, timer::now(), "handoff");
        }
        bots::clearGrassAsk(bot.charId);
        bots::clearCureWait(bot.charId);
        bots::forgetPreyState(bot.charId);
        bots::forgetRideTrip(bot.charId); // before endRoute: a handoff is not a dropped plan
        bots::endRoute(bot.charId);
        bots::forgetPathTrack(bot.charId);
        bots::forgetBazaarStuck(bot.charId);
        bots::forgetQuestFight(bot.charId);
        // The Bot (and its ShopTrip) is destroyed here without releaseShop: a wage seller would stay listed
        // on this process and block its party's wage trips (partyWageTaken) after it comes back.
        bots::dropWageSeller(bot.charId);

        const auto prev = PChar->loc.zone != nullptr ? PChar->getZone() : dest;
        // Not Shutdown: a logout would delete the party row. Zoning keeps it for the other map.
        if (PChar->loc.zone != nullptr)
        {
            charutils::removeCharFromZone(PChar);
        }

        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE chars SET pos_zone = ?, pos_prevzone = ?, pos_x = ?, pos_y = ?, pos_z = ?, pos_rot = ?, moghouse = 0, boundary = 0 "
                             "WHERE charid = ?",
                             dest, prev, at.x, at.y, at.z, at.rotation, bot.charId);
        }

        bots::breakCamp(PChar);
        bots::dropOuting(bot.charId);
        // The trip is process-local. A handed-off citizen must not keep a travel slot here.
        if (bot.citizen)
        {
            bots::noteCitizenLogout(bot.charId);
        }
        // Same walk as a logout. writeZero keeps a party id of 0 being stored and noted.
        const auto keep = recruitKeep(PChar, bot.charId);
        applyRecruit(bot, keep.keep, keep.partyId, true);

        bots::noteLastSeen(bot);
        // The character is still here. A shard on it has to leave before the entity is dropped.
        bots::shardOnLogout(bot);
        bots::subjobOnLogout(bot);
        // Destroy first, while the session still names this map, so the destructor's party reload lands here.
        // Then retarget the row. A delete would cascade accounts_parties before the other map can reload it.
        bot.session->PChar.reset();

        const auto ipp = IPP(zoneutils::GetZoneIPP(dest));
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE accounts_sessions SET server_addr = ?, server_port = ? WHERE charid = ?",
                             ipp.getIP(), ipp.getPort(), bot.charId);
        }

        if (!bots::noteHandoff(bot.charId, dest, toPort))
        {
            // Not published. Drop the session (that cascade is wanted) and the claim.
            {
                bots::BotDbTimer t;
                db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", bot.charId);
            }
            ShowErrorFmt("bots: could not hand {} to map {} (zone {})", bot.name, toPort, static_cast<uint16>(dest));
            bots::releaseBot(bot.charId);
            return true;
        }

        ShowInfoFmt("bots: {} handed to map {} (zone {})", bot.name, toPort, static_cast<uint16>(dest));
        return true;
    }

    // Handoffs aimed at a zone this process runs, and ones nobody took within 60 seconds.
    void pollHandoffs()
    {
        bots::expireHandoffs();
        for (const auto& arrival : bots::listArrivals())
        {
            if (isOnline(arrival.charId))
            {
                continue;
            }
            if (!bots::claimArrival(arrival.charId, arrival.zone))
            {
                continue;
            }

            ShowInfoFmt("bots: {} arrived from map {} (zone {})", arrival.name, arrival.fromPort, static_cast<uint16>(arrival.zone));
            login(bots::PoolEntry{
                .name   = arrival.name,
                .charId = arrival.charId,
                .accId  = arrival.accId,
                .job    = arrival.job,
                .level  = arrival.level,
            }, true);
            if (const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == arrival.charId; });
                bot != online_.end())
            {
                bot->arrivedAt = timer::now();
                if (bot->entity() != nullptr)
                {
                    bots::noteRemoteParty(bot->entity());
                }
            }
        }
    }

    // True when this bot was not already waiting. Session and rotate log the decision off that.
    auto enqueueLogout(bots::Bot& bot, const LogoutWhy why, const bool force, const bool front) -> bool
    {
        // Already waiting on the zone pass. Queuing them spends a logout slot on a no-op.
        if (releaseAfterZone_.contains(bot.charId))
        {
            return false;
        }

        if (auto it = logoutQueued_.find(bot.charId); it != logoutQueued_.end())
        {
            if (force || why == LogoutWhy::Rotate || why == LogoutWhy::Session)
            {
                it->second.why   = why;
                it->second.force = it->second.force || force;
            }
            if (force)
            {
                std::erase(logoutOrder_, bot.charId);
                logoutOrder_.push_front(bot.charId);
            }
            return false;
        }

        logoutQueued_.emplace(bot.charId, LogoutRequest{ bot.charId, why, force });
        if (front)
        {
            logoutOrder_.push_front(bot.charId);
        }
        else
        {
            logoutOrder_.push_back(bot.charId);
        }
        return true;
    }

    void cancelLogoutKind(const LogoutWhy why)
    {
        std::erase_if(logoutOrder_, [&](const uint32 charId)
                      {
                          const auto it = logoutQueued_.find(charId);
                          if (it == logoutQueued_.end() || it->second.why != why)
                          {
                              return false;
                          }
                          logoutQueued_.erase(it);
                          return true;
                      });
    }

    // A missing key reads as 0. That would stall the queue forever, so the documented defaults stand in.
    auto logoutPerTick() const -> uint32
    {
        const auto setting = bots::settingOr<uint32>("bots.LOGOUT_PER_TICK", 2);
        return setting == 0 ? 2 : setting;
    }

    auto logoutBudget() const -> std::chrono::milliseconds
    {
        const auto setting = bots::settingOr<uint32>("bots.LOGOUT_BUDGET_MS", 50);
        return std::chrono::milliseconds(setting == 0 ? 50 : setting);
    }

    enum class DrainStep : uint8
    {
        Run,
        Later,
        Drop,
    };

    auto classifyLogout(const bots::Bot& bot, const LogoutRequest& req) const -> DrainStep
    {
        if (req.why == LogoutWhy::ZoneFail)
        {
            return DrainStep::Run;
        }

        if (req.why == LogoutWhy::Empty)
        {
            if (drainTarget_ != 0)
            {
                return DrainStep::Drop;
            }
            if (!req.force && inCutscene(bot))
            {
                return DrainStep::Later;
            }
            return DrainStep::Run;
        }

        if (req.why == LogoutWhy::OverCap)
        {
            // Still in the vector until the end of the tick. Each side has its own cap.
            // With every switch off, the count is characters that are actually in a zone, as before.
            const auto side = bots::botCohort(bot);
            std::size_t on  = 0;
            if (!bots::anyCohortOn())
            {
                on = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& other) { return other.entity() != nullptr; }));
            }
            else if (side == 0 && !bots::keyBotsOn())
            {
                // Only Yamato or Famiglia is on. The pool count skips those cohorts and wants a spawned entity,
                // which is what the JP-only count did.
                on = static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& other) {
                    return bots::botCohort(other) == 0 && other.entity() != nullptr;
                }));
            }
            else
            {
                on = countSides()[side];
            }
            const auto cap = side < sideTarget_.size() ? sideTarget_[side] : 0;
            if (cap == 0 || on <= cap || !isFree(bot))
            {
                return DrainStep::Drop;
            }
            if (inCutscene(bot))
            {
                return DrainStep::Later;
            }
            return DrainStep::Run;
        }

        if (req.why == LogoutWhy::Session)
        {
            const auto* PChar = bot.entity();
            if (PChar == nullptr || !canEndSession(bot, PChar) || shipHoldNow(bot, PChar, timer::now()))
            {
                return DrainStep::Drop;
            }
            return DrainStep::Run;
        }

        if (req.why == LogoutWhy::Rotate)
        {
            if (!isFree(bot) || bot.citizen || bots::bazaarSitting(bot, bot.entity()))
            {
                return DrainStep::Drop;
            }
            if (inCutscene(bot))
            {
                return DrainStep::Later;
            }
            return DrainStep::Run;
        }

        return DrainStep::Drop;
    }

    // The only place logout() runs. N per tick, and stop once the time budget is spent; the rest stay queued.
    void drainLogouts()
    {
        if (!drainOpen_ && logoutOrder_.size() > 1)
        {
            drainOpen_  = true;
            drainBegan_ = timer::now();
            drainDone_  = 0;
            ShowInfoFmt("bots: logging out {} bots, paced", logoutOrder_.size());
        }

        const auto perTick = logoutPerTick();
        const auto budget  = logoutBudget();
        const auto start   = timer::now();
        uint32     done    = 0;
        std::size_t seen   = 0;
        const auto guard   = logoutOrder_.size();

        while (!logoutOrder_.empty() && seen < guard)
        {
            const auto charId = logoutOrder_.front();
            const auto queued = logoutQueued_.find(charId);
            if (queued == logoutQueued_.end())
            {
                logoutOrder_.pop_front();
                ++seen;
                continue;
            }

            const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == charId; });
            if (bot == online_.end())
            {
                logoutOrder_.pop_front();
                logoutQueued_.erase(queued);
                ++seen;
                continue;
            }

            // Gone already, except a failed zone-in that never finished loading: logout still deletes the session row.
            if (bot->entity() == nullptr && queued->second.why != LogoutWhy::ZoneFail)
            {
                logoutOrder_.pop_front();
                logoutQueued_.erase(queued);
                ++seen;
                continue;
            }

            const auto step = classifyLogout(*bot, queued->second);
            if (step == DrainStep::Later)
            {
                logoutOrder_.pop_front();
                logoutOrder_.push_back(charId);
                ++seen;
                continue;
            }
            if (step == DrainStep::Drop)
            {
                logoutOrder_.pop_front();
                logoutQueued_.erase(queued);
                ++seen;
                continue;
            }

            if (done >= perTick || timer::now() - start >= budget)
            {
                break;
            }

            const auto why   = queued->second.why;
            const auto force = queued->second.force;
            logoutOrder_.pop_front();
            logoutQueued_.erase(queued);
            if (why == LogoutWhy::Session || why == LogoutWhy::Rotate)
            {
                resting_[bot->charId] = timer::now() + std::chrono::minutes(15);
            }
            logout(*bot, force);
            ++done;
            ++seen;
            if (drainOpen_)
            {
                ++drainDone_;
            }
        }

        if (drainOpen_ && logoutOrder_.empty())
        {
            const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(timer::now() - drainBegan_).count();
            ShowInfoFmt("bots: logged out {} bots, paced, in {:.1f} s", drainDone_, ms / 1000.0);
            drainOpen_ = false;
            drainDone_ = 0;
        }
    }

    // Party bookkeeping, session row, and the free. keepRecruit was decided before Shutdown cleared PParty.
    // The log counts whoever still has a character and is not waiting on the zone pass.
    void finishLogout(bots::Bot& bot, const bool keepRecruit, const uint32 partyId)
    {
        auto* PChar = bot.entity();
        if (PChar != nullptr)
        {
            bots::breakCamp(PChar);
        }
        bots::dropOuting(bot.charId);
        bots::clearHopDeny(bot.charId);
        bots::pilotOnLogout(bot.charId);
        bots::shardOnLogout(bot);
        bots::subjobOnLogout(bot);
        bots::crafterForget(bot); // Grok merge fix round (Claude #7): a no-op when logout() already did it
        bots::forgetQuestLog(bot.charId); // Grok merge fix round (Claude #9): the next login is a fresh baseline
        if (bot.citizen)
        {
            bots::noteCitizenLogout(bot.charId);
        }
        applyRecruit(bot, keepRecruit, partyId, false);

        // Logout may have deferred. The character is still up here, so a farm that outlived that call still ends.
        if (bot.woundsFarm)
        {
            bots::endWoundsFarm(bot, timer::now(), "logout");
        }
        bots::clearGrassAsk(bot.charId);
        bots::clearCureWait(bot.charId);
        bots::forgetPreyState(bot.charId);
        bots::forgetRideTrip(bot.charId); // before endRoute: logout may have deferred, the character is still up
        bots::endRoute(bot.charId);
        bots::forgetPathTrack(bot.charId);
        bots::forgetBazaarStuck(bot.charId);
        bots::forgetQuestFight(bot.charId);
        bots::dropWageSeller(bot.charId);
        bots::noteLastSeen(bot);
        bots::releaseBot(bot.charId);
        {
            bots::BotDbTimer t;
            db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", bot.charId);
        }
        if (bot.session != nullptr)
        {
            bot.session->PChar.reset();
        }

        const auto stillOn = std::ranges::count_if(online_, [this](const bots::Bot& other) { return other.entity() != nullptr && !leaving(other); });
        ShowInfoFmt("bots: {} logged out ({} online)", bot.name, stillOn);
    }

    // The zone pass took the zone-change branch (it had already passed the Shutdown test, inside
    // IsZoneReady). Put the logout bookkeeping back: party, zoning, and the position SendToZone wrote.
    void repairZonedLogout(bots::Bot& bot, CCharEntity* PChar, const HeldLogout& held)
    {
        releaseParty(PChar);
        // RemoveMember has passed the lead. The note was taken in logout() before PParty changed.
        bots::takeLeadDryStay(bot.charId, true);
        if (PChar->playerConfig.RecruitFlg)
        {
            PChar->playerConfig.RecruitFlg = false;
            charutils::SavePlayerSettings(PChar);
        }
        if (PChar->PSession != nullptr)
        {
            PChar->PSession->shuttingDown = 1;
        }
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE char_stats SET zoning = 0 WHERE charid = ?", bot.charId);
            db::preparedStmt("UPDATE chars SET pos_zone = ?, pos_prevzone = ?, pos_x = ?, pos_y = ?, pos_z = ?, pos_rot = ?, boundary = ? "
                             "WHERE charid = ?",
                             held.zoneId, held.prevZone, held.pos.x, held.pos.y, held.pos.z, held.pos.rotation, held.boundary, bot.charId);
        }
    }

    // Free characters whose zone pass has already taken them out of m_charsToChangeZone.
    void releaseFinishedLogouts()
    {
        if (releaseAfterZone_.empty())
        {
            return;
        }

        std::vector<uint32> done;
        for (const auto& [charId, held] : releaseAfterZone_)
        {
            const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == charId; });
            if (bot == online_.end())
            {
                done.push_back(charId);
                continue;
            }
            auto* PChar = bot->entity();
            // CharZoneOut nulls loc.zone inside removeCharFromZone, and that same zone pass
            // erases the pending-zone pointer before it yields. A null zone means the erase finished.
            if (PChar != nullptr && PChar->loc.zone != nullptr)
            {
                continue;
            }
            if (PChar != nullptr)
            {
                // Allies and event targets can be set again during the wait. loc.zone is null, so use the saved zone.
                clearOutsideRefs(PChar, held.zone);
                if (PChar->PSession == nullptr || PChar->PSession->shuttingDown != 1)
                {
                    repairZonedLogout(*bot, PChar, held);
                }
            }
            finishLogout(*bot, held.keepRecruit, held.partyId);
            done.push_back(charId);
        }
        for (const auto charId : done)
        {
            releaseAfterZone_.erase(charId);
        }
    }

    // Mirrors the session cleanup a timed-out client gets.
    // force is the failed zone-in path: the character never finished arriving, so it cannot wait out a cutscene.
    // Only drainLogouts calls this. A loop of saves here is what trips the watchdog.
    void logout(bots::Bot& bot, const bool force = false)
    {
        if (releaseAfterZone_.contains(bot.charId))
        {
            return;
        }

        auto* PChar = bot.entity();
        if (!force && inCutscene(bot))
        {
            return;
        }
        // The farm's marker and ask clock are this session. End it while the character is still here.
        if (bot.woundsFarm)
        {
            bots::endWoundsFarm(bot, timer::now(), "logout");
        }
        bots::clearGrassAsk(bot.charId);
        bots::clearCureWait(bot.charId);
        bots::forgetPreyState(bot.charId);
        bots::forgetRideTrip(bot.charId); // before endRoute: the character is still in the zone
        bots::releaseArbiterFight(bot, PChar, timer::now()); // before endRoute: the walk is still there to fold
        bots::endRoute(bot.charId);
        bots::forgetPathTrack(bot.charId);
        bots::forgetBazaarStuck(bot.charId);
        bots::forgetQuestFight(bot.charId);
        bots::dropWageSeller(bot.charId);
        bots::releaseCrowdHold(bot.charId);
        bots::townRelease(bot, packets_.get(), PChar);
        // Held or not, the entry goes with the character. A stale /away is cleared at the next login.
        bots::townForget(bot.charId);
        // Grok merge fix round (Claude #7): every logout path, not only the one outside a cutscene.
        bots::crafterForget(bot);
        lastLanding_.erase(bot.charId); // SHIPHOLD2

        // Before Shutdown. removeCharFromZone's shutdown branch clears PParty, so a later read cannot see the party.
        // The dry camps are still keyed by this leader. A member who stays lets takeLeadDryStay name the new leader
        // once SetLeader has run (finishLogout / repairZonedLogout).
        bots::noteLeaderDryStay(PChar);
        const auto recruit = recruitKeep(PChar, bot.charId);

        if (PChar != nullptr && PChar->loc.zone != nullptr)
        {
            // Bots level in parties; the next placement goes by the new level.
            if (const auto entry = poolRow(bot.charId); entry != pool_.end())
            {
                entry->level = PChar->GetMLevel();
            }

            // A trade window a player still has open is closed before the character goes. INTERACTIONS does not gate that.
            // The bazaar close stays on the switch.
            // In a cutscene the client cancel is refused, and there is no next tick to retry, so close it on the server side.
            if (PChar->isInEvent())
            {
                PlayerTradeTransaction::cancel(PChar);
            }
            else
            {
                bots::declineTrade(bot, *packets_, PChar);
            }
            if (bots::interactionsOn())
            {
                bots::bazaarShut(bot, *packets_, PChar);
            }

            bots::repairPosition(PChar, "logout");
            {
                bots::tickprof::Span save(bots::tickprof::Part::Db);
                persist::flush(PChar, IsLogout::Yes);
                charutils::SaveCharPosition(PChar);
            }

            if (PChar->PPet != nullptr && PChar->PPet->objtype == TYPE_MOB)
            {
                petutils::DespawnPet(PChar);
            }

            clearOutsideRefs(PChar, PChar->loc.zone);
            // Despawn the pet the way DecreaseZoneCounter does, then drop PPet. The pet tick deletes
            // a Disappear pet before the zone pass, and that pass must not use the freed pet.
            quietFollowers(PChar);

            HeldLogout held;
            held.zone        = PChar->loc.zone;
            held.zoneId      = PChar->getZone();
            held.prevZone    = PChar->loc.prevzone;
            held.pos         = PChar->loc.p;
            held.boundary    = PChar->loc.boundary;
            held.keepRecruit = recruit.keep;
            held.partyId     = recruit.partyId;

            // charTick inserts into the pending-zone set for requestedZoneChange, requestedWarp, or Shutdown.
            // It does not insert for Disappear, and HomePoint can clear requestedWarp while leaving the
            // pointer in the set. Shutdown is what makes the pass take its logout branch and erase it.
            // The free waits until that erase: loc.zone is null only after it.
            PChar->requestedWarp       = WarpRequest::None;
            PChar->requestedZoneChange = true;
            PChar->status              = xi::Status::Shutdown;
            bot.leaving                = true;
            releaseAfterZone_.insert_or_assign(bot.charId, held);
            ShowInfoFmt("bots: {} logout deferred (zoning)", bot.name);
            return;
        }

        finishLogout(bot, recruit.keep, recruit.partyId);
    }

    // Inclusive minutes in [SESSION_MIN, SESSION_MAX]. Null when SESSION_MAX is 0 (sessions off).
    auto sessionMinutes() const -> std::optional<uint32>
    {
        auto lo = bots::settingOr<uint32>("bots.SESSION_MIN", 20);
        auto hi = bots::settingOr<uint32>("bots.SESSION_MAX", 120);
        if (hi == 0)
        {
            return std::nullopt;
        }
        if (hi < lo)
        {
            const auto tmp = lo;
            lo             = hi;
            hi             = tmp;
        }

        const auto span = hi - lo;
        return span == 0 ? lo : lo + xirand::GetRandomNumber<uint32>(span + 1);
    }

    // FERRY_RIDE_FIX (SMALLFIX): the session end waits on a voyage zone and on the dock it lands on, at most 30 min
    // past the planned end. Read only: the drain asks this for a queued session logout.
    auto shipHoldNow(const bots::Bot& bot, const CCharEntity* PChar, const timer::time_point now) const -> bool
    {
        if (!bots::ferryRideFixOn() || PChar == nullptr || bot.sessionEnds == timer::time_point{})
        {
            return false;
        }
        const auto it    = shipEnd_.find(bot.charId);
        const auto track = it != shipEnd_.end() && it->second.first == bot.sessionEnds ? it->second.second : bots::travelplan::ShipTrack{};
        const auto past  = std::chrono::duration_cast<std::chrono::milliseconds>(now - bot.sessionEnds).count();
        if (PChar->loc.zone == nullptr)
        {
            // SHIPHOLD: mid-zone after a ride waits for the landing (the cap still applies); never aboard, as before.
            return track.rode && past < bots::travelplan::kShipHoldCapMs;
        }
        const auto zone   = static_cast<uint16>(PChar->getZone());
        const bool onShip = bots::onVoyageZone(zone);
        const auto nowMs  = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        return bots::travelplan::shipEndHeld(true, track, onShip, zone, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z, past, nowMs);
    }

    // The session end is due: step this bot's ship track, then ask shipHoldNow. Logs the hold once per voyage.
    auto sessionShipHeld(const bots::Bot& bot, const CCharEntity* PChar, const timer::time_point now) -> bool
    {
        if (!bots::ferryRideFixOn() || PChar == nullptr)
        {
            shipEnd_.erase(bot.charId);
            return false;
        }
        // SHIPHOLD: a mid-zone look (loc.zone null, Disappear/Shutdown) or one at the zone origin keeps the track and
        // does not stamp the landing (the old code erased the track here, and the next look read "never aboard").
        const bool zoning = PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->status == xi::Status::Shutdown;
        const auto zone   = static_cast<uint16>(PChar->getZone());
        const bool onShip = PChar->loc.zone != nullptr && bots::onVoyageZone(zone);
        const auto nowMs  = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()).count();
        auto& row = shipEnd_[bot.charId];
        if (row.first != bot.sessionEnds)
        {
            row = { bot.sessionEnds, {} }; // a track left by an earlier session
        }
        // SHIPHOLD2: the end came due after a landing the track never saw (41.5.83 Popolato, 41 s after). Seeded once.
        if (const auto land = lastLanding_.find(bot.charId); land != lastLanding_.end())
        {
            row.second = bots::travelplan::seedShipTrack(row.second, land->second, nowMs);
            lastLanding_.erase(land);
        }
        const bool settled  = bots::travelplan::settledLook(zoning, PChar->loc.p.x, PChar->loc.p.z);
        const auto lastLook = row.second.lastLookMs;
        const auto track    = bots::travelplan::stepShipTrack(row.second, onShip, zone, PChar->loc.p.x, PChar->loc.p.y, PChar->loc.p.z, nowMs, settled);
        row.second            = track;
        row.second.lastLookMs = nowMs;
        if (!shipHoldNow(bot, PChar, now))
        {
            // SHIPHOLD: name the path that let a ride's hold go (once: the track goes with it).
            if (track.rode)
            {
                const auto past  = std::chrono::duration_cast<std::chrono::milliseconds>(now - bot.sessionEnds).count();
                const auto why   = bots::travelplan::shipReleaseWhy(track, zone, past, nowMs);
                const float dx   = PChar->loc.p.x - track.x;
                const float dy   = PChar->loc.p.y - track.y;
                const float dz   = PChar->loc.p.z - track.z;
                const auto since = track.landedMs > 0 ? nowMs - track.landedMs : std::int64_t{ -1 };
                ShowInfoFmt("bots: {} ship hold released: {}", bot.name,
                            bots::travelplan::shipReleaseText(why, std::sqrt(dx * dx + dy * dy + dz * dz), since,
                                                              lastLook > 0 ? nowMs - lastLook : std::int64_t{ -1 }));
            }
            shipEnd_.erase(bot.charId);
            return false;
        }
        if (onShip && !track.said)
        {
            row.second.said = true;
            ShowInfoFmt("bots: {} session end held: on the ship", bot.name);
        }
        return true;
    }

    // A session that has already ended may log the bot out. Same bar as rotate (no party), and not
    // mid-fight. withPlayer keeps a real player's party from ever timing out, including while they zone.
    // returnUntil is the same bar: a party walking back from a wipe is not free.
    auto canEndSession(const bots::Bot& bot, const CCharEntity* PChar) const -> bool
    {
        if (bot.citizen || bot.withPlayer || !isFree(bot) || bots::bazaarSitting(bot, PChar))
        {
            return false;
        }
        if (PChar->PAI == nullptr || PChar->isDead() || PChar->PAI->IsEngaged() || inCutscene(bot))
        {
            return false;
        }
        return PChar->status != xi::Status::Disappear && PChar->status != xi::Status::Shutdown;
    }

    // Not in a party. Walking back from a wipe counts as not free too: rotate, balance, and session
    // logout all use this, and a zone tick can drop PParty.
    static auto isFree(const bots::Bot& bot) -> bool
    {
        const auto* PChar = bot.entity();
        // A leader standing alone while the first invite is out is not free: balance and rotate would walk them off the spot.
        // KAZHAM_RIDE: neither is a bot on that trip. A session end, a rotate, or a balance would leave it over the sea.
        return PChar != nullptr && PChar->PParty == nullptr && !bot.egFarm && bot.returnUntil == timer::time_point{} && bots::recruitByLeader(bot.charId) == nullptr &&
               !bots::kazhamRideBusy(bot.charId);
    }

    // Logout marked Shutdown and is waiting for the zone pass to drop the character.
    auto leaving(const bots::Bot& bot) const -> bool
    {
        return bot.leaving || releaseAfterZone_.contains(bot.charId);
    }

    // A bot in online_ with a live character. The char id index replaces the scan; the entity is still read live.
    auto isOnline(const uint32 charId) const -> bool
    {
        // Stale after the three erase_if sweeps and login's push_back, the only places online_ changes shape.
        // A size change or an index that no longer names this char id also rebuilds, as a safety net.
        if (onlineAtStale_ || onlineAtSize_ != online_.size())
        {
            indexOnline();
        }
        if (onlineDupes_)
        {
            // Two entries with one char id: any of them with a character counts, as the old scan did.
            return std::ranges::any_of(online_, [&](const auto& bot) { return bot.charId == charId && bot.entity() != nullptr; });
        }
        auto at = onlineAt_.find(charId);
        if (at != onlineAt_.end() && (at->second >= online_.size() || online_[at->second].charId != charId))
        {
            indexOnline();
            if (onlineDupes_)
            {
                return std::ranges::any_of(online_, [&](const auto& bot) { return bot.charId == charId && bot.entity() != nullptr; });
            }
            at = onlineAt_.find(charId);
        }
        return at != onlineAt_.end() && online_[at->second].entity() != nullptr;
    }

    void indexOnline() const
    {
        onlineAt_.clear();
        onlineAt_.reserve(online_.size());
        onlineDupes_ = false;
        for (std::size_t i = 0; i < online_.size(); ++i)
        {
            if (!onlineAt_.emplace(online_[i].charId, i).second)
            {
                onlineDupes_ = true;
            }
        }
        onlineAtSize_  = online_.size();
        onlineAtStale_ = false;
    }

    // When KEY_BOTS is on, a resting key bot only comes back early if every other key bot is resting too.
    auto hasUnrested(const bool key) const -> bool
    {
        const auto now   = timer::now();
        const bool split = bots::keyBotsOn();
        return std::ranges::any_of(pool_,
                                   [&](const auto& entry)
                                   {
                                       if (entry.cohort >= 2 && !(entry.cohort == 4 && !bots::haremOn()))
                                       {
                                           return false;
                                       }
                                       if (split && entry.keyBot != key)
                                       {
                                           return false;
                                       }
                                       const auto rested = resting_.find(entry.charId);
                                       return !isOnline(entry.charId) && (rested == resting_.end() || now >= rested->second);
                                   });
    }

    // Logs out up to count bots that aren't in a party (0: all of them); replacements follow at the login interval.
    // The saves are queued. rotate(0) used to run every one inside this call.
    auto rotate(const uint32 count) -> std::vector<std::string>
    {
        std::vector<bots::Bot*> free;
        for (auto& bot : online_)
        {
            const auto roster = bot.jpBot ? static_cast<uint8>(2) : bot.windyBot ? static_cast<uint8>(3) : bot.haremBot ? static_cast<uint8>(4) : static_cast<uint8>(0);
            if (isFree(bot) && !leaving(bot) && !bot.citizen && !bots::cohortStaysUp(roster) && !bots::sageBot(bot) && !bots::crafterBot(bot) && !bots::fillerBot(bot) && !bots::subhelpBot(bot) && !bots::pilotNamed(bot.name) && !bots::shellLeader(bot.charId) && !inCutscene(bot) && !bots::bazaarSitting(bot, bot.entity()))
            {
                free.push_back(&bot);
            }
        }

        std::ranges::shuffle(free, std::mt19937{ xirand::GetRandomNumber<uint32>(std::numeric_limits<uint32>::max()) });
        if (count > 0 && free.size() > count)
        {
            free.resize(count);
        }

        std::vector<std::string> names;
        for (auto* bot : free)
        {
            // resting_ is set when the save runs. Until then the bot is still online, so login will not pick them.
            // A bot already waiting is not named: enqueueLogout refuses them, and the reply would claim a logout that did not queue.
            if (enqueueLogout(*bot, LogoutWhy::Rotate, false, false))
            {
                names.push_back(bot->name);
            }
        }

        nextLogin_ = timer::now();
        if (names.empty())
        {
            return { "No bots outside a party to rotate." };
        }

        std::vector<std::string> lines{ fmt::format("Rotating out {} bots; others will log in to replace them:", names.size()) };
        for (std::size_t i = 0; i < names.size(); i += 5)
        {
            const auto end = std::min(names.size(), i + 5);
            lines.push_back(fmt::format("  {}", fmt::join(names.begin() + i, names.begin() + end, ", ")));
        }
        return lines;
    }

    // One line per bot, so the chat log doesn't cut it off.
    auto status() const -> std::vector<std::string>
    {
        static constexpr std::array<const char*, 23> jobs = {
            "",    "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
            "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
        };

        std::vector<std::string> lines;
        for (const auto& bot : online_)
        {
            const auto* PChar = bot.entity();
            if (PChar == nullptr || PChar->loc.zone == nullptr)
            {
                continue;
            }

            auto zone = PChar->loc.zone->getName();
            std::ranges::replace(zone, '_', ' ');

            const auto job = static_cast<std::size_t>(PChar->GetMJob());
            lines.push_back(fmt::format("  {} - {}{} - {}{}", bot.name, job < jobs.size() ? jobs[job] : "?", PChar->GetMLevel(), zone,
                                        PChar->PParty ? " (in a party)" : ""));
        }

        lines.insert(lines.begin(), fmt::format("Bots online: {} of {}", lines.size(), pool_.size()));
        return lines;
    }

    int64                         tickCount_{};
    uint64                        logicTick_{}; // not cleared with the minute line; AWAY_THINK_EVERY staggers on it
    std::size_t                   playAt_{}; // next online bot whose playtime is written, one per tick
    timer::duration               tickTotal_{};
    timer::duration               tickWorst_{};
    uint64                        orderTurn_{}; // S415 R5: moves the start of the away bots' order every tick
    timer::time_point             tickReported_{};
    bool                          enabled_{ false };
    Scheduler*                    scheduler_{ nullptr };
    std::optional<Scheduler::Token> tickToken_;
    std::unique_ptr<PacketSystem> packets_; // its rate limiter reads Lua settings, so not at static init
    std::vector<bots::PoolEntry>            pool_;
    std::unordered_map<uint32, std::size_t> poolAt_; // char id -> index in pool_. The pool is not reshaped after load.
    std::set<uint32>                        poolIds_;
    std::set<std::string>         poolNames_;
    std::vector<bots::Bot>        online_;
    // isOnline's char id -> index in online_. Marked stale where online_ changes shape (erase_if sweeps, login's push_back).
    mutable std::unordered_map<uint32, std::size_t> onlineAt_;
    mutable std::size_t                             onlineAtSize_{};
    mutable bool                                    onlineAtStale_{ true };
    mutable bool                                    onlineDupes_{};
    // citizenIds(pool_) and bindCitizenHomes, kept until a setting they read changes. pool_ is loaded once in OnInit
    // and never reshaped, so the settings and the pool size are the whole key.
    std::set<uint32>                                citizens_;
    std::optional<std::tuple<uint32, std::size_t>>  citizensKey_;
    std::optional<std::tuple<uint32, uint32, uint32, std::size_t>> homesKey_;
    timer::time_point             nextPresenceCheck_{};
    timer::time_point             nextZonePresence_{};
    timer::time_point             lastRealPlayer_{};
    timer::time_point             nextLogin_{};
    timer::time_point             nextSageLogin_{}; // SG
    timer::time_point             nextCrafterLogin_{};
    timer::time_point             nextFillerLogin_{};
    timer::time_point             nextSubhelpLogin_{};
    timer::time_point             nextPilotLogin_{}; // OP
    timer::time_point             nextLeaderLogin_{}; // SG shell leaders
    timer::time_point             nextLogout_{};
    timer::time_point             nextRotate_{};
    timer::time_point             nextBalance_{};
    timer::time_point             nextGrouping_{};
    timer::time_point             nextSeek_{};
    timer::time_point             nextHandoff_{};
    timer::time_point             nextPanel_{}; // PANEL_CHAT outbox, about every 2 seconds
    timer::time_point             nextPanelGm_{}; // PANEL_GM queue, once a second
    struct DueInvite
    {
        uint32            charId{};
        std::string       name;
        timer::time_point when{};
    };
    std::vector<DueInvite>              dueInvites_;
    std::map<uint32, timer::time_point> seekerAsked_; // real player char id, not asked again until this time
    std::map<uint32, timer::time_point> leaderAsked_; // bot leader char id
    std::map<uint32, timer::time_point> resting_; // rotated-out bots and when they may return

    std::deque<uint32>              logoutOrder_;
    std::map<uint32, LogoutRequest> logoutQueued_;
    // FERRY_RIDE_FIX: session ends held aboard a ship (SMALLFIX), with the session end each track was made for.
    std::map<uint32, std::pair<timer::time_point, bots::travelplan::ShipTrack>> shipEnd_;
    std::map<uint32, bots::travelplan::LandStamp> lastLanding_; // SHIPHOLD2: last ride ashore per online bot
    // Character is out of the think loop but not freed: the zone tick still has the pointer.
    std::map<uint32, HeldLogout>        releaseAfterZone_;
    std::map<uint32, ZoneSeen>          zoneSeen_;
    std::map<uint32, timer::time_point> warpAt_; // last tick requestedWarp was set; the hold outlives the flag by two ticks
    std::map<uint32, timer::time_point> handoffWait_;
    std::size_t                     drainTarget_{};
    std::array<std::size_t, 5>       sideTarget_{};
    std::array<std::size_t, 5>       sideRows_{};
    std::array<timer::time_point, 5> nextCensus_{};
    timer::time_point               nextMapCensus_{};
    std::map<uint32, timer::time_point> crowdWait_{}; // level 1 over the nation cap may log in after this
    std::array<timer::time_point, 3>    crowdNoted_{}; // last "level 1s wait" line per nation
    bool                            drainOpen_{ false };
    timer::time_point               drainBegan_{};
    std::size_t                     drainDone_{};
};

auto bots::zonePassHolds(const uint32 charId) -> bool
{
    if (gModule == nullptr)
    {
        return false;
    }
    const auto bot = std::ranges::find_if(gModule->online_, [&](const bots::Bot& candidate) { return candidate.charId == charId; });
    if (bot == gModule->online_.end())
    {
        return false;
    }
    return gModule->zonePassHolds(*bot, timer::now());
}

REGISTER_CPP_MODULE(BotModule);
