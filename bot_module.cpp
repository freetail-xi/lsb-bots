//
// Bots module: brings pooled bots online while real players are connected.
//
//   Settings are in settings/bots.lua, the pool in the bot_pool table.
//   Bot characters are created on startup for pool rows that don't have one yet.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/scheduler/scheduler.h"
#include "common/settings.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/ai/helpers/pathfind.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/party.h"
#include "map/map_constants.h"
#include "map/packet_system.h"
#include "map/enums/party_kind.h"
#include "map/packets/c2s/0x00a_login.h"
#include "map/packets/c2s/0x06e_group_solicit_req.h"
#include "map/persist_batch.h"
#include "map/utils/charutils.h"
#include "map/utils/moduleutils.h"
#include "map/utils/petutils.h"
#include "map/utils/zoneutils.h"
#include "map/status_effect_container.h"
#include "map/map_engine.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <deque>
#include <map>
#include <optional>
#include <random>
#include <set>

#include <fmt/ranges.h>

namespace
{

constexpr auto kPresenceInterval = std::chrono::seconds(5);
constexpr auto kHandoffInterval  = std::chrono::seconds(3); // arrivals and expired handoffs, not every tick
constexpr auto kBalanceInterval  = std::chrono::seconds(30);
constexpr auto kGroupingInterval = std::chrono::seconds(4); // one recruit step: an invite, or a new party
constexpr auto kSlowStep         = std::chrono::milliseconds(200);

// A party fills by walking (and zoning) to the leader, not by already standing together. One invite each recruit pass.
constexpr uint8 kHealerLevel = 15; // at this level and up, a party wants a healer; below it, the healer slot is skipped

constexpr auto kSeekInviteDelay = std::chrono::seconds(5); // the tell, then the invite
constexpr auto kSeekerCooldown  = std::chrono::minutes(15);
constexpr auto kLeaderCooldown  = std::chrono::minutes(40);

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

auto rolesOf(const std::vector<bots::Bot*>& group) -> Roles
{
    Roles roles;
    bool  healerTaken = false;
    for (const auto* bot : group)
    {
        auto* PChar = bot->entity();
        if (PChar == nullptr)
        {
            continue;
        }
        const auto job = PChar->GetMJob();
        roles.highest  = std::max(roles.highest, static_cast<int>(PChar->GetMLevel()));
        if (bots::isTank(job))
        {
            roles.tank = true;
        }
        const bool heal = healerRank(job) > 0;
        if (heal && !healerTaken)
        {
            healerTaken = true;
        }
        else if (isSupportJob(job))
        {
            roles.support = true;
        }
    }
    roles.healer = healerTaken;
    return roles;
}

// Tank, then a healer from 15 up, then one support, then damage. Best of that slot: tank score, healer rank, puller rank.
auto pickRole(const Roles& roles, const std::vector<bots::Bot*>& candidates, const int center, const int lo, const int hi) -> bots::Bot*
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
    const auto better = [](const bots::Bot* a, const bots::Bot* b, const Slot slot) -> bool
    {
        auto* PCharA = a->entity();
        auto* PCharB = b->entity();
        if (slot == Slot::Healer)
        {
            const int ra = healerRank(PCharA->GetMJob());
            const int rb = healerRank(PCharB->GetMJob());
            if (ra != rb)
            {
                return ra > rb;
            }
        }
        else if (slot == Slot::Tank)
        {
            const int ra = tankScore(PCharA->GetMJob());
            const int rb = tankScore(PCharB->GetMJob());
            if (ra != rb)
            {
                return ra > rb;
            }
        }
        else
        {
            const int ra = bots::pullerRank(PCharA->GetMJob(), PCharA->GetMLevel());
            const int rb = bots::pullerRank(PCharB->GetMJob(), PCharB->GetMLevel());
            if (ra != rb)
            {
                return ra < rb;
            }
        }
        return PCharA->GetMLevel() > PCharB->GetMLevel();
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
            if (settings::get<bool>("bots.JOB_CHANGE"))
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

} // namespace

// "LFM 18-24, need WHM + 2 DD". Empty when the party is already full. Role names are the job that slot is usually filled by.
auto bots::lfmLine(const CCharEntity* PChar, const uint8 center) -> std::string
{
    if (PChar == nullptr)
    {
        return {};
    }

    bool tank        = false;
    bool healerTaken = false;
    bool support     = false;
    int  count       = 0;
    int  highest     = static_cast<int>(PChar->GetMLevel());
    const auto note  = [&](const CBattleEntity* PMember)
    {
        ++count;
        highest            = std::max(highest, static_cast<int>(PMember->GetMLevel()));
        const auto job    = PMember->GetMJob();
        const bool heal   = healerRank(job) > 0;
        if (bots::isTank(job))
        {
            tank = true;
        }
        if (heal && !healerTaken)
        {
            healerTaken = true;
        }
        else if (isSupportJob(job))
        {
            support = true;
        }
    };
    if (PChar->PParty == nullptr)
    {
        note(PChar);
    }
    else
    {
        for (const auto* PMember : PChar->PParty->members)
        {
            note(PMember);
        }
    }
    if (count >= 6)
    {
        return {};
    }

    const int spread = bots::partySpread();
    const int lo     = std::max(1, static_cast<int>(center) - spread);
    const int hi     = std::min(75, static_cast<int>(center) + spread);
    const bool wantHealer = highest >= kHealerLevel && !healerTaken;

    std::vector<std::string> need;
    if (!tank)
    {
        need.emplace_back("PLD");
    }
    if (wantHealer)
    {
        need.emplace_back("WHM");
    }
    if (!support)
    {
        need.emplace_back("BRD");
    }
    const int open = 6 - count;
    const int reserved = (!tank ? 1 : 0) + (wantHealer ? 1 : 0) + (!support ? 1 : 0);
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

class BotModule : public CPPModule
{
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

    void OnInit() override
    {
        enabled_ = settings::get<bool>("bots.ENABLED");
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
        if (bots::keyBotsOn())
        {
            bots::flagKeyBots(pool_);
        }
        bots::ensureLinkshell();

        std::size_t flagged   = 0;
        std::size_t jpFlagged = 0;
        for (const auto& entry : pool_)
        {
            poolIds_.insert(entry.charId);
            bots::registerPoolChar(entry.charId);
            if (entry.keyBot)
            {
                bots::registerKeyChar(entry.charId);
                ++flagged;
            }
            if (entry.cohort == 2)
            {
                ++jpFlagged;
                if (bots::jpBotsOn())
                {
                    bots::registerJpChar(entry.charId);
                }
            }
            poolNames_.insert(entry.name);
        }

        bots::startChat();
        bots::loadTradeData();
        bots::loadShopData();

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

        ShowInfoFmt("bots: map {} serves {} zones, owns bots in {} of them", split.port, split.zones, split.botZones);
        if (split.split)
        {
            ShowInfoFmt("bots: split mode: {} map processes share the pool", split.processes);
        }
        ShowInfoFmt("bots: {} in the pool, up to {} online", pool_.size(), bots::localOnlineCap());
        if (bots::keyBotsOn())
        {
            ShowInfoFmt("bots: key bots: 0/{} online, keystone 0 wearing", flagged);
        }
        if (bots::jpBotsOn())
        {
            ShowInfoFmt("bots: jp bots: 0/{} online, yamato 0 wearing", jpFlagged);
        }
    }

    // The engine's scheduler is only reachable through a real player's session.
    void OnCharZoneIn(CCharEntity* PChar) override
    {
        if (!enabled_ || tickToken_ || poolIds_.contains(PChar->id) || !PChar->PSession || !PChar->PSession->scheduler)
        {
            return;
        }

        scheduler_ = PChar->PSession->scheduler;
        tickToken_.emplace(scheduler_->intervalOnMainThread(kLogicUpdateInterval,
                                                            [this]()
                                                            {
                                                                tick();
                                                            }));
    }

    // A real player's party invite pulls the bot out of whatever party it's in, so the invite can land.
    // An alliance invite is left alone when ALLIANCE is on and this bot already leads a party.
    auto OnIncomingPacket(MapSession* PSession, CCharEntity* PChar, CBasicPacket& packet) -> bool override
    {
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

        if (it->citizen)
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

            ShowInfoFmt("bots: {}'s alliance invite to {} is taken as a party invite", PChar->getName(), it->name);
            invite->Kind = PartyKind::Party;
        }

        if (invite->Kind != PartyKind::Party)
        {
            return false;
        }

        if (it->entity()->PParty != nullptr && it->entity()->PParty != PChar->PParty)
        {
            ShowInfoFmt("bots: {} leaves its party for {}'s invite", it->name, PChar->getName());
            bots::leaveParty(*it, *packets_);
        }

        return false;
    }

    void tick()
    {
        bots::tickprof::setOn(bots::settingOr<bool>("bots.TICK_PROFILE", false));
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
                    const auto worst = ms(module.tickWorst_);
                    if (bots::tickprof::on)
                    {
                        const auto p = bots::tickprof::takeMs(ticks);
                        ShowInfoFmt("bots: tick {:.1f} ms average, {:.1f} ms worst over {} ticks, {} bots online, profile idle {:.1f} mob {:.1f} path {:.1f} route {:.1f} settle {:.1f} party {:.1f} db {:.1f}",
                                    avg, worst, ticks, module.online_.size(), p.idle, p.mob, p.path, p.route, p.settle, p.party, p.db);
                    }
                    else
                    {
                        bots::tickprof::reset();
                        ShowInfoFmt("bots: tick {:.1f} ms average, {:.1f} ms worst over {} ticks, {} bots online", avg, worst, ticks, module.online_.size());
                    }
                    module.tickReported_ = timer::now();
                    module.tickCount_    = 0;
                    module.tickTotal_    = {};
                    module.tickWorst_    = {};
                }
            }
        } timing{ *this, now };

        // Commands can log bots out between ticks.
        std::erase_if(online_,
                      [](const auto& bot)
                      {
                          return bot.entity() == nullptr;
                      });

        if (now >= nextPresenceCheck_)
        {
            nextPresenceCheck_ = now + kPresenceInterval;
            if (bots::countRealPlayers() > 0)
            {
                lastRealPlayer_ = now;
            }
        }

        const auto grace  = std::chrono::seconds(settings::get<uint32>("bots.LOGOUT_GRACE"));
        // KEEP_ONLINE (test servers): the pool stays logged in with no real player on, so overnight watches keep running.
        static const bool keepOnline = bots::settingOr<bool>("bots.KEEP_ONLINE", false);
        const bool        wanted     = keepOnline || (lastRealPlayer_ != timer::time_point{} && now - lastRealPlayer_ <= kPresenceInterval + grace);
        // Key bots and JP bots sit beside the normal cap. Neither is part of MAX_ONLINE, and neither takes its slots.
        const bool keys = bots::keyBotsOn();
        const bool jps  = bots::jpBotsOn();
        std::size_t plain  = 0;
        std::size_t keyed  = 0;
        std::size_t jpRows = 0;
        for (const auto& entry : pool_)
        {
            if (entry.cohort == 2)
            {
                ++jpRows;
                continue;
            }
            if (keys && entry.keyBot)
            {
                ++keyed;
            }
            else
            {
                ++plain;
            }
        }
        poolTarget_  = wanted ? std::min<std::size_t>(bots::localOnlineCap(), plain) : 0;
        keyTarget_   = wanted && keys ? std::min<std::size_t>(bots::keyBotsOnline(), keyed) : 0;
        jpTarget_    = wanted && jps ? std::min<std::size_t>(bots::jpBotsOnline(), jpRows) : 0;
        drainTarget_ = poolTarget_ + keyTarget_ + jpTarget_;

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
        const auto live   = online_.size();
        const auto keyOn  = keys ? countOnline(true) : 0;
        const auto jpOn   = jps ? countJp() : 0;
        const auto poolOn = live - keyOn - jpOn;
        if (!wanted)
        {
            // An empty server queues everyone. The saves themselves run later, under the logout budget.
            for (auto& bot : online_)
            {
                if (bot.entity() == nullptr || inCutscene(bot))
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
        else if ((poolOn < poolTarget_ || keyOn < keyTarget_ || jpOn < jpTarget_) && poolOn <= poolTarget_ && keyOn <= keyTarget_ && jpOn <= jpTarget_ && now >= nextLogin_)
        {
            nextLogin_ = now + std::chrono::seconds(settings::get<uint32>("bots.LOGIN_INTERVAL"));
            loginNext();
        }
        else if ((poolOn > poolTarget_ || keyOn > keyTarget_ || jpOn > jpTarget_) && now >= nextLogout_)
        {
            // Over the cap with players still on: only bots outside a party go, one name a second.
            // A key bot is not dropped to make room for the normal pool, or the other way around. JP bots are a third side.
            nextLogout_    = now + std::chrono::seconds(1);
            const auto drop = [&](const bots::Bot& bot)
            {
                // A handoff just landed. Over the share, a free bot can wait.
                const bool justArrived = bot.arrivedAt != timer::time_point{} && now - bot.arrivedAt < std::chrono::seconds(60);
                return !justArrived && isFree(bot);
            };
            const auto poolBot = [&](const bots::Bot& bot) { return (!jps || !bot.jpBot) && (!keys || !bot.keyBot); };
            auto       it      = online_.rend();
            if (poolOn > poolTarget_)
            {
                it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) { return drop(bot) && poolBot(bot) && !bot.citizen && !inCutscene(bot); });
                if (it == online_.rend())
                {
                    it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) { return drop(bot) && poolBot(bot) && !inCutscene(bot); });
                }
            }
            if (it == online_.rend() && keyOn > keyTarget_)
            {
                it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) { return drop(bot) && bot.keyBot && !inCutscene(bot); });
            }
            if (it == online_.rend() && jpOn > jpTarget_)
            {
                it = std::ranges::find_if(online_.rbegin(), online_.rend(), [&](const bots::Bot& bot) { return drop(bot) && bot.jpBot && !inCutscene(bot); });
            }
            if (it != online_.rend())
            {
                enqueueLogout(*it, LogoutWhy::OverCap, false, false);
            }
        }

        if (keys)
        {
            if (nextKeyCensus_ == timer::time_point{})
            {
                nextKeyCensus_ = now + std::chrono::minutes(10);
            }
            else if (now >= nextKeyCensus_)
            {
                nextKeyCensus_ = now + std::chrono::minutes(10);
                for (auto& bot : online_)
                {
                    if (bot.keyBot)
                    {
                        bots::retryCohortPearl(bot, lua);
                    }
                }
                std::size_t wearing = 0;
                for (const auto& bot : online_)
                {
                    if (bot.keyBot && bots::wearsKeystone(bot.entity()))
                    {
                        ++wearing;
                    }
                }
                ShowInfoFmt("bots: key bots: {}/{} online, keystone {} wearing", keyOn, keyed, wearing);
            }
        }

        if (jps)
        {
            if (nextJpCensus_ == timer::time_point{})
            {
                nextJpCensus_ = now + std::chrono::minutes(10);
            }
            else if (now >= nextJpCensus_)
            {
                nextJpCensus_ = now + std::chrono::minutes(10);
                for (auto& bot : online_)
                {
                    if (bot.jpBot)
                    {
                        bots::retryCohortPearl(bot, lua);
                    }
                }
                std::size_t wearing = 0;
                for (const auto& bot : online_)
                {
                    if (bot.jpBot && bots::wearsYamato(bot.entity()))
                    {
                        ++wearing;
                    }
                }
                ShowInfoFmt("bots: jp bots: {}/{} online, yamato {} wearing", jpOn, jpRows, wearing);
            }
        }

        if (wanted && now >= nextBalance_)
        {
            nextBalance_ = now + kBalanceInterval;
            balance();
        }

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
        }

        if (wanted)
        {
            sendDueInvites(now);
        }

        if (const auto minutes = settings::get<uint32>("bots.ROTATE_MINUTES"); wanted && minutes > 0 && now >= nextRotate_)
        {
            if (nextRotate_ != timer::time_point{})
            {
                rotate(1);
            }
            nextRotate_ = now + std::chrono::minutes(minutes);
        }

        const auto occupied = bots::occupiedZones(poolIds_);
        // Once per tick, not once per bot. SOLO_BELOW 0 leaves the active line as it was.
        const auto soloBelow        = settings::get<uint32>("bots.SOLO_BELOW");
        const bool soloActive       = settings::get<bool>("bots.SOLO_ACTIVE");
        const bool activeEverywhere = settings::get<bool>("bots.ACTIVE_EVERYWHERE");

        // passLoot picks one lotter from this list. Cleared before anyone erases a bot.
        bots::setLootBots(online_);
        // One pass per cohort per KEY_ALLIANCE_MINUTES. Invites are pending before think() accepts them.
        bots::keyAllianceTick(online_, *packets_, now);
        for (auto& bot : online_)
        {
            // Logged out this tick; a logout also leaves the session pending a zone, so check this first.
            if (bot.entity() == nullptr)
            {
                continue;
            }

            const auto queuedIt = logoutQueued_.find(bot.charId);
            const bool queued   = queuedIt != logoutQueued_.end();
            // A failed zone-in is already waiting to log out. enterZone again would load the character twice.
            if (queued && queuedIt->second.why == LogoutWhy::ZoneFail)
            {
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
            }
            else if (queued)
            {
                // Already chosen. Skipping think keeps a mass drain from doing every bot's work and every save in one tick.
                continue;
            }
            else if (auto* PChar = bot.entity(); PChar != nullptr)
            {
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

                if (wanted && bot.sessionEnds != timer::time_point{} && now >= bot.sessionEnds && canEndSession(bot, PChar))
                {
                    // Parked when the save actually runs, or the next login often picks the same bot straight back (test, 2026-11-23).
                    if (enqueueLogout(bot, LogoutWhy::Session, false, false))
                    {
                        ShowInfoFmt("bots: {}'s session is over", bot.name);
                    }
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

                bots::reviewJob(bot);
                if ((PChar->GetMLevel() != bot.preparedLevel || bot.regear) && !PChar->PAI->IsEngaged() && PChar->loc.zone != nullptr)
                {
                    timed("prepare", [&] { bots::prepare(bot, lua); });
                }
                if (bot.regear)
                {
                    if (const auto pooled = std::ranges::find(pool_, bot.charId, &bots::PoolEntry::charId); pooled != pool_.end())
                    {
                        pooled->level = PChar->GetMLevel();
                    }
                    bot.regear = false;
                }
                if (bot.toStarter)
                {
                    bot.toStarter = false;
                    if (!bot.mission && soloBelow > 0 && PChar->loc.zone != nullptr && PChar->status == xi::Status::Normal &&
                        static_cast<uint32>(PChar->GetMLevel()) < soloBelow && !bots::inStartingArea(PChar->getZone()))
                    {
                        const auto nation = static_cast<uint8>(PChar->profile.nation);
                        if (const auto place = bots::soloPlace(PChar->GetMLevel(), nation))
                        {
                            ShowInfoFmt("bots: {} goes to {} to level (level {})", bot.name, zoneText(place->zone), static_cast<int>(PChar->GetMLevel()));
                            bots::travel(PChar, place->zone, place->pos, "starter");
                        }
                    }
                }
                timed("sort", [&] { bots::sortBags(bot, *packets_, now); });
                timed("restock", [&] { bots::restock(bot, lua, now); });
                timed("linkshell", [&] { bots::linkshellUpkeep(bot, lua, now); });
                // ACTIVE_EVERYWHERE (test): every bot plays as if a real player were in its zone, to measure what that costs.
                // SOLO_ACTIVE: a bot below SOLO_BELOW, alone in a starting area, hunts with nobody else in the zone.
                const bool soloHere = soloActive && soloBelow > 0 && !bot.citizen && !bot.withPlayer && PChar->PParty == nullptr &&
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
                timed("think", [&] { bots::think(bot, *packets_, poolIds_, active, now); });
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
                    }
                    else if (levelNow < bot.levelSeen)
                    {
                        bot.levelSeen = levelNow;
                    }
                }
            }
        }
        bots::clearLootBots();

        for (const auto& row : bots::takeHandoffs())
        {
            const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == row.charId; });
            if (bot == online_.end() || bot->entity() == nullptr)
            {
                continue;
            }
            if (logoutQueued_.contains(bot->charId))
            {
                // Keep the request. A logout that does not run (player came back, budget spent) still needs it.
                bots::queueHandoff(row.charId, row.zone, row.pos);
                continue;
            }
            if (inCutscene(*bot) || !handoff(*bot, row.zone, row.pos))
            {
                bots::queueHandoff(row.charId, row.zone, row.pos);
            }
        }

        drainLogouts();

        std::erase_if(online_,
                      [](const auto& bot)
                      {
                          return bot.entity() == nullptr;
                      });

        bots::handleChat(online_, poolNames_);
        bots::chatter(online_, poolNames_, now);
        bots::deliverChat(online_, *packets_);

        std::erase_if(online_,
                      [](const auto& bot)
                      {
                          return bot.entity() == nullptr;
                      });
    }

    // Claims, places, and logs this bot in. False when another map owns them or their zone is not here.
    auto placeAndLogin(const bots::PoolEntry& chosen) -> bool
    {
        if (!bots::claimBot(chosen.charId))
        {
            return false;
        }

        const auto soloBelow  = settings::get<uint32>("bots.SOLO_BELOW");
        // FRESH_START never places from the card level. A level under SOLO_BELOW still uses soloPlace below.
        const auto campChance = bots::freshStartOn() ? 0u : bots::settingOr<uint32>("bots.CAMP_CHANCE", 70);
        if (soloBelow > 0 && chosen.level < soloBelow)
        {
            if (const auto place = bots::soloPlace(chosen.level, charNation(chosen.charId)))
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
            if (campRoll || !homeHere)
            {
                if (!camps.empty())
                {
                    const auto& camp = camps[xirand::GetRandomNumber<std::size_t>(camps.size())];
                    bots::placeAt(chosen.charId, { camp.zone, bots::spotNear(camp.zone, camp.pos, 5.0f, 25.0f) });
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
            else
            {
                bots::placeAtHome(chosen.charId);
            }
        }

        login(chosen);
        return true;
    }

    auto countOnline(const bool key) const -> std::size_t
    {
        return static_cast<std::size_t>(std::ranges::count_if(online_, [&](const bots::Bot& bot)
                                                              {
                                                                  // JP bots are their own side. Loading bots count too, see live.
                                                                  if (bots::jpBotsOn() && bot.jpBot)
                                                                  {
                                                                      return false;
                                                                  }
                                                                  return bot.keyBot == key;
                                                              }));
    }

    auto countJp() const -> std::size_t
    {
        if (!bots::jpBotsOn())
        {
            return 0;
        }
        return static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bot.jpBot; }));
    }

    // A key or JP slot: the role furthest under the 4/5/5 mix, close in level to whoever is already on.
    auto loginGroup(const bool jp) -> bool
    {
        std::array<std::size_t, 4> roles{};
        int                        levelSum = 0;
        int                        levelN   = 0;
        for (const auto& bot : online_)
        {
            if ((jp ? !bot.jpBot : !bot.keyBot) || bot.entity() == nullptr)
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

        const auto cap = jp ? bots::jpBotsOnline() : bots::keyBotsOnline();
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
                if ((jp ? entry.cohort != 2 : !entry.keyBot) || !available(entry) || bots::keyRole(entry.job) != static_cast<uint8>(role))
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

    // Least-represented job first, so the online set stays mixed.
    // Citizens (lowest char ids) log in before anyone else, and never at a camp.
    void loginNext()
    {
        if (bots::jpBotsOn() && countJp() < jpTarget_)
        {
            if (loginGroup(true))
            {
                return;
            }
        }
        if (bots::keyBotsOn() && countOnline(true) < keyTarget_)
        {
            if (loginGroup(false))
            {
                return;
            }
            if (countOnline(false) >= poolTarget_)
            {
                return;
            }
        }

        const auto citizens = bots::citizenIds(pool_);
        const auto citizenZone = static_cast<xi::ZoneId>(settings::get<uint32>("bots.CITIZEN_ZONE"));
        if (!citizens.empty() && bots::zoneLocal(citizenZone))
        {
            const bots::PoolEntry* citizen = nullptr;
            for (const auto& entry : pool_)
            {
                if (citizens.contains(entry.charId) && available(entry) && (citizen == nullptr || entry.charId < citizen->charId))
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
        const auto window = static_cast<int>(settings::get<uint32>("bots.LEVEL_WINDOW"));
        const auto nearPlayer = [&](const bots::PoolEntry& entry)
        {
            return std::ranges::any_of(playerLevels, [&](const uint8 level) { return std::abs(static_cast<int>(entry.level) - static_cast<int>(level)) <= window; });
        };

        std::vector<const bots::PoolEntry*> candidates;
        std::size_t                         fewest   = std::numeric_limits<std::size_t>::max();
        bool                                bestNear = false;
        for (const auto& entry : pool_)
        {
            if (!available(entry) || citizens.contains(entry.charId) || entry.cohort == 2 || (bots::keyBotsOn() && entry.keyBot))
            {
                continue;
            }

            const bool near  = nearPlayer(entry);
            const auto count = jobsOnline[entry.job];
            if ((near && !bestNear) || (near == bestNear && count < fewest))
            {
                fewest   = count;
                bestNear = near;
                candidates.clear();
            }
            if (near == bestNear && count == fewest)
            {
                candidates.push_back(&entry);
            }
        }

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

    // A recruiting party invites one bot at a time: same zone first, then an idle bot in another zone.
    // Tank, then healer from 15, then one support, then damage. The band is the leader's level at the start.
    void formParties()
    {
        if (!settings::get<bool>("bots.BOT_PARTIES"))
        {
            return;
        }

        if (bots::keyBotsOn() || bots::jpBotsOn())
        {
            static std::set<std::pair<uint32, std::size_t>> noted;
            for (const auto& bot : online_)
            {
                const char* label = nullptr;
                if (bots::keyBotsOn() && bot.keyBot)
                {
                    label = "keystone";
                }
                else if (bots::jpBotsOn() && bot.jpBot)
                {
                    label = "yamato";
                }
                if (label == nullptr)
                {
                    continue;
                }
                auto* PChar = bot.entity();
                if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->PParty->members.size() < 2)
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
        const auto occupied         = bots::occupiedZones(poolIds_);
        const bool activeEverywhere = settings::get<bool>("bots.ACTIVE_EVERYWHERE");
        const auto soloBelow        = settings::get<uint32>("bots.SOLO_BELOW");

        const auto leveling = [&](const auto level) { return soloBelow > 0 && static_cast<uint32>(level) < soloBelow; };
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
                const auto leader = std::ranges::find_if(online_, [&](const bots::Bot& bot) { return bot.charId == row.leaderId; });
                if (leader != online_.end() && leader->entity() != nullptr && leader->entity()->PParty != nullptr)
                {
                    auto* PParty = leader->entity()->PParty;
                    band.open    = !(PParty->IsFull() || PParty->members.size() >= 6);
                    band.lo      = 255;
                    band.hi      = 0;
                    for (const auto* PMember : PParty->members)
                    {
                        band.lo = std::min(band.lo, static_cast<int>(PMember->GetMLevel()));
                        band.hi = std::max(band.hi, static_cast<int>(PMember->GetMLevel()));
                    }
                }
                found = bands.emplace(row.leaderId, band).first;
            }
            return found->second.open && bots::fitsBand(static_cast<int>(row.center), found->second.lo, found->second.hi, level);
        };
        // Key bots only party with key bots. JP bots only party with JP bots. Normal bots only party with normal bots.
        // A real player is none of those, so this filter does not apply to them.
        const auto sameSide = [&](const bots::Bot& candidate, const uint32 leaderId) -> bool
        {
            if (!bots::keyBotsOn() && !bots::jpBotsOn())
            {
                return true;
            }
            const auto leader = std::ranges::find_if(online_, [&](const bots::Bot& bot) { return bot.charId == leaderId; });
            return leader != online_.end() && bots::botCohort(*leader) == bots::botCohort(candidate);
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
            for (const auto other : bots::recruitLeaderIds())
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

        std::set<std::string> pending;
        for (const auto id : bots::recruitLeaderIds())
        {
            if (const auto* rec = bots::recruitByLeader(id))
            {
                const auto bot = std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == rec->leaderId; });
                if (bot != online_.end())
                {
                    for (const auto& name : bot->invites)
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

            const auto findBot = [&](const uint32 charId)
            {
                return std::ranges::find_if(online_, [&](const bots::Bot& candidate) { return candidate.charId == charId; });
            };
            const auto leads = [](const bots::Bot& candidate)
            {
                auto* P = candidate.entity();
                return P != nullptr && !candidate.citizen && P->PParty != nullptr && P->PParty->GetLeader() == P;
            };
            const auto solo = [&](const bots::Bot& candidate)
            {
                auto* P = candidate.entity();
                return P != nullptr && !candidate.citizen && P->PParty == nullptr && rec->partyId == 0 && rec->campAvg == 0 && !rec->atCamp;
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
                return PLeader != nullptr && PLeader->id == id;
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
            if (PChar->PParty != nullptr)
            {
                rec->partyId = PChar->PParty->GetPartyID();
            }

            const bool full = PChar->PParty != nullptr && (PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6);
            if (full)
            {
                continue;
            }

            const bool heading = bot->headingOut || bot->returnUntil != timer::time_point{};
            if (!rec->atCamp && rec->campAvg == 0 && !heading && minutes > 0 && now - rec->since >= std::chrono::minutes(minutes))
            {
                ShowInfoFmt("bots: {}'s party disbands: short for {} minutes", bot->name, minutes);
                bot->invites.clear();
                if (PChar->PParty != nullptr)
                {
                    bots::disbandParty(*bot, *packets_);
                }
                bots::endRecruit(PChar->id, now);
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
                for (auto* PMember : PChar->PParty->members)
                {
                    lo = std::min(lo, static_cast<int>(PMember->GetMLevel()));
                    hi = std::max(hi, static_cast<int>(PMember->GetMLevel()));
                }
            }

            const auto eligible = [&](bots::Bot& candidate, const bool otherZone)
            {
                auto* PCand = candidate.entity();
                if (PCand == nullptr || &candidate == &*bot || candidate.citizen || candidate.egFarm || candidate.withPlayer || candidate.mission ||
                    bots::zoneLoopAvoids(candidate, PChar->id, rec->zone, now) || !sameSide(candidate, PChar->id) ||
                    PCand->PParty != nullptr || PCand->loc.zone == nullptr || PCand->requestedZoneChange || PCand->isDead() || PCand->status != xi::Status::Normal || leveling(PCand->GetMLevel()) ||
                    bots::recruitByLeader(candidate.charId) != nullptr || pending.contains(candidate.name) ||
                    !bots::fitsBand(rec->center, lo, hi, static_cast<int>(PCand->GetMLevel())))
                {
                    return false;
                }
                if (!otherZone)
                {
                    return PCand->getZone() == rec->zone;
                }
                // Idle, and not someone a party already recruiting in their own zone can still take.
                return PCand->getZone() != rec->zone && idle(candidate) && !held(candidate, PChar->id);
            };

            std::vector<bots::Bot*> same;
            std::vector<bots::Bot*> far;
            for (auto& candidate : online_)
            {
                if (eligible(candidate, false))
                {
                    same.push_back(&candidate);
                }
                else if (eligible(candidate, true))
                {
                    far.push_back(&candidate);
                }
            }

            // Same zone first. Roles come from everyone in the party, players included.
            Roles folded;
            bool  healerTaken = false;
            const auto addJob = [&](const CBattleEntity* PMember)
            {
                folded.highest = std::max(folded.highest, static_cast<int>(PMember->GetMLevel()));
                const auto job = PMember->GetMJob();
                if (bots::isTank(job))
                {
                    folded.tank = true;
                }
                if (healerRank(job) > 0 && !healerTaken)
                {
                    healerTaken = true;
                }
                else if (isSupportJob(job))
                {
                    folded.support = true;
                }
            };
            if (PChar->PParty == nullptr)
            {
                addJob(PChar);
            }
            else
            {
                for (auto* PMember : PChar->PParty->members)
                {
                    addJob(PMember);
                }
            }
            folded.healer = healerTaken;

            bots::Bot* pick = nullptr;
            if (PChar->PParty == nullptr)
            {
                auto pool = same;
                pool.push_back(&*bot);
                auto group = partyFrom(&*bot, pool);
                if (group.size() >= 2 && group.front() == &*bot)
                {
                    pick = group[1];
                }
            }
            if (pick == nullptr)
            {
                auto banded = nearLeader(&*bot, same, rec->center, lo, hi);
                std::erase(banded, &*bot);
                pick = pickRole(folded, banded, static_cast<int>(rec->center), lo, hi);
                if (pick == nullptr)
                {
                    auto away = nearLeader(&*bot, far, rec->center, lo, hi);
                    std::erase(away, &*bot);
                    pick = pickRole(folded, away, static_cast<int>(rec->center), lo, hi);
                }
            }
            if (pick != nullptr && (pick->mission || bots::charZoning(pick->entity()) || bots::groupedWith(PChar, pick->charId)))
            {
                // Already in this party (including mid-zone, when PParty is null) or still on a mission trip.
                pick = nullptr;
            }
            if (pick != nullptr)
            {
                bot->invites.push_back(pick->name);
                pending.insert(pick->name);
            }
            bots::recruitInvited(PChar->id, now);
        }

        // One new party per pass. Bots a party in this zone can still take are left to it. A lone bot waits if any open party fits them.
        // Key bots are a separate cluster, so they never seed a party with the normal pool.
        std::map<std::pair<uint16, uint8>, std::vector<bots::Bot*>> byZone;
        for (auto& bot : online_)
        {
            auto* PChar = bot.entity();
            if (PChar == nullptr || bot.citizen || bot.egFarm || bot.withPlayer || bot.mission || PChar->PParty != nullptr || PChar->loc.zone == nullptr || PChar->isDead() ||
                PChar->requestedZoneChange || PChar->status != xi::Status::Normal || leveling(PChar->GetMLevel()) || bots::recruitByLeader(bot.charId) != nullptr || inCutscene(bot))
            {
                continue;
            }
            const uint8 side = bots::botCohort(bot);
            byZone[{ static_cast<uint16>(PChar->getZone()), side }].push_back(&bot);
        }

        std::pair<uint16, uint8> bestCluster{};
        int                      bestCount = 0;
        for (auto& [cluster, bots] : byZone)
        {
            const auto zone = static_cast<xi::ZoneId>(cluster.first);
            // Key bots group with each other even in a zone with no real player. Everyone else still waits for one.
            if (cluster.second == 0 && !activeEverywhere && !occupied.contains(zone))
            {
                continue;
            }
            std::erase_if(bots, [&](const bots::Bot* candidate) { return held(*candidate, 0) || bots::leaderCooling(candidate->charId, now); });
            if (static_cast<int>(bots.size()) > bestCount)
            {
                bestCount   = static_cast<int>(bots.size());
                bestCluster = cluster;
            }
        }
        if (bestCount == 0)
        {
            return;
        }
        if (bestCount < 2)
        {
            auto*       only  = byZone[bestCluster].front();
            const auto* POnly = only->entity();
            if (POnly != nullptr)
            {
                const int level = static_cast<int>(POnly->GetMLevel());
                for (const auto other : bots::recruitLeaderIds())
                {
                    if (!sameSide(*only, other))
                    {
                        continue;
                    }
                    if (const auto* row = bots::recruitByLeader(other); row != nullptr && couldTake(*row, level))
                    {
                        return;
                    }
                }
            }
        }

        auto seeds = byZone[bestCluster];
        if (seeds.empty())
        {
            return;
        }

        auto* leader = chooseLeader(seeds);
        if (leader == nullptr || leader->entity() == nullptr)
        {
            return;
        }
        bots::beginRecruit(leader->entity(), now);
        const int center = static_cast<int>(leader->entity()->GetMLevel());
        const int spread = bots::partySpread();
        ShowInfoFmt("bots: {} recruiting (band {}-{}) in zone {}", leader->name, std::max(1, center - spread), std::min(75, center + spread),
                    zoneText(leader->entity()->getZone()));
    }

    // One seeking player, told once, then invited a few seconds later. A recruiting party asks while it is short.
    // A party already at a camp, or in a fight, still asks too. The level check is the party band, not LEVEL_WINDOW.
    void askSeekers(const timer::time_point now)
    {
        if (!settings::get<bool>("bots.INVITE_SEEKERS"))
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
            if (PChar == nullptr || bot.citizen || bot.egFarm || bots::botCohort(bot) == 2 || PChar->loc.zone == nullptr || !bot.invites.empty())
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

            bool  hasTank     = false;
            bool  healerTaken = false;
            bool  hasSupport  = false;
            uint8 lo          = static_cast<uint8>(PChar->GetMLevel());
            uint8 hi          = lo;
            const auto note   = [&](const CBattleEntity* PMember)
            {
                lo = std::min(lo, static_cast<uint8>(PMember->GetMLevel()));
                hi = std::max(hi, static_cast<uint8>(PMember->GetMLevel()));
                const auto job = PMember->GetMJob();
                if (bots::isTank(job))
                {
                    hasTank = true;
                }
                if (healerRank(job) > 0 && !healerTaken)
                {
                    healerTaken = true;
                }
                else if (isSupportJob(job))
                {
                    hasSupport = true;
                }
            };
            if (PChar->PParty == nullptr)
            {
                note(PChar);
            }
            else
            {
                lo = 255;
                hi = 0;
                for (auto* PMember : PChar->PParty->members)
                {
                    note(PMember);
                }
            }

            const auto* rec    = bots::recruitFor(PChar);
            const auto  center = static_cast<uint8>(rec != nullptr ? rec->center : PChar->GetMLevel());
            const bool  wantHealer = std::max(lo, hi) >= kHealerLevel && !healerTaken;
            offers.push_back(Offer{ &bot, lo, hi, center, !hasTank, wantHealer, !hasSupport, true, recruiting });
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

            const auto band = offer.lo == offer.hi ? fmt::format("{}", offer.lo) : fmt::format("{}-{}", offer.lo, offer.hi);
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
                          if (bot != online_.end() && !bot->citizen && bot->entity() != nullptr)
                          {
                              auto*       PLeader = bot->entity();
                              const auto* PPlayer = zoneutils::GetCharByName(due.name);
                              const bool  canLead = PLeader->PParty == nullptr || (PLeader->PParty->GetLeader() == PLeader && !PLeader->PParty->IsFull());
                              int         lo      = static_cast<int>(PLeader->GetMLevel());
                              int         hi      = lo;
                              int         center  = lo;
                              if (const auto* rec = bots::recruitFor(PLeader))
                              {
                                  center = static_cast<int>(rec->center);
                              }
                              if (PLeader->PParty != nullptr)
                              {
                                  lo = 255;
                                  hi = 0;
                                  for (const auto* PMember : PLeader->PParty->members)
                                  {
                                      lo = std::min(lo, static_cast<int>(PMember->GetMLevel()));
                                      hi = std::max(hi, static_cast<int>(PMember->GetMLevel()));
                                  }
                              }
                              const bool inBand = PPlayer != nullptr && bots::fitsBand(center, lo, hi, static_cast<int>(PPlayer->GetMLevel()));
                              if (PPlayer != nullptr && PPlayer->PParty == nullptr && !bots::invitesRefused(PPlayer->id) && canLead && inBand &&
                                  !std::ranges::contains(bot->invites, due.name))
                              {
                                  bot->invites.push_back(due.name);
                              }
                          }
                          return true;
                      });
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

    // Keeps a few free bots in every zone a real player is in: log one in there, or bring one over from an empty zone.
    void balance()
    {
        const auto wantedPerZone = settings::get<uint32>("bots.BOTS_PER_PLAYER_ZONE");
        if (wantedPerZone == 0)
        {
            return;
        }

        const auto window   = static_cast<int>(settings::get<uint32>("bots.LEVEL_WINDOW"));
        const auto leeway   = static_cast<float>(settings::get<uint32>("bots.PLAYER_LEEWAY"));
        const auto zones    = bots::playerZones(poolIds_);
        const auto citizens = bots::citizenIds(pool_);
        const auto soloBelow = settings::get<uint32>("bots.SOLO_BELOW");
        // A bot under SOLO_BELOW is out leveling. Don't log it into a player's zone or haul it out of a starting area.
        const auto leveling = [&](const auto level) { return soloBelow > 0 && static_cast<uint32>(level) < soloBelow; };
        const bool citizenWaiting = bots::zoneLocal(static_cast<xi::ZoneId>(settings::get<uint32>("bots.CITIZEN_ZONE"))) &&
                                    std::ranges::any_of(pool_, [&](const auto& entry) { return citizens.contains(entry.charId) && available(entry); });

        for (const auto& [zone, players] : zones)
        {
            const auto here = std::ranges::count_if(online_,
                                                    [&](const auto& bot)
                                                    {
                                                        auto* PChar = bot.entity();
                                                        return PChar != nullptr && !bot.citizen && !bot.withPlayer && !bot.jpBot && !(bots::keyBotsOn() && bot.keyBot) &&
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
                place.pos = bots::spotNear(zone, players.pos, minRadius, maxRadius);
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

            const auto poolOn = bots::keyBotsOn() || bots::jpBotsOn()
                                    ? static_cast<std::size_t>(std::ranges::count_if(online_,
                                                                                     [](const bots::Bot& bot)
                                                                                     {
                                                                                         if (bots::jpBotsOn() && bot.jpBot)
                                                                                         {
                                                                                             return false;
                                                                                         }
                                                                                         if (bots::keyBotsOn() && bot.keyBot)
                                                                                         {
                                                                                             return false;
                                                                                         }
                                                                                         return true; // loading bots count too, see live
                                                                                     }))
                                    : static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& bot) { return bot.entity() != nullptr; }));
            if (!citizenWaiting && poolOn < ((bots::keyBotsOn() || bots::jpBotsOn()) ? poolTarget_ : bots::localOnlineCap()))
            {
                const bots::PoolEntry* best = nullptr;
                for (const auto& entry : pool_)
                {
                    if (available(entry) && !citizens.contains(entry.charId) && entry.cohort != 2 && !(bots::keyBotsOn() && entry.keyBot) && !leveling(entry.level) &&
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
                if (isFree(bot) && !bot.mission && !bot.citizen && !bot.jpBot && !(bots::keyBotsOn() && bot.keyBot) && !inCutscene(bot) && !leveling(PChar->GetMLevel()) && PChar->loc.zone != nullptr && PChar->status == xi::Status::Normal && !zones.contains(PChar->getZone()) &&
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
        bot.citizen = bots::citizenIds(pool_).contains(entry->charId);
        if (const auto pooled = std::ranges::find(pool_, entry->charId, &bots::PoolEntry::charId); pooled != pool_.end())
        {
            bot.keyBot = pooled->keyBot;
            bot.jpBot  = pooled->cohort == 2;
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

        // After enterZone's prepare, never inside LoadChar. A gain re-gears for the new level.
        // FRESH_START does not call catchUp. catchUpOn is false whatever bots.CATCH_UP says.
        if (bots::catchUpOn() && bots::catchUp(bot) > 0)
        {
            if (const auto pooled = std::ranges::find(pool_, bot.charId, &bots::PoolEntry::charId); pooled != pool_.end())
            {
                if (auto* PChar = bot.entity())
                {
                    pooled->level = PChar->GetMLevel();
                }
            }
            bots::prepare(bot, lua);
        }

        // Citizens and JP bots stay up. JP has no spare roster, so a session logout would leave the group short.
        const auto minutes = bot.citizen || bot.jpBot ? std::optional<uint32>{} : sessionMinutes();
        if (minutes)
        {
            bot.sessionEnds = timer::now() + std::chrono::minutes(*minutes);
            ShowInfoFmt("bots: {} logged in for {} minutes ({} online)", bot.name, *minutes, online_.size() + 1);
        }
        else
        {
            ShowInfoFmt("bots: {} logged in ({} online)", bot.name, online_.size() + 1);
        }
        online_.push_back(std::move(bot));
    }

    // Loads the character and runs the client's zone-in, for the first login and for every zone change.
    // arriving is the claimArrival login: the handoff left the session row, so it is updated in place.
    auto enterZone(bots::Bot& bot, const bool arriving = false) -> bool
    {
        auto PChar = charutils::LoadChar(bot.charId);
        if (PChar == nullptr)
        {
            ShowErrorFmt("bots: could not load {}", bot.name);
            return false;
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
                    bots::noteBadPosition(PChar.get(), *spot, "home");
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

        PChar->PSession       = bot.session.get();
        PChar->PAI->PathFind  = bots::makePathFind(PChar.get());
        bot.session->PChar    = std::move(PChar);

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

        if (loggingIn)
        {
            bots::prepare(bot, lua);
        }

        // Rested while offline; also covers characters created at a level above their stored HP.
        if (loggingIn && !PEntity->isDead())
        {
            PEntity->addHP(PEntity->GetMaxHP());
            PEntity->addMP(PEntity->GetMaxMP());
        }

        // The character was just loaded; the next think sends the seeking flag again.
        bot.seekingApplied = false;

        return true;
    }

    // The destination map logs this bot back in. The session row stays, pointed at that map, so the
    // accounts_parties cascade does not fire. Status is not Shutdown, so removeCharFromZone does not
    // drop the party either, and destroying the character only pops the in-memory member.
    auto handoff(bots::Bot& bot, const xi::ZoneId zone, const position_t& pos) -> bool
    {
        auto* PChar = bot.entity();
        if (PChar == nullptr)
        {
            return false;
        }

        auto       dest = zone;
        position_t at   = pos;
        if (!bots::keepPosition(PChar, at, dest, "handoff"))
        {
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

        if (const auto entry = std::ranges::find(pool_, bot.charId, &bots::PoolEntry::charId); entry != pool_.end())
        {
            entry->level = PChar->GetMLevel();
        }

        if (PChar->PPet != nullptr && PChar->PPet->objtype == TYPE_MOB)
        {
            petutils::DespawnPet(PChar);
        }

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
        bool keepRecruit = false;
        if (PChar->PParty != nullptr && bots::recruitByLeader(bot.charId) != nullptr)
        {
            for (const auto* PMember : PChar->PParty->members)
            {
                if (PMember != PChar && PMember->objtype == TYPE_PC && bots::isPoolChar(PMember->id))
                {
                    keepRecruit = true;
                    break;
                }
            }
            if (keepRecruit)
            {
                if (auto* rec = bots::recruitByLeader(bot.charId); rec != nullptr && rec->partyId == 0)
                {
                    rec->partyId = PChar->PParty->GetPartyID();
                }
            }
        }
        if (!keepRecruit)
        {
            bots::dropRecruit(bot.charId);
        }

        bots::noteLastSeen(bot);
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
            }
        }
    }

    // True when this bot was not already waiting. Session and rotate log the decision off that.
    auto enqueueLogout(bots::Bot& bot, const LogoutWhy why, const bool force, const bool front) -> bool
    {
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
        const auto setting = settings::get<uint32>("bots.LOGOUT_PER_TICK");
        return setting == 0 ? 2 : setting;
    }

    auto logoutBudget() const -> std::chrono::milliseconds
    {
        const auto setting = settings::get<uint32>("bots.LOGOUT_BUDGET_MS");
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
            // Still in the vector until the end of the tick, so count characters that are actually in a zone.
            // Each side has its own cap: a key bot over KEY_BOTS_ONLINE, or a pool bot over MAX_ONLINE.
            const bool keys = bots::keyBotsOn();
            const bool jps  = bots::jpBotsOn();
            const auto on   = jps && bot.jpBot    ? countJp()
                              : keys && bot.keyBot ? countOnline(true)
                              : keys               ? countOnline(false)
                              : jps                ? static_cast<std::size_t>(std::ranges::count_if(online_,
                                                                                            [](const bots::Bot& other)
                                                                                            {
                                                                                                return !other.jpBot && other.entity() != nullptr;
                                                                                            }))
                                                   : static_cast<std::size_t>(std::ranges::count_if(online_, [](const bots::Bot& other) { return other.entity() != nullptr; }));
            const auto cap  = jps && bot.jpBot ? jpTarget_ : keys && bot.keyBot ? keyTarget_ : poolTarget_;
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
            if (PChar == nullptr || !canEndSession(bot, PChar))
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

    // Mirrors the session cleanup a timed-out client gets.
    // force is the failed zone-in path: the character never finished arriving, so it cannot wait out a cutscene.
    // Only drainLogouts calls this. A loop of saves here is what trips the watchdog.
    void logout(bots::Bot& bot, const bool force = false)
    {
        auto* PChar = bot.entity();
        if (!force && inCutscene(bot))
        {
            return;
        }

        if (PChar != nullptr && PChar->loc.zone != nullptr)
        {
            // Bots level in parties; the next placement goes by the new level.
            if (const auto entry = std::ranges::find(pool_, bot.charId, &bots::PoolEntry::charId); entry != pool_.end())
            {
                entry->level = PChar->GetMLevel();
            }

            // A trade window or a bazaar a player still has open is closed with the client's packets before the character goes.
            if (bots::interactionsOn())
            {
                bots::declineTrade(bot, *packets_, PChar);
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

            PChar->status = xi::Status::Shutdown;
            charutils::removeCharFromZone(PChar);
        }

        if (PChar != nullptr)
        {
            bots::breakCamp(PChar);
        }
        bots::dropOuting(bot.charId);
        // Another bot is still in this party: keep the row so the next formParties moves it onto whoever leads.
        bool keepRecruit = false;
        if (PChar != nullptr && PChar->PParty != nullptr && bots::recruitByLeader(bot.charId) != nullptr)
        {
            for (const auto* PMember : PChar->PParty->members)
            {
                if (PMember != PChar && PMember->objtype == TYPE_PC && bots::isPoolChar(PMember->id))
                {
                    keepRecruit = true;
                    break;
                }
            }
            if (keepRecruit)
            {
                if (auto* rec = bots::recruitByLeader(bot.charId); rec != nullptr && rec->partyId == 0)
                {
                    rec->partyId = PChar->PParty->GetPartyID();
                }
            }
        }
        if (!keepRecruit)
        {
            bots::dropRecruit(bot.charId);
        }

        bots::noteLastSeen(bot);
        bots::releaseBot(bot.charId);
        {
            bots::BotDbTimer t;
            db::preparedStmt("DELETE FROM accounts_sessions WHERE charid = ?", bot.charId);
        }
        bot.session->PChar.reset();

        const auto stillOn = std::ranges::count_if(online_, [](const bots::Bot& other) { return other.entity() != nullptr; });
        ShowInfoFmt("bots: {} logged out ({} online)", bot.name, stillOn);
    }

    // Inclusive minutes in [SESSION_MIN, SESSION_MAX]. Null when SESSION_MAX is 0 (sessions off).
    auto sessionMinutes() const -> std::optional<uint32>
    {
        auto lo = settings::get<uint32>("bots.SESSION_MIN");
        auto hi = settings::get<uint32>("bots.SESSION_MAX");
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
        return PChar != nullptr && PChar->PParty == nullptr && !bot.egFarm && bot.returnUntil == timer::time_point{} && bots::recruitByLeader(bot.charId) == nullptr;
    }

    auto isOnline(const uint32 charId) const -> bool
    {
        return std::ranges::any_of(online_,
                                   [&](const auto& bot)
                                   {
                                       return bot.charId == charId && bot.entity() != nullptr;
                                   });
    }

    // When KEY_BOTS is on, a resting key bot only comes back early if every other key bot is resting too.
    auto hasUnrested(const bool key) const -> bool
    {
        const auto now   = timer::now();
        const bool split = bots::keyBotsOn();
        return std::ranges::any_of(pool_,
                                   [&](const auto& entry)
                                   {
                                       if (entry.cohort == 2)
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
            if (isFree(bot) && !bot.citizen && !bot.jpBot && !inCutscene(bot) && !bots::bazaarSitting(bot, bot.entity()))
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
            names.push_back(bot->name);
            // resting_ is set when the save runs. Until then the bot is still online, so login will not pick them.
            enqueueLogout(*bot, LogoutWhy::Rotate, false, false);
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
    timer::duration               tickTotal_{};
    timer::duration               tickWorst_{};
    timer::time_point             tickReported_{};
    bool                          enabled_{ false };
    Scheduler*                    scheduler_{ nullptr };
    std::optional<Scheduler::Token> tickToken_;
    std::unique_ptr<PacketSystem> packets_; // its rate limiter reads Lua settings, so not at static init
    std::vector<bots::PoolEntry>  pool_;
    std::set<uint32>              poolIds_;
    std::set<std::string>         poolNames_;
    std::vector<bots::Bot>        online_;
    timer::time_point             nextPresenceCheck_{};
    timer::time_point             lastRealPlayer_{};
    timer::time_point             nextLogin_{};
    timer::time_point             nextLogout_{};
    timer::time_point             nextRotate_{};
    timer::time_point             nextBalance_{};
    timer::time_point             nextGrouping_{};
    timer::time_point             nextSeek_{};
    timer::time_point             nextHandoff_{};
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
    std::size_t                     drainTarget_{};
    std::size_t                     poolTarget_{};
    std::size_t                     keyTarget_{};
    std::size_t                     jpTarget_{};
    timer::time_point               nextKeyCensus_{};
    timer::time_point               nextJpCensus_{};
    bool                            drainOpen_{ false };
    timer::time_point               drainBegan_{};
    std::size_t                     drainDone_{};
};

REGISTER_CPP_MODULE(BotModule);
