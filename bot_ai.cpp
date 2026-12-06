//
// Bot behaviour, run once per logic tick for each online bot.
//

#include "bots.h"
#include "bot_meet.h"
#include "bot_presence.h"
#include "bot_wage.h"
#include "bot_solo_pick.h"
#include "bot_party_gather.h"
#include "bot_join_guard.h"
#include "bot_camps_data.h"
#include "bot_helm_data.h"
#include "bot_harem_data.h"
#include "bot_route.h"
#include "bot_pull_cap.h"
#include "bot_pull_clock.h"
#include "bot_prey_window.h"
#include "bot_camp_reach.h"
#include "map/spawn_slot.h"

#include "common/database.h"
#include "common/earth_time.h"
#include "common/lua.h"
#include "common/settings.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "data/enums/item_flag.h"
#include "data/enums/key_item.h"
#include "data/enums/msg_basic.h"
#include "data/enums/skill_type.h"

#include "map/ability.h"
#include "map/ai/ai_container.h"
#include "map/ai/controllers/player_controller.h"
#include "map/ai/helpers/pathfind.h"
#include "map/ai/states/item_state.h"
#include "map/autotranslate.h"
#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/entities/npc_entity.h"
#include "map/entities/trust_entity.h"
#include "map/items/transactions/npc_trade.h"
#include "map/enums/chat_message_type.h"
#include "map/enums/mission_log.h"
#include "map/enums/party_kind.h"
#include "map/event_info.h"
#include "map/notoriety_container.h"
#include "map/packet_system.h"
#include "map/packets/c2s/0x01a_action.h"
#include "map/packets/entity_update.h"
#include "map/packets/c2s/0x036_item_transfer.h"
#include "map/packets/c2s/0x037_item_use.h"
#include "map/battlefield.h"
#include "map/packets/c2s/0x05b_eventend.h"
#include "map/packets/c2s/0x05c_eventendxzy.h"
#include "map/packets/c2s/0x06e_group_solicit_req.h"
#include "map/packets/c2s/0x06f_group_leave.h"
#include "map/packets/c2s/0x070_group_breakup.h"
#include "map/packets/c2s/0x071_group_strike.h"
#include "map/packets/c2s/0x033_trade_res.h"
#include "map/packets/c2s/0x041_trophy_entry.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/packets/c2s/0x074_group_solicit_res.h"
#include "map/packets/c2s/0x0dc_config.h"
#include "data/enums/animation.h"
#include "data/enums/emote.h"
#include "data/enums/emote_mode.h"
#include "map/packets/c2s/0x05d_motion.h"
#include "map/packets/c2s/0x0e8_camp.h"
#include "map/packets/c2s/0x0ea_sit.h"
#include "map/enums/msg_std.h"
#include "map/packets/s2c/0x009_message.h"
#include "map/packets/s2c/0x017_chat_std.h"
#include "map/packets/s2c/0x029_battle_message.h"
#include "map/packets/s2c/0x05a_motionmes.h"
#include "map/packets/s2c/0x11d_partyreq.h"
#include "map/party.h"
#include "map/treasure_pool.h"
#include "map/spell.h"
#include "map/blue_spell.h"
#include "map/status_effect_container.h"
#include "map/utils/battleutils.h"
#include "data/enums/mob_mod.h"

#include <fstream>
#include "map/map_engine.h"
#include "map/item_container.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/items/item_weapon.h"
#include "map/utils/charutils.h"
#include "map/utils/itemutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <cctype>
#include <cstring>
#include <set>
#include <string>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <cstddef>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots
{

auto recruitFor(const CCharEntity* PChar) -> PartyRecruit*;
void noteRecruitChanged();
void applyMeetZones(PartyRecruit& rec, const CCharEntity* PChar);
auto partyCampMatches(int level, xi::ZoneId zone) -> bool;

// An errand trip (shop, fish, craft, gather, bazaar, auction) owns movement until it ends.
// Not timed. Callers include movement and upkeep, and the clock costs more than the field checks.
auto errandBusy(const Bot& bot) -> bool
{
    return bot.shop.has_value() || bot.fishing.has_value() || bot.crafting.has_value() || bot.gather.has_value() || bot.bazaar.has_value() ||
           bot.auction.has_value();
}

enum class MoveGroup : uint8
{
    None = 0,
    Errand,
    Activity,
};

auto moveGroup(const char* source) -> MoveGroup
{
    if (source == nullptr)
    {
        return MoveGroup::None;
    }
    if (std::strcmp(source, "shop") == 0 || std::strcmp(source, "fish") == 0 || std::strcmp(source, "craft") == 0 || std::strcmp(source, "auction") == 0 ||
        std::strcmp(source, "bazaar") == 0)
    {
        return MoveGroup::Errand;
    }
    if (std::strcmp(source, "starter") == 0 || std::strcmp(source, "solo") == 0 || std::strcmp(source, "seeking") == 0 || std::strcmp(source, "farm") == 0 ||
        std::strcmp(source, "gather") == 0 || std::strcmp(source, "prey") == 0 || std::strcmp(source, "roam") == 0 || std::strcmp(source, "recruit") == 0)
    {
        return MoveGroup::Activity;
    }
    return MoveGroup::None;
}

struct SwapHold
{
    timer::time_point until{};
    MoveGroup         group{ MoveGroup::None };
};

std::map<uint32, SwapHold> swapHolds;

void noteMoveSwap(CCharEntity* PChar, const xi::ZoneId dest, const char* source)
{
    const auto group = moveGroup(source);
    if (PChar == nullptr || group == MoveGroup::None || PChar->getZone() == dest)
    {
        return;
    }
    auto& hold = swapHolds[PChar->id];
    hold.until = timer::now() + std::chrono::seconds(60);
    hold.group = group;
}

auto moveSwapHeld(CCharEntity* PChar, const xi::ZoneId dest, const char* source) -> bool
{
    if (PChar == nullptr || PChar->getZone() == dest)
    {
        return false;
    }
    const auto group = moveGroup(source);
    if (group == MoveGroup::None)
    {
        return false;
    }
    const auto it = swapHolds.find(PChar->id);
    if (it == swapHolds.end() || it->second.group == MoveGroup::None || it->second.group == group)
    {
        return false;
    }
    if (timer::now() >= it->second.until)
    {
        swapHolds.erase(it);
        return false;
    }
    return true;
}

void clearMoveSwap(const uint32 charId)
{
    swapHolds.erase(charId);
}

// Save sites that refuse a write. A live loc.p goes through repairPosition, which logs the other line.
void noteSavePosition(const std::string& name, const uint32 charId, const position_t& pos, const uint16 zone, const char* caller)
{
    if (caller == nullptr)
    {
        return;
    }
    static std::map<uint32, timer::time_point> nextLog;
    const auto                                 now = timer::now();
    auto&                                      at  = nextLog[charId];
    if (at != timer::time_point{} && now < at)
    {
        return;
    }
    at = now + std::chrono::hours(1);
    ShowInfoFmt("bots: {} bad position {} {} {} in {} from {}", name, pos.x, pos.y, pos.z, zone, caller);
}

namespace
{

struct MobAim
{
    // Closest living mob that currently has this character as its battle target.
    // Aggro sets a target before Attack, which is what mobTargetsChar wants.
    std::unordered_map<const void*, std::unordered_map<uint32, position_t>> ids;
    // Someone an engaged mob is actually in Attack on. The rest rule used IsEngaged.
    std::unordered_map<const void*, std::unordered_set<uint32>>             engaged;
    // Every mob the one walk saw, the ones that were up, and the short list the aggro scans read.
    // Cleared in place so the next tick keeps the capacity.
    std::unordered_map<const void*, std::vector<CMobEntity*>>               listed;
    std::unordered_map<const void*, std::vector<CMobEntity*>>               hot;
    std::unordered_map<const void*, std::vector<CMobEntity*>>               live;
    std::unordered_set<const void*>                                         ready;
};

uint64 mobEpoch = 0;

auto mobAim() -> MobAim&
{
    static MobAim held;
    return held;
}

} // namespace

void clearMobTargets()
{
    auto& aim = mobAim();
    for (auto& entry : aim.ids)
    {
        entry.second.clear();
    }
    for (auto& entry : aim.engaged)
    {
        entry.second.clear();
    }
    for (auto& entry : aim.listed)
    {
        entry.second.clear();
    }
    for (auto& entry : aim.hot)
    {
        entry.second.clear();
    }
    for (auto& entry : aim.live)
    {
        entry.second.clear();
    }
    aim.ready.clear();
    ++mobEpoch;
}

auto mobListEpoch() -> uint64
{
    return mobEpoch;
}

auto openZoneFill(const void* zone) -> ZoneFill
{
    auto& aim = mobAim();
    return ZoneFill{ &aim.ids[zone], &aim.engaged[zone], &aim.listed[zone], &aim.hot[zone], &aim.live[zone] };
}

// One pass. isAlive() dynamic_casts the death and despawn states, and GetBattleTarget() looks the
// entity up, so both run only for a mob that already looks like it is in a fight. A disappeared mob
// or one with no HP fails the cheap test and is not resolved. The hot list is the same set as before:
// a resolved target, Attack animation, a claim, or call for help, including a corpse that still has one.
void absorbZoneMob(ZoneFill& fill, CMobEntity* PMob)
{
    fill.listed->push_back(PMob);
    if (PMob == nullptr)
    {
        return;
    }
    const bool cheapDead = PMob->health.hp <= 0 || PMob->status == xi::Status::Disappear;
    if (!cheapDead)
    {
        fill.live->push_back(PMob);
    }
    const bool engaged  = PMob->PAI != nullptr && PMob->animation == xi::Animation::Attack;
    const bool haveAim  = PMob->battleTarget().isSet();
    const bool owned    = PMob->m_OwnerID.isSet();
    const bool help     = (PMob->m_flags & xi::EntityFlags::CallForHelp) != xi::EntityFlags::None;
    if (!engaged && !haveAim && !owned && !help)
    {
        return;
    }
    CBattleEntity* target = nullptr;
    if (haveAim)
    {
        target = PMob->GetBattleTarget();
    }
    if (target != nullptr || engaged || owned || help)
    {
        fill.hot->push_back(PMob);
    }
    if (target == nullptr || cheapDead || PMob->PAI == nullptr || !PMob->isAlive())
    {
        return;
    }
    auto&      at    = *fill.ids;
    const auto found = at.find(target->id);
    if (found == at.end() || distanceSquared(target->loc.p, PMob->loc.p) < distanceSquared(target->loc.p, found->second))
    {
        at[target->id] = PMob->loc.p;
    }
    if (engaged)
    {
        fill.engaged->insert(target->id);
    }
}

auto zoneMobList(const void* zone) -> const std::vector<CMobEntity*>&
{
    static const std::vector<CMobEntity*> empty;
    if (zone == nullptr)
    {
        return empty;
    }
    const auto& listed = mobAim().listed;
    const auto  it     = listed.find(zone);
    return it == listed.end() ? empty : it->second;
}

auto zoneHotList(const void* zone) -> const std::vector<CMobEntity*>&
{
    static const std::vector<CMobEntity*> empty;
    if (zone == nullptr)
    {
        return empty;
    }
    const auto& hot = mobAim().hot;
    const auto  it  = hot.find(zone);
    return it == hot.end() ? empty : it->second;
}

auto zoneLiveList(const void* zone) -> const std::vector<CMobEntity*>&
{
    static const std::vector<CMobEntity*> empty;
    if (zone == nullptr)
    {
        return empty;
    }
    const auto& live = mobAim().live;
    const auto  it   = live.find(zone);
    return it == live.end() ? empty : it->second;
}

void finishMobTargets(const void* zone)
{
    if (zone != nullptr)
    {
        mobAim().ready.insert(zone);
    }
}

auto mobTargetsReady(const void* zone) -> bool
{
    return zone != nullptr && mobAim().ready.contains(zone);
}

// True when a living mob within `within` already has this character as its battle target.
// Aggro sets that before anyone is on the hate list. The walk is once per zone per tick.
// `within` is the scan's threat range, so a mob the scan would ignore does not wake an idle bot.
auto mobTargetsChar(CCharEntity* PChar, const float within) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (!mobTargetsReady(PChar->loc.zone))
    {
        profiledMobs(PChar->loc.zone,[](CMobEntity*) {});
    }
    const auto& aim  = mobAim();
    const auto  zone = aim.ids.find(PChar->loc.zone);
    if (zone == aim.ids.end())
    {
        return false;
    }
    const auto it = zone->second.find(PChar->id);
    if (it == zone->second.end())
    {
        return false;
    }
    return distance(PChar->loc.p, it->second) < within;
}

// A real player in this party, loaded on this process. Same zone wins over one elsewhere.
// A member with no AI is skipped: isDead() reads it.
// Outside the anonymous namespace so party chat can describe the same choice think() makes.
auto realMemberLoaded(const CCharEntity* PChar) -> CCharEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    CCharEntity* POtherZone = nullptr;
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember == PChar || PMember->objtype != TYPE_PC || isPoolChar(PMember->id) || PMember->PAI == nullptr || PMember->isDead())
        {
            continue;
        }
        auto* PPlayer = dynamic_cast<CCharEntity*>(PMember);
        if (PPlayer == nullptr || PPlayer->loc.zone == nullptr || PPlayer->status != xi::Status::Normal)
        {
            continue;
        }
        if (PChar->loc.zone != nullptr && PPlayer->getZone() == PChar->getZone())
        {
            return PPlayer;
        }
        if (POtherZone == nullptr)
        {
            POtherZone = PPlayer;
        }
    }
    return POtherZone;
}

// A real player still standing in this zone, including one who is dead or in a cutscene.
// Those are not a follow target, and the party does not walk off and leave them.
auto realMemberInZone(const CCharEntity* PChar) -> CCharEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember == PChar || PMember->objtype != TYPE_PC || isPoolChar(PMember->id) || PMember->loc.zone == nullptr ||
            PMember->getZone() != PChar->getZone())
        {
            continue;
        }
        return dynamic_cast<CCharEntity*>(PMember);
    }
    return nullptr;
}

auto preySkipped(uint32 charId, uint32 mobId, timer::time_point tick) -> bool;

// The claim stays. Grace belonged to the return window that just ended, or to the outing
// this call is replacing. The next capped refusal gets its own one tick.
// Only the leader. A member whose own window ends must not wipe the grace the leader
// just noted, or the next capped confirm retries instead of clearing.
void clearPartyArrivalGrace(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return;
    }
    campClaims().clearArrivalGrace(CampClaims::Owner::party(key));
}

void endReturnWindow(Bot& bot, CCharEntity* PChar)
{
    bot.returnUntil = {};
    clearPartyArrivalGrace(PChar);
}

// Kept or refused head-outs since this leave was asked. A new ask starts the count over.
std::unordered_map<uint32, uint8> departRefused;

void noteDepartAsked(const uint32 leaderId)
{
    departRefused.erase(leaderId);
}

auto departRefusalCount(const uint32 leaderId) -> int
{
    const auto it = departRefused.find(leaderId);
    if (it == departRefused.end())
    {
        return 0;
    }
    return static_cast<int>(it->second);
}

void rememberDepartRefusal(const uint32 leaderId)
{
    auto& count = departRefused[leaderId];
    if (count < 250)
    {
        ++count;
    }
}

// On only for an unpartied bot while SAFE_SOLO_PICKS is on. The solo hunt passes
// this into its live pick and its camp cluster. A party, the off switch, seeking,
// and the farm leave every name counting.
auto deathLook(const CCharEntity* PChar, const timer::time_point tick) -> DeathLook
{
    DeathLook look;
    if (PChar == nullptr || PChar->PParty != nullptr || !safeSoloPicksOn())
    {
        return look;
    }
    look.on   = true;
    look.bot  = PChar->id;
    look.tick = tick;
    return look;
}

// Defined with the presence check. startSeeking calls it when a city seek would otherwise stay put.
auto presenceSeek(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool;
// A presence walk that failed. That bot is not sent to that zone again for kHoldMinutes.
void presenceRefused(uint32 charId, uint16 zone, timer::time_point now);
// S415 R1. True when a pinned ZONE_PRESENCE fill declines this pending invite (and logs it, throttled).
auto presenceInviteRefused(Bot& bot, CCharEntity* PChar, uint32 fromId, timer::time_point tick) -> bool;

namespace
{

constexpr float kFollowDistance  = 3.0f;
constexpr float kRegroupDistance = 50.0f; // further than this from the leader, warp to them
constexpr float kCasterDistance  = 15.0f; // casters keep about this far from their target
constexpr float kArcherDistance  = 9.0f;  // close enough for full ranged damage
constexpr float kToTankDistance  = 4.0f;  // how close to the tank a bot runs when it pulls hate
constexpr float kRaiseRange      = 18.0f; // a little inside casting range
constexpr float kRestHealRange   = 20.0f; // same reach healingWanted uses; a hurt member further out does not stand the healer
constexpr float kCampSpread      = 6.0f;  // how far from the camp spot bots stand
constexpr float kEmoteNear       = 6.0f;  // an emote at nobody in particular is answered this close
constexpr uint32 kEmoteChance    = 60;    // percent, for those
constexpr float kCampHold        = 10.0f; // a monster further out than this from camp is waited for
constexpr uint8 kHelpBelowHPP    = 40;    // unless whoever it's on is below this
constexpr float kWanderRadius    = 6.0f;
constexpr float kThreatRange     = 40.0f; // how far away a monster attacking the party gets noticed
constexpr float kHuntRange       = 30.0f; // how far a bot on its own looks for something to fight
constexpr auto  kPreyDry         = std::chrono::seconds(60); // solo under SOLO_BELOW: nothing to hunt for this long, then move
constexpr auto  kSpotDry         = std::chrono::minutes(3);  // a built camp spot with no fitting prey, then the next spot of the row
constexpr auto  kPreyMove        = std::chrono::minutes(2);  // and not more often than this
constexpr float kPreyNear        = 5.0f;                     // close enough to the new spot to start hunting again
constexpr float kPreyFloor       = 6.0f;                     // a cliff or a bank: the mob is this far above or below
constexpr auto  kPreyGiveUp      = std::chrono::seconds(45); // no closer, and not a floor gap: pick something else
constexpr auto  kPreyCliff       = std::chrono::seconds(30); // the floor gap is already the reason
constexpr auto  kPreySkipFor     = std::chrono::minutes(3);  // do not walk back to the same mob

struct PreyApproach
{
    uint32            mob{};
    std::string       name;
    timer::time_point since{};
    float             dist{};
    position_t        foot{};
    position_t        prev{};
    bool              hasPrev{};
};

struct PreySkip
{
    uint32            mob{};
    std::string       name;
    timer::time_point until{};
};

std::unordered_map<uint32, PreyApproach>      gPreyApproach;
std::unordered_map<uint32, std::vector<PreySkip>> gPreySkip;
constexpr float kGatherRange     = 80.0f;                    // a visible HELM point at least this close, or the bot does not start
constexpr float kGatherNear      = 4.0f;                     // stand this close; the server accepts the trade out to 6
constexpr auto  kGatherGap       = std::chrono::seconds(4);  // between trades
constexpr auto  kGatherEvent     = std::chrono::seconds(5);  // a trade that opens no event ends the trip
constexpr auto  kGatherTrip      = std::chrono::minutes(5);
constexpr auto  kGatherRest      = std::chrono::minutes(10); // after a trip, before another
constexpr auto  kActivityGap     = std::chrono::minutes(3);  // a free bot picks an activity at most this often
constexpr auto  kActivityFor     = std::chrono::minutes(30); // solo and seeking last this long, then the bot picks again
constexpr auto  kCensusEvery     = std::chrono::minutes(10);
constexpr int   kBagNearlyFull   = 5; // restock deletes loot once fewer slots than this are free, unless a shop sell can take them
constexpr uint8 kGatherTrades    = 8;
constexpr uint8 kGatherFree      = 3; // stop once fewer inventory slots than this are free
constexpr auto  kHomepointDelay  = std::chrono::seconds(60);
constexpr auto  kRaiseWait       = std::chrono::minutes(3);
constexpr auto  kReturnCap       = std::chrono::minutes(10); // a wiped bot party may walk back this long, then idle
// 2026-12-06 (R38 final): a camp head-out (startHeadOut) runs this long before the per-head-out walk judge strikes:
// live zone crossings take a median 12-20 min (p90 40), so 10 min struck one hop short. Only startHeadOut uses it.
constexpr auto  kHeadOutCap      = std::chrono::minutes(25);
constexpr float kHeadOutNear     = 30.0f; // a trip out of town ends this close to the camp, not merely in its zone
constexpr auto  kHeadOutWait     = std::chrono::minutes(5); // one look for a camp to leave town, per leader
constexpr auto  kSettleTime      = std::chrono::seconds(2); // the leader has stopped for this long
constexpr auto  kPlayerGoneGrace = std::chrono::seconds(20);
constexpr auto  kLeaderAway      = std::chrono::seconds(60); // party leader on another map: wait, then leave
constexpr auto  kApartKick       = std::chrono::minutes(15); // a member who never reaches the gathering party is dropped
constexpr uint32 kAttackKey      = 0x30000;
constexpr float  kPincerNear     = 3.0f;    // a pincerstone is clicked only with the leader this close to that stone

// The bot think is running. travel() and follow() read it so an event gate does not walk the alliance twice.
Bot*              gEventBot = nullptr;
timer::time_point gEventTick{};

// Hall of the Gods 251, Ru'Aun Gardens 130, The Shrine of Ru'Avitau 178 (data/enums/zone.yaml).
auto skyZone(const xi::ZoneId zone) -> bool
{
    return zone == xi::ZoneId::HallOfTheGods || zone == xi::ZoneId::RuaunGardens || zone == xi::ZoneId::TheShrineOfRuavitau;
}

// Al'Taieu 33, Grand Palace of Hu'Xzoi 34, The Garden of Ru'Hmet 35 (data/enums/zone.yaml).
auto seaZone(const xi::ZoneId zone) -> bool
{
    return zone == xi::ZoneId::Altaieu || zone == xi::ZoneId::GrandPalaceOfHuxzoi || zone == xi::ZoneId::TheGardenOfRuhmet;
}

// Sky when SKY is on, Sea when SEA is on, classic Dynamis when DYNAMIS is on. Each switch works with the others off.
auto eventZoneOn(const xi::ZoneId zone) -> bool
{
    return (skyOn() && skyZone(zone)) || (seaOn() && seaZone(zone)) || (dynamisOn() && dynamisZone(zone));
}

auto eventZone(const xi::ZoneId zone) -> bool
{
    return skyZone(zone) || seaZone(zone) || dynamisZone(zone);
}

// Absolute Virtue, and the Jailer of Love it spawns from. Self-defence must not start either fight.
auto virtueMob(const CBattleEntity* PMob) -> bool
{
    if (PMob == nullptr)
    {
        return false;
    }
    const auto named = [](const std::string& text)
    {
        const auto key = lowerCase(text);
        return key == "absolute_virtue" || key == "absolute virtue" || key == "jailer_of_love" || key == "jailer of love";
    };
    return named(PMob->getName()) || named(PMob->packetName);
}

// Time-extension and mega-boss mobs. The minutes and the win key item go to whoever landed the kill
// (dynamis.lua timeExtensionOnDeath, megaBossOnDeath). The names are the mob scripts that call those.
auto extensionMob(const CBattleEntity* PMob) -> bool
{
    if (PMob == nullptr)
    {
        return false;
    }
    static constexpr std::array<std::string_view, 23> names = {
        "adamantking_image", "angra_mainyu", "antaeus", "apocalyptic_beast", "avatar_idol", "cirrate_christelle", "diabolos_club",
        "diabolos_diamond", "diabolos_heart", "diabolos_spade", "dynamis_lord", "effigy_prototype", "goblin_golem", "goblin_statue",
        "gudha_effigy", "icon_prototype", "overlords_tombstone", "prototype_eye", "rearguard_eye", "statue_prototype", "tombstone_prototype",
        "tzee_xicu_idol", "warchief_tombstone",
    };
    const auto named = [](const std::string& text)
    {
        std::string key;
        key.reserve(text.size());
        for (const unsigned char c : text)
        {
            if (c == '\'' || c == '"')
            {
                continue;
            }
            key.push_back(static_cast<char>(std::tolower(c == ' ' || c == '-' ? '_' : c)));
        }
        return std::ranges::find(names, key) != names.end();
    };
    return named(PMob->getName()) || named(PMob->packetName);
}

auto refuseEvent(Bot& bot, CCharEntity* PChar, const xi::ZoneId dest) -> bool;
void noteEventFollow(Bot& bot, CCharEntity* PChar, CCharEntity* PLeader);
auto blockPincerstone(Bot& bot, const CBaseEntity* PTarget) -> bool;
auto blockSeaClick(Bot& bot, const CBaseEntity* PTarget) -> bool;
auto eventClaims(CCharEntity* PChar) -> bool;

// Sets gEventBot for every return from this think, including the early ones.
struct EventScope
{
    explicit EventScope(Bot& bot, const timer::time_point tick)
    {
        gEventBot  = &bot;
        gEventTick = tick;
    }
    ~EventScope()
    {
        gEventBot  = nullptr;
        gEventTick = {};
    }
    EventScope(const EventScope&)       = delete;
    auto operator=(const EventScope&)   = delete;
};

void sendAction(Bot& bot, PacketSystem& packets, const GP_CLI_COMMAND_ACTION_ACTIONID actionId, const CBaseEntity* PTarget, const uint32 param = 0)
{
    // The server refuses these while /healing, and while the sit animation is up ("Character in invalid animation state").
    // Resting decides when to stand (rest(), a monster on the bot); until then the action waits. A /sit stands up here,
    // and that packet clears the animation before the action is sent.
    using enum GP_CLI_COMMAND_ACTION_ACTIONID;
    const bool blockedResting = actionId == Attack || actionId == CastMagic || actionId == JobAbility || actionId == Shoot || actionId == Weaponskill;
    if (actionId == Talk && (blockPincerstone(bot, PTarget) || blockSeaClick(bot, PTarget)))
    {
        return;
    }
    if (blockedResting && bot.entity() != nullptr && bot.entity()->StatusEffectContainer != nullptr)
    {
        if (bot.entity()->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            return;
        }
        if (bot.sitting)
        {
            setSitting(bot, packets, false);
        }
    }

    auto  packet     = makePacket<GP_CLI_COMMAND_ACTION>();
    auto* action     = packet->as<GP_CLI_COMMAND_ACTION>();
    action->UniqueNo = PTarget->id;
    action->ActIndex = PTarget->targid;
    action->ActionID = actionId;
    action->ActionBuf[0] = param;
    send(bot, packets, *packet);
}

// An invite that was not accepted is not asked again. A pool bot waits 10 minutes.
// A cohort bot waits 1: the 10 minute hold was why Famiglia stayed uninvited after one miss.
void noteInviteAsked(const std::string& name, timer::time_point now, uint8 side);
void noteInviteAccepted(const std::string& name);

// S415 R12: the accept's party rows (bot_join_guard.h). A held invite remembers its inviter and since when.
// S415 R13: the clock restarts only for a new invite (another inviter, or think saw the invite gone), never on a gap
// between asks; inviterHeld remembers a hold for the inviter's side so its leaving this map does not accept.
struct JoinHold
{
    uint32            from{};
    timer::time_point since{};
    timer::time_point seen{};        // the last ask (joinHoldStaleMs is only a safety net)
    bool              inviterHeld{}; // held at least once because the inviter was between zones here
    bool              seenHere{};    // S415 R14: this inviter was on this map while its invite was pending
};

auto joinHolds() -> std::map<uint32, JoinHold>&
{
    static std::map<uint32, JoinHold> holds;
    return holds;
}

// S415 R36: the rows sharing this character's partyid (its own included); 0 when it has no row or partyid 0.
auto partyRowCount(const uint32 charId) -> int
{
    const auto row = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT partyid FROM accounts_parties WHERE charid = ? LIMIT 1", charId);
    }());
    if (!row || row->rowsCount() == 0 || !row->next())
    {
        return 0;
    }
    const auto partyId = row->get<uint32>("partyid");
    if (partyId == 0)
    {
        return 0;
    }
    const auto count = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT COUNT(*) AS n FROM accounts_parties WHERE partyid = ?", partyId);
    }());
    if (!count || !count->next())
    {
        return 0;
    }
    return static_cast<int>(count->get<uint32>("n"));
}

// One side's rows. releaseStaleParty drops a leftover pool row first (it refuses inside a gap or while zoning).
auto joinSide(CCharEntity* PWho) -> JoinSide
{
    JoinSide side;
    if (PWho == nullptr)
    {
        return side;
    }
    side.inParty      = PWho->PParty != nullptr;
    const bool zoning = charZoning(PWho);
    if (!side.inParty)
    {
        side.row = partyRow(PWho->id) && !releaseStaleParty(PWho);
    }
    side.gap = zoning || (side.row && partyGapOpen(PWho->id));
    return side;
}

// S415 R13: the join guard runs before think and the pilot stop work or start a weapon buy (inviteStopWork,
// inviteWeapon), so a declined invite costs the bot nothing. Accept: go on to the accept. Wait: nothing sent, the invite
// stays and the next think asks again. Skip: declined here. Alliance accepts are not checked: both sides already have
// parties and the server only updates rows.
auto joinGuardStep(Bot& bot, PacketSystem& packets) -> JoinGuard
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->InvitePending.entity.UniqueNo == 0 || PChar->InvitePending.kind != PartyKind::Party)
    {
        joinHolds().erase(bot.charId);
        return JoinGuard::Accept;
    }
    const auto fromId = PChar->InvitePending.entity.UniqueNo;
    CCharEntity* PFrom = nullptr;
    if (auto* inviter = missionBot(fromId); inviter != nullptr)
    {
        PFrom = inviter->entity();
    }
    if (PFrom == nullptr)
    {
        PFrom = zoneutils::GetChar(fromId);
    }
    const auto now      = timer::now();
    auto&      holds    = joinHolds();
    const auto found    = holds.find(bot.charId);
    const bool have     = found != holds.end() && found->second.since != timer::time_point{};
    const bool seenHere = found != holds.end() && found->second.from == fromId && found->second.seenHere;
    const auto since    = have ? std::chrono::duration_cast<std::chrono::milliseconds>(now - found->second.seen).count() : 0;
    auto&      hold     = holds[bot.charId];
    if (joinHoldRestart(have, have && hold.from == fromId, since, joinHoldStaleMs(static_cast<std::int64_t>(awayThinkEvery()) * 400)))
    {
        hold = JoinHold{ fromId, now, now, false, seenHere };
    }
    hold.seen = now;
    // S415 R14: an inviter that is not on this map is held (kJoinWaitMs, then accepted) when it has a party row or was
    // here for this invite: it may be changing maps. One with no row never seen here is a genuine cross-map invite.
    if (PFrom != nullptr)
    {
        hold.seenHere = true;
    }
    const bool away   = PFrom == nullptr && !hold.inviterHeld && (hold.seenHere || partyRow(fromId));
    const auto waited = std::chrono::duration_cast<std::chrono::milliseconds>(now - hold.since).count();
    const auto check  = joinGuard(joinSide(PChar), PFrom != nullptr, joinSide(PFrom), waited, hold.inviterHeld, away);
    // S415 R36: check first. The accept after the Away wait makes the inviter's map run new CParty(inviter) when its
    // pointer is null; an inviter row alone in its party is such a stale row, and that insert is the duplicate.
    // S415 R36b: a pool-bot inviter only (no SELECT for a real player: its trust party has one row and is live).
    const bool fromBot = isPoolChar(fromId);
    if (false && check.step == JoinGuard::Accept && check.why == JoinWhy::Away && inviterRowAlone(fromBot ? partyRowCount(fromId) : 0, fromBot)) // R36 final audit: OFF - a live bot party of one also has one row (the server keeps a leader-only party); declining refused real joins
    {
        holds.erase(bot.charId);
        if (throttle(bot, 0xE2106u, fromId, std::chrono::minutes(1), now))
        {
            ShowInfoFmt("bots: {} declines {}'s invite: the inviter's party row has no party (stale row on its map; accept would insert it twice)",
                        bot.name, fromId);
        }
        declineInvite(bot, packets);
        return JoinGuard::Skip;
    }
    if (check.step == JoinGuard::Accept)
    {
        if (check.why == JoinWhy::Away && throttle(bot, 0xE2105u, fromId, std::chrono::minutes(1), now))
        {
            ShowInfoFmt("bots: {} accepts {}'s invite after the wait ({})", bot.name, fromId, joinGuardText(check));
        }
        // S415 R14: the record stays while this invite is pending (seenHere); the clock starts over for a later hold
        // (a weapon or bazaar wait between the guard and the accept). think drops it when the invite is gone.
        hold.since       = timer::time_point{};
        hold.inviterHeld = false;
        return JoinGuard::Accept;
    }
    const std::string from = PFrom != nullptr ? std::string(PFrom->getName()) : std::to_string(fromId);
    const std::string who  = check.inviterSide ? from : bot.name;
    const std::string with = check.inviterSide ? bot.name : from;
    if (check.step == JoinGuard::Wait)
    {
        if (check.inviterSide)
        {
            hold.inviterHeld = true;
        }
        if (throttle(bot, 0xE2103u, fromId, std::chrono::minutes(1), now))
        {
            ShowInfoFmt("bots: {} {}, join held ({}; {} accepting {}'s invite)", who, joinGuardLead(check), joinGuardText(check), bot.name, from);
        }
        return JoinGuard::Wait;
    }
    holds.erase(bot.charId);
    if (throttle(bot, 0xE2104u, fromId, std::chrono::minutes(1), now))
    {
        ShowInfoFmt("bots: {} {}, join skipped ({}{}; {} {})", who, joinGuardLead(check), joinGuardText(check), waited >= kJoinWaitMs ? ", held 10 s" : "",
                    check.inviterSide ? "invite to" : "invite from", with);
    }
    declineInvite(bot, packets);
    return JoinGuard::Skip;
}

// S415 R36 (bug fix, no switch): a real player's party accept (0x074, OnIncomingPacket) of a pool bot's invite. Check
// first (bot_join_guard.h playerAcceptHeld): a bot inviter on this map with a party row and no party pointer would be
// inserted again by new CParty(inviter). True: the accept is held (not processed); the player's pending invite is
// cleared with the server's own "cannot be processed" message, and the bot invites again later.
// Outside the anonymous namespace: bot_module.cpp calls it (bots.h).
} // namespace

auto holdPlayerAccept(CCharEntity* PPlayer) -> bool
{
    if (PPlayer == nullptr || isPoolChar(PPlayer->id) || PPlayer->InvitePending.entity.UniqueNo == 0 || PPlayer->InvitePending.kind != PartyKind::Party ||
        PPlayer->PParty != nullptr)
    {
        return false;
    }
    const auto fromId = PPlayer->InvitePending.entity.UniqueNo;
    if (!isPoolChar(fromId))
    {
        return false;
    }
    CCharEntity* PFrom = nullptr;
    if (auto* inviter = missionBot(fromId); inviter != nullptr)
    {
        PFrom = inviter->entity();
    }
    if (PFrom == nullptr || PFrom->PParty != nullptr)
    {
        return false;
    }
    const auto side = joinSide(PFrom);
    if (!playerAcceptHeld(side))
    {
        return false;
    }
    ShowInfoFmt("bots: {}'s accept of {}'s invite held: {} ({}; the accept would insert {}'s party row twice)", PPlayer->getName(), PFrom->getName(),
                PFrom->getName(), side.row && side.gap ? "party row, between zones" : "party row with no party", PFrom->getName());
    PPlayer->pushPacket<GP_SERV_COMMAND_MESSAGE>(PPlayer, 0, 0, MsgStd::CannotBeProcessed);
    PPlayer->InvitePending.clean();
    return true;
}

namespace
{

// Sends the accept. The join guard (joinGuardStep) already ran this tick, before any work was stopped.
void acceptInvite(Bot& bot, PacketSystem& packets)
{
    // They joined. A later leave (band, leader away) can be asked again.
    // Fishing stops here, after the decline paths. A bot invite that is turned down
    // (a solo beastmaster, a citizen, a weapon buy that does not start) leaves the trip up.
    noteInviteAccepted(bot.name);
    if (bot.fishing)
    {
        // Logged once the invite is taken. A decline before this call leaves the line in the water.
        if (interactionsOn())
        {
            if (auto* PChar = bot.entity(); PChar != nullptr)
            {
                if (auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
                    PFrom != nullptr && !isPoolChar(PFrom->id) &&
                    throttle(bot, 0xE2001u, PFrom->id, std::chrono::minutes(1), timer::now()))
                {
                    ShowInfoFmt("bots: {} ends fishing with {}", bot.name, PFrom->getName());
                    noteInteraction("invite");
                }
            }
        }
        stopFishing(bot, packets, timer::now(), "party invite");
    }
    if (auto* PChar = bot.entity(); PChar != nullptr && PChar->loc.zone != nullptr)
    {
        bot.joinedFrom = PChar->getZone();
    }
    auto packet                                         = makePacket<GP_CLI_COMMAND_GROUP_SOLICIT_RES>();
    packet->as<GP_CLI_COMMAND_GROUP_SOLICIT_RES>()->Res = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_SOLICIT_RES_RES::Accept);
    send(bot, packets, *packet);
}

// Ends a cutscene with its default choice, as a client skipping through it would.
void finishEvent(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint32 option = 0)
{
    if (PChar == nullptr || PChar->currentEvent == nullptr)
    {
        return;
    }
    const auto* PTarget = PChar->currentEvent->targetEntity;

    auto  packet   = makePacket<GP_CLI_COMMAND_EVENTEND>();
    auto* end      = packet->as<GP_CLI_COMMAND_EVENTEND>();
    end->UniqueNo  = PTarget ? PTarget->id : PChar->id;
    end->ActIndex  = PTarget ? PTarget->targid : PChar->targid;
    end->EndPara   = option; // 0 skips. A ferry ticket and a dungeon exit pass the option the script reads.
                             // Dynamis Trail Markings: option 0 enters. Cutscene 100, no Dynamis status, ejects.
    end->Mode      = static_cast<uint16_t>(GP_CLI_COMMAND_EVENTEND_MODE::End);
    end->EventNum  = static_cast<uint16_t>(PChar->getZone());
    end->EventPara = static_cast<uint16_t>(PChar->currentEvent->eventId);
    send(bot, packets, *packet);
}

// 0x06E. Party invites and alliance invites are the same packet; Kind is the only difference.
void solicit(Bot& bot, PacketSystem& packets, const uint32 charId, const uint16 targId, const PartyKind kind)
{
    auto  packet      = makePacket<GP_CLI_COMMAND_GROUP_SOLICIT_REQ>();
    auto* request     = packet->as<GP_CLI_COMMAND_GROUP_SOLICIT_REQ>();
    request->UniqueNo = charId;
    request->ActIndex = targId;
    request->Kind     = kind;
    send(bot, packets, *packet);
}

// S415 R25: when each bot last zoned in (notePartyGap, the zone-in), for the inviter's hold (bot_join_guard.h).
auto inviterZoneIns() -> std::unordered_map<uint32, timer::time_point>&
{
    static std::unordered_map<uint32, timer::time_point> rows;
    return rows;
}

// S415 R25 (bug fix, no switch): a leader zoning or within kInviterSettleMs of a zone-in sends no party invite (its
// accounts_parties row is being re-saved; an accept then re-inserts it). Logged once per hold, with the queue.
// S415 R40 (bug fix, no switch): nor while its party gap is open, its route's current hop is a zone line within
// kInviteLineNear, or it snapped a stand to a zone line within kInviteSnapMs (the invite went out just before the
// zone-out and was accepted during the hand-off: Voth '445', 41.5.22). The line hold is bounded (bot_join_guard.h
// inviterLineHold): moved away, or kInviteLineHoldMaxMs on the same line.
auto invitesHeldByZoning(const Bot& bot, const CCharEntity* PChar) -> bool
{
    static std::unordered_map<uint32, InviterHold> said;
    static std::unordered_map<uint32, LineHoldClock> clocks;
    const auto& rows  = inviterZoneIns();
    const auto  it    = rows.find(bot.charId);
    const auto  since = it == rows.end() ? std::int64_t{ -1 }
                                         : static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(timer::now() - it->second).count());
    InviterLine at;
    at.zoning = inviterHolds(charZoning(PChar), since) || partyGapOpen(bot.charId);
    if (!at.zoning)
    {
        const auto near = routeLineNear(PChar);
        at.lineFlat     = near.lineFlat;
        at.line         = near.line;
        at.sinceSnapMs  = near.sinceSnapMs;
        at.snapLine     = near.snapLine;
    }
    const auto nowMs = static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(timer::now().time_since_epoch()).count());
    const auto hold  = inviterLineHold(at, clocks[bot.charId], nowMs);
    if (hold == InviterHold::Send)
    {
        clocks.erase(bot.charId);
        said.erase(bot.charId);
        return false;
    }
    if (const auto prev = said.find(bot.charId); prev == said.end() || prev->second != hold)
    {
        said[bot.charId] = hold;
        const auto next  = bot.invites.empty() ? std::string() : fmt::format(", next {}", bot.invites.front());
        switch (hold)
        {
            case InviterHold::Zoning:
                ShowInfoFmt("bots: {} holds invites: just zoned ({} queued{})", bot.name, bot.invites.size(), next);
                break;
            case InviterHold::Line:
                ShowInfoFmt("bots: {} holds invites: at a zone line (line {}, flat {:.1f}; {} queued{})", bot.name, at.line, at.lineFlat, bot.invites.size(), next);
                break;
            case InviterHold::Snap:
                ShowInfoFmt("bots: {} holds invites: snapped to a zone line (line {}, {} ms ago; {} queued{})", bot.name, at.snapLine, at.sinceSnapMs,
                            bot.invites.size(), next);
                break;
            case InviterHold::Bound:
                ShowInfoFmt("bots: {} holds invites: at a zone line too long ({} s), sending ({} queued{})", bot.name, kInviteLineHoldMaxMs / 1000,
                            bot.invites.size(), next);
                break;
            case InviterHold::Send:
                break;
        }
    }
    return !inviterHoldSends(hold);
}

// Answers a join request (the newer /prcmd system) with a normal invite.
// S415 R26: true when the invite went out. A caller that kicks a bot or marks something for this invite checks
// invitesHeldByZoning first (and keeps the request for a later tick), so the hold here is only a safety net.
auto invite(Bot& bot, PacketSystem& packets, const uint32 charId, const uint16 targId) -> bool
{
    auto* PChar = bot.entity();
    // A zone-loop drop clears PParty and leaves the leader's row. The next recruit creates a party
    // and that insert is the duplicate. Alliance invites do not come through here.
    // S415 R25: nor within 3 s of a zone-in (the queue above holds its invite; a join request is kept, heldJoins).
    if (PChar == nullptr || groupedWith(PChar, charId) || charZoning(PChar) || charId == 0 || invitesHeldByZoning(bot, PChar))
    {
        return false;
    }
    if (PChar->PParty == nullptr)
    {
        releaseStaleParty(PChar);
    }
    if (PChar->PParty == nullptr && partyRow(PChar->id))
    {
        return false;
    }
    if (auto* PTarget = zoneutils::GetChar(charId); PTarget != nullptr && charZoning(PTarget))
    {
        return false;
    }
    solicit(bot, packets, charId, targId, PartyKind::Party);
    // A bot who does not accept is not asked again. Recorded when the invite goes out.
    // A cohort mate waits 1 minute; anyone else waits 10. The side is read here, while the bot list is set.
    if (auto* PTarget = zoneutils::GetChar(charId); PTarget != nullptr && isPoolChar(PTarget->id))
    {
        uint8 side = 0;
        if (const auto* who = missionBot(PTarget->id))
        {
            side = botCohort(*who);
        }
        noteInviteAsked(PTarget->getName(), timer::now(), side);
    }
    return true;
}

// Only the party leader may take the party out of an alliance (0x06f_group_leave.cpp).
void sendAllianceLeave(Bot& bot, PacketSystem& packets)
{
    auto packet                                    = makePacket<GP_CLI_COMMAND_GROUP_LEAVE>();
    packet->as<GP_CLI_COMMAND_GROUP_LEAVE>()->Kind = PartyKind::Alliance;
    send(bot, packets, *packet);
}

// A leader breaking up takes the whole party with it; leaving passes the lead on.
// A party that is in an alliance leaves the alliance first, or the breakup is refused.
// S415 R18 PARTY_LOCAL_FIRST: apart rows of a leader (break-up) or of a member (leave) end (startHeadOut, below).
void endApartRows(uint32 leaderId, uint32 memberId);

void leaveOrBreakUp(Bot& bot, PacketSystem& packets, const bool breakUp)
{
    auto* PChar = bot.entity();
    // S415 R17: the invite origins this membership wrote end with it (a leader leaving or breaking up ends its own
    // rows too). Kept either way: only written with PARTY_LOCAL_FIRST on.
    partylocal::forgetOriginsOfMember(PChar->id);
    if (PChar->PParty->GetLeader() == PChar)
    {
        partylocal::forgetOriginsOfLeader(PChar->id);
    }
    // S415 R18 PARTY_LOCAL_FIRST: a member leaving ends its apart rows; a break-up ends the leader's. A leader that only
    // leaves keeps them: the lead passes on and the new leader carries them (startHeadOut).
    endApartRows(breakUp && PChar->PParty->GetLeader() == PChar ? PChar->id : 0, PChar->id);
    if (breakUp && PChar->PParty->GetLeader() == PChar)
    {
        // Not gated on ALLIANCE on purpose: if the key is turned off while a party is still allied,
        // 0x070 alone is refused and the party could never break up (JOB_AL_NOTES.md). A party that
        // was never in an alliance is unchanged.
        if (PChar->PParty->m_PAlliance != nullptr)
        {
            sendAllianceLeave(bot, packets);
        }
        noteEvent(bot, "broke up the party");
        auto packet                                      = makePacket<GP_CLI_COMMAND_GROUP_BREAKUP>();
        packet->as<GP_CLI_COMMAND_GROUP_BREAKUP>()->Kind = PartyKind::Party;
        send(bot, packets, *packet);
    }
    else
    {
        noteEvent(bot, "left the party");
        auto packet                                    = makePacket<GP_CLI_COMMAND_GROUP_LEAVE>();
        packet->as<GP_CLI_COMMAND_GROUP_LEAVE>()->Kind = PartyKind::Party;
        send(bot, packets, *packet);
    }
}

// The /sea "seeking party" flag. With ACTIVITIES, on while the bot is looking for a party.
// Otherwise on while it has no party and a real player is in its zone.
void setSeeking(Bot& bot, PacketSystem& packets, const bool seeking)
{
    auto  packet      = makePacket<GP_CLI_COMMAND_CONFIG>();
    auto* config      = packet->as<GP_CLI_COMMAND_CONFIG>();
    config->InviteFlg = 1;
    config->SetFlg    = static_cast<uint8_t>(seeking ? GP_CLI_COMMAND_CONFIG_SETFLG::On : GP_CLI_COMMAND_CONFIG_SETFLG::Off);
    send(bot, packets, *packet);
    bot.seeking = seeking;
}

// One line for the stand that ends a sit whose rest line was logged. Cleared with the flag in setResting.
void noteStand(Bot& bot, const CCharEntity* PChar, const std::string_view why)
{
    if (bot.restNoted && PChar != nullptr && !why.empty())
    {
        ShowInfoFmt("bots: {} stands ({})", PChar->getName(), why);
    }
}

void setResting(Bot& bot, PacketSystem& packets, const bool resting)
{
    // Standing ends this sit, including a stand from a fight or a zone that never reached rest().
    // A stand the server does itself (damage, talk, the sit packet) is cleared wherever the bot is found not resting.
    if (!resting)
    {
        bot.restNoted = false;
        bot.fightRest = false;
    }

    // /heal is refused while engaged. Standing back up is still sent.
    if (resting)
    {
        auto* PChar = bot.entity();
        if (PChar != nullptr && PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr))
        {
            return;
        }
    }

    // The server checks the animation, but bots decide by the Healing effect, and the two can disagree (the effect
    // outlives the sit animation). "Off" while not in the Healing animation is refused, every tick, so the bot stays
    // stuck resting: drop the effect the way the server's own "Off" does. "On" while already healing is refused too.
    if (auto* PChar = bot.entity(); PChar != nullptr && PChar->StatusEffectContainer != nullptr)
    {
        const bool animHealing = PChar->animation == xi::Animation::Healing;
        if (!resting && !animHealing)
        {
            PChar->StatusEffectContainer->DelStatusEffectSilent(xi::StatusEffect::Healing);
            return;
        }
        if (resting && animHealing)
        {
            return;
        }
    }

    auto packet                                = makePacket<GP_CLI_COMMAND_CAMP>();
    packet->as<GP_CLI_COMMAND_CAMP>()->Mode    = static_cast<uint32_t>(resting ? GP_CLI_COMMAND_CAMP_MODE::On : GP_CLI_COMMAND_CAMP_MODE::Off);
    send(bot, packets, *packet);
}

auto hasRealPlayer(const CParty* PParty, const std::set<uint32>& botIds) -> bool
{
    return std::ranges::any_of(PParty->members,
                               [&](const CBattleEntity* PMember)
                               {
                                   return PMember->objtype == TYPE_PC && !botIds.contains(PMember->id);
                               });
}

// The loaded leader, or the name stored for the party when that character is on another map.
auto partyLeaderName(CParty* PParty) -> std::string;

auto leaderOf(CCharEntity* PChar) -> CCharEntity*
{
    if (PChar->PParty == nullptr)
    {
        return nullptr;
    }

    auto* PLeader = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    return PLeader == PChar ? nullptr : PLeader;
}

// The party member a bot was told to follow or assist, or the leader. A member zoning drops off the list for a moment, so
// the choice is only forgotten once the bot is out of the party.
auto partner(CCharEntity* PChar, uint32& id, CCharEntity* PLeader) -> CCharEntity*
{
    if (PChar->PParty == nullptr)
    {
        id = 0;
    }
    if (id == 0)
    {
        return PLeader;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember->id == id)
        {
            return dynamic_cast<CCharEntity*>(PMember);
        }
    }
    return PLeader;
}

auto inParty(const CCharEntity* PChar, const CBattleEntity* PEntity) -> bool
{
    if (PChar == nullptr || PEntity == nullptr)
    {
        return false;
    }
    if (PEntity == PChar)
    {
        return true;
    }
    // The same set withTrusts builds, without a vector per mob on the combat walk.
    if (PEntity->objtype == TYPE_TRUST && PEntity->PMaster == PChar)
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    if (PEntity->PParty == PChar->PParty)
    {
        return true;
    }
    return PEntity->objtype == TYPE_TRUST && PEntity->PMaster != nullptr && PEntity->PMaster->PParty == PChar->PParty;
}

// The mob a real party member is already engaged on, in this zone. The first one in the member list.
auto realMemberTarget(const CCharEntity* PChar) -> CBattleEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember == PChar || PMember->objtype != TYPE_PC || isPoolChar(PMember->id) || PMember->PAI == nullptr ||
            PMember->isDead() || PMember->getZone() != PChar->getZone() || !PMember->PAI->IsEngaged())
        {
            continue;
        }
        auto* PMob = PMember->GetBattleTarget();
        if (PMob != nullptr && PMob->objtype == TYPE_MOB && PMob->PAI != nullptr && !PMob->isDead() && PMob->getZone() == PChar->getZone())
        {
            return PMob;
        }
    }
    return nullptr;
}

// This mob is the party's fight: it is already swinging at someone in the party, or a real member is engaged on it.
auto partyFight(const CCharEntity* PChar, const CBattleEntity* PTarget) -> bool
{
    if (PTarget == nullptr)
    {
        return false;
    }
    if (inParty(PChar, PTarget->GetBattleTarget()))
    {
        return true;
    }
    const auto* PReal = realMemberTarget(PChar);
    return PReal != nullptr && PReal == PTarget;
}

// The leader's target, or else the nearest mob attacking anyone in the party.
// A solo who is idle and not under attack has already returned. Everyone else still scans:
// a mob on a party member is not this bot's own hate list.
auto combatTarget(Bot& bot, CCharEntity* PChar, CCharEntity* PLeader) -> CBattleEntity*
{
    // Sky or Sea: no focus orders and no following a bot leader's pick, so a bot never starts a fight there.
    // The aggro scan at the end still runs: a mob already attacking this party is fought back
    // (reviewer change, laptop: otherwise an aggroing Sky mob kills bots that stand still).
    // Absolute Virtue and Jailer of Love are left out of that scan.
    const bool eventFight = eventClaims(PChar);

    // Asked to leave this one alone.
    const auto valid = [&](CBattleEntity* PMob)
    {
        return PMob != nullptr && PMob->objtype == TYPE_MOB && !PMob->isDead() && PMob->getZone() == PChar->getZone() && PMob->id != bot.holdTarget;
    };

    // Asked to attack this one; a monster's target index is the low 12 bits of its id.
    if (eventFight)
    {
        bot.focusTarget = 0;
    }
    // A real member's engage is the fight, whoever is leading. A hunt focus must not beat it.
    if (!eventFight)
    {
        // An attack order on another mob (focusTarget) stays: the player asked for it. A Harem hunt's
        // focus is cleared before this when a player is in the party.
        if (auto* PReal = realMemberTarget(PChar); PReal != nullptr && valid(PReal) && (bot.focusTarget == 0 || bot.focusTarget == PReal->id))
        {
            return PReal;
        }
    }
    if (bot.focusTarget != 0)
    {
        auto* PFocus = dynamic_cast<CBattleEntity*>(PChar->GetEntity(static_cast<uint16>(bot.focusTarget & 0xFFF), TYPE_MOB));
        if (PFocus != nullptr && PFocus->id == bot.focusTarget && valid(PFocus))
        {
            // A player claimed it first, or is standing on it. The party's own claim is still this fight.
            // Not gated on INTERACTIONS: that switch is emotes, and a claim yield is not optional.
            if (PFocus->objtype == TYPE_MOB)
            {
                auto*       PMob = static_cast<CMobEntity*>(PFocus);
                // Call for Help cleared the claim so anyone may join (mob_entity.cpp SetCallForHelpFlag).
                // Yielding here is what left the caller standing alone.
                if (PMob->GetCallForHelpFlag())
                {
                    return PFocus;
                }
                const auto  owner = PMob->m_OwnerID.isSet() ? PMob->m_OwnerID.UniqueNo : 0;
                const auto  ours  = [&](const uint32 id) -> bool
                {
                    if (id == PChar->id)
                    {
                        return true;
                    }
                    if (PChar->PParty == nullptr)
                    {
                        return false;
                    }
                    const auto inParty = [&](const CParty* PParty)
                    {
                        return PParty != nullptr && std::ranges::any_of(PParty->members,
                                                                         [&](const CBattleEntity* PMember)
                                                                         {
                                                                             return PMember != nullptr && PMember->id == id;
                                                                         });
                    };
                    if (inParty(PChar->PParty))
                    {
                        return true;
                    }
                    // Another party of the same alliance claimed it: still our fight.
                    if (const auto* PAlliance = PChar->PParty->m_PAlliance; PAlliance != nullptr)
                    {
                        return std::ranges::any_of(PAlliance->partyList, [&](const CParty* PParty) { return inParty(PParty); });
                    }
                    return false;
                };
                const bool taken  = owner != 0 && !ours(owner);
                const bool nearby = owner == 0 && leaveForPlayers(PChar, PMob);
                if (taken || nearby)
                {
                    const CCharEntity* PWho = nullptr;
                    if (taken)
                    {
                        if (auto* POwner = zoneutils::GetChar(owner); POwner != nullptr && !isPoolChar(POwner->id))
                        {
                            PWho = POwner;
                        }
                    }
                    else
                    {
                        const float leeway = static_cast<float>(playerLeeway());
                        PWho               = realPlayerAt(PChar->getZone(), PMob->loc.p, leeway);
                    }
                    bot.focusTarget = 0;
                    bot.nextHunt    = {};
                    if (PWho != nullptr)
                    {
                        ShowInfoFmt("bots: {} yields claim with {}", bot.name, PWho->getName());
                        noteInteraction("claim");
                    }
                }
                else
                {
                    return PFocus;
                }
            }
            else
            {
                return PFocus;
            }
        }
        bot.focusTarget = 0;
    }

    // S415 R23 (PARTY_LOCAL_FIRST, at a camp): the leader's target is followed when it is on the party. One the puller
    // is bringing in (beingPulled), or the leading puller's target out on a pull that is not on the party yet, is
    // left alone: members hold the camp. Any other leader target comes after a monster on a party member here, so
    // the members at camp assist on what is hitting the camp instead of leaving one member to tank it alone.
    // S415 R24: the camp is the party's Pull (campRuleFor), not campSpot: campSpot is nullopt while a leading puller is
    // more than 20 y out on its pull, which let members chase its opener. A bot with an assist order (bot.assistId,
    // PLeader is then that member) keeps the old order: no camp rule.
    CBattleEntity* PLeadTarget = nullptr;
    if (!eventFight && PLeader != nullptr && PLeader->PAI != nullptr && PLeader->PAI->IsEngaged() && valid(PLeader->GetBattleTarget()))
    {
        auto*      PTarget  = PLeader->GetBattleTarget();
        const bool campRule = partyLocalFirstOn() && PChar->PParty != nullptr && campRuleFor(PChar, bot.assistId != 0);
        if (!campRule)
        {
            return PTarget;
        }
        if (!beingPulled(PChar, PTarget))
        {
            if (inParty(PChar, PTarget->GetBattleTarget()))
            {
                return PTarget;
            }
            if (!(PLeader->id == pullerOf(PChar) && pullerOut(PChar)))
            {
                PLeadTarget = PTarget;
            }
        }
    }

    // A monster that aggros engages before anyone is on its hate list, so look for whatever is attacking the party.
    // A sleeping link waits until nothing awake is left.
    if (PChar->loc.zone == nullptr)
    {
        return PLeadTarget;
    }
    CBattleEntity* PNearest = nullptr;
    const float    threat2  = kThreatRange * kThreatRange;
    const bool     seaHere  = seaOn() && seaZone(PChar->getZone());
    snapshotHot(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            // Animation can leave Attack while the mob is performing an action; its battle target is the stable
            // indication that it is still fighting someone in the party.
            if (PMob == nullptr)
            {
                return;
            }
            const float away2 = distanceSquared(PChar->loc.p, PMob->loc.p);
            if (away2 >= threat2 || !valid(PMob) || !inParty(PChar, PMob->GetBattleTarget()) || beingPulled(PChar, PMob) ||
                (seaHere && virtueMob(PMob))) // SEA only (reviewer change, laptop)
            {
                return;
            }
            const bool better = PNearest == nullptr || (asleep(PNearest) && !asleep(PMob)) ||
                                (asleep(PNearest) == asleep(PMob) && away2 < distanceSquared(PChar->loc.p, PNearest->loc.p));
            if (better)
            {
                PNearest = PMob;
            }
        });
    if (PNearest != nullptr && PLeadTarget != nullptr && PNearest != PLeadTarget)
    {
        // S415 R23: once per bot and monster.
        static std::unordered_map<uint32, uint32> assistSaid;
        if (auto& said = assistSaid[PChar->id]; said != PNearest->id)
        {
            said              = PNearest->id;
            const auto* POn   = PNearest->GetBattleTarget();
            // R24: the leader's target, not an assist order (the camp rule is off with one).
            ShowInfoFmt("bots: {} defends camp: {} on {} first, before leader {}'s target {}", PChar->getName(), PNearest->getName(),
                        POn != nullptr ? memberName(POn) : std::string("?"), PLeader->getName(), PLeadTarget->getName());
        }
    }
    return PNearest != nullptr ? PNearest : PLeadTarget;
}

auto navMeshOf(const CCharEntity* PChar) -> NavMesh*
{
    return PChar->loc.zone != nullptr ? PChar->loc.zone->navMesh() : nullptr;
}

// FollowPath copies each waypoint's y onto the character. A bad poly height is repaired
// before the next zone save can write it.
void stepCurrentPath(CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return;
    }
    {
        tickprof::Span span(tickprof::Part::Path);
        PChar->PAI->PathFind->FollowPath(tick);
    }
    repairPosition(PChar, "path");
}

enum class PathTry : uint8
{
    Found,
    Miss,
    Deferred, // budget spent; the current path was not cleared
};

// A long walk goes through one waypoint of the bot's own first: beside the halfway point, 4-12 yalms to the
// left or right of the straight line, fixed per bot and snapped to the navmesh. Bots heading the same way
// used to share the exact shortest path and walk it single file. Two helpers on one call mostly take opposite sides.
struct Via
{
    position_t goal{};
    position_t at{};
    bool       done{};
};
std::unordered_map<uint32, Via> gVia;
constexpr float kViaFrom = 50.0f;

auto viaFor(CCharEntity* PChar, const position_t& goal) -> std::optional<position_t>
{
    const auto here = PChar->loc.p;
    const auto far  = distance(here, goal);
    if (far < kViaFrom)
    {
        gVia.erase(PChar->id);
        return std::nullopt;
    }
    auto& via = gVia[PChar->id];
    if (via.goal.x != goal.x || via.goal.z != goal.z)
    {
        if (distance(via.goal, goal) > 8.0f || (via.at.x == 0.0f && via.at.z == 0.0f))
        {
            via       = Via{};
            via.goal  = goal;
            auto* mesh = navMeshOf(PChar);
            const float dx = goal.x - here.x;
            const float dz = goal.z - here.z;
            const float len = std::sqrt(dx * dx + dz * dz);
            if (mesh == nullptr || len < 1.0f)
            {
                via.done = true;
                return std::nullopt;
            }
            const uint32 hash = PChar->id * 2654435761u;
            const float  side = (hash & 1u) != 0 ? 1.0f : -1.0f;
            const float  size = std::min(4.0f + static_cast<float>((hash >> 1) % 9), far * 0.15f);
            position_t   mid  = here;
            mid.x = here.x + dx * 0.5f + (dz / len) * side * size;
            mid.z = here.z + dz * 0.5f - (dx / len) * side * size;
            mid.y = (here.y + goal.y) * 0.5f;
            const auto near = navClosest(mesh, mid);
            if (near.later)
            {
                gVia.erase(PChar->id); // the mesh query waits; plan the via on a later call
                return std::nullopt;
            }
            if (!near.point || !charsPosOk(*near.point) || distance(*near.point, mid) > 6.0f)
            {
                via.done = true;
                return std::nullopt;
            }
            via.at = *near.point;
        }
        via.goal = goal;
    }
    if (via.done)
    {
        return std::nullopt;
    }
    if (distance(here, via.at) < 4.0f)
    {
        via.done = true;
        return std::nullopt;
    }
    return via.at;
}

// The walk's current destination is this bot's own via point for the goal, not a stale path.
auto viaHeading(const uint32 charId, const position_t& destination) -> bool
{
    const auto it = gVia.find(charId);
    return it != gVia.end() && !it->second.done && distance(it->second.at, destination) < 3.0f;
}

// A path to pos, or else to the nearest point on the navmesh to it: a spot worked out from angles can be inside a wall.
// Deferred does not call PathTo: that would clear the path the bot is already walking.
auto pathNear(CCharEntity* PChar, const position_t& pos, const float within) -> PathTry
{
    auto&      path  = *PChar->PAI->PathFind;
    const auto start = [&](const position_t& to) -> PathTry
    {
        if (!pathbudget::allow())
        {
            return PathTry::Deferred;
        }
        pathbudget::Charge charge;
        tickprof::Span     span(tickprof::Part::Path);
        const bool         found = within > 0.0f ? path.PathAround(to, within, PATHFLAG_RUN) : path.PathTo(to, PATHFLAG_RUN);
        return found ? PathTry::Found : PathTry::Miss;
    };
    if (const auto via = viaFor(PChar, pos))
    {
        const auto tried = start(*via);
        if (tried != PathTry::Miss)
        {
            return tried;
        }
        gVia[PChar->id].done = true;
    }
    if (const auto tried = start(pos); tried != PathTry::Miss)
    {
        return tried;
    }
    auto* mesh = navMeshOf(PChar);
    if (mesh == nullptr)
    {
        return PathTry::Miss;
    }
    const auto near = navClosest(mesh, pos);
    if (near.later)
    {
        return PathTry::Deferred;
    }
    if (near.point && !charsPosOk(*near.point))
    {
        noteSavePosition(PChar->getName(), PChar->id, *near.point, static_cast<uint16>(PChar->getZone()), "navmesh");
        return PathTry::Miss;
    }
    if (near.point && distance(*near.point, pos) > 0.5f)
    {
        return start(*near.point);
    }
    return PathTry::Miss;
}

// No path found: a bot on the navmesh steps along its surface, which stops at walls and ledges; one off it (in a wall,
// up a cliff) goes back onto it. Only a zone without a navmesh is walked in a straight line.
void stepSafely(CCharEntity* PChar, const position_t& pos)
{
    auto&       path = *PChar->PAI->PathFind;
    auto* mesh = navMeshOf(PChar);
    if (mesh != nullptr)
    {
        if (!pathbudget::allow())
        {
            stepStraightIfClose(PChar, pos);
            return;
        }
        position_t reached{};
        bool       moved = false;
        {
            pathbudget::Charge charge;
            moved = mesh->moveAlongSurface(PChar->loc.p, pos, reached);
        }
        // moveAlongSurface then getPolyHeight. A zero-length off-mesh link makes that height NaN,
        // and a bad poly can come back huge or just past the chars.pos_y column. StepTo would write
        // it onto loc.p, and the next zone save fails.
        if (moved)
        {
            if (!charsPosOk(reached))
            {
                noteSavePosition(PChar->getName(), PChar->id, reached, static_cast<uint16>(PChar->getZone()), "navmesh");
                return;
            }
            if (distance(reached, PChar->loc.p) > 0.1f)
            {
                path.StepTo(reached, true);
                repairPosition(PChar, "navmesh");
            }
            return;
        }
    }
    if (mesh != nullptr)
    {
        const auto back = navClosest(mesh, PChar->loc.p);
        if (back.later)
        {
            stepStraightIfClose(PChar, pos);
            return;
        }
        if (back.point)
        {
            if (!charsPosOk(*back.point))
            {
                noteSavePosition(PChar->getName(), PChar->id, *back.point, static_cast<uint16>(PChar->getZone()), "unstuck");
                return;
            }
            path.WarpTo(*back.point, 0.0f);
            repairPosition(PChar, "unstuck");
            return;
        }
    }
    if (!charsPosOk(pos))
    {
        noteSavePosition(PChar->getName(), PChar->id, pos, static_cast<uint16>(PChar->getZone()), "navmesh");
        return;
    }
    path.StepTo(pos, true);
    repairPosition(PChar, "navmesh");
}

// Walks to an exact spot, repathing only when the spot has moved on (the target turned or moved).
void moveToSpot(CCharEntity* PChar, const position_t& spot, const timer::time_point tick)
{
    auto& path = *PChar->PAI->PathFind;

    if (distance(PChar->loc.p, spot) > 0.8f)
    {
        if (!path.IsFollowingPath() || distance(path.GetDestination(), spot) > 1.0f)
        {
            const auto tried = pathNear(PChar, spot, 0.0f);
            if (tried == PathTry::Miss)
            {
                stepSafely(PChar, spot);
            }
            else if (tried == PathTry::Deferred && !path.IsFollowingPath())
            {
                stepStraightIfClose(PChar, spot);
            }
        }
    }
    else if (path.IsFollowingPath())
    {
        path.Clear();
    }

    if (path.IsFollowingPath())
    {
        followStep(PChar, tick);
    }
}

// A spread around camp. A deferred search is not the anchor: keep walking the path already in hand.
void stepNearCamp(CCharEntity* PChar, const position_t& camp, const timer::time_point tick)
{
    const auto spread = spotNear(PChar->getZone(), camp, 1.5f, kCampSpread - 1.0f);
    if (spread.later)
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath())
        {
            followStep(PChar, tick);
        }
        return;
    }
    moveToSpot(PChar, spread.point, tick);
}

// A PC in this party that is not a pool character. realNear, partyHoldsPlayer and pilotMoveBlock share it.
auto realInParty(const CParty* PParty) -> bool
{
    if (PParty == nullptr)
    {
        return false;
    }
    for (const auto* PMember : PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            return true;
        }
    }
    return false;
}

// The first such member with a name, or null. realMemberName and partyHasRealPlayer share it; no string is built.
auto namedRealMember(const CParty* PParty) -> const CBattleEntity*
{
    if (PParty == nullptr)
    {
        return nullptr;
    }
    for (const auto* PMember : PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id) && !PMember->getName().empty())
        {
            return PMember;
        }
    }
    return nullptr;
}

// A real player in this party or its alliance. A mission trip yields to them.
auto realNear(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    if (realInParty(PChar->PParty))
    {
        return true;
    }
    if (const auto* PAlliance = PChar->PParty->m_PAlliance)
    {
        for (const auto* PParty : PAlliance->partyList)
        {
            if (realInParty(PParty))
            {
                return true;
            }
        }
    }
    return false;
}

// Zone changes in the last 30 seconds. More than four starts a 60 second hold.
struct ZoneHop
{
    xi::ZoneId        zone{};
    timer::time_point when{};
    const char*       source{}; // the travel() caller, a string literal
};

struct ZoneGuard
{
    std::vector<ZoneHop> hops;
    timer::time_point    holdUntil{};
    bool                 logged{};
};

std::map<uint32, ZoneGuard> zoneGuards;

// The 30-minute drop. travel() refuses every caller until this passes, including balance and a
// starter move, which run before the bot is in gOnline. A first loop does not set it. A second
// loop within 30 minutes does, and only when no real player is in the party or alliance.
// Keystone, Yamato, and Famiglia never set it.
std::map<uint32, timer::time_point> zoneTravelHold;

// Two loops within 10 minutes while this bot is with a real player and still following.
// "follow" still zones with the leader. Every other caller waits. The party is not dropped.
std::map<uint32, timer::time_point> zoneFollowOnly;

struct LoopMark
{
    timer::time_point at{};
    bool              followed{}; // that loop was while following, with a real player in the party
};

std::map<uint32, LoopMark> zoneLoopMarks;
std::map<std::string, int> zoneLoopPairs;

void holdZoneTravel(const uint32 id, const timer::time_point until)
{
    zoneTravelHold[id] = until;
}

void releaseZoneTravel(const uint32 id)
{
    zoneTravelHold.erase(id);
}

auto zoneTravelHeld(const uint32 id) -> bool
{
    const auto it = zoneTravelHold.find(id);
    if (it == zoneTravelHold.end())
    {
        return false;
    }
    if (timer::now() < it->second)
    {
        return true;
    }
    zoneTravelHold.erase(it);
    return false;
}

void holdZoneFollow(const uint32 id, const timer::time_point until)
{
    zoneFollowOnly[id] = until;
}

auto zoneFollowHeld(const uint32 id) -> bool
{
    const auto it = zoneFollowOnly.find(id);
    if (it == zoneFollowOnly.end())
    {
        return false;
    }
    if (timer::now() < it->second)
    {
        return true;
    }
    zoneFollowOnly.erase(it);
    return false;
}

// travel() and walkZoneHeld share these two holds. A "follow" source still crosses the follow hold.
enum class ZoneMoveHold : uint8
{
    Clear,
    Travel,
    Follow,
};

auto zoneMoveHold(const CCharEntity* PChar, const char* source) -> ZoneMoveHold
{
    if (zoneTravelHeld(PChar->id))
    {
        return ZoneMoveHold::Travel;
    }
    if (zoneFollowHeld(PChar->id) && (source == nullptr || std::strcmp(source, "follow") != 0))
    {
        return ZoneMoveHold::Follow;
    }
    return ZoneMoveHold::Clear;
}

void noteLoopPair(const std::string& callers)
{
    if (!callers.empty())
    {
        ++zoneLoopPairs[callers];
    }
}

// First call arms the hour. After that, the top 5 caller pairs since the last print.
void noteLoopCensus(const timer::time_point tick)
{
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + std::chrono::hours(1);
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + std::chrono::hours(1);
    std::vector<std::pair<int, std::string>> ranked;
    ranked.reserve(zoneLoopPairs.size());
    for (const auto& [key, count] : zoneLoopPairs)
    {
        ranked.emplace_back(count, key);
    }
    std::ranges::sort(ranked, [](const auto& a, const auto& b) {
        if (a.first != b.first)
        {
            return a.first > b.first;
        }
        return a.second < b.second;
    });
    if (ranked.empty())
    {
        ShowInfoFmt("bots: zone loops: none");
        return;
    }
    std::string line;
    const auto  n = std::min<std::size_t>(ranked.size(), 5);
    for (std::size_t i = 0; i < n; ++i)
    {
        if (!line.empty())
        {
            line += ", ";
        }
        line += fmt::format("({}) {}", ranked[i].second, ranked[i].first);
    }
    ShowInfoFmt("bots: zone loops: {}", line);
    zoneLoopPairs.clear();
}

auto zonePlaceName(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("zone {}", static_cast<uint16>(zone));
}

auto zoneLoopHolding(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    const auto it = zoneGuards.find(PChar->id);
    return it != zoneGuards.end() && it->second.holdUntil != timer::time_point{} && timer::now() < it->second.holdUntil;
}

auto loopBot(CCharEntity* PChar) -> Bot*
{
    if (PChar == nullptr)
    {
        return nullptr;
    }
    Bot* bot = missionBot(PChar->id);
    if (bot == nullptr && gEventBot != nullptr && gEventBot->entity() == PChar)
    {
        bot = gEventBot;
    }
    return bot;
}

// Keystone, Yamato, Famiglia, Vanadiel's Harem. The flags are the exemption the drop already used.
auto loopCohort(const Bot* bot) -> bool
{
    return bot != nullptr && (bot->keyBot || bot->jpBot || bot->windyBot || bot->haremBot);
}

// A real player is in this party or alliance. withPlayer covers the short gap while that player is zoning
// and missing from the member list, so a loop in that gap does not look like a solo bot. No party means
// the flag is left over from the last tick: starter travel runs before think() clears it.
auto withRealPlayer(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    if (realNear(PChar))
    {
        return true;
    }
    const auto* bot = loopBot(PChar);
    return bot != nullptr && bot->withPlayer;
}

// Partied with a real player and still using follow. stay is an order to hold still, so it is not this.
// The party leader counts when follow() would chase the alliance leader. A member counts either way:
// the leader they follow may be a bot, and the real player is in the party.
auto followingRealPlayer(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || !withRealPlayer(PChar))
    {
        return false;
    }
    const auto* bot = loopBot(PChar);
    if (bot != nullptr && bot->stay)
    {
        return false;
    }
    if (PChar->PParty->GetLeader() != PChar)
    {
        return true;
    }
    if (!allianceOn() || PChar->PParty->m_PAlliance == nullptr)
    {
        return false;
    }
    auto* PMain = PChar->PParty->m_PAlliance->getMainParty();
    auto* main  = PMain != nullptr ? dynamic_cast<CCharEntity*>(PMain->GetLeader()) : nullptr;
    return main != nullptr && main != PChar;
}

// Once per logged loop, not on the later refusals of the same hold. zoneLoopBlocked sets the 60 second
// hold as this returns. The party drop waits for a second loop. A real player's party is never dropped.
void noteZoneLoop(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto now       = timer::now();
    const bool following = followingRealPlayer(PChar);
    auto&      mark      = zoneLoopMarks[PChar->id];
    const bool recent30  = mark.at != timer::time_point{} && now - mark.at < std::chrono::minutes(30);
    const bool recent10  = mark.at != timer::time_point{} && mark.followed && following && now - mark.at < std::chrono::minutes(10);
    mark.at              = now;
    mark.followed        = following;

    if (recent10)
    {
        holdZoneFollow(PChar->id, now + std::chrono::minutes(30));
        ShowInfoFmt("bots: {} follows the leader only for 30 minutes", PChar->getName());
        return;
    }

    Bot* bot = loopBot(PChar);
    if (loopCohort(bot) || withRealPlayer(PChar))
    {
        return;
    }
    if (!recent30 || bot == nullptr || bot->zoneLoopDrop)
    {
        return;
    }
    if (bot->zoneAvoidUntil != timer::time_point{} && now < bot->zoneAvoidUntil)
    {
        return;
    }
    bot->zoneLoopDrop = true;
}

// True when this change is the fifth (or more) in 30 seconds, or the hold is still running.
// The bot is not moved. The line is logged once per hold.
auto zoneLoopBlocked(CCharEntity* PChar, const xi::ZoneId dest, const char* source) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() == dest)
    {
        return false;
    }
    const auto now   = timer::now();
    auto&      guard = zoneGuards[PChar->id];
    if (guard.holdUntil != timer::time_point{})
    {
        if (now < guard.holdUntil)
        {
            return true;
        }
        guard.hops.clear();
        guard.holdUntil = {};
        guard.logged    = false;
    }
    const auto window = std::chrono::seconds(30);
    const char* who   = source != nullptr && source[0] != '\0' ? source : "travel";
    std::erase_if(guard.hops, [&](const ZoneHop& hop) { return now - hop.when > window; });
    guard.hops.push_back(ZoneHop{ dest, now, who });
    if (guard.hops.size() <= 4)
    {
        return false;
    }
    if (!guard.logged)
    {
        std::string zones;
        std::string callers;
        // Whole names, not a text search of the joined list: that missed a repeat of the first entry ("A, B, A").
        std::vector<std::string> listed;
        for (const auto& hop : guard.hops)
        {
            auto name = zonePlaceName(hop.zone);
            if (std::ranges::find(listed, name) != listed.end())
            {
                continue;
            }
            if (!zones.empty())
            {
                zones += ", ";
            }
            zones += name;
            listed.push_back(std::move(name));
        }
        std::vector<const char*> seen;
        for (const auto& hop : guard.hops)
        {
            const char* call = hop.source != nullptr ? hop.source : "travel";
            bool        have = false;
            for (const char* one : seen)
            {
                if (std::strcmp(one, call) == 0)
                {
                    have = true;
                    break;
                }
            }
            if (have)
            {
                continue;
            }
            seen.push_back(call);
            if (!callers.empty())
            {
                callers += ", ";
            }
            callers += call;
        }
        std::vector<std::string> ordered;
        ordered.reserve(seen.size());
        for (const char* call : seen)
        {
            ordered.emplace_back(call);
        }
        std::ranges::sort(ordered);
        std::string pair;
        for (const auto& name : ordered)
        {
            if (!pair.empty())
            {
                pair += ", ";
            }
            pair += name;
        }
        noteLoopPair(pair);
        ShowInfoFmt("bots: {} zone loop ({}) {}", PChar->getName(), zones, callers);
        guard.logged = true;
        noteZoneLoop(PChar);
    }
    guard.holdUntil = now + std::chrono::seconds(60);
    return true;
}

// While the path budget is on, a follower keeps the path it has until the leader has moved
// more than a few yalms from the spot last pathed toward, or two seconds have passed.
constexpr float kFollowRepathYalms = 4.0f;
constexpr auto  kFollowRepathEvery = std::chrono::seconds(2);

struct FollowMemo
{
    position_t        at{};
    timer::time_point when{};
    bool              held{};
};

std::map<uint32, FollowMemo> followMemos;

auto followerKeepsPath(CCharEntity* PChar, const position_t& leader, const timer::time_point tick) -> bool
{
    if (!pathbudget::on || PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return false;
    }
    if (!PChar->PAI->PathFind->IsFollowingPath())
    {
        return false;
    }
    // In range the old path is cleared by moveToward. Keeping it walks through the leader.
    if (distance(PChar->loc.p, leader) <= kFollowDistance)
    {
        return false;
    }
    const auto it = followMemos.find(PChar->id);
    if (it == followMemos.end() || !it->second.held)
    {
        return false;
    }
    if (distance(it->second.at, leader, true) > kFollowRepathYalms || tick - it->second.when >= kFollowRepathEvery)
    {
        return false;
    }
    followStep(PChar, tick);
    return true;
}

void noteFollowerPath(const uint32 id, const position_t& leader, const timer::time_point tick)
{
    if (!pathbudget::on)
    {
        return;
    }
    followMemos[id] = FollowMemo{ leader, tick, true };
}

// The leader's saved zone. A different zone is kept for 10 seconds. The same zone, or 0, is kept for 5,
// so a leader still saved here is not read again every tick. Rows nobody has asked about for two minutes
// are dropped on a sweep, not on every call.
auto remoteLeaderZone(const uint32 leaderId, const xi::ZoneId here, const timer::time_point tick) -> xi::ZoneId
{
    struct Row
    {
        xi::ZoneId        zone{};
        timer::time_point at{};
    };
    static std::map<uint32, Row> cache;
    static timer::time_point     swept{};
    constexpr auto               kCache = std::chrono::seconds(10);
    constexpr auto               kSame  = std::chrono::seconds(5);
    constexpr auto               kSweep = std::chrono::seconds(30);
    constexpr auto               kStale = std::chrono::minutes(2);
    if (leaderId == 0)
    {
        return xi::ZoneId::Unknown;
    }
    if (swept == timer::time_point{} || tick >= swept + kSweep)
    {
        swept = tick;
        for (auto it = cache.begin(); it != cache.end();)
        {
            if (it->second.at != timer::time_point{} && tick - it->second.at >= kStale)
            {
                it = cache.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }
    if (const auto it = cache.find(leaderId); it != cache.end() && it->second.at != timer::time_point{})
    {
        const bool sameOrZero = static_cast<uint16>(it->second.zone) == 0 || it->second.zone == here;
        if (tick - it->second.at < (sameOrZero ? kSame : kCache))
        {
            return it->second.zone;
        }
    }
    xi::ZoneId zone = xi::ZoneId::Unknown;
    bool       read = false;
    const auto rset = ([&]
                       {
                           bots::BotDbTimer t;
                           return db::preparedStmt("SELECT pos_zone FROM chars WHERE charid = ? LIMIT 1", leaderId);
                       }());
    if (rset && rset->rowsCount() && rset->next())
    {
        zone = static_cast<xi::ZoneId>(rset->get<uint16>("pos_zone"));
        read = true;
    }
    if (!read)
    {
        if (const auto it = cache.find(leaderId); it != cache.end() && it->second.zone != here && static_cast<uint16>(it->second.zone) != 0)
        {
            return it->second.zone;
        }
        return xi::ZoneId::Unknown;
    }
    cache[leaderId] = Row{ zone, tick };
    return zone;
}

// Sky, Sea, Dynamis, and Wings of the Goddess [S] zones are not a party walk.
auto partyWalkZone(const xi::ZoneId zone) -> bool
{
    return !skyZone(zone) && !seaZone(zone) && !dynamisZone(zone) && !pastZone(zone);
}

// Both ends are ordinary zones, and a zone line joins them. The same zone counts.
// Past, Sky, Sea, Dynamis, and a pair the lines do not join stay an instant move.
auto partyRoutes(const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    if (!partyWalkZone(from) || !partyWalkZone(to))
    {
        return false;
    }
    if (from == to)
    {
        return true;
    }
    return zoneReach(from, to).has_value();
}

// S415 R34c: partyRoutes, and not a pair whose party-type plan just came back over the hop cap (partyWalkOver, 10 min).
// Only for callers whose "no walk" branch travel()s: follow, pfollow, the party meet, a recruit yank to a local camp.
// The never-leave walk after a leader on another map, campWalkPossible and a camp on the other process keep partyRoutes.
auto partyWalkOk(const CCharEntity* PChar, const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    return partyRoutes(from, to) && (PChar == nullptr || !partyWalkOver(PChar->id, from, to));
}

// The instant move replaces a party walk. A mission, hourglass, or bag trip is left in place.
void dropPartyRoute(const uint32 id)
{
    if (routeNamed(id, "pfollow") || routeNamed(id, "camp") || routeNamed(id, "party") || routeNamed(id, "recruit") || routeNamed(id, "starter"))
    {
        endRoute(id);
    }
}

// A pool party: a bot leads, and no real player is in it. The leave-on-unreachable rule is only
// for that party. Following a real player (playerFollowParty) never qualifies.
auto poolParty(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.playerFollowParty != 0 || PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto* PLeader = PChar->PParty->GetLeader();
    if (PLeader == nullptr || !isPoolChar(PLeader->id))
    {
        return false;
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            return false;
        }
    }
    return true;
}

void clearLeaderReach(Bot& bot)
{
    bot.leaderReachAt  = {};
    bot.leaderHopUntil = {};
}

// The existing leader-away leave. A real travel() failure waits kLeaderAway.
// hopWindow means the hop-deny expiry has already passed, so the member leaves now.
// True once this member has left. A real player's party, the party leader, a mission,
// and a fight do not leave. A refusal on purpose never reaches here.
auto leaderUnreachable(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const timer::time_point tick, const bool hopWindow) -> bool
{
    if (packets == nullptr || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar || bot.mission.has_value() ||
        !poolParty(bot, PChar))
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return false;
    }
    if (!hopWindow)
    {
        if (bot.leaderReachAt == timer::time_point{})
        {
            bot.leaderReachAt = tick;
            return false;
        }
        if (tick - bot.leaderReachAt < kLeaderAway)
        {
            return false;
        }
    }
    ShowInfoFmt("bots: {} leaves the party: leader is on another map", PChar->getName());
    leaveParty(bot, *packets);
    clearLeaderReach(bot);
    bot.leaderAwayAt = {};
    endRoute(PChar->id);
    return true;
}

// Moved clears the leave clock. Failed counts toward it. A hold on purpose does neither.
void countLeaderTravel(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const TravelResult moved, const timer::time_point tick)
{
    if (moved == TravelResult::Moved)
    {
        clearLeaderReach(bot);
        return;
    }
    if (moved == TravelResult::Failed)
    {
        leaderUnreachable(bot, packets, PChar, tick, false);
    }
}

// A failed closed party walk. The hop-cap deny waits until its own expiry, and the clock
// starts on this tick. Any other failure waits kLeaderAway, so the walk cannot retry forever.
void countClosedWalk(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const xi::ZoneId dest, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar || !poolParty(bot, PChar))
    {
        return;
    }
    const auto until = routeHopUntil(PChar->id, PChar->getZone(), dest);
    if (until != timer::time_point{} && tick < until)
    {
        bot.leaderHopUntil = until;
        if (bot.leaderReachAt == timer::time_point{})
        {
            bot.leaderReachAt = tick;
        }
        return;
    }
    leaderUnreachable(bot, packets, PChar, tick, false);
}

// True when this member should stand or leave instead of planning the pair again.
// The wait is the hop-deny expiry, not a clock that starts on a later tick.
auto holdLeader(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const xi::ZoneId dest, const timer::time_point tick) -> bool
{
    const auto until = routeHopUntil(PChar->id, PChar->getZone(), dest);
    const bool held  = until != timer::time_point{} && tick < until;
    if (held)
    {
        bot.leaderHopUntil = until;
        if (bot.leaderReachAt == timer::time_point{})
        {
            bot.leaderReachAt = tick;
        }
        return true;
    }
    if (bot.leaderHopUntil != timer::time_point{})
    {
        // routeHopUntil drops the row on timer::now(), which can be a moment ahead of tick.
        const bool due = tick + std::chrono::seconds(2) >= bot.leaderHopUntil;
        if (due)
        {
            if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
            {
                return true;
            }
            if (leaderUnreachable(bot, packets, PChar, tick, true))
            {
                return true;
            }
            // Not a pool party, or a mission owns the bot. The deny is over.
            clearLeaderReach(bot);
            return false;
        }
        if (until == timer::time_point{})
        {
            // This goal is not the pair that was denied. The old wait does not carry over.
            clearLeaderReach(bot);
        }
    }
    return false;
}

void follow(CCharEntity* PChar, CCharEntity* PLeader, const timer::time_point tick, PacketSystem* packets)
{
    // Party members and an alliance following its main leader both come through here.
    tickprof::Span party(tickprof::Part::Party);
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || PLeader->inMogHouse())
    {
        return;
    }
    // A dead real player, same zone: raiseErrand walks to cast range. A dead pool bot is still closed on,
    // so the in-range raise in act() can land. Another zone keeps the travel below; that walk is PF's.
    if (PLeader->PAI != nullptr && PLeader->isDead() && !isPoolChar(PLeader->id) && PLeader->getZone() == PChar->getZone())
    {
        return;
    }
    if (PLeader->status != xi::Status::Normal)
    {
        return;
    }

    // A nation-mission trip owns movement until it ends, including Follow act. Same-zone walking
    // still happens for Follow. A cross-zone travel() is refused for every act. A real player still wins.
    if (gEventBot != nullptr && gEventBot->entity() == PChar && gEventBot->mission && gEventBot->mission->act != MissionAct::Follow && !realNear(PChar))
    {
        return;
    }
    if (zoneLoopHolding(PChar))
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return;
    }

    // Met again, in the same zone: the homepoint hold is over. A later Sky or Sea entry is a normal follow.
    if (gEventBot != nullptr && gEventBot->entity() == PChar && gEventBot->eventHold && PLeader->getZone() == PChar->getZone())
    {
        gEventBot->eventHold = false;
    }
    if (gEventBot != nullptr && gEventBot->entity() == PChar && gEventBot->eventFollowZone != 0 && PLeader->getZone() == PChar->getZone() &&
        static_cast<uint16>(PChar->getZone()) == gEventBot->eventFollowZone)
    {
        gEventBot->eventFollowZone = 0;
    }

    if (PLeader->getZone() == PChar->getZone() && gEventBot != nullptr && gEventBot->entity() == PChar)
    {
        clearLeaderReach(*gEventBot);
    }

    // In the leader's zone the Arrived path never runs, so the finished walk would stay and the next trip would fail.
    if (routeNamed(PChar->id, "pfollow"))
    {
        const auto have = routeGoal(PChar->id);
        if (PLeader->getZone() == PChar->getZone() || (have && *have == PChar->getZone()))
        {
            endRoute(PChar->id);
        }
    }

    if (PLeader->getZone() != PChar->getZone())
    {
        // The camp row owns this cross. Following the leader back to town while rec->zone is still
        // the field is what turns one head-out into a zone loop (town, field, town, field).
        if (isPoolChar(PLeader->id))
        {
            if (const auto* rec = recruitFor(PChar); rec != nullptr && rec->campAvg > 0 && PLeader->getZone() != rec->zone)
            {
                return;
            }
        }
        if (gEventBot != nullptr && gEventBot->entity() == PChar)
        {
            if (refuseEvent(*gEventBot, PChar, PLeader->getZone()))
            {
                return;
            }
            noteEventFollow(*gEventBot, PChar, PLeader);
        }
        // The leader's zone is the goal. Each member plans its own walk.
        // Past, Sky, Sea, Dynamis, and a pair with no zone line stay instant. There is no retry.
        // Only the party leader's zone counts. A named partner in an unreachable zone is not a reason to leave.
        const bool reachLeader = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PLeader;
        if (movePartyOn() && partyWalkOk(PChar, PChar->getZone(), PLeader->getZone()))
        {
            if (reachLeader && gEventBot != nullptr && gEventBot->entity() == PChar && holdLeader(*gEventBot, packets, PChar, PLeader->getZone(), tick))
            {
                return;
            }
            if (routeHopHeld(PChar->id, PChar->getZone(), PLeader->getZone(), tick))
            {
                return;
            }
            const auto step = routeToZone(PChar, PLeader->getZone(), tick, "pfollow", gEventBot, packets, PLeader->loc.p);
            if (step == RouteMove::Failed && reachLeader && gEventBot != nullptr && gEventBot->entity() == PChar)
            {
                countClosedWalk(*gEventBot, packets, PChar, PLeader->getZone(), tick);
            }
            if (step != RouteMove::Arrived)
            {
                return;
            }
        }
        else if (movePartyOn())
        {
            // No zone line, but a pass may be all that is missing. Search, and stand if nothing else crosses.
            // travel() would put them on the other continent without the pass.
            if (!shipDenied(PChar->getZone(), PLeader->getZone(), PChar).empty())
            {
                if (routeToZone(PChar, PLeader->getZone(), tick, "pfollow", gEventBot, packets, PLeader->loc.p) != RouteMove::Arrived)
                {
                    return;
                }
            }
            else
            {
                dropPartyRoute(PChar->id);
                const auto moved = travel(PChar, PLeader->getZone(), PLeader->loc.p, "follow");
                if (reachLeader && gEventBot != nullptr && gEventBot->entity() == PChar)
                {
                    countLeaderTravel(*gEventBot, packets, PChar, moved, tick);
                }
                return;
            }
        }
        else if (!shipDenied(PChar->getZone(), PLeader->getZone(), PChar).empty())
        {
            if (routeToZone(PChar, PLeader->getZone(), tick, "follow", gEventBot, packets, PLeader->loc.p) != RouteMove::Arrived)
            {
                return;
            }
        }
        else
        {
            travel(PChar, PLeader->getZone(), PLeader->loc.p, "follow");
            return;
        }
    }

    if (distance(PChar->loc.p, PLeader->loc.p) > kRegroupDistance)
    {
        // Behind the leader, on the navmesh: the spot behind them can be inside a wall.
        if (!charsPosOk(PLeader->loc.p))
        {
            noteSavePosition(PChar->getName(), PChar->id, PLeader->loc.p, static_cast<uint16>(PChar->getZone()), "follow");
            return;
        }
        PChar->PAI->PathFind->WarpTo(PLeader->loc.p, kFollowDistance);
        repairPosition(PChar, "follow");
        auto* mesh = navMeshOf(PChar);
        if (mesh != nullptr)
        {
            // A fresh warp is a repair. A deferred snap would leave the follower inside a wall, and the
            // next tick is already close, so this branch would not run again.
            const auto onMesh = navClosest(mesh, PChar->loc.p, true);
            if (onMesh.point && distance(*onMesh.point, PChar->loc.p) > 1.0f)
            {
                if (!charsPosOk(*onMesh.point))
                {
                    noteSavePosition(PChar->getName(), PChar->id, *onMesh.point, static_cast<uint16>(PChar->getZone()), "unstuck");
                    return;
                }
                PChar->PAI->PathFind->WarpTo(*onMesh.point, 0.0f);
                repairPosition(PChar, "unstuck");
            }
        }
        return;
    }

    if (!followerKeepsPath(PChar, PLeader->loc.p, tick))
    {
        // Remember the leader only when a query actually ran. A defer, or a tick that did not ask, retries.
        if (const auto step = moveToward(PChar, PLeader->loc.p, kFollowDistance, tick); step.queried)
        {
            noteFollowerPath(PChar->id, PLeader->loc.p, tick);
        }
    }
}

// A fitting emote back for a player's, or none.
auto emoteReply(const xi::Emote theirs) -> std::optional<xi::Emote>
{
    using E = xi::Emote;
    static const std::map<E, std::vector<E>> replies = {
        { E::Wave, { E::Wave } },                     { E::Bow, { E::Bow } },
        { E::Salute, { E::Salute } },                 { E::Goodbye, { E::Goodbye, E::Wave } },
        { E::Welcome, { E::Bow, E::Smile } },         { E::Cheer, { E::Cheer, E::Hurray } },
        { E::Joy, { E::Joy, E::Cheer } },             { E::Hurray, { E::Hurray, E::Cheer } },
        { E::Clap, { E::Bow, E::Smile } },            { E::Praise, { E::Blush, E::Bow } },
        { E::Smile, { E::Smile } },                   { E::Grin, { E::Grin, E::Laugh } },
        { E::Laugh, { E::Laugh, E::Grin } },          { E::Cry, { E::Comfort } },
        { E::Sulk, { E::Comfort } },                  { E::Sigh, { E::Comfort, E::Sigh } },
        { E::Comfort, { E::Smile, E::Bow } },         { E::Panic, { E::Comfort } },
        { E::Poke, { E::Huh, E::Stare, E::Doubt } },  { E::Slap, { E::Angry, E::Fume, E::Cry } },
        { E::Stare, { E::Stare, E::Huh } },           { E::Blush, { E::Smile } },
        { E::Angry, { E::Panic, E::Doubt, E::Sulk } }, { E::Fume, { E::Comfort, E::Doubt } },
        { E::Point, { E::Huh } },                     { E::Kneel, { E::Bow } },
        { E::Dance, { E::Dance, E::Clap, E::Cheer } }, { E::Doze, { E::Poke } },
        { E::Surprised, { E::Surprised, E::Huh } },   { E::Amazed, { E::Surprised, E::Huh } },
        { E::Shocked, { E::Surprised, E::Huh } },     { E::Doubt, { E::Think, E::Doubt } },
        { E::Think, { E::Think } },                   { E::Huh, { E::Huh, E::Think } },
        { E::Yes, { E::Yes } },                       { E::No, { E::Doubt, E::No } },
        { E::Psych, { E::Huh } },                     { E::Disgusted, { E::Doubt, E::Sigh } },
    };
    const auto it = replies.find(theirs);
    if (it == replies.end())
    {
        return std::nullopt;
    }
    return it->second[xirand::GetRandomNumber<std::size_t>(it->second.size())];
}

// In town a bot strolls from one NPC to another (shops, the auction house, guards) and hangs about there,
// sometimes sitting or using an emote. Elsewhere it roams a little around where it logged in.
constexpr uint16 kEntryEvent = 32000; // a battlefield entrance's menu
constexpr uint8  kEntryTries = 3;
constexpr uint32 kEntryKey   = 0xA0000;

// The leader is already inside: the entry menu gets their battlefield and arena, and the bot comes out of it beside them,
// where a player's client would send the arena's own spot.
auto answerEntry(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    auto*      PLeader = leaderOf(PChar);
    const auto options = PChar->GetLocalVar("[BCNM]MenuOptions");
    if (PChar->currentEvent->eventId != kEntryEvent || bot.entryAnswered || PLeader == nullptr || PLeader->PBattlefield == nullptr || options == 0)
    {
        return false;
    }

    const auto* PTarget = PChar->currentEvent->targetEntity;
    auto        packet  = makePacket<GP_CLI_COMMAND_EVENTENDXZY>();
    auto*       answer  = packet->as<GP_CLI_COMMAND_EVENTENDXZY>();
    auto        at      = PLeader->loc.p;
    auto        zone    = PChar->getZone();
    const auto  here    = zone;
    const bool  atOk    = charsPosOk(at);
    const bool  kept    = keepPosition(PChar, at, zone, "entry");
    // A repaired spot can be the home point of another zone. That must not go out as this zone's menu answer.
    if (!atOk || !kept || zone != here)
    {
        return false;
    }
    answer->x           = at.x;
    answer->y           = at.y;
    answer->z           = at.z;
    answer->dir         = static_cast<int8_t>(at.rotation);
    answer->UniqueNo    = PTarget ? PTarget->id : PChar->id;
    answer->ActIndex    = PTarget ? PTarget->targid : PChar->targid;
    answer->EndPara     = (static_cast<uint32>(std::countr_zero(options)) << 4) | PLeader->PBattlefield->GetArea();
    answer->EventNum    = static_cast<uint16_t>(PChar->getZone());
    answer->EventPara   = kEntryEvent;
    answer->Mode        = 1;
    send(bot, packets, *packet);
    bot.entryAnswered = true;
    return true;
}

// Into the leader's battlefield through the entrance they used, once the game has cleared the bot for it.
// Left outside (not cleared, or it's full) the bot waits where it is until the leader comes back out.
auto followIn(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PLeader, const timer::time_point tick) -> bool
{
    if (PLeader == nullptr)
    {
        return false;
    }
    if (PLeader->isInEvent() && PLeader->currentEvent->eventId == kEntryEvent && PLeader->currentEvent->targetEntity != nullptr)
    {
        bot.entranceId     = PLeader->currentEvent->targetEntity->id;
        bot.entranceTargid = PLeader->currentEvent->targetEntity->targid;
    }
    if (PLeader->PBattlefield == nullptr || PLeader->getZone() != PChar->getZone())
    {
        bot.entryTries = 0;
        return false;
    }
    if (PChar->PBattlefield != nullptr)
    {
        return false;
    }
    if (missionHoldsEntry(PChar))
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return true;
    }

    auto* PDoor = bot.entranceId != 0 ? PChar->GetEntity(bot.entranceTargid, TYPE_NPC) : nullptr;
    if (PDoor == nullptr || PDoor->id != bot.entranceId || bot.entryTries >= kEntryTries ||
        !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield))
    {
        PChar->PAI->PathFind->Clear();
        return true;
    }
    if (distance(PChar->loc.p, PDoor->loc.p) > 4.0f)
    {
        moveToward(PChar, PDoor->loc.p, 3.0f, tick);
        return true;
    }
    if (throttle(bot, kEntryKey, PDoor->id, std::chrono::seconds(6), tick))
    {
        ++bot.entryTries;
        PChar->PAI->PathFind->Clear();
        sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Talk, PDoor);
    }
    return true;
}

void wander(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    auto&      path = *PChar->PAI->PathFind;
    const bool town = PChar->loc.zone != nullptr &&
                      (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;

    // A town-life walk is followed here too. townAct stops it when the zone is empty, and yields the tick when it owns it.
    if (path.IsFollowingPath())
    {
        if (!(town && townLifeOn() && townAct(bot, packets, PChar, tick)))
        {
            followStep(PChar, tick);
        }
        return;
    }

    if (town && townAct(bot, packets, PChar, tick))
    {
        return;
    }

    if (tick < bot.nextWander)
    {
        return;
    }

    if (!town)
    {
        bot.strollWait = false;
        bot.nextWander = tick + std::chrono::seconds(xirand::GetRandomNumber(20, 90));
        if (!pathbudget::allow())
        {
            bot.nextWander = tick;
            return;
        }
        bool roaming = false;
        {
            pathbudget::Charge charge;
            tickprof::Span     span(tickprof::Part::Path);
            roaming = path.RoamAround(bot.home, kWanderRadius, 1, 3);
        }
        if (roaming)
        {
            followStep(PChar, tick);
        }
        return;
    }

    bot.nextWander = tick + std::chrono::seconds(xirand::GetRandomNumber(45, 180));

    // Lingering: sit down or emote now and then before moving on.
    // A stroll already waiting on the budget skips this roll, so a defer does not sit, stand, and emote every tick.
    if (!bot.strollWait)
    {
        if (const auto roll = xirand::GetRandomNumber<uint32>(100); roll < 35)
        {
            if (roll < 15 && !bot.sitting)
            {
                setSitting(bot, packets, true);
            }
            else if (!bot.sitting)
            {
                static constexpr std::array<xi::Emote, 8> idle = { xi::Emote::Wave, xi::Emote::Think, xi::Emote::Doze, xi::Emote::Laugh,
                                                                  xi::Emote::Yes,  xi::Emote::Sigh,  xi::Emote::Cheer, xi::Emote::Stare };
                emote(bot, packets, idle[xirand::GetRandomNumber<std::size_t>(idle.size())]);
            }
            return;
        }
        bot.strollWait = true;
    }

    std::vector<position_t> spots;
    // Same names citizens skip, so a stroll doesn't stop on a furnace, a door, or a home point.
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc->status == xi::Status::Normal && !PNpc->IsNameHidden() && !skippedNpc(prettyName(PNpc->getName())) &&
                distance(PChar->loc.p, PNpc->loc.p) < 100.0f)
            {
                spots.push_back(PNpc->loc.p);
            }
        });
    if (spots.empty())
    {
        bot.strollWait = false;
        return;
    }

    if (!pathbudget::allow())
    {
        // Retry next tick. strollWait stays set, so the sit and emote roll does not run again.
        bot.nextWander = tick;
        return;
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    bot.strollWait = false;
    bool strolling = false;
    {
        pathbudget::Charge charge;
        tickprof::Span     span(tickprof::Part::Path);
        strolling = path.PathAround(spots[xirand::GetRandomNumber<std::size_t>(spots.size())], 2.5f);
    }
    if (strolling)
    {
        followStep(PChar, tick);
    }
}

// A level-75 Sage that is not helping stays in the Sage cities: back to Lower Jeuno from anywhere else, and
// in a city only the town stroll (town life where it runs). Errands, camps, activities and missions would
// otherwise walk it out of reach of the players it answers.
void sageHold(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "sage");
    }
    if (bot.partyMeet)
    {
        clearPartyMeet(bot);
    }
    if (!sageCity(PChar->getZone()))
    {
        // A missing pass still takes the travel() fallback: a Sage off in Kazham or Whitegate is no service at all.
        if (routeToZone(PChar, xi::ZoneId::LowerJeuno, tick, "home", &bot, &packets) == RouteMove::Failed)
        {
            travel(PChar, xi::ZoneId::LowerJeuno, position_t{ -16.089f, -0.101f, -32.041f, 0, 250 }, "home");
        }
        return;
    }
    if (routeActive(bot.charId))
    {
        endRoute(bot.charId);
    }
    wander(bot, packets, PChar, tick);
}

auto partyCanRaise(CCharEntity* PChar) -> bool
{
    return PChar->PParty != nullptr && std::ranges::any_of(PChar->PParty->members,
                                                           [&](CBattleEntity* PMember)
                                                           {
                                                               return PMember != PChar && !PMember->isDead() &&
                                                                      (spell::CanUseSpell(PMember, SpellID::Raise) || spell::CanUseSpell(PMember, SpellID::Raise_II));
                                                           });
}

// A group that is together and healthy enough for the next pull.
auto partyReady(CCharEntity* PLeader) -> bool
{
    return std::ranges::all_of(withTrusts(PLeader),
                               [&](const CBattleEntity* PMember)
                               {
                                   return PMember->getZone() == PLeader->getZone() && !PMember->isDead() && PMember->GetHPP() >= 70 &&
                                          distance(PMember->loc.p, PLeader->loc.p) < 15.0f;
                               });
}

// Pool members are here and fit. A real player still walking to the camp does not hold the puller.
auto poolReady(CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->PParty == nullptr)
    {
        return false;
    }
    bool any = false;
    for (auto* PMember : PLeader->PParty->members)
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        any = true;
        if (PMember->PAI == nullptr || PMember->isDead() || PMember->getZone() != PLeader->getZone() || PMember->GetHPP() < 70 ||
            distance(PMember->loc.p, PLeader->loc.p) >= 15.0f)
        {
            return false;
        }
    }
    return any;
}

// One walk of a starter zone every few seconds, shared by every solo there. Claim and "a player is
// standing on it" come from this list. A mob another bot already chose is held without a second walk.
constexpr auto kCrowdSnap = std::chrono::seconds(4);
constexpr auto kCrowdHold = std::chrono::seconds(45);

struct CrowdMob
{
    uint32     id{};
    position_t pos{};
    int        level{};
    bool       open{};
};

struct CrowdSnap
{
    timer::time_point       when{};
    std::vector<CrowdMob>   mobs;
    std::vector<position_t> players;
};

struct CrowdHold
{
    uint32            by{};
    timer::time_point until{};
};

auto crowdSnaps() -> std::map<uint16, CrowdSnap>&
{
    static std::map<uint16, CrowdSnap> held;
    return held;
}

auto crowdHolds() -> std::map<uint32, CrowdHold>&
{
    static std::map<uint32, CrowdHold> held;
    return held;
}

auto crowdSnap(CCharEntity* PChar, const timer::time_point tick) -> const CrowdSnap&
{
    auto&      snaps = crowdSnaps();
    const auto id    = static_cast<uint16>(PChar->getZone());
    auto&      snap  = snaps[id];
    if (snap.when != timer::time_point{} && tick >= snap.when && tick - snap.when < kCrowdSnap)
    {
        return snap;
    }

    snap.mobs.clear();
    snap.players.clear();
    snap.when = tick;
    snapshotMobs(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr)
            {
                return;
            }
            CrowdMob row;
            row.id    = PMob->id;
            row.pos   = PMob->loc.p;
            row.level = static_cast<int>(PMob->GetMLevel());
            row.open  = PMob->m_Type == xi::MobType::Normal && !PMob->isDead() && PMob->PAI != nullptr && PMob->PAI->IsSpawned() &&
                       !PMob->PAI->IsEngaged() && !PMob->m_OwnerID.isSet();
            snap.mobs.push_back(row);
        });
    if (auto* PZone = zoneutils::GetZone(PChar->getZone()))
    {
        for (const auto charId : realPlayerIds(PChar->getZone()))
        {
            const auto* POther = PZone->GetCharByID(charId);
            if (POther != nullptr && !POther->inMogHouse())
            {
                snap.players.push_back(POther->loc.p);
            }
        }
    }
    return snap;
}

// TryLink's add: a roaming party member that CanLink from this mob (its own radius, sight, facing,
// superlink). A same-family member is skipped unless this mob links with kin or force-links.
// No party, or a party of one, means engaging this mob does not pull another.
auto linkBeside(CMobEntity* PMob) -> bool
{
    if (PMob == nullptr || PMob->loc.zone == nullptr || PMob->PParty == nullptr || PMob->PParty->members.size() < 2 ||
        PMob->getMobMod(xi::MobMod::OneWayLinking) != 0)
    {
        return false;
    }
    const auto super = static_cast<int16>(PMob->getMobMod(xi::MobMod::Superlink));
    for (auto* member : PMob->PParty->members)
    {
        if (member == nullptr || member == PMob || member->objtype != TYPE_MOB)
        {
            continue;
        }
        auto* other = static_cast<CMobEntity*>(member);
        // isAlive reads the AI. A pet links with its master only, and TryLink does not pull it here.
        if (other->PAI == nullptr || !other->isAlive() || other->PMaster != nullptr || !other->PAI->IsRoaming())
        {
            continue;
        }
        if (PMob->m_Family == other->m_Family && !PMob->ShouldForceLink() && PMob->m_Link == 0)
        {
            continue;
        }
        if (other->CanLink(&PMob->loc.p, super))
        {
            return true;
        }
    }
    return false;
}

} // namespace

// S415 R23: how many roaming camp-mates would link from this mob (linkBeside's test, counted). pickTarget's
// linking-pack rule (PARTY_LOCAL_FIRST).
auto linkersBeside(CMobEntity* PMob) -> int
{
    if (PMob == nullptr || PMob->loc.zone == nullptr || PMob->PParty == nullptr || PMob->PParty->members.size() < 2 ||
        PMob->getMobMod(xi::MobMod::OneWayLinking) != 0)
    {
        return 0;
    }
    const auto super = static_cast<int16>(PMob->getMobMod(xi::MobMod::Superlink));
    int        count = 0;
    for (auto* member : PMob->PParty->members)
    {
        if (member == nullptr || member == PMob || member->objtype != TYPE_MOB)
        {
            continue;
        }
        auto* other = static_cast<CMobEntity*>(member);
        if (other->PAI == nullptr || !other->isAlive() || other->PMaster != nullptr || !other->PAI->IsRoaming())
        {
            continue;
        }
        if (PMob->m_Family == other->m_Family && !PMob->ShouldForceLink() && PMob->m_Link == 0)
        {
            continue;
        }
        if (other->CanLink(&PMob->loc.p, super))
        {
            ++count;
        }
    }
    return count;
}

namespace
{

// The HP/MP bar huntFieldReady uses for a solo low mage. Melee (the opening cast is not paid for twice)
// hunts at kRestHPP. A cast fight hunts at kHuntHPP and 50% MP. Rest uses the same lines, so there is
// no band where the mage neither hunts nor kneels.
auto lowMageHuntBar(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->GetHPP() < kRestHPP)
    {
        return false;
    }
    if (!lowMageOpening(PChar))
    {
        return true;
    }
    if (PChar->GetHPP() < kHuntHPP)
    {
        return false;
    }
    return PChar->GetMaxMP() == 0 || PChar->GetMPP() >= 50;
}

// Too Weak through Easy Prey. Decent Challenge at the hunt bar above, so a mage who is cleared to hunt
// takes one instead of standing on it. Even Match only at level 1: nothing in the game is weaker, and
// +1 is still Tough. The caller asks linkBeside of the row this accepts, not of every row.
auto lowMagePrey(CCharEntity* PChar, CMobEntity* PMob) -> bool
{
    if (PChar == nullptr || PMob == nullptr)
    {
        return false;
    }
    const auto diff = static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), PMob));
    if (diff <= static_cast<uint8>(EMobDifficulty::EasyPrey))
    {
        return true;
    }
    const bool decent  = diff == static_cast<uint8>(EMobDifficulty::DecentChallenge);
    const bool evenAt1 = PChar->GetMLevel() <= 1 && diff == static_cast<uint8>(EMobDifficulty::EvenMatch);
    if (!decent && !evenAt1)
    {
        return false;
    }
    // Stricter than the hunt bar for Decent: the Stone BLMs died taking Decent mobs at 70% HP with no MP for a
    // second nuke, so Decent needs both nukes paid for and the full hunt line. Even Match at level 1 uses the hunt
    // bar itself (nothing is weaker at level 1); a stricter line there left a 70-79% mage neither hunting nor resting.
    if (decent)
    {
        return PChar->GetHPP() >= kHuntHPP && lowMageOpening(PChar) && (PChar->GetMaxMP() == 0 || PChar->GetMPP() >= 50);
    }
    return lowMageHuntBar(PChar);
}

// An aggressive mob several levels over `level`, close to this point in that zone.
auto higherAggroAt(CZone* PZone, const int level, const position_t& at) -> bool
{
    if (PZone == nullptr)
    {
        return false;
    }
    const float near2 = 18.0f * 18.0f;
    bool        hit   = false;
    snapshotLive(PZone,
        [&](CMobEntity* PMob)
        {
            if (hit || PMob == nullptr || PMob->PAI == nullptr || PMob->isDead() || !PMob->m_Aggro)
            {
                return;
            }
            if (static_cast<int>(PMob->GetMLevel()) - level < 3)
            {
                return;
            }
            if (distanceSquared(at, PMob->loc.p) <= near2)
            {
                hit = true;
            }
        });
    return hit;
}

// An aggressive mob several levels up, close to this point. A solo that picks beside it dies to the add.
auto higherAggroNear(CCharEntity* PChar, const position_t& at) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PParty != nullptr)
    {
        return false;
    }
    return higherAggroAt(PChar->loc.zone, static_cast<int>(PChar->GetMLevel()), at);
}

// S415 R4 (SAFE_SOLO_PICKS, bot_solo_pick.h soloLinkRefused): the live solo pick's link check. The old rule asked
// linkBeside only of a spell-less melee or a low mage; an unpartied bot of any job is asked now (an ordered mob is
// still taken). One line per bot and zone when the new rule refuses a mob the old one would have taken.
auto soloPickLinks(CCharEntity* PChar, CMobEntity* PMob, const bool weak, const bool lowMage, const bool ordered) -> bool
{
    if (PChar == nullptr || PMob == nullptr || !soloLinkRefused(weak, lowMage, safeSoloPicksOn(), PChar->PParty != nullptr, ordered) || !linkBeside(PMob))
    {
        return false;
    }
    if (!weak && !lowMage && PChar->loc.zone != nullptr)
    {
        static std::set<uint64> said;
        const auto key = (static_cast<uint64>(PChar->id) << 16) | static_cast<uint64>(PChar->getZone());
        if (said.insert(key).second)
        {
            ShowInfoFmt("bots: {} solo pick skips a linking camp: {} lv {} in {}", PChar->getName(), prettyName(PMob->getName()), static_cast<int>(PMob->GetMLevel()),
                        prettyName(PChar->loc.zone->getName()));
        }
    }
    return true;
}

static_assert(static_cast<uint8>(EMobDifficulty::EvenMatch) == static_cast<uint8>(SoloCon::EvenMatch));
static_assert(static_cast<uint8>(EMobDifficulty::Tough) == static_cast<uint8>(SoloCon::Tough));
static_assert(static_cast<uint8>(EMobDifficulty::VeryTough) == static_cast<uint8>(SoloCon::VeryTough));
static_assert(readsDeathBook(BookCaller::LivePick));
static_assert(readsDeathBook(BookCaller::SoloCluster));
static_assert(!readsDeathBook(BookCaller::FarmStart));
static_assert(!readsDeathBook(BookCaller::FarmHunt));
static_assert(!readsDeathBook(BookCaller::Blue));
static_assert(!readsDeathBook(BookCaller::Seeking));
static_assert(!readsDeathBook(BookCaller::GrassFight));
static_assert(!readsDeathBook(BookCaller::CanFarm));
static_assert(!copyClusterNames(false, true));
static_assert(!copyClusterNames(true, true));
static_assert(askDeathBook(BookCaller::LivePick, false));
static_assert(!askDeathBook(BookCaller::LivePick, true));
static_assert(!askDeathBook(BookCaller::Blue, false));
static_assert(!askDeathBook(BookCaller::FarmHunt, false));
static_assert(foldsPerMob(true, true) == 1);
static_assert(noteDeathSource(DeathSource::Killer, true, true));
static_assert(!noteDeathSource(DeathSource::Battle, true, true));
static_assert(farmKillsBookedPlaceholder(true));

// S415 R1: the NM flags the pick gate refuses. Fodderchief Vokdek and Sureshot Snatgat are [notorious, battlefield, event].
auto nmTyped(const CMobEntity* PMob) -> bool
{
    return PMob != nullptr && (PMob->m_Type & (xi::MobType::Notorious | xi::MobType::Battlefield | xi::MobType::Event)) != xi::MobType::Normal;
}

// Unpartied, and not an attack order for this mob. Even Match and easier.
// readBook is the live pick (huntTarget, crowdPick). huntCamp already asked in
// soloMob, and blue does not ask: both pass false. An NM name skips the con check.
// SAFE_SOLO_PICKS off returns before any of that: the pick is the one from before the gate.
// A party is not asked: the caller still hunts with its own gap.
auto unpartiedPreyOk(CCharEntity* PChar, CMobEntity* PMob, const bool orderedThis, const timer::time_point tick, const bool nmNamed = false, const bool readBook = false) -> bool
{
    if (!safeSoloPicksOn())
    {
        return preyPickOk(false, false, false, 0, false, nmNamed);
    }
    if (PChar == nullptr || PMob == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const bool party = PChar->PParty != nullptr;
    if (party || orderedThis)
    {
        return preyPickOk(true, party, orderedThis, 0, false, nmNamed);
    }
    // S415 R1: never an NM (notorious, battlefield or event type), and nothing near where one hit a soloist lately.
    if (notoriousRefused(true, false, false, nmNamed, nmTyped(PMob)))
    {
        return false;
    }
    if (!nmNamed && nmDangerBook().near(static_cast<uint16>(PChar->getZone()), PMob->loc.p.x, PMob->loc.p.z, tick))
    {
        return false;
    }
    const auto con     = static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), PMob));
    bool       avoided = false;
    if (readBook)
    {
        const auto      zone = static_cast<uint16>(PChar->getZone());
        const DeathLook look{ true, PChar->id, tick };
        avoided = nameAvoided(look, zone, PMob->packetName, PMob->getName());
    }
    return preyPickOk(true, false, false, con, avoided, nmNamed);
}

// Nearest open mob in hunt range that no other bot is already walking to. The snapshot is the claim check.
// A spell-less mage takes a mob at or below its level, and not one with a linker standing beside it.
auto crowdPick(CCharEntity* PChar, const timer::time_point tick) -> CMobEntity*
{
    auto& holds = crowdHolds();
    for (auto it = holds.begin(); it != holds.end();)
    {
        if (it->second.by == PChar->id || it->second.until <= tick)
        {
            it = holds.erase(it);
        }
        else
        {
            ++it;
        }
    }

    const auto& snap    = crowdSnap(PChar, tick);
    const int   level   = static_cast<int>(PChar->GetMLevel());
    const bool  weak    = spelllessMelee(PChar);
    const bool  lowMage = PChar->PParty == nullptr && lowLevelMage(PChar);
    // This pick is the unpartied starter hunt. +1 is Tough (base exp 220). The switch stops at Even Match.
    const int   hiGap   = crowdPickHi(weak || lowMage, safeSoloPicksOn());
    const float leeway = static_cast<float>(playerLeeway());
    // linkBeside walks the mob's party. Ask it of the nearest pick, then the next, not of every row.
    struct Candidate
    {
        CMobEntity* mob{};
        float       dist{};
    };
    std::vector<Candidate> cands;
    for (const auto& row : snap.mobs)
    {
        if (!row.open || distance(PChar->loc.p, row.pos) > kHuntRange || holds.contains(row.id))
        {
            continue;
        }
        const int gap = row.level - level;
        if (gap < -6 || gap > hiGap)
        {
            continue;
        }
        auto* PMob = dynamic_cast<CMobEntity*>(PChar->GetEntity(static_cast<uint16>(row.id & 0xFFF), TYPE_MOB));
        if (PMob == nullptr || PMob->id != row.id || PMob->isDead() || PMob->PAI == nullptr || !PMob->PAI->IsSpawned() || PMob->PAI->IsEngaged() ||
            PMob->m_OwnerID.isSet() || PMob->m_Type != xi::MobType::Normal)
        {
            continue;
        }
        const float dist = distance(PChar->loc.p, PMob->loc.p);
        const int   live = static_cast<int>(PMob->GetMLevel()) - level;
        if (live < -6 || live > hiGap || dist > kHuntRange)
        {
            continue;
        }
        if (leeway > 0.0f && std::ranges::any_of(snap.players, [&](const position_t& at) { return distance(PMob->loc.p, at) < leeway; }))
        {
            continue;
        }
        if (preySkipped(PChar->id, PMob->id, tick))
        {
            continue;
        }
        cands.push_back(Candidate{ PMob, dist });
    }
    std::stable_sort(cands.begin(), cands.end(), [](const Candidate& a, const Candidate& b) { return a.dist < b.dist; });
    // The bot's own spot does not depend on the candidate. One scan, then give up, instead of
    // walking the live list again for every row.
    if (higherAggroNear(PChar, PChar->loc.p))
    {
        return nullptr;
    }
    CMobEntity* best = nullptr;
    for (const auto& cand : cands)
    {
        // CheckMob is cheap. linkBeside walks the mob's party, so only a row this would take is asked.
        if (!unpartiedPreyOk(PChar, cand.mob, false, tick, false, askDeathBook(BookCaller::LivePick, false)))
        {
            continue;
        }
        if (lowMage && !lowMagePrey(PChar, cand.mob))
        {
            continue;
        }
        if (soloPickLinks(PChar, cand.mob, weak, lowMage, false))
        {
            continue;
        }
        if (higherAggroNear(PChar, cand.mob->loc.p))
        {
            continue;
        }
        best = cand.mob;
        break;
    }
    // The snapshot is a few seconds old. One fresh check on the mob this bot would take.
    if (best != nullptr && leaveForPlayers(PChar, best))
    {
        best = nullptr;
    }
    if (best != nullptr)
    {
        holds[best->id] = CrowdHold{ PChar->id, tick + kCrowdHold };
    }
    return best;
}

// HP and MP only. huntFieldReady adds the outdoors/dungeon gate. dropForRest uses this alone so a
// battlefield, which is neither, does not look unready and drop its focus.
auto huntBarReady(const CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr && lowLevelMage(PChar))
    {
        // Same bar lowMagePrey uses for Decent Challenge, and for Even Match at level 1.
        return lowMageHuntBar(PChar);
    }
    const bool spellless = spelllessMelee(PChar);
    if (PChar->GetHPP() < (spellless ? kRestHPP : kHuntHPP))
    {
        return false;
    }
    if (spellless)
    {
        return true;
    }
    return PChar->GetMaxMP() == 0 || PChar->GetMPP() >= 50;
}

// Outdoors or a dungeon, healthy, and not out of MP. The zone pointer is the caller's.
// canHunt adds the null-zone check. huntTarget does not, and still does not.
// A spell-less mage has nothing to spend MP on, so HP is the only bar, and its line is kRestHPP: it hunts at
// or above the line rest() kneels under, so there is no band where it neither hunts nor rests.
auto huntFieldReady(const CCharEntity* PChar) -> bool
{
    const auto type = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
    if ((type & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) == 0)
    {
        return false;
    }
    return huntBarReady(PChar);
}

// A bot on its own picks an unclaimed monster near its level and goes for it, like a player soloing.
// A mob a real player is fighting or has claimed, or one standing within PLAYER_LEEWAY of a real player
// outside this bot's party, is left alone. Something that attacks the bot is still fought (combatTarget).
// CROWD, below SOLO_BELOW in a starter zone: the shared snapshot above, so the claim check is not one mob
// walk per bot and two bots do not take the same mob.
// The recruit yank's failed-walk hold (think), by character: no recruit route again before this.
auto recruitRetries() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> rows;
    return rows;
}

auto campZoneText(const CCharEntity* PChar, xi::ZoneId zone) -> std::string;
void erasePartyStay(CCharEntity* PChar);

// ---- S415 R28 Part B (PARTY_LOCAL_FIRST): camp walk failures per party leader (bot_camp_reach.h) ----
namespace
{
auto campFailMemos() -> std::unordered_map<uint32, campreach::Memo>&
{
    static std::unordered_map<uint32, campreach::Memo> rows;
    return rows;
}

// S415 R29 (4): per leader, where its current head-out started and the foot hops left from there.
auto campProgress() -> std::unordered_map<uint32, campreach::Progress>&
{
    static std::unordered_map<uint32, campreach::Progress> rows;
    return rows;
}
} // namespace

// ms left on this leader's avoid of `zone` after failed camp walks (0: none, or the switch is off).
auto campWalkAvoidLeft(const uint32 leaderId, const xi::ZoneId zone, const timer::time_point tick) -> std::int64_t
{
    if (!partyLocalFirstOn())
    {
        return 0;
    }
    const auto& rows = campFailMemos();
    const auto  it   = rows.find(leaderId);
    return it == rows.end() ? 0 : campreach::avoidLeft(it->second, static_cast<uint16>(zone), partyLocalMs(tick));
}

// The party gives up its camp: the Pull there, the claimed spot, the table stay, and the recruit row's camp (back to
// "no camp", standing here, so the recruit yank stops walking to it). The zone is avoided by this leader for 30 min.
void dropPartyCamp(Bot& bot, CCharEntity* PChar, const xi::ZoneId zone, const std::string_view why, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    auto& memo = campFailMemos()[PChar->id];
    auto& row  = memo.zones[static_cast<uint16>(zone)];
    row.fails        = 0;
    row.lastMs       = partyLocalMs(tick);
    row.avoidUntilMs = partyLocalMs(tick) + campreach::kAvoidMs;
    if (hasPull(PChar))
    {
        breakCamp(PChar);
    }
    releaseCampSpot(PChar->id);
    erasePartyStay(PChar);
    if (auto* rec = recruitFor(PChar); rec != nullptr && !rec->farm && rec->zone == zone)
    {
        rec->campAvg = 0;
        rec->atCamp  = false;
        rec->depart  = false;
        rec->zone    = PChar->getZone();
        rec->spot    = PChar->loc.p;
        rec->since   = timer::now();
        applyMeetZones(*rec, PChar);
        noteRecruitChanged();
    }
    if (bot.returnUntil == timer::time_point{})
    {
        bot.nextHeadOut = tick; // pick another camp on the next look
    }
    ShowInfoFmt("bots: {}'s party drops its camp in zone {}: {} (avoids it {} min)", PChar->getName(), campZoneText(PChar, zone), why,
                campreach::kAvoidMs / 60'000);
}

// A camp walk of this party's leader failed ("over the hop cap" avoids the zone at once), or its 10 min ran out.
// The second failure for the same camp zone within 30 min avoids it. Only the leader's own walks count.
void noteCampWalkFail(Bot& bot, CCharEntity* PChar, const xi::ZoneId zone, const bool overCap, const std::string_view what, const timer::time_point tick)
{
    if (!partyLocalFirstOn() || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || static_cast<uint16>(zone) == 0 ||
        bot.egFarm || bot.withPlayer || partyHasRealPlayer(PChar->PParty))
    {
        return;
    }
    if (const auto* rec = recruitFor(PChar); rec != nullptr && rec->farm)
    {
        return;
    }
    auto&      memo    = campFailMemos()[PChar->id];
    const auto now     = partyLocalMs(tick);
    const bool avoided = campreach::noteFail(memo, static_cast<uint16>(zone), overCap, now);
    if (!avoided)
    {
        ShowInfoFmt("bots: {}'s party camp walk to {} failed ({}, {} of {})", PChar->getName(), campZoneText(PChar, zone), what,
                    campreach::failsOf(memo, static_cast<uint16>(zone)), campreach::kFailsToAvoid);
        return;
    }
    dropPartyCamp(bot, PChar, zone, fmt::format("camp walk failed ({})", what), tick);
    if (campFailMemos().size() > 2048)
    {
        for (auto it = campFailMemos().begin(); it != campFailMemos().end();)
        {
            campreach::prune(it->second, now);
            it = it->second.zones.empty() ? campFailMemos().erase(it) : std::next(it);
        }
    }
}

// The leader reached its camp zone: the failures counted for it are forgotten.
void noteCampWalkArrived(const CCharEntity* PChar, const xi::ZoneId zone, const timer::time_point tick)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (const auto it = campFailMemos().find(PChar->id); it != campFailMemos().end())
    {
        campreach::noteArrived(it->second, static_cast<uint16>(zone), partyLocalMs(tick));
    }
}

// S415 R28 (A2): the recruit walk to `rec->zone` is under way or can run (the recruit yank's own tests: not held after
// a failed route, a route or a ship stand when MOVE_PARTY can walk it, else a travel() unless the camp is on another
// map process).
auto campWalkPossible(const CCharEntity* PChar, const PartyRecruit& rec, const timer::time_point tick) -> bool
{
    if (routeNamed(PChar->id, "recruit") || routeNamed(PChar->id, "camp"))
    {
        return true;
    }
    if (const auto hold = recruitRetries().find(PChar->id); hold != recruitRetries().end() && tick < hold->second)
    {
        return false;
    }
    const auto here   = PChar->getZone();
    const bool denied = !shipDenied(here, rec.zone, PChar).empty();
    const bool walk   = partyRoutes(here, rec.zone) || denied;
    if ((movePartyOn() || denied) && walk)
    {
        return true;
    }
    return !denied && !(splitMode() && !zoneLocal(rec.zone));
}

// A bot on its own picks an unclaimed monster near its level and goes for it, like a player soloing.
// A mob a real player is fighting or has claimed, or one standing within PLAYER_LEEWAY of a real player
// outside this bot's party, is left alone. Something that attacks the bot is still fought (combatTarget).
// CROWD, below SOLO_BELOW in a starter zone: the shared snapshot above, so the claim check is not one mob
// walk per bot and two bots do not take the same mob.
// S415 R27 (PARTY_LOCAL_FIRST): a partied bot whose party has picked a camp (its recruit row's zone is the camp's) starts
// no solo fight outside that zone (pullcap::huntHeldAway). Logged once per bot per 5 min.
// S415 R28 (A2): only while the walk there can run (campWalkPossible) and with no real player (the party, the alliance
// or this bot's withPlayer). The leader's hold has a 10 min limit (pullcap::huntHoldStep): then it drops the camp
// (dropPartyCamp: the zone avoided 30 min) and hunts or heads out again.
auto huntHeldAwayFromCamp(Bot& bot, CCharEntity* PChar, const bool companyPlayer, const timer::time_point tick) -> bool
{
    static std::unordered_map<uint32, pullcap::HuntHold> holds;
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        holds.erase(bot.charId);
        return false;
    }
    const auto* rec     = recruitFor(PChar);
    const bool  hasCamp = rec != nullptr && !rec->farm && (rec->campAvg > 0 || rec->atCamp) && rec->zone != xi::ZoneId{};
    const bool  inZone  = hasCamp && PChar->getZone() == rec->zone;
    const bool  real    = bot.withPlayer || companyPlayer || partyHasRealPlayer(PChar->PParty);
    const bool  walk    = hasCamp && !inZone && !real && campWalkPossible(PChar, *rec, tick);
    const bool  held    = pullcap::huntHeldAway(partyLocalFirstOn(), true, hasCamp, inZone, walk, real);
    const bool  leader  = PChar->PParty->GetLeader() == PChar;
    const auto  step    = pullcap::huntHoldStep(holds[bot.charId], held && leader, partyLocalMs(tick),
                                                   static_cast<std::int64_t>(awayThinkEvery()) * 400); // S415 R30 (4): the think cadence
    if (!held)
    {
        holds.erase(bot.charId);
        return false;
    }
    if (step == pullcap::HuntHoldStep::Drop)
    {
        holds.erase(bot.charId);
        dropPartyCamp(bot, PChar, rec->zone, fmt::format("held outside it {} min (here {})", pullcap::kHuntHoldDropMs / 60'000, campZoneText(PChar, PChar->getZone())),
                      tick);
        return false;
    }
    static std::unordered_map<uint32, timer::time_point> said;
    if (auto& at = said[bot.charId]; at == timer::time_point{} || tick - at >= std::chrono::minutes(5))
    {
        at = tick;
        ShowInfoFmt("bots: {} holds its hunt: partied, camp in zone {} (here {})", bot.name, static_cast<int>(rec->zone), static_cast<int>(PChar->getZone()));
    }
    if (said.size() > 4096)
    {
        std::erase_if(said, [&](const auto& row) { return tick - row.second > std::chrono::minutes(10); });
    }
    return true;
}

auto huntTarget(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> CBattleEntity*
{
    if (tick < bot.nextHunt)
    {
        return nullptr;
    }
    bot.nextHunt = tick + std::chrono::seconds(xirand::GetRandomNumber(8, 25));

    if (!huntFieldReady(PChar))
    {
        return nullptr;
    }
    // Same answer for every candidate. One scan of the live list, then no pick at all.
    if (PChar->PParty == nullptr && higherAggroNear(PChar, PChar->loc.p))
    {
        return nullptr;
    }

    if (crowdOn() && PChar->PParty == nullptr && inStartingArea(PChar->getZone()))
    {
        const auto soloBelow = soloBelowLevel();
        if (soloBelow > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelow)
        {
            return crowdPick(PChar, tick);
        }
    }

    const int  level = PChar->GetMLevel();
    // A party of three or more still reaches +3. A smaller party stays at +1.
    // SAFE_SOLO_PICKS: an unpartied hunt stops at Even Match. +1 is Tough (base exp 220) through level 75.
    const bool party    = PChar->PParty != nullptr;
    const bool bigParty = party && withTrusts(PChar).size() >= 3;
    int        toughest = huntToughest(party, bigParty, safeSoloPicksOn());
    const bool weak    = spelllessMelee(PChar);
    const bool lowMage = PChar->PParty == nullptr && lowLevelMage(PChar);
    if (weak || lowMage)
    {
        toughest = 0;
    }
    const float hunt2 = kHuntRange * kHuntRange;
    // S415 R36 (PARTY_LOCAL_FIRST): a partied hunt (a field party with no camp) skips a family that killed its party here
    // twice in 15 min (bot_party_deaths.h). Empty for a solo bot and nearly always for a party.
    const auto unsafeFams = party ? unsafeFamiliesFor(PChar, tick) : std::vector<uint16>{};
    // linkBeside walks the mob's party. One pass collects the legal prey; only the nearest is asked, then the next.
    struct Near
    {
        CMobEntity* mob{};
        float       away2{};
    };
    std::vector<Near> near;
    snapshotLive(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr || PMob->PAI == nullptr)
            {
                return;
            }
            const float away2 = distanceSquared(PChar->loc.p, PMob->loc.p);
            if (away2 > hunt2)
            {
                return;
            }
            const int gap = PMob->GetMLevel() - level;
            if (gap < -6 || gap > toughest || PMob->isDead() || !PMob->PAI->IsSpawned() || PMob->animation == xi::Animation::Attack ||
                PMob->m_OwnerID.isSet() || PMob->m_Type != xi::MobType::Normal || leaveForPlayers(PChar, PMob) || preySkipped(PChar->id, PMob->id, tick) ||
                (!unsafeFams.empty() && std::ranges::contains(unsafeFams, static_cast<uint16>(PMob->m_Family))))
            {
                return;
            }
            near.push_back(Near{ PMob, away2 });
        });
    std::stable_sort(near.begin(), near.end(), [](const Near& a, const Near& b) { return a.away2 < b.away2; });
    for (const auto& row : near)
    {
        // CheckMob is cheap. linkBeside walks the mob's party, so only a row this would take is asked.
        // A same-level mob can still check Tough when EXP_LVL_MOD is set. An order keeps that mob only.
        if (!unpartiedPreyOk(PChar, row.mob, orderedThisMob(bot.orderedFocus, row.mob->id), tick, false, askDeathBook(BookCaller::LivePick, false)))
        {
            continue;
        }
        if (lowMage && !lowMagePrey(PChar, row.mob))
        {
            continue;
        }
        if (soloPickLinks(PChar, row.mob, weak, lowMage, orderedThisMob(bot.orderedFocus, row.mob->id)))
        {
            continue;
        }
        if (PChar->PParty == nullptr && higherAggroNear(PChar, row.mob->loc.p))
        {
            continue;
        }
        return row.mob;
    }
    return nullptr;
}

void fight(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick)
{
    if (!PChar->PAI->IsEngaged())
    {
        // A refused engage (someone else's claim) shouldn't be retried every tick.
        if (throttle(bot, kAttackKey, PTarget->id, std::chrono::seconds(3), tick))
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Attack, PTarget);
        }
    }
    else if (PChar->GetBattleTarget() != PTarget)
    {
        sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::ChangeTarget, PTarget);
    }

    const float reach = PChar->GetMeleeRange(PTarget);
    if (const auto spot = combatSpot(PChar, PTarget, reach * 0.7f))
    {
        moveToSpot(PChar, *spot, tick);
    }
    else
    {
        moveToward(PChar, PTarget->loc.p, reach * 0.8f, tick);
    }

    if (!PChar->PAI->PathFind->IsFollowingPath())
    {
        PChar->PAI->PathFind->LookAt(PTarget->loc.p);
    }
}

// Casters and archers fan out behind the target at range; one that has hate holds its ground and takes it.
// Holds its ground while the distance still works: re-placing each time the monster turns kept archers and casters
// running, and a shot or cast started on the move is interrupted.
void keepRange(CCharEntity* PChar, CBattleEntity* PTarget, const float range, const timer::time_point tick)
{
    auto&      path   = *PChar->PAI->PathFind;
    const auto inBand = [&](const position_t& at)
    {
        const float gap = distance(at, PTarget->loc.p);
        return gap >= range * 0.6f && gap <= range + 3.0f;
    };
    if (path.IsFollowingPath() ? inBand(path.GetDestination()) : inBand(PChar->loc.p))
    {
        if (path.IsFollowingPath())
        {
            followStep(PChar, tick);
        }
        else
        {
            path.LookAt(PTarget->loc.p);
        }
        return;
    }

    if (const auto spot = combatSpot(PChar, PTarget, range))
    {
        moveToSpot(PChar, *spot, tick);
    }
    else
    {
        PChar->PAI->PathFind->Clear();
    }

    if (!PChar->PAI->PathFind->IsFollowingPath())
    {
        PChar->PAI->PathFind->LookAt(PTarget->loc.p);
    }
}

// MP for a cure this job will actually cast. BLU heals with blue magic, not Cure.
auto canPayHeal(CCharEntity* PChar) -> bool
{
    const auto pays = [&](const SpellID id)
    {
        const auto* PSpell = spell::GetSpell(id);
        return PSpell != nullptr && spell::CanUseSpell(PChar, id) && PChar->health.mp >= PSpell->getMPCost();
    };
    if (PChar->GetMJob() == xi::Job::BLU)
    {
        return pays(SpellID::Magic_Fruit) || pays(SpellID::Wild_Carrot);
    }
    return pays(SpellID::Cure);
}

// No WHM, RDM, SCH, or GEO/WHM: the highest BLU is the healer the spec names. A player or bot ahead of a trust, then level.
auto bluHealer(CCharEntity* PChar) -> CBattleEntity*
{
    if (PChar->PParty == nullptr || partyHealer(PChar) != nullptr)
    {
        return nullptr;
    }
    CBattleEntity* PBest = nullptr;
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember->isDead() || PMember->getZone() != PChar->getZone() || PMember->GetMJob() != xi::Job::BLU)
        {
            continue;
        }
        // A player or bot ahead of a trust, then the higher level. Same tie-break partyHealer uses.
        const bool better = PBest == nullptr || (PMember->objtype != TYPE_TRUST && PBest->objtype == TYPE_TRUST) ||
                            ((PMember->objtype == TYPE_TRUST) == (PBest->objtype == TYPE_TRUST) && PMember->GetMLevel() > PBest->GetMLevel());
        if (better)
        {
            PBest = PMember;
        }
    }
    return PBest;
}

// 2: the healer the party leans on, including that BLU. 1: another WHM, RDM, SCH, GEO/WHM, or BLU, who still stands for
// someone near death. 0: not a healer wake.
auto wakeTier(CCharEntity* PChar) -> int
{
    if (PChar->PParty == nullptr)
    {
        return 0;
    }
    if (partyHealer(PChar) == PChar || bluHealer(PChar) == PChar)
    {
        return 2;
    }
    const auto job = PChar->GetMJob();
    if (job == xi::Job::WHM || job == xi::Job::RDM || job == xi::Job::SCH || job == xi::Job::BLU ||
        (job == xi::Job::GEO && PChar->GetSJob() == xi::Job::WHM))
    {
        return 1;
    }
    return 0;
}

// Someone this healer stands for. The one the party leans on stands below REST_HEALER_WAKE_PCT, for a cure that was
// asked for, and (a WHM) for an ailment it can cleanse. Any other healer stands below kEmergencyHPP, the line act()
// uses when it is not the party's cure. Not itself: its own HP comes back by staying down. A dead member counts only
// when Raise can be cast now and they do not already have one pending. act() retries Raise every 15s, and a prompt
// left unanswered keeps m_hasRaise set, so standing for that body would hold the healer up. Without the MP to heal,
// standing would leave them up and never sitting.
auto healWake(CCharEntity* PChar) -> CBattleEntity*
{
    const int tier = wakeTier(PChar);
    if (tier == 0 || !canPayHeal(PChar))
    {
        return nullptr;
    }

    const auto canRaise = [&]()
    {
        for (const auto id : { SpellID::Raise, SpellID::Raise_II })
        {
            const auto* PSpell = spell::GetSpell(id);
            if (PSpell != nullptr && spell::CanUseSpell(PChar, id) && PChar->health.mp >= PSpell->getMPCost())
            {
                return true;
            }
        }
        return false;
    };
    const bool raises = canRaise();
    const auto line   = tier == 2 ? restHealerWakePct() : kEmergencyHPP;

    CBattleEntity* PWorst = nullptr;
    for (auto* PMember : withTrusts(PChar))
    {
        if (PMember == nullptr || PMember == PChar || PMember->getZone() != PChar->getZone() ||
            distance(PChar->loc.p, PMember->loc.p) > kRestHealRange)
        {
            continue;
        }
        // deadToRaise skips a raise that is already pending. Party raises go through act(), which also requires
        // a Raise they can cast, in this zone, and not at themselves.
        bool wake = false;
        if (PMember->isDead())
        {
            auto* PDead = dynamic_cast<CCharEntity*>(PMember);
            wake        = PDead != nullptr && raises && PDead->m_hasRaise == 0;
        }
        else if (PMember->GetHPP() < line)
        {
            wake = true;
        }
        else if (tier == 2 && ((PMember->GetHPP() < 100 && askedForCure(PMember->id, timer::now())) || needsCleanse(PChar, PMember)))
        {
            wake = true;
        }
        if (!wake)
        {
            continue;
        }
        if (PWorst == nullptr || (PMember->isDead() && !PWorst->isDead()) ||
            (PMember->isDead() == PWorst->isDead() && PMember->GetHPP() < PWorst->GetHPP()))
        {
            PWorst = PMember;
        }
    }
    return PWorst;
}

// A live engaged mob is on someone in this party. A tick with no target of our own is not "out of combat" while this is true.
// The engaged set is the zone's one walk this tick (profiledMobs), not a second walk per bot.
auto partyFighting(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (!mobTargetsReady(PChar->loc.zone))
    {
        profiledMobs(PChar->loc.zone, [](CMobEntity*) {});
    }
    const auto zone = mobAim().engaged.find(PChar->loc.zone);
    if (zone == mobAim().engaged.end())
    {
        return false;
    }
    if (zone->second.contains(PChar->id))
    {
        return true;
    }
    for (const auto* trust : PChar->PTrusts)
    {
        if (trust != nullptr && zone->second.contains(trust->id))
        {
            return true;
        }
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : withTrusts(PChar))
    {
        if (member != nullptr && member != PChar && zone->second.contains(member->id))
        {
            return true;
        }
    }
    return false;
}

// The bar that put them on the ground. A spell-less mage kneeling for HP must not read as an MP sit.
void noteRestBars(Bot& bot, CCharEntity* PChar, const bool fight)
{
    if (bot.restNoted || PChar == nullptr)
    {
        return;
    }
    const bool soloMage = PChar->PParty == nullptr && lowLevelMage(PChar);
    const bool opening  = soloMage && lowMageOpening(PChar);
    const bool lowHP    = soloMage ? (opening ? PChar->GetHPP() < kHuntHPP : PChar->GetHPP() < kRestHPP) : PChar->GetHPP() < kRestHPP;
    const bool lowMP    = soloMage ? (opening && PChar->GetMaxMP() > 0 && PChar->GetMPP() < 50) : (PChar->GetMaxMP() > 0 && PChar->GetMPP() <= restMpPct());
    const bool caster  = !spelllessMelee(PChar) && (isCaster(PChar->GetMJob()) || PChar->GetMJob() == xi::Job::RDM) && PChar->PPet == nullptr;
    const bool keepsTP = signetWorks(PChar) || PChar->health.tp == 0;
    const bool healer  = healerBeside(PChar);
    // Same split wantsRest uses. A fight sit is the MP line; restInFight does not look at HP.
    // A spell-less mage who waited out a busy healer is an HP sit, not an ordered one.
    const bool gaveUp = !fight && spelllessMelee(PChar) && lowHP && healer && !keepsTP && cureUnanswered(PChar);
    const bool forHP  = !fight && lowHP && (keepsTP || !healer || gaveUp);
    const bool forMP  = fight || (lowMP && (caster || PChar->health.tp == 0 || !healer));
    // gaveUp is the HP sit. Low MP on that same kneel stays in the line: a spell-less mage with
    // TP left would otherwise read as if they sat only because the cure never came.
    if (gaveUp && lowMP)
    {
        ShowInfoFmt("bots: {} rests anyway, no cure in 20s (hp {}%, mp {}%)", PChar->getName(), PChar->GetHPP(), PChar->GetMPP());
    }
    else if (gaveUp)
    {
        ShowInfoFmt("bots: {} rests anyway, no cure in 20s (hp {}%)", PChar->getName(), PChar->GetHPP());
    }
    else if (forHP && forMP)
    {
        ShowInfoFmt("bots: {} rests (hp {}%, mp {}%)", PChar->getName(), PChar->GetHPP(), PChar->GetMPP());
    }
    else if (forHP)
    {
        ShowInfoFmt("bots: {} rests (hp {}%)", PChar->getName(), PChar->GetHPP());
    }
    else if (forMP)
    {
        ShowInfoFmt("bots: {} rests (mp {}%)", PChar->getName(), PChar->GetMPP());
    }
    else
    {
        ShowInfoFmt("bots: {} rests (ordered)", PChar->getName());
    }
    bot.restNoted = true;
}

// /heal when MP is at or below REST_MP_PCT, or when HP is low, once the leader has stopped. Stand when both are full.
// Casters used to sit whenever they were missing anything, which was a rest after every cast. That is gone.
// An avatar out is not the caster shortcut. Tanks and damage dealers low on HP rest if it costs no TP (Signet working
// here, or none to lose) or nobody can cure them; otherwise they ask the healer for a cure. Low on MP, they rest once
// their TP is gone, except a caster, who sits for MP without waiting the TP out. And whenever told to.
// Once down, stay down until HP and MP are full. The party's healer stands early for healWake. The leader walking off
// still stands them so they can follow. A pull never reaches here. A fight is restInFight, and think returns before this.
auto rest(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PLeader, const timer::time_point tick) -> bool
{
    tickprof::Span span(tickprof::Part::Rest);
    const bool resting = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    if (!resting)
    {
        // The server dropped Healing without a stand from here. The next sit has to be able to log.
        bot.restNoted = false;
        bot.fightRest = false;
    }
    else if (bot.fightRest && (bot.foughtAt == timer::time_point{} || tick - bot.foughtAt >= kSettleTime) && !partyFighting(PChar))
    {
        // Really out of combat: no mob on the party, and the last fight tick has settled. A gap between one mob
        // dying and the next (still on the party, or newer than the settle) keeps the in-fight sit until 50% MP.
        bot.fightRest = false;
    }
    // A spell-less mage knelt for HP. Full HP stands them; leftover MP is not a cast they are waiting on.
    const bool spellless = spelllessMelee(PChar);
    const bool full      = PChar->GetHPP() == 100 && (spellless || PChar->GetMaxMP() == 0 || PChar->GetMPP() == 100);
    const bool caster    = !spellless && (isCaster(PChar->GetMJob()) || PChar->GetMJob() == xi::Job::RDM) && PChar->PPet == nullptr;
    const bool lowHP   = PChar->GetHPP() < kRestHPP;
    const bool keepsTP = signetWorks(PChar) || PChar->health.tp == 0;
    const bool healer  = healerBeside(PChar);
    // S415 R19: a party rest after a heavy pull kneels everyone at camp until full.
    bool       low     = bot.restNow || wantsRest(PChar) || partyRestAsked(PChar);
    // A solo beastmaster sits at low HP, or at 30% MP or under, between fights. Other jobs keep the line above.
    if (bstSoloer(PChar) && PChar->PParty == nullptr)
    {
        low = bot.restNow || lowHP || (PChar->GetMaxMP() > 0 && PChar->GetMPP() <= 30);
    }
    if (full)
    {
        bot.restNow = false;
    }
    if (!caster && lowHP && healer && !keepsTP && !resting)
    {
        askForCure(bot, tick);
    }

    // Sitting down waits for the leader to stop. Once down, stay until full unless the leader walks off or a heal is due.
    bool settled       = true;
    bool near          = true;
    bool leaderResting = false;
    if (PLeader != nullptr)
    {
        leaderResting = PLeader->StatusEffectContainer != nullptr && PLeader->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
        const auto camp = campSpot(PChar);
        near            = camp ? distance(PChar->loc.p, *camp) <= kCampSpread
                               : PLeader->getZone() == PChar->getZone() && distance(PChar->loc.p, PLeader->loc.p) <= kFollowDistance + 2.0f;
        settled         = near && (camp || leaderResting || tick - bot.leaderMovedAt >= kSettleTime);
    }

    auto* PWake = healWake(PChar);
    if (resting)
    {
        if (PWake != nullptr)
        {
            noteStand(bot, PChar, fmt::format("healing {}", memberName(PWake)));
            setResting(bot, packets, false);
            return false;
        }
        if (full || !near)
        {
            // full is the spec's stand. The leader walking off is the other way a logged sit ends here.
            noteStand(bot, PChar, full ? "full" : "leader");
            setResting(bot, packets, false);
            return false;
        }
        return true;
    }

    // Losing HP stands a resting character up, so a bot draining (Sublimation charging, poison) doesn't kneel into it.
    // A member under the wake line needs the healer up, not sitting.
    const bool draining = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::SublimationActivated) || PChar->getMod(xi::Mod::REGEN_DOWN) > 0;
    // full already ignores MP for a spell-less mage. Sitting again on that same tick would kneel and stand forever.
    if (low && !full && PWake == nullptr && settled && !draining && canAct(PChar))
    {
        // Still engaged, or still holding a target: /heal would be refused. Skip this tick.
        // The party pulling or fighting is the same guard think already applied before calling rest.
        if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
        {
            return false;
        }
        PChar->PAI->PathFind->Clear();
        setResting(bot, packets, true);
        // The camp packet is applied here. Log only once it stuck: rests (mp <n>%), whatever made them kneel.
        if (!PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            return true;
        }
        if (!bot.restNoted)
        {
            noteRestBars(bot, PChar, false);
        }
        return true;
    }
    return false;
}

// The mob this bot is fighting, or any other live engaged mob, is on this bot.
// Other mobs come from the zone's one target walk this tick, not a walk per caster.
auto targetedInFight(CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    if (PTarget != nullptr && PTarget->GetBattleTarget() == PChar)
    {
        return true;
    }
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (!mobTargetsReady(PChar->loc.zone))
    {
        profiledMobs(PChar->loc.zone, [](CMobEntity*) {});
    }
    const auto zone = mobAim().engaged.find(PChar->loc.zone);
    return zone != mobAim().engaged.end() && zone->second.contains(PChar->id);
}

// In a fight, a magic user with no pet out sits once MP drops below REST_FIGHT_MP_PCT and stays down until it reaches
// REST_FIGHT_STAND_PCT. A pet's perpetuation cancels the MP tick, so an avatar stays up. The party's healer stands
// sooner for healWake. A mob on this bot stands them too, an add they can sleep, and HP that is draining. Each of
// those logs a stand. A sit that started between fights is kept only when MP is already under that line.
// Out of a fight, rest() is unchanged (30% or less, then until full).
auto restInFight(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PTarget) -> bool
{
    tickprof::Span span(tickprof::Part::Rest);
    const bool resting = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    if (!resting)
    {
        // The server dropped Healing without a stand from here. The next sit has to be able to log.
        bot.restNoted = false;
        bot.fightRest = false;
    }

    const auto job = PChar->GetMJob();
    // Nothing to cast: do not disengage and sit for MP in front of the mob. Melee stays up and swings.
    if (spelllessMelee(PChar) || (PChar->PParty == nullptr && lowLevelMage(PChar)) || (!isCaster(job) && job != xi::Job::RDM) || PChar->PPet != nullptr ||
        PChar->GetMaxMP() == 0 || PTarget == nullptr)
    {
        return false;
    }

    const bool targeted = targetedInFight(PChar, PTarget);
    const bool sleepAdd = addNeedsSleep(PChar, PTarget);
    const auto mp       = PChar->GetMPP();
    const auto sitAt    = restFightMpPct();
    const auto standAt  = restFightStandPct();
    const bool tapped   = mp < sitAt && mp < standAt;
    auto*      PWake    = healWake(PChar);
    const bool draining = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::SublimationActivated) || PChar->getMod(xi::Mod::REGEN_DOWN) > 0;

    // A logged rest pairs with a stand. The fight recovery is mp, not full: they are not full, and this is not a heal.
    const auto interrupt = [&]() -> const char*
    {
        if (targeted)
        {
            return "targeted";
        }
        if (sleepAdd)
        {
            return "sleep";
        }
        if (draining)
        {
            return "draining";
        }
        return nullptr;
    };

    if (resting && bot.fightRest)
    {
        if (PWake != nullptr)
        {
            noteStand(bot, PChar, fmt::format("healing {}", memberName(PWake)));
            setResting(bot, packets, false);
            return false;
        }
        if (const char* why = interrupt())
        {
            noteStand(bot, PChar, why);
            setResting(bot, packets, false);
            return false;
        }
        if (mp >= standAt)
        {
            noteStand(bot, PChar, fmt::format("mp {}%", mp));
            setResting(bot, packets, false);
            return false;
        }
        return true;
    }

    if (resting)
    {
        // Sat down between fights. Someone already hurt: stand and say so. Otherwise a fight keeps the sit
        // only when this bot is already tapped. Anything else stands them here, with a reason.
        if (PWake != nullptr)
        {
            noteStand(bot, PChar, fmt::format("healing {}", memberName(PWake)));
            setResting(bot, packets, false);
            return false;
        }
        if (tapped && !targeted && !sleepAdd && !draining)
        {
            if (!bot.restNoted)
            {
                noteRestBars(bot, PChar, true);
            }
            bot.fightRest = true;
            return true;
        }
        noteStand(bot, PChar, interrupt() != nullptr ? interrupt() : "fight");
        setResting(bot, packets, false);
        return false;
    }

    if (tapped && !targeted && !sleepAdd && PWake == nullptr && !draining && canAct(PChar))
    {
        // The server refuses /heal while engaged. Disengage first; camp once that has landed.
        if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
        {
            if (PChar->PAI->IsEngaged())
            {
                disengage(bot, packets);
            }
            if (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr)
            {
                return true;
            }
        }

        PChar->PAI->PathFind->Clear();
        setResting(bot, packets, true);
        if (!PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            return true;
        }
        if (!bot.restNoted)
        {
            noteRestBars(bot, PChar, true);
        }
        bot.fightRest = true;
        return true;
    }
    return false;
}

// No real player in the party. withPlayer still covers the grace after one leaves, so that party does not walk back.
auto partyIsBots(const Bot& bot, const CCharEntity* PChar, const std::set<uint32>& botIds) -> bool
{
    return PChar->PParty != nullptr && !bot.withPlayer && !hasRealPlayer(PChar->PParty, botIds);
}

auto campZoneText(const CCharEntity* PChar, const xi::ZoneId zone) -> std::string
{
    if (PChar->loc.zone != nullptr && PChar->getZone() == zone)
    {
        return prettyName(PChar->loc.zone->getName());
    }
    if (auto* PZone = zoneutils::GetZone(zone)) // CZone::getName is not const
    {
        return prettyName(PZone->getName());
    }
    return "somewhere";
}

// The stay still names a mark campSpotById will not answer. A wipe must not store that point.
auto deadCampStay(const CCharEntity* PChar) -> bool;

// Copies the Pull camp while a bot-only party is dead. A raise before the homepoint drops it again.
void rememberCamp(Bot& bot, const CCharEntity* PChar, const std::set<uint32>& botIds)
{
    if (bot.returnUntil != timer::time_point{} || bot.returnCamp || !partyIsBots(bot, PChar, botIds))
    {
        return;
    }
    if (deadCampStay(PChar))
    {
        return;
    }
    if (const auto camp = campPlace(PChar))
    {
        bot.returnCamp = camp;
    }
}

// Homepoint of a bot-only party that had a camp: walk back, for at most kReturnCap. A second homepoint does not extend it.
void startReturn(Bot& bot, CCharEntity* PChar, const std::set<uint32>& botIds, const timer::time_point tick)
{
    if (bot.returnUntil != timer::time_point{})
    {
        return;
    }
    if (!partyIsBots(bot, PChar, botIds))
    {
        bot.returnCamp.reset();
        return;
    }
    // A head-out to a live replacement keeps headingOut set. A wipe return does not.
    if (!bot.headingOut && deadCampStay(PChar))
    {
        bot.returnCamp.reset();
        return;
    }
    if (!bot.returnCamp)
    {
        bot.returnCamp = campPlace(PChar);
    }
    if (!bot.returnCamp)
    {
        return;
    }
    bot.returnUntil = tick + kReturnCap;
    clearPartyArrivalGrace(PChar);
    const auto where = campZoneText(PChar, bot.returnCamp->zone);
    noteEvent(bot, fmt::format("wiped at {}, heading back", where));
    ShowInfoFmt("bots: {} is heading back to {}", PChar->getName(), where);
    // PARTY_GATHER: the leader's next pull waits for the walk back too. Off: no-op.
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        noteCampHeading(PChar->id, tick, gatherPartySize(PChar));
    }
}

// A camp a bot-only party in town is walking to. Each walker keeps a copy, so a leader arriving
// (and erasing their own entry) does not take the spot id off someone still crossing the zone.
// The party's own copy is campWalks, keyed by the camp key. remoteGoing counts that, once per party.
// spotId is set only when this walk was started for that built spot. A pilot point, a farm, or an errand stays 0.
struct Outing
{
    Place             place{};
    timer::time_point until{};
    uint32            spotId{};
    uint32            campKey{}; // 0 when this walk is not a table camp
    bool              arrived{}; // the leader has reached the spot; the party is no longer "going"
};

std::map<uint32, Outing> outings;   // char id -> this walker's copy
std::map<uint32, Outing> campWalks; // camp key -> the party's walk

auto campKeyForChar(const CCharEntity* PChar) -> uint32;

bool                                          outingZonesDirty = true;
std::unordered_map<uint16, std::vector<uint32>> outingLeadersByZone;

void noteOutingZones()
{
    outingZonesDirty = true;
}

// The leader's walk, and the same spot on every member who already copied one.
// A spot id of 0 does not wipe a spot a member stored for a real camp.
void publishOuting(CCharEntity* PChar, const Outing& outing)
{
    if (PChar == nullptr)
    {
        return;
    }
    // A new outing is a new return window. Grace from the walk being replaced does not carry.
    clearPartyArrivalGrace(PChar);
    Outing stored = outing;
    stored.campKey = campKeyForChar(PChar);
    stored.arrived = false;
    outings[PChar->id] = stored;
    if (stored.campKey != 0)
    {
        campWalks[stored.campKey] = stored;
    }
    if (stored.spotId != 0 && PChar->PParty != nullptr)
    {
        for (auto* member : PChar->PParty->members)
        {
            if (member == nullptr || member->id == PChar->id || member->objtype != TYPE_PC)
            {
                continue;
            }
            const auto it = outings.find(member->id);
            if (it == outings.end())
            {
                continue;
            }
            it->second.spotId  = stored.spotId;
            it->second.place   = stored.place;
            it->second.until   = stored.until;
            it->second.campKey = stored.campKey;
            it->second.arrived = false;
        }
    }
    noteOutingZones();
}

void ensureOutingZones()
{
    if (!outingZonesDirty)
    {
        return;
    }
    outingLeadersByZone.clear();
    for (const auto& [id, outing] : outings)
    {
        outingLeadersByZone[static_cast<uint16>(outing.place.zone)].push_back(id);
    }
    outingZonesDirty = false;
}
std::set<uint32> departSoon; // a player said to head out and this leader has no recruit row yet

// The table camp this party is on, and the offer to leave it. Keyed by a camp key this module
// assigns when the party commits. SetLeader replaces the party id; recruitFor moves partyCamp.
constexpr uint16 kNoTable = 0xFFFF;
constexpr uint8  kMoveReady = 50; // HP and MP before a party walks to the next camp
constexpr auto   kSeenFor   = std::chrono::minutes(5);
constexpr float  kCluster   = 40.0f; // campBlocked's distance: mobs this close are one spot
constexpr int    kRemoteHopWeight = 40; // zone-line hops, added to the level-fit cost. Local camps pay none of it.

// S415 R20 (PARTY_LOCAL_FIRST): a head-out's camp pickers leave out every zone marked unsafe after a wipe for this
// party (campUnsafeFor), so the next fitting camp is chosen instead of the marked one being dropped afterwards.
// S415 R28 Part B (PARTY_LOCAL_FIRST): also every camp the leader can't walk to: one its camp walks failed at (campreach,
// 30 min), and (reach) one with no on-foot walk from the leader's zone inside the hop cap (recruitFootHops, the RECRUIT_NEAR
// measure: zone lines priced as the planner prices them, dungeons open), or whose only roads are blocked
// (recruitRoadBlocked: only penalised lines; S415 R29: North Gustaberg judged on the leader's level, as the planner splits
// it). A head-out that finds
// nothing with reach on asks again with it off (the failure memory stays).
// S415 R33 (PARTY_LOCAL_FIRST): camp rows each party leader left bound-dry (pullcap::DryRows, 30 min).
pullcap::DryRows boundDryRows;

auto tickMs(const timer::time_point tick) -> std::int64_t
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(tick.time_since_epoch()).count();
}

struct CampAvoid
{
    const CCharEntity*             leader{};
    int                            level{};
    timer::time_point              tick{};
    std::map<uint16, std::int64_t> skipped{}; // zone -> ms left on its mark, for the head-out's line
    bool                           reach{};   // R28: leave out camps out of walking reach (the head-out's pickers)
    std::map<uint16, std::string>  unreach{}; // R28: zone -> why it was left out, for the head-out's line
    bool                           reachCut{}; // R28: a camp was left out for reach (not for a failed walk)

    auto avoids(const xi::ZoneId zone) -> bool
    {
        const auto left = campUnsafeFor(leader, zone, level, tick);
        if (left > 0)
        {
            skipped[static_cast<uint16>(zone)] = left;
            return true;
        }
        if (!partyLocalFirstOn() || leader == nullptr)
        {
            return false;
        }
        if (const auto failed = campWalkAvoidLeft(leader->id, zone, tick); failed > 0)
        {
            unreach[static_cast<uint16>(zone)] = fmt::format("its camp walk failed, {} min left", (failed + 59'999) / 60'000);
            return true;
        }
        if (!reach || leader->loc.zone == nullptr || leader->getZone() == zone)
        {
            return false;
        }
        // S415 R29: from where the leader stands (North Gustaberg's lowland / terrace are separate planner nodes).
        if (recruitFootHops(zone, leader->getZone(), ngStandY(leader)) < 0)
        {
            unreach[static_cast<uint16>(zone)] = "no walk inside the hop cap";
            reachCut                           = true;
            return true;
        }
        if (const auto why = recruitRoadBlocked(leader, zone); !why.empty())
        {
            unreach[static_cast<uint16>(zone)] = std::string(why);
            reachCut                           = true;
            return true;
        }
        return false;
    }

    // S415 R33: a camp row this party left bound-dry within 30 min (no A -> B -> A between two dry camps).
    auto avoidsRow(const uint16 row) const -> bool
    {
        return partyLocalFirstOn() && leader != nullptr && pullcap::dryRowLeft(boundDryRows, leader->id, row, tickMs(tick)) > 0;
    }
};

struct TablePin
{
    Place  place{};
    uint16 index{ kNoTable };
    uint8  lo{};
    uint8  hi{};
    int    inRange{};
    uint32 spotId{};
};

struct TableStay
{
    bool                           active{};
    bool                           go{}; // accepted, or a bot party ready to walk
    bool                           offered{};
    bool                           headingSaid{};
    bool                           outgrown{};
    bool                           wasBusy{};
    uint16                         index{ kNoTable };
    uint8                          lo{};
    uint8                          hi{};
    uint32                         spotId{};     // the spot this party still holds, until it arrives at the next one
    uint32                         spotNext{};   // walked to next; a pending claim while spotId stays put
    bool                           spotLogged{};
    int                            spotLive{}; // fitting prey inside the spot on the last look
    timer::time_point              spotDry{}; // no fitting prey inside the built spot since this
    // S415 R32 (PARTY_LOCAL_FIRST): spots this stay left as dry after a lift (capSpotDry): never picked again this stay, so
    // the party does not move between two dry spots and back; every spot tried: the camp is outgrown.
    std::set<uint32>               leftDry;
    bool                           capDrySaid{}; // the "looks for another camp" line for a bound-dry camp, once per stay
    timer::time_point              nextCheck{};
    std::optional<TablePin>        pin;
    std::map<uint32, timer::time_point> seen; // mob id, last time it was alive in the level window
    // S415 R35: the prey window this party camps on (partyPreyFit), set at the commit and on every watchCampLevel look.
    preywin::Fit                   fit{};
    uint32                         serial{}; // S415 R35c: this stay's number (commitTable), the below-tier hold's budget key
};

std::map<uint32, TableStay> tableStays;

auto campTableOn() -> bool;

auto stayActiveFor(const CCharEntity* PChar) -> bool
{
    if (!campTableOn() || PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return false;
    }
    const auto stay = tableStays.find(key);
    return stay != tableStays.end() && stay->second.active;
}

auto deadCampStay(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return false;
    }
    const auto stay = tableStays.find(key);
    return stay != tableStays.end() && stay->second.spotId != 0 && !campSpotById(stay->second.spotId);
}

std::set<uint32>               bandLeft;   // leave packet already sent; the party list has not dropped them yet
std::map<uint32, PartyRecruit> recruits;
std::map<uint32, timer::time_point> leadCooldown;

// party id -> first leader key, and camp zone -> leader keys. Rebuilt when a row changes.
bool                                              recruitShapeDirty = true;
std::unordered_map<uint32, uint32>                recruitPartyLeader;
std::unordered_map<uint16, std::vector<uint32>>   recruitLeadersByZone;

void rebuildRecruitShape()
{
    recruitPartyLeader.clear();
    recruitLeadersByZone.clear();
    for (const auto& [id, rec] : recruits)
    {
        if (rec.partyId != 0)
        {
            recruitPartyLeader.emplace(rec.partyId, id);
        }
        recruitLeadersByZone[static_cast<uint16>(rec.zone)].push_back(id);
    }
    recruitShapeDirty = false;
}

void ensureRecruitShape()
{
    if (recruitShapeDirty)
    {
        rebuildRecruitShape();
    }
}

// Party id -> camp key. SetLeader replaces m_PartyID, so the key is what stays, claims, and the
// party walk are stored under. recruitFor moves this row when it sees the leader change.
// campKeyForParty is defined outside this block so other files can call it. This map is visible there.
std::unordered_map<uint32, uint32> partyCamp;
uint32                             nextCampKey = 1;

auto entityById(uint32 charId) -> CCharEntity*;

auto campKeyForChar(const CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    return campKeyForParty(PChar->PParty->GetPartyID());
}

// The spot id this party's walk was started for, if a member still has the copy.
auto campKeyOnParty(const CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr)
        {
            continue;
        }
        const auto it = outings.find(member->id);
        if (it == outings.end() || it->second.campKey == 0)
        {
            continue;
        }
        if (tableStays.contains(it->second.campKey) || campWalks.contains(it->second.campKey))
        {
            return it->second.campKey;
        }
    }
    return 0;
}

void eraseCampRecords(const uint32 key)
{
    if (key == 0)
    {
        return;
    }
    tableStays.erase(key);
    campWalks.erase(key);
    releaseCampClaim(key);
}

// Drop the stay, the claim, and the party walk for this key, and every party id that pointed at it.
void dropCampKey(const uint32 key)
{
    if (key == 0)
    {
        return;
    }
    for (auto it = partyCamp.begin(); it != partyCamp.end();)
    {
        if (it->second == key)
        {
            it = partyCamp.erase(it);
        }
        else
        {
            ++it;
        }
    }
    eraseCampRecords(key);
    noteOutingZones();
}

void forgetCamp(const uint32 partyId)
{
    if (partyId == 0)
    {
        return;
    }
    const auto it = partyCamp.find(partyId);
    if (it == partyCamp.end())
    {
        return;
    }
    const auto key = it->second;
    partyCamp.erase(it);
    eraseCampRecords(key);
    noteOutingZones();
}

// Point newPartyId at the camp this party already holds. The old party id stops naming it.
void retargetCamp(const uint32 oldPartyId, const uint32 newPartyId, const CCharEntity* PChar)
{
    if (newPartyId == 0 || oldPartyId == newPartyId)
    {
        return;
    }
    uint32 key = 0;
    if (oldPartyId != 0)
    {
        if (const auto it = partyCamp.find(oldPartyId); it != partyCamp.end())
        {
            key = it->second;
        }
    }
    if (const auto walked = campKeyOnParty(PChar); walked != 0)
    {
        key = walked;
    }
    // The camp key does not change with the party id. The claim stays on that key; there is no handoff.
    if (key == 0 || campKeyForParty(newPartyId) == key)
    {
        return;
    }
    for (auto it = partyCamp.begin(); it != partyCamp.end();)
    {
        if (it->second == key)
        {
            it = partyCamp.erase(it);
        }
        else
        {
            ++it;
        }
    }
    if (const auto clash = partyCamp.find(newPartyId); clash != partyCamp.end() && clash->second != key)
    {
        eraseCampRecords(clash->second);
        partyCamp.erase(clash);
    }
    partyCamp.emplace(newPartyId, key);
}

// A party with no recruit row still has the key on a member's walk. Point the current party id at it.
void bindCampFromParty(const CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    const auto partyId = PChar->PParty->GetPartyID();
    if (partyId == 0 || campKeyForParty(partyId) != 0)
    {
        return;
    }
    const auto key = campKeyOnParty(PChar);
    if (key == 0)
    {
        return;
    }
    retargetCamp(0, partyId, PChar);
}

auto takeCampKey(const uint32 partyId) -> uint32
{
    if (partyId == 0)
    {
        return 0;
    }
    if (const auto have = campKeyForParty(partyId); have != 0)
    {
        return have;
    }
    auto key = nextCampKey++;
    if (key == 0)
    {
        key = nextCampKey++;
    }
    partyCamp.emplace(partyId, key);
    return key;
}

// The recruit row learned a new party id. Move the camp with it.
void adoptPartyId(PartyRecruit& rec, const uint32 newId, const CCharEntity* PChar)
{
    if (newId != 0 && rec.partyId != newId)
    {
        retargetCamp(rec.partyId, newId, PChar);
        rec.partyId = newId;
        noteRecruitChanged();
    }
    if (newId != 0 && campKeyForParty(newId) == 0)
    {
        bindCampFromParty(PChar);
    }
}

// End of a recruit or a dropped camp. The cached party id can be the one from before SetLeader.
void releaseCampParty(const uint32 partyId, const uint32 charId)
{
    if (partyId != 0 && campKeyForParty(partyId) != 0)
    {
        forgetCamp(partyId);
        return;
    }
    if (const auto* PChar = entityById(charId); PChar != nullptr)
    {
        if (const auto live = campKeyForChar(PChar); live != 0 && PChar->PParty != nullptr)
        {
            forgetCamp(PChar->PParty->GetPartyID());
            return;
        }
        if (const auto walked = campKeyOnParty(PChar); walked != 0)
        {
            dropCampKey(walked);
        }
    }
}

// By invitee name, so a new recruit (this leader or another) does not ask a no-show again.
// inviteAskedAt is the send time. It becomes a hold only when they never accept.
// inviteSide is the cohort at send time: 0 waits 10 minutes, a cohort waits 1.
std::map<std::string, timer::time_point> inviteAskedAt;
std::map<std::string, timer::time_point> inviteBackoffUntil;
std::map<std::string, uint8>             inviteSide;

void noteInviteAsked(const std::string& name, const timer::time_point now, const uint8 side)
{
    if (name.empty())
    {
        return;
    }
    if (const auto hold = inviteBackoffUntil.find(name); hold != inviteBackoffUntil.end() && now < hold->second)
    {
        return;
    }
    inviteSide[name]    = side;
    inviteAskedAt[name] = now;
}

void noteInviteAccepted(const std::string& name)
{
    inviteAskedAt.erase(name);
    inviteBackoffUntil.erase(name);
    inviteSide.erase(name);
}

void endHeadOut(Bot& bot, CCharEntity* PChar)
{
    if (!bot.headingOut)
    {
        return;
    }
    uint32 key = 0;
    if (const auto own = outings.find(PChar->id); own != outings.end())
    {
        key = own->second.campKey;
    }
    const auto* PLead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
    if (PLead != nullptr && PLead != PChar)
    {
        if (const auto it = outings.find(PLead->id); it != outings.end())
        {
            bot.nextHeadOut = it->second.until;
        }
        else if (key != 0)
        {
            if (const auto it = campWalks.find(key); it != campWalks.end())
            {
                bot.nextHeadOut = it->second.until;
            }
        }
    }
    outings.erase(PChar->id);
    // The leader arriving ends "a party is walking there". Members still crossing keep their own copy.
    if (key != 0 && PLead == PChar)
    {
        if (const auto it = campWalks.find(key); it != campWalks.end())
        {
            it->second.arrived = true;
        }
    }
    noteOutingZones();
    bot.headingOut = false;
    // Arrived in the zone the camp was picked in. Further recruits travel here, and the party keeps fighting.
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->loc.zone != nullptr)
    {
        if (auto* rec = recruitFor(PChar); rec != nullptr && rec->campAvg > 0 && PChar->getZone() == rec->zone)
        {
            rec->atCamp = true;
            rec->spot   = PChar->loc.p;
        }
    }
}

// A member of a party already walking out copies the leader's camp onto the return path.
void joinOuting(Bot& bot, CCharEntity* PChar, const std::set<uint32>& /*botIds*/, const timer::time_point tick)
{
    // A real player in the party still walks out with it: they said so, or the party filled to six.
    if (bot.returnUntil != timer::time_point{} || PChar->PParty == nullptr)
    {
        return;
    }
    auto* PLead = PChar->PParty->GetLeader();
    if (PLead == nullptr || PLead == PChar)
    {
        return;
    }
    // The party walk outlives the leader's own entry. A member still crossing reads that.
    const Outing* src = nullptr;
    if (const auto key = campKeyForParty(PChar->PParty->GetPartyID()); key != 0)
    {
        if (const auto it = campWalks.find(key); it != campWalks.end())
        {
            src = &it->second;
        }
    }
    const auto leadWalk = outings.find(PLead->id);
    if (src == nullptr && leadWalk != outings.end())
    {
        src = &leadWalk->second;
    }
    if (src == nullptr)
    {
        return;
    }
    const Outing copied = *src;
    if (copied.until != timer::time_point{} && tick >= copied.until)
    {
        if (copied.campKey != 0)
        {
            campWalks.erase(copied.campKey);
        }
        outings.erase(PLead->id);
        noteOutingZones();
        return;
    }
    // A remote camp has to be copied before the leader hands off, or the member never walks and then leaves.
    const bool remoteOuting = splitMode() && !zoneLocal(copied.place.zone);
    if (!remoteOuting && bot.nextHeadOut > tick)
    {
        return;
    }
    // Own copy of the spot. The leader's entry is erased when the leader arrives, and this walk is still going.
    outings[PChar->id] = copied;
    noteOutingZones();
    bot.returnCamp  = copied.place;
    bot.returnUntil = copied.until;
    bot.headingOut  = true;
}

auto averageLevel(const CCharEntity* PChar) -> int
{
    if (PChar->PParty == nullptr || PChar->PParty->members.empty())
    {
        return static_cast<int>(PChar->GetMLevel());
    }
    int sum = 0;
    for (const auto* PMember : PChar->PParty->members)
    {
        sum += static_cast<int>(PMember->GetMLevel());
    }
    const auto count = static_cast<int>(PChar->PParty->members.size());
    return (sum + count / 2) / count;
}

auto partyBusy(const CCharEntity* PChar) -> bool
{
    return PChar->PParty != nullptr && std::ranges::any_of(PChar->PParty->members, [](const CBattleEntity* PMember)
                                                           {
                                                               return PMember->isDead() || (PMember->PAI != nullptr && PMember->PAI->IsEngaged());
                                                           });
}

// Cities, and the field zones a party standing in one would reach first. Retail zone ids, the ones LSB uses.
// There is no distance between zones in this module, so "nearest" is: this zone, then this list, then any open camp.
auto neighborZones(const xi::ZoneId here) -> std::vector<xi::ZoneId>
{
    struct Row
    {
        uint16 zone;
        uint16 near[4];
    };
    static constexpr Row rows[] = {
        { 230, { 100, 101, 102, 140 } }, { 231, { 100, 101, 102, 140 } }, { 232, { 100, 101, 102, 140 } }, { 233, { 100, 101, 102, 140 } },
        { 234, { 106, 107, 108, 172 } }, { 235, { 106, 107, 108, 172 } }, { 236, { 106, 107, 108, 109 } }, { 237, { 106, 107, 108, 172 } },
        { 238, { 115, 116, 117, 145 } }, { 239, { 115, 116, 117, 192 } }, { 240, { 115, 116, 117, 118 } }, { 241, { 115, 116, 117, 145 } },
        { 242, { 115, 116, 117, 192 } }, { 243, { 105, 110, 120, 119 } }, { 244, { 105, 110, 120, 119 } }, { 245, { 110, 105, 120, 119 } },
        { 246, { 120, 110, 105, 119 } },
    };
    std::vector<xi::ZoneId> zones;
    const auto id = static_cast<uint16>(here);
    for (const auto& row : rows)
    {
        if (row.zone == id)
        {
            for (const auto zoneId : row.near)
            {
                zones.push_back(static_cast<xi::ZoneId>(zoneId));
            }
            break;
        }
    }
    return zones;
}

// Starting areas, and the three fields beside them, are solo and duo below 10. Not a party camp.
auto partyCampZone(const uint16 zone) -> bool
{
    if (inStartingArea(static_cast<xi::ZoneId>(zone)))
    {
        return false;
    }
    return zone != 102 && zone != 108 && zone != 117;
}

// A 76-99 row is invisible while LEVEL_CAP is 75. A zone that only has one of those
// used to have no row, and the local camp was kept.
auto campRowSeen(const camps::Camp& row) -> bool
{
    return !camps::levelcapRow(row) || levelCap() > 75;
}

// A party row in the camp table. Starter fields are not camps, and neither is a zone with no row.
// level >= 0: a 76+ row does not list the zone for a character still under 76. The arrival
// wait must not treat Gusgen as a camp handoff for a level-25 party.
auto listedCamp(const uint16 zone, const int level = -1) -> bool
{
    if (!partyCampZone(zone))
    {
        return false;
    }
    for (const auto& row : camps::kCamps)
    {
        if (row.zone != zone || !campRowSeen(row))
        {
            continue;
        }
        if (level >= 0 && camps::levelcapRow(row) && level < 76)
        {
            continue;
        }
        return true;
    }
    return false;
}

// Parties on this map already walking to a remote zone. Pulls never include that zone, so the outing is the crowd.
// One camp key is one party. Member copies of that walk are not parties.
auto remoteGoing(const xi::ZoneId zone, const uint32 exceptLeader) -> int
{
    ensureOutingZones();
    const auto now = timer::now();
    if (auto* PExcept = entityById(exceptLeader); PExcept != nullptr)
    {
        recruitFor(PExcept);
    }
    const auto selfKey = campKeyForChar(entityById(exceptLeader));
    int        n       = 0;
    std::unordered_set<uint32> seen;
    const auto countKey = [&](const uint32 key, const Outing& outing)
    {
        if (key == 0 || key == selfKey || outing.arrived || outing.place.zone != zone)
        {
            return;
        }
        if (outing.until != timer::time_point{} && now >= outing.until)
        {
            return;
        }
        if (seen.insert(key).second)
        {
            ++n;
        }
    };
    for (const auto& [key, outing] : campWalks)
    {
        countKey(key, outing);
    }
    for (const auto& [id, outing] : outings)
    {
        if (outing.campKey != 0)
        {
            // The leader arriving marks the party walk, not the copies. Those copies are not another party.
            if (const auto walk = campWalks.find(outing.campKey); walk != campWalks.end() && walk->second.arrived)
            {
                continue;
            }
            countKey(outing.campKey, outing);
            continue;
        }
        if (id == exceptLeader || outing.place.zone != zone)
        {
            continue;
        }
        if (outing.until != timer::time_point{} && now >= outing.until)
        {
            continue;
        }
        if (ownerPartyId(id) != 0 && !leadsItsParty(id))
        {
            continue;
        }
        ++n;
    }
    return n;
}

// The built spot of this row with room, nearest to where this character enters the zone.
// A party takes a spot with nobody on it. A solo takes one with no party and fewer than four solos.
// Empty when the row has no spots, or every spot is at the cap (the caller keeps the old cluster).
auto pickCampSpot(CCharEntity* PChar, const uint16 row, const uint32 exceptId, const bool party) -> std::optional<camps::Spot>
{
    const auto spots = campSpotsForRow(row);
    if (spots.empty() || PChar == nullptr)
    {
        return std::nullopt;
    }
    const auto zone = static_cast<xi::ZoneId>(spots.front().zone);
    position_t from{};
    bool       have = false;
    if (PChar->loc.zone != nullptr && PChar->getZone() == zone)
    {
        from = PChar->loc.p;
        have = true;
    }
    else if (PChar->loc.zone != nullptr)
    {
        if (const auto approach = zoneReach(PChar->getZone(), zone))
        {
            from = approach->land;
            have = true;
        }
    }
    // A GM mark is taken before any built spot at this band, even when the built spot is closer.
    // A full mark falls through to the built spots. With no marks this is the nearest built spot.
    const camps::Spot* bestGm    = nullptr;
    const camps::Spot* bestBuilt = nullptr;
    float              distGm    = 0.0f;
    float              distBuilt = 0.0f;
    for (const auto& spot : spots)
    {
        if (spot.id == exceptId || !campSpotFree(spot.id, PChar->id, party))
        {
            continue;
        }
        const float away = have ? distance(from, spot.center) : 0.0f;
        if (campSpotIsGm(spot.id))
        {
            if (bestGm == nullptr || away < distGm)
            {
                bestGm = &spot;
                distGm = away;
            }
        }
        else if (bestBuilt == nullptr || away < distBuilt)
        {
            bestBuilt = &spot;
            distBuilt = away;
        }
    }
    const camps::Spot* best = bestGm != nullptr ? bestGm : bestBuilt;
    // best points into spots, which dies with this function. Copy it out.
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return *best;
}

// A camp this process does not run. Ranked by how far the zone lines are, then by how close the band sits to the level.
// Any loaded camp findCamps already accepted beats these: that camp's mobs are in the level window, so its fit cost is 0.
struct RemoteCamp
{
    Place  place{};
    int    hops{};
    int    grow{};
    uint16 index{ kNoTable };
    uint8  lo{};
    uint8  hi{};
    uint32 spotId{};
    uint16 targets{};
};

auto leavingMeetTown(const CCharEntity* PLeader) -> bool;

// why (optional): PARTY_GATHER's reason for the camp returned, from the remote list. With the switch
// on and the party leaving its meet town, a present-day remote camp beats a [S] one; only [S] fits:
// it stays. Off: the ranking is 54082621's and why is Off.
auto bestRemoteCamp(CCharEntity* PLeader, const int level, const uint16 exceptIndex, PastCampWhy* why = nullptr, CampAvoid* avoid = nullptr)
    -> std::optional<RemoteCamp>
{
    tickprof::Span camp(tickprof::Part::Camp);
    if (!splitMode() || PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return std::nullopt;
    }
    const auto from = PLeader->getZone();
    struct Ranked
    {
        RemoteCamp camp{};
        int        going{};
        int        score{};
    };
    std::vector<Ranked> ranked;
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        if (index == exceptIndex)
        {
            continue;
        }
        const auto& row = camps::kCamps[index];
        if (!campRowSeen(row) || level < static_cast<int>(row.lo) || level > static_cast<int>(row.hi) || afterEra(row.zone) || !partyCampZone(row.zone))
        {
            continue;
        }
        const auto zone = static_cast<xi::ZoneId>(row.zone);
        if (zoneLocal(zone) || (avoid != nullptr && avoid->avoids(zone)))
        {
            continue;
        }
        const auto port = zonePort(zone);
        if (port == 0 || port == mapPort())
        {
            continue;
        }
        const auto approach = zoneReach(from, zone);
        if (!approach || campBlocked(zone, approach->land, PLeader->id))
        {
            continue;
        }
        position_t stood    = approach->land;
        uint32     spotId   = 0;
        uint16     targets  = 0;
        if (const auto spot = pickCampSpot(PLeader, index, 0, true))
        {
            stood   = spot->center;
            spotId  = spot->id;
            targets = spot->targets;
        }
        const int mid   = (static_cast<int>(row.lo) + static_cast<int>(row.hi)) / 2;
        const int grow  = mid > level ? mid - level : 100 + (level - mid);
        const int score = approach->hops * kRemoteHopWeight + grow;
        const int going = remoteGoing(zone, PLeader->id);
        ranked.push_back(Ranked{ RemoteCamp{ Place{ zone, stood }, approach->hops, grow, index, row.lo, row.hi, spotId, targets }, going, score });
    }
    const bool gather  = partyGatherOn();
    const auto listWhy = preferPresentRows(gather, gather && leavingMeetTown(PLeader), ranked,
                                           [](const Ranked& r) { return pastZone(r.camp.place.zone); });
    if (ranked.empty())
    {
        return std::nullopt;
    }
    std::ranges::sort(ranked, [](const Ranked& a, const Ranked& b)
                      {
                          if (a.going != b.going)
                          {
                              return a.going < b.going;
                          }
                          if (a.score != b.score)
                          {
                              return a.score < b.score;
                          }
                          return a.camp.index < b.camp.index;
                      });
    // Two camps within one hop of each other, and the same crowd, both get used.
    std::size_t which = 0;
    if (ranked.size() >= 2 && ranked[1].going == ranked[0].going && ranked[1].score - ranked[0].score <= kRemoteHopWeight)
    {
        which = xirand::GetRandomNumber<std::size_t>(2);
    }
    if (why != nullptr)
    {
        *why = returnedCampWhy(listWhy, gather && pastZone(ranked[which].camp.place.zone));
    }
    return ranked[which].camp;
}

// True when a loaded camp is still inside a table band for this level, or findCamps kept a camp
// whose zone has no row. Past every listed local hi, a remote band can win.
auto localRowCovers(const std::vector<Place>& open, const int level) -> bool
{
    for (const auto& camp : open)
    {
        const auto zone   = static_cast<uint16>(camp.zone);
        bool       listed = false;
        for (const auto& row : camps::kCamps)
        {
            if (row.zone != zone)
            {
                continue;
            }
            // A 76+ row does not list the zone for a party still in the classic range.
            // Gusgen's only row is 80-86; a level-25 camp there stays local.
            if (!campRowSeen(row) || (camps::levelcapRow(row) && level < 76))
            {
                continue;
            }
            listed = true;
            if (level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi) && partyCampZone(row.zone))
            {
                return true;
            }
        }
        if (!listed)
        {
            return true;
        }
    }
    return false;
}

// Average level, mobs from findCamps at that level. Skip a spot another party is already camped on. Prefer this zone, then a neighbor.
// PARTY_GATHER: why the last party camp pick kept or dropped the [S] camps. startHeadOut logs it.
auto lastPastCampWhy() -> PastCampWhy&
{
    static thread_local PastCampWhy why = PastCampWhy::Off;
    return why;
}

// The leader is standing in its band's meet town (the party formed there). Off: never asked.
auto leavingMeetTown(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return false;
    }
    const auto* rec = recruitFor(PLeader);
    return rec != nullptr && static_cast<uint16>(rec->meetTown) != 0 && PLeader->getZone() == rec->meetTown;
}

// Drops the [S] zones from a camp list when PARTY_GATHER is on, the party is leaving its meet
// town, and a present-day camp is also on the list. zoneOf reads a row's zone. Off: untouched, Off.
template <typename T, typename ZoneOf>
auto preferPresentCamps(const CCharEntity* PLeader, std::vector<T>& rows, ZoneOf zoneOf) -> PastCampWhy
{
    const bool on = partyGatherOn();
    return preferPresentRows(on, on && leavingMeetTown(PLeader), rows, [&](const T& row) { return pastZone(zoneOf(row)); });
}

auto rowPrey(uint16 index) -> const preywin::RowPrey*;

// S415 R35 (PARTY_LOCAL_FIRST): a zone whose table row for this level has spawned prey, none of it inside the party's
// window: findCamps' fallback must not send the party there either (its mobs near the level are what the row left out,
// e.g. Valkurm's linking flock bats for a no-healer avg-11 party).
auto preyRejectsZone(const xi::ZoneId zone, const int level, const preywin::Fit& fit) -> bool
{
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        const auto& row = camps::kCamps[index];
        if (static_cast<xi::ZoneId>(row.zone) != zone || !campRowSeen(row) || level < static_cast<int>(row.lo) || level > static_cast<int>(row.hi))
        {
            continue;
        }
        if (const auto* prey = rowPrey(index); prey != nullptr && !preywin::preyFits(*prey, fit))
        {
            return true;
        }
    }
    return false;
}

auto pickPartyCamp(CCharEntity* PLeader, const uint8 level, CampAvoid* avoid = nullptr) -> std::optional<Place>
{
    tickprof::Span camp(tickprof::Part::Camp);
    std::vector<Place> open;
    // S415 R35: only with the avoid list (not a farm's pick).
    const bool                  preyTest = partyLocalFirstOn() && avoid != nullptr;
    const auto                  fit      = partyPreyFit(PLeader, static_cast<int>(level));
    std::map<xi::ZoneId, bool>  rejects;
    // Loaded camps. A zone on another map is not in findCamps. bestRemoteCamp ranks those by hops and level fit.
    for (const auto& camp : findCamps(level))
    {
        if (zoneLocal(camp.zone) && partyCampZone(static_cast<uint16>(camp.zone)) && !campBlocked(camp.zone, camp.pos, PLeader->id) &&
            (avoid == nullptr || !avoid->avoids(camp.zone)))
        {
            if (preyTest)
            {
                const auto [it, fresh] = rejects.try_emplace(camp.zone, false);
                if (fresh)
                {
                    it->second = preyRejectsZone(camp.zone, static_cast<int>(level), fit);
                }
                if (it->second)
                {
                    continue;
                }
            }
            open.push_back(camp);
        }
    }
    auto& why = lastPastCampWhy();
    why       = PastCampWhy::Off;
    const auto partyLevel = static_cast<int>(level);
    // One map never asks. Split: a local mob camp wins while its table row still covers the level.
    // The coverage test reads the whole local list, before PARTY_GATHER drops any [S] camp.
    if (open.empty() || (splitMode() && !localRowCovers(open, partyLevel)))
    {
        // PARTY_GATHER: the remote pick prefers a present-day camp too, and names its own reason.
        if (const auto remote = bestRemoteCamp(PLeader, partyLevel, kNoTable, &why, avoid))
        {
            return remote->place;
        }
        if (open.empty())
        {
            return std::nullopt;
        }
    }
    // PARTY_GATHER, leaving the meet town: a present-day camp beats a [S] one. Off: unchanged.
    // Whatever camp inZone returns below comes from this list: present-day when [S] was dropped,
    // [S] when only [S] fit, and the reason says the same.
    why = preferPresentCamps(PLeader, open, [](const Place& row) { return row.zone; });

    const auto inZone = [&](const xi::ZoneId zone) -> std::optional<Place>
    {
        std::vector<Place> spots;
        for (const auto& camp : open)
        {
            if (camp.zone == zone)
            {
                spots.push_back(camp);
            }
        }
        if (spots.empty())
        {
            return std::nullopt;
        }
        if (PLeader->loc.zone != nullptr && PLeader->getZone() == zone)
        {
            const Place* best = &spots.front();
            auto          dist = distance(PLeader->loc.p, best->pos);
            for (const auto& camp : spots)
            {
                if (const auto away = distance(PLeader->loc.p, camp.pos); away < dist)
                {
                    best = &camp;
                    dist = away;
                }
            }
            return *best;
        }
        return spots[xirand::GetRandomNumber<std::size_t>(spots.size())];
    };

    if (PLeader->loc.zone != nullptr)
    {
        if (auto here = inZone(PLeader->getZone()))
        {
            return here;
        }
        for (const auto zone : neighborZones(PLeader->getZone()))
        {
            if (auto camp = inZone(zone))
            {
                return camp;
            }
        }
    }

    std::map<xi::ZoneId, int> count;
    for (const auto& camp : open)
    {
        count[camp.zone]++;
    }
    xi::ZoneId bestZone = open.front().zone;
    int        bestN    = 0;
    for (const auto& [zone, n] : count)
    {
        if (n > bestN)
        {
            bestN    = n;
            bestZone = zone;
        }
    }
    return inZone(bestZone);
}

auto campTableOn() -> bool
{
    return settingOr<bool>("bots.CAMP_TABLE", true);
}

auto moveEvery() -> timer::duration
{
    const auto seconds = settingOr<uint32>("bots.CAMP_MOVE_CHECK_SECONDS", 60);
    return std::chrono::seconds(seconds == 0 ? 60 : seconds);
}

auto entityById(uint32 charId) -> CCharEntity*;

// The stay follows the camp key. recruitFor moves partyCamp onto the party id this character has now.
auto stayOf(const uint32 charId) -> TableStay*
{
    auto* PChar = entityById(charId);
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    // One lookup must not re-enter while the move is in progress.
    static bool syncing = false;
    if (!syncing)
    {
        syncing = true;
        recruitFor(PChar);
        syncing = false;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return nullptr;
    }
    const auto it = tableStays.find(key);
    return it == tableStays.end() ? nullptr : &it->second;
}

// The walk to stay->spotNext ended before the party arrived. Drop that pending claim and
// keep the spot they are standing on, so the claim and stay->spotId name the same spot.
void keepStoodClaim(CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return;
    }
    auto* stay = stayOf(PChar->id);
    if (stay == nullptr || stay->spotNext == 0)
    {
        return;
    }
    const auto stood = stay->spotId;
    stay->spotNext   = 0;
    const auto key   = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return;
    }
    const auto owner = CampClaims::Owner::party(key);
    // Drop the pending next. A confirmed spot underfoot stays. Re-claim when that confirmed
    // spot is not the one the stay names, including a hold left behind on a refused commit.
    // A refusal drops the mismatched hold. The stay then names no spot, so nothing walks there.
    // Admit only when the cut will reclaim, so a match does not wipe the leader's solo claim.
    const auto predicted = stoodFix(standingAfterCut(campClaims(), owner), stood);
    const bool canReclaim = predicted == StoodFix::Reclaim && stood != 0 && partySpotOpen(PChar->id, stood, key);
    if (keepStoodRepair(campClaims(), owner, stood, canReclaim) == StoodKeep::Cleared)
    {
        stay->spotId = 0;
    }
}

void erasePartyStay(CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (PChar->PParty != nullptr)
    {
        if (const auto partyId = PChar->PParty->GetPartyID(); partyId != 0 && campKeyForParty(partyId) != 0)
        {
            forgetCamp(partyId);
            return;
        }
    }
    if (const auto walked = campKeyOnParty(PChar); walked != 0)
    {
        dropCampKey(walked);
        return;
    }
    if (const auto it = outings.find(PChar->id); it != outings.end() && it->second.campKey != 0)
    {
        dropCampKey(it->second.campKey);
    }
}

// A built spot is a point, so the party walks onto it. The old camp was a loose cluster and stopped 30 yalms out.
auto campArriveNear(const CCharEntity* PChar) -> float
{
    if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() != nullptr)
    {
        if (const auto* stay = stayOf(PChar->PParty->GetLeader()->id); stay != nullptr && (stay->spotId != 0 || stay->spotNext != 0))
        {
            return kPreyNear;
        }
    }
    return kHeadOutNear;
}

// The spot id stored on this character's own outing. 0 is a walk that was not started for a built spot.
auto headOutSpot(const CCharEntity* PChar) -> uint32
{
    if (PChar == nullptr)
    {
        return 0;
    }
    const auto own = outings.find(PChar->id);
    return own == outings.end() ? 0 : own->second.spotId;
}

// The head-out copied the spot center before this zone was loaded, so it was never snapped.
// Re-read the spot (that snaps it) and aim the walk there, only when this walk was started for that spot.
// A pilot point or an errand in the same zone keeps the point it was given. A center the mesh cannot
// reach keeps the old 30 yalm arrival. Refusing the path at the zone line is not arrival.
auto refreshCampStand(Bot& bot, CCharEntity* PChar) -> float
{
    const float plain = campArriveNear(PChar);
    // A wipe-return is the zone, not a spot. Leave that stand where it was set.
    if (!bot.headingOut || PChar == nullptr || !bot.returnCamp || PChar->PParty == nullptr || PChar->PParty->GetLeader() == nullptr)
    {
        return plain;
    }
    const auto* stay = stayOf(PChar->PParty->GetLeader()->id);
    if (stay == nullptr || (stay->spotId == 0 && stay->spotNext == 0))
    {
        return plain;
    }
    const uint32 want = stay->spotNext != 0 ? stay->spotNext : stay->spotId;
    const auto   spot = campSpotById(want);
    if (!spot || static_cast<xi::ZoneId>(spot->zone) != bot.returnCamp->zone || headOutSpot(PChar) != want)
    {
        return plain;
    }
    bot.returnCamp->pos = spot->center;
    if (const auto outing = outings.find(PChar->id); outing != outings.end() && outing->second.place.zone == bot.returnCamp->zone)
    {
        outing->second.place.pos = spot->center;
        if (outing->second.campKey != 0)
        {
            if (const auto party = campWalks.find(outing->second.campKey); party != campWalks.end() && party->second.place.zone == bot.returnCamp->zone)
            {
                party->second.place.pos = spot->center;
            }
        }
    }
    if (PChar->loc.zone == nullptr || PChar->getZone() != bot.returnCamp->zone)
    {
        return plain;
    }
    auto* mesh = PChar->loc.zone->navMesh();
    if (mesh != nullptr && !mesh->validPosition(spot->center))
    {
        return kHeadOutNear;
    }
    return kPreyNear;
}

auto tableGoing(const uint32 leaderId) -> bool
{
    const auto* stay = stayOf(leaderId);
    return stay != nullptr && stay->go && stay->pin.has_value();
}

// packetName is the template key, unless the yaml set display_name. name is the script, which defaults to that key
// and is often the key with a variant suffix taken off. Job splits keep the key as the packet name, so Ghoul_blm and
// Ghoul_war stay distinct. A suffix match is only when both strings were rewritten to the same base.
auto matchesToken(const CMobEntity* PMob, const std::string_view token) -> bool
{
    if (PMob == nullptr || token.empty())
    {
        return false;
    }
    const std::string_view packet = PMob->packetName;
    const std::string_view script = PMob->getName();
    if (packet == token || script == token)
    {
        return true;
    }
    if (packet.empty() || packet != script)
    {
        return false;
    }
    return token.size() > packet.size() + 1 && token.starts_with(packet) && token[packet.size()] == '_';
}

auto matchesTargets(const CMobEntity* PMob, std::string_view targets) -> bool
{
    while (!targets.empty())
    {
        const auto cut   = targets.find(',');
        const auto token = targets.substr(0, cut);
        if (matchesToken(PMob, token))
        {
            return true;
        }
        if (cut == std::string_view::npos)
        {
            break;
        }
        targets.remove_prefix(cut + 1);
    }
    return false;
}

// A mob that spawns in a pack: a mob party of two or more (linkBeside's precondition; the flock bats of Valkurm).
auto packedMob(const CMobEntity* PMob) -> bool
{
    // R39: this LSB puts every linking mob of a family into ONE zone-wide mob party (zone_entities.cpp ~385-428), so "in
    // a mob party of 2+" marks every Hill_Lizard / Sand_Hare in Valkurm as a pack and camp choice dropped them all
    // (41.5.22: "skips camp Valkurm Dunes: no prey ... floor 18"). Whether a mob would actually link is a proximity
    // question, answered at pull time (pickTarget's linkersBeside / partyready::linkRule, linksNone). Camp choice and
    // spot liveness no longer treat a linking family as a pack.
    (void)PMob;
    return false;
}

// A live normal mob of a camp target inside the party's prey window. S415 R35: the window is the party's
// (partyPreyFit: its con window cut at its own caps; packs only for a full party with a healer), not the fixed
// average +1..+5 band that sent capped parties to camps they could not pull (PARTY_LOCAL_FIRST off: that band still).
auto campMob(const CMobEntity* PMob, const std::string_view targets, const preywin::Fit& fit) -> bool
{
    if (PMob == nullptr || PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr || !PMob->isAlive() || PMob->PAI == nullptr || !PMob->PAI->IsSpawned())
    {
        return false;
    }
    return preywin::mobFits(fit, static_cast<int>(PMob->GetMLevel()), packedMob(PMob)) && matchesTargets(PMob, targets);
}

// S415 R35: each camp row's prey as spawned in its zone (normal mobs with a spawn point, every one in the zone's list,
// up or not): one Family per listed target that spawns there, with its level span and whether it comes in packs. Built
// once, the first time the zone has mobs on this process (a zone not loaded here, or not filled yet, answers nullptr and
// is asked again later). A listed target that does not spawn there is left out.
auto rowPrey(const uint16 index) -> const preywin::RowPrey*
{
    static std::array<std::optional<preywin::RowPrey>, camps::kCamps.size()> cache;
    if (index >= camps::kCamps.size())
    {
        return nullptr;
    }
    auto& slot = cache[index];
    if (slot)
    {
        return &*slot;
    }
    const auto& row   = camps::kCamps[index];
    auto*       PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(row.zone));
    if (PZone == nullptr)
    {
        return nullptr;
    }
    std::vector<preywin::Family> fams;
    for (auto targets = row.targets; !targets.empty();)
    {
        const auto cut = targets.find(',');
        fams.push_back(preywin::Family{ targets.substr(0, cut), 0, 0, false, 0 });
        if (cut == std::string_view::npos)
        {
            break;
        }
        targets.remove_prefix(cut + 1);
    }
    int seen = 0;
    snapshotMobs(PZone,
                 [&](CMobEntity* PMob)
                 {
                     if (PMob == nullptr)
                     {
                         return;
                     }
                     ++seen;
                     if (PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr || (PMob->m_SpawnPoint.x == 0.0f && PMob->m_SpawnPoint.z == 0.0f))
                     {
                         return;
                     }
                     for (auto& fam : fams)
                     {
                         if (!matchesToken(PMob, fam.name))
                         {
                             continue;
                         }
                         const int lo = static_cast<int>(PMob->m_minLevel);
                         const int hi = std::max(lo, static_cast<int>(PMob->m_maxLevel));
                         fam.lo       = fam.spawns == 0 ? lo : std::min(fam.lo, lo);
                         fam.hi       = fam.spawns == 0 ? hi : std::max(fam.hi, hi);
                         fam.packed   = fam.packed || packedMob(PMob);
                         ++fam.spawns;
                         break;
                     }
                 });
    if (seen == 0)
    {
        return nullptr; // no mob list yet (lazy loading): not cached
    }
    std::erase_if(fams, [](const preywin::Family& fam) { return fam.spawns == 0; });
    slot = preywin::RowPrey{ std::move(fams) };
    return &*slot;
}

auto partyRested(const CCharEntity* PChar) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember->GetHPP() < kMoveReady || (PMember->GetMaxMP() > 0 && PMember->GetMPP() < kMoveReady))
        {
            return false;
        }
    }
    return true;
}

void noteSeen(TableStay& stay, CZone* PZone, const timer::time_point tick)
{
    if (PZone == nullptr || stay.index >= camps::kCamps.size())
    {
        return;
    }
    const auto targets = camps::kCamps[stay.index].targets;
    const auto box     = stay.spotId != 0 ? campSpotById(stay.spotId) : std::nullopt;
    // A removed mark, or any mark while CAMP_SPOTS is off, does not resolve. Counting every
    // target in the zone would keep the party here. An empty look is what the dry clock moves on.
    if (stay.spotId != 0 && !box)
    {
        stay.seen.clear();
        stay.spotLive = 0;
        return;
    }
    int        live    = 0;
    snapshotLive(PZone,
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr || (box && distance(box->center, PMob->loc.p) > box->radius))
            {
                return;
            }
            if (campMob(PMob, targets, stay.fit))
            {
                stay.seen[PMob->id] = tick;
                ++live;
            }
        });
    stay.spotLive = live;
    for (auto it = stay.seen.begin(); it != stay.seen.end();)
    {
        if (tick - it->second > kSeenFor)
        {
            it = stay.seen.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

// A loaded zone, or one this process manages and has not loaded yet. Unloaded zones have no mobs to stand on.
auto zoneLocal(const uint16 zoneId, const std::set<xi::ZoneId>& managed) -> bool
{
    const auto zone = static_cast<xi::ZoneId>(zoneId);
    return zoneutils::GetZone(zone) != nullptr || managed.contains(zone);
}

// The densest group of these mobs, stood off the middle the way a prey spot stands off one spawn.
auto clusterSpot(const CCharEntity* PLeader, const xi::ZoneId zone, const std::vector<position_t>& spots) -> std::optional<position_t>
{
    if (spots.empty())
    {
        return std::nullopt;
    }

    const bool here = PLeader->loc.zone != nullptr && PLeader->getZone() == zone;
    struct Seed
    {
        std::size_t at{};
        int         count{};
        float       dist{};
    };
    std::vector<Seed> seeds;
    seeds.reserve(spots.size());
    for (std::size_t i = 0; i < spots.size(); ++i)
    {
        int count = 0;
        for (const auto& spot : spots)
        {
            if (distance(spots[i], spot) <= kCluster)
            {
                ++count;
            }
        }
        const float dist = here ? distance(PLeader->loc.p, spots[i]) : 0.0f;
        seeds.push_back(Seed{ i, count, dist });
    }
    std::ranges::sort(seeds, [](const Seed& a, const Seed& b)
                      {
                          if (a.count != b.count)
                          {
                              return a.count > b.count;
                          }
                          return a.dist < b.dist;
                      });

    for (const auto& seed : seeds)
    {
        float x = 0.0f;
        float y = 0.0f;
        float z = 0.0f;
        int   n = 0;
        for (const auto& spot : spots)
        {
            if (distance(spots[seed.at], spot) <= kCluster)
            {
                x += spot.x;
                y += spot.y;
                z += spot.z;
                ++n;
            }
        }
        if (n == 0)
        {
            continue;
        }
        position_t mid = spots[seed.at];
        mid.x          = x / static_cast<float>(n);
        mid.y          = y / static_cast<float>(n);
        mid.z          = z / static_cast<float>(n);
        const auto stood = spotNear(zone, mid, 5.0f, 25.0f, true).point;
        if (!campBlocked(zone, stood, PLeader->id))
        {
            return stood;
        }
    }
    return std::nullopt;
}

// A free built spot that has live prey inside its radius, nearest to where this character enters.
// exceptId is the spot being left, so a dry move does not pick it again.
// dry: another spot is free and none of those have prey. The caller skips the row. All full is not dry:
// that still falls through to the old cluster.
struct LiveSpot
{
    bool                       dry{ false };
    std::optional<camps::Spot> spot;
    int                        live{};
    std::vector<position_t>    prey; // every fitting mob in the zone, so a later cluster check does not scan again
};

// beside, when set, walks a mob's party. It is asked only of a mob inside a free spot that
// could still win, after the cheap fit has already counted that spot. nullptr keeps the old count.
template <typename Fit>
auto pickLiveSpot(const CCharEntity* PChar, CZone* PZone, const std::vector<camps::Spot>& built, const bool party, Fit&& fit, const uint32 exceptId = 0,
                  bool (*beside)(CMobEntity*) = nullptr) -> LiveSpot
{
    LiveSpot out;
    if (built.empty() || PChar == nullptr || PZone == nullptr)
    {
        return out;
    }
    struct PreyAt
    {
        CMobEntity* mob{};
        position_t  pos{};
    };
    std::vector<PreyAt> held;
    snapshotLive(PZone,
        [&](CMobEntity* PMob)
        {
            if (PMob != nullptr && fit(PMob))
            {
                held.push_back(PreyAt{ PMob, PMob->loc.p });
            }
        });
    const auto zone = static_cast<xi::ZoneId>(built.front().zone);
    std::optional<position_t> from;
    if (PChar->loc.zone != nullptr && PChar->getZone() == zone)
    {
        from = PChar->loc.p;
    }
    else if (PChar->loc.zone != nullptr)
    {
        if (const auto approach = zoneReach(PChar->getZone(), zone))
        {
            from = approach->land;
        }
    }
    // Marks with prey win before a built spot, even a closer one. A dry mark does not hide a
    // built spot that has prey. dry is unchanged: some spot was free and none of those had prey.
    bool                       open      = false;
    float                      gmAway    = 0.0f;
    float                      plainAway = 0.0f;
    int                        gmLive    = 0;
    int                        plainLive = 0;
    std::optional<camps::Spot> gm;
    std::optional<camps::Spot> plain;
    for (const auto& spot : built)
    {
        if (spot.id == exceptId || !campSpotFree(spot.id, PChar->id, party))
        {
            continue;
        }
        open = true;
        int n = 0;
        for (const auto& one : held)
        {
            if (distance(spot.center, one.pos) <= spot.radius)
            {
                ++n;
            }
        }
        if (n == 0)
        {
            continue;
        }
        const float away = from ? distance(*from, spot.center) : 0.0f;
        if (beside != nullptr)
        {
            const bool mark = campSpotIsGm(spot.id);
            // A nearer spot already won. Do not walk this spot's parties.
            if ((mark && gm && away >= gmAway) || (!mark && (gm || (plain && away >= plainAway))))
            {
                continue;
            }
            n = 0;
            for (const auto& one : held)
            {
                if (distance(spot.center, one.pos) > spot.radius || beside(one.mob))
                {
                    continue;
                }
                ++n;
                break;
            }
            if (n == 0)
            {
                continue;
            }
        }
        if (campSpotIsGm(spot.id))
        {
            if (!gm || away < gmAway)
            {
                gm      = spot;
                gmLive  = n;
                gmAway  = away;
            }
        }
        else if (!plain || away < plainAway)
        {
            plain     = spot;
            plainLive = n;
            plainAway = away;
        }
    }
    if (gm)
    {
        out.spot = gm;
        out.live = gmLive;
    }
    else if (plain)
    {
        out.spot = plain;
        out.live = plainLive;
    }
    out.prey.reserve(held.size());
    for (const auto& one : held)
    {
        out.prey.push_back(one.pos);
    }
    out.dry = open && !out.spot;
    return out;
}

// The next built spot of this row that is free and has live camp prey. Empty when every other opening is dry or full.
auto pickLivePartySpot(CCharEntity* PChar, const uint16 row, const uint32 exceptId, const std::set<uint32>* leftDry = nullptr) -> std::optional<camps::Spot>
{
    if (PChar == nullptr || row >= camps::kCamps.size())
    {
        return std::nullopt;
    }
    const auto& campRow = camps::kCamps[row];
    auto*       PZone   = zoneutils::GetZone(static_cast<xi::ZoneId>(campRow.zone));
    if (PZone == nullptr)
    {
        return std::nullopt;
    }
    const auto fit   = partyPreyFit(PChar, averageLevel(PChar)); // S415 R35
    auto       built = campSpotsForRow(row);
    if (leftDry != nullptr)
    {
        pullcap::dropTriedSpots(built, *leftDry); // S415 R32: not back to a spot this stay left dry
    }
    const auto pick = pickLiveSpot(PChar, PZone, built, true, [&](CMobEntity* PMob) { return campMob(PMob, campRow.targets, fit); }, exceptId);
    return pick.spot;
}

// S415 R35: "<leader>'s party skips camp <zone>: no prey in lv<a>-<b> (floor <f>)", once per leader and row per 30 min.
void sayPreySkip(const CCharEntity* PLeader, const uint16 index, const preywin::Fit& fit, const preywin::RowPrey& prey, const timer::time_point tick)
{
    static std::map<std::pair<uint32, uint16>, timer::time_point> said;
    auto& at = said[{ PLeader->id, index }];
    if (at != timer::time_point{} && tick - at < std::chrono::minutes(30))
    {
        return;
    }
    at = tick;
    if (said.size() > 4096)
    {
        std::erase_if(said, [&](const auto& row) { return tick - row.second > std::chrono::minutes(30); });
    }
    ShowInfoFmt("bots: {}'s party skips camp {}: no prey in lv{}-{} (floor {}{})", PLeader->getName(),
                campZoneText(PLeader, static_cast<xi::ZoneId>(camps::kCamps[index].zone)), fit.live.lo, fit.live.hi, preywin::preyFloor(prey, fit),
                "");
}

// lo <= L <= hi, this process's zone, at least one target alive in the party's prey window (S415 R35: partyPreyFit; the
// row's spawned prey must meet it first). Fewest other parties, then prey nearest the middle of the window (S415 R35;
// before: a row middle a little above L), then a neighbour of where the party is. One of the two best, so overlapping
// camps both get used.
auto pickTableCamp(CCharEntity* PLeader, const int level, const uint16 exceptIndex, CampAvoid* avoid = nullptr) -> std::optional<TablePin>
{
    tickprof::Span       camp(tickprof::Part::Camp);
    const auto           fit = partyPreyFit(PLeader, level); // S415 R35
    std::set<xi::ZoneId> managed;
    if (zoneutils::IsLazyLoadingEnabled())
    {
        for (const auto& entry : zoneutils::GetManagedZones())
        {
            managed.insert(entry.first);
        }
    }

    struct Cand
    {
        TablePin pin;
        int      parties{};
        int      grow{};
        int      travel{};
    };
    std::vector<Cand> cands;
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        if (index == exceptIndex)
        {
            continue;
        }
        const auto& row = camps::kCamps[index];
        if (!campRowSeen(row) || level < static_cast<int>(row.lo) || level > static_cast<int>(row.hi) || afterEra(row.zone) || !partyCampZone(row.zone) ||
            !zoneLocal(row.zone, managed) || (avoid != nullptr && (avoid->avoidsRow(index) || avoid->avoids(static_cast<xi::ZoneId>(row.zone)))))
        {
            continue;
        }
        auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(row.zone));
        if (PZone == nullptr)
        {
            continue;
        }
        // S415 R35 (PARTY_LOCAL_FIRST): the row's spawned prey must meet the party's window, or it is not a camp for it.
        // S415 R35b: admitted on the pull window (fit.live), ranked on one scale (preywin::rankScore): prey centred in the
        // narrow camp window first, then prey only in the pull window, then rows with no prey data yet; an outgrow penalty
        // for a row the party leaves within a few levels.
        int grow = preywin::legacyGrow(level, static_cast<int>(row.lo), static_cast<int>(row.hi));
        if (partyLocalFirstOn())
        {
            const auto* prey = rowPrey(index);
            grow             = preywin::rankScore(prey, fit, level, static_cast<int>(row.lo), static_cast<int>(row.hi));
            if (grow < 0)
            {
                sayPreySkip(PLeader, index, fit, *prey, timer::now());
                continue;
            }
        }

        std::optional<position_t> stood;
        uint32                    spotId  = 0;
        int                       inRange = 0;
        const auto                built   = campSpotsForRow(index);
        if (!built.empty())
        {
            // A free spot with nothing alive in its radius is not a camp. The party used to skip the row.
            const auto pick = pickLiveSpot(PLeader, PZone, built, true, [&](CMobEntity* PMob) { return campMob(PMob, row.targets, fit); });
            if (pick.dry)
            {
                continue;
            }
            if (pick.spot)
            {
                stood   = pick.spot->center;
                spotId  = pick.spot->id;
                inRange = pick.live;
            }
        }
        // No built spots, or every one is full: the live cluster this row used before.
        if (!stood)
        {
            std::vector<position_t> live;
            snapshotLive(PZone,
                [&](CMobEntity* PMob)
                {
                    if (campMob(PMob, row.targets, fit))
                    {
                        live.push_back(PMob->loc.p);
                    }
                });
            stood   = clusterSpot(PLeader, static_cast<xi::ZoneId>(row.zone), live);
            inRange = static_cast<int>(live.size());
        }
        if (!stood)
        {
            continue;
        }

        int            travel = 2;
        const auto     zone   = static_cast<xi::ZoneId>(row.zone);
        if (PLeader->loc.zone != nullptr)
        {
            if (PLeader->getZone() == zone)
            {
                travel = 0;
            }
            else
            {
                for (const auto near : neighborZones(PLeader->getZone()))
                {
                    if (near == zone)
                    {
                        travel = 1;
                        break;
                    }
                }
            }
        }
        TablePin pin;
        pin.place   = Place{ zone, *stood };
        pin.index   = index;
        pin.lo      = row.lo;
        pin.hi      = row.hi;
        pin.inRange = inRange;
        pin.spotId  = spotId;
        cands.push_back(Cand{ pin, partiesCamping(zone, PLeader->id), grow, travel });
    }
    // Not in the list above: the zone is not loaded here. Used when no local row still covers the level.
    auto       remoteWhy = PastCampWhy::Off;
    const auto remote    = splitMode() ? bestRemoteCamp(PLeader, level, exceptIndex, &remoteWhy, avoid) : std::nullopt;
    const auto remotePin = [&]() -> std::optional<TablePin>
    {
        if (!remote)
        {
            return std::nullopt;
        }
        TablePin pin;
        pin.place   = remote->place;
        pin.index   = remote->index;
        pin.lo      = remote->lo;
        pin.hi      = remote->hi;
        pin.inRange = static_cast<int>(remote->targets);
        pin.spotId  = remote->spotId;
        return pin;
    };
    // PARTY_GATHER, leaving the meet town: a present-day row beats a [S] one. Off: unchanged.
    // No local row: the remote pick applied the same preference and names its own reason.
    auto& why = lastPastCampWhy();
    why       = PastCampWhy::Off;
    if (cands.empty())
    {
        why = remoteWhy;
        return remotePin();
    }
    why = preferPresentCamps(PLeader, cands, [](const Cand& cand) { return cand.pin.place.zone; });

    // S415 R35c (PARTY_LOCAL_FIRST): the rankScore tier first (prey in the camp window, then only in the pull window, then
    // unknown prey); inside it fewest other parties, the score, travel. The random top-2 stays inside the best tier. Off:
    // as before (parties, grow, travel).
    const bool tiered = partyLocalFirstOn();
    const auto keyOf  = [&](const Cand& c) { return preywin::RankKey{ tiered ? preywin::rankTier(c.grow) : 0, c.parties, c.grow, c.travel }; };
    std::ranges::stable_sort(cands, [&](const Cand& a, const Cand& b) { return preywin::rankBefore(keyOf(a), keyOf(b)); });
    const auto which = cands.size() >= 2 && keyOf(cands[1]).tier == keyOf(cands[0]).tier ? xirand::GetRandomNumber<std::size_t>(2) : 0;
    // Every candidate's band contains the level. A remote row does not replace one that still covers.
    return cands[which].pin;
}

// True when this party's own key can take the spot. The key is the one commitTable will store
// on, not a second lookup of the leader's party.
auto pinClaimable(const CCharEntity* PChar, const uint32 spotId) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || spotId == 0 || !campSpotById(spotId))
    {
        return false;
    }
    const auto key      = campKeyForParty(PChar->PParty->GetPartyID());
    const auto owner    = CampClaims::Owner::party(key);
    auto&      claims   = campClaims();
    const auto self     = CampClaims::Owner::solo(PChar->id);
    const bool soloHere = claims.standing(self) == spotId || claims.next(self) == spotId;
    return claims.free(spotId, owner, soloHere ? PChar->id : 0);
}

// The spot id the stay holds, or 0 when the pin named no built spot.
// A refused spot does not write the stay and does not release the hold. The caller releases
// only after it has a place to walk, and leaves both alone when the head-out is abandoned.
auto commitTable(const uint32 leaderId, const TablePin& pin, CZone* PZone, const int level, const timer::time_point tick) -> uint32
{
    auto* PChar = entityById(leaderId);
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    const auto partyId = PChar->PParty->GetPartyID();
    if (partyId == 0)
    {
        return 0;
    }
    const auto key   = takeCampKey(partyId);
    const auto store = partyClaimOwner(key, 0);
    auto       owner = CampClaims::Owner::party(store);
    bool       admitted = false;
    if (pin.spotId == 0)
    {
        // The release key is the store key, never a second lookup.
        owner = CampClaims::Owner::party(commitReleaseKey(store, false));
    }
    else
    {
        admitted = partySpotOpen(leaderId, pin.spotId, store);
    }
    const auto outcome = commitTableClaim(campClaims(), owner, pin.spotId, admitted);
    if (outcome == TableCommit::Refused)
    {
        return 0;
    }
    TableStay stay;
    stay.active     = true;
    stay.index      = pin.index;
    stay.lo         = pin.lo;
    stay.hi         = pin.hi;
    stay.nextCheck  = tick + moveEvery();
    stay.spotLogged = false;
    stay.spotDry    = {};
    stay.spotId     = outcome == TableCommit::Claimed ? pin.spotId : 0;
    stay.fit        = partyPreyFit(PChar, level); // S415 R35
    noteSeen(stay, PZone, tick);
    static uint32 stayCount = 0;
    stay.serial     = ++stayCount; // S415 R35c
    tableStays[key] = std::move(stay);
    return pin.spotId;
}

void markDepart(CCharEntity* PChar)
{
    noteDepartAsked(PChar->id);
    if (auto* rec = recruitFor(PChar))
    {
        rec->depart = true;
        return;
    }
    departSoon.insert(PChar->id);
}

// Outgrown a table camp: say so, and a bot party walks. A player's party waits for "let's go" or "move".
void watchCampLevel(Bot& bot, CCharEntity* PChar, const std::set<uint32>& botIds, const timer::time_point tick)
{
    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return;
    }
    // recruitFor moves partyCamp when the lead changes. The stay stays under the camp key. Read it after that.
    auto* rec  = recruitFor(PChar);
    auto* stay = stayOf(PChar->id);
    if (rec != nullptr && rec->farm)
    {
        return;
    }
        if (stay == nullptr || !stay->active)
        {
            if (rec != nullptr && rec->atCamp && rec->campAvg > 0 && !partyBusy(PChar) && averageLevel(PChar) >= static_cast<int>(rec->campAvg) + 3)
            {
                rec->depart = true;
                noteDepartAsked(PChar->id);
            }
            return;
        }
    if (stay->go)
    {
        return;
    }

    const bool busy   = partyBusy(PChar);
    const bool killed = stay->wasBusy && !busy;
    stay->wasBusy     = busy;
    const bool due    = killed || tick >= stay->nextCheck;
    if (due)
    {
        if (tick >= stay->nextCheck)
        {
            stay->nextCheck = tick + moveEvery();
        }
        if (rec != nullptr && rec->atCamp && PChar->loc.zone != nullptr)
        {
            const int level = averageLevel(PChar);
            // S415 R35 (PARTY_LOCAL_FIRST): the dry mark held 5 min and nothing moved the party (no other spot, no camp
            // passed): it no longer widens the window (R33's "bound is off"). The party drops this camp (the row and the
            // zone stay out of its picks for 30 min) and the head-out picks again: another camp that has prey for it, a
            // low camp (findCamps), or none (it holds where it is and keeps recruiting).
            if (capDryGaveUp(PChar))
            {
                pullcap::noteDryRow(boundDryRows, PChar->id, stay->index, tickMs(tick));
                dropPartyCamp(bot, PChar, PChar->getZone(),
                              pullClockV2On() ? "camp clock: nothing pulled and no other camp for 5 min after the move was due"
                                              : "no prey inside its window and no other camp for 5 min",
                              tick);
                return;
            }
            stay->fit = partyPreyFit(PChar, level); // S415 R35: the window as the party is now (size, healers)
            noteSeen(*stay, PChar->loc.zone, tick);
            stay->outgrown = level > static_cast<int>(stay->hi);
            // S415 R32 (PARTY_LOCAL_FIRST): after a lift the bounded window has found only prey above it (capSpotDry):
            // the spot counts as dry now, though it has prey the bound refuses (the puller already waited the stall out).
            const bool capDry = capSpotDry(PChar);
            bool       dryOut = false; // S415 R33: the camp is outgrown because of the dry mark (not by level, not a thin camp)
            if (!capDry)
            {
                stay->capDrySaid = false;
            }
            // A built spot that has been empty for a few minutes tries another spot of the same row
            // before the party gives the zone up. No spots at all keeps the old "fewer than two mobs" leave.
            if (!stay->outgrown && stay->spotId != 0)
            {
                // spotLive is this look. seen keeps a mob for five minutes after it dies, which is too slow to leave a spot.
                if (stay->spotLive == 0 || capDry)
                {
                    if (capDry && (stay->spotDry == timer::time_point{} || tick - stay->spotDry < kSpotDry))
                    {
                        stay->spotDry = tick - kSpotDry;
                    }
                    if (stay->spotDry == timer::time_point{})
                    {
                        stay->spotDry = tick;
                    }
                    if (!busy && partyRested(PChar) && tick - stay->spotDry >= kSpotDry)
                    {
                        if (const auto next = pickLivePartySpot(PChar, stay->index, stay->spotId, &stay->leftDry))
                        {
                            // The spot underfoot stays claimed. The next one is pending until they arrive.
                            // A second party that took it in the same check does not start this walk.
                            if (claimNextSpot(PChar->id, next->id, campKeyForParty(PChar->PParty->GetPartyID())))
                            {
                                if (capDry)
                                {
                                    // S415 R32: this spot is not picked again this stay (no ping-pong between dry spots).
                                    stay->leftDry.insert(stay->spotId);
                                    ShowInfoFmt("bots: {}'s party: {}, moves to spot {} ({} of the row left dry)", PChar->getName(),
                                                pullClockV2On() ? "camp clock: nothing pulled here" : "only prey above the bounded window here", next->id,
                                                stay->leftDry.size());
                                    clearCapDry(PChar);
                                }
                                stay->spotNext   = next->id;
                                stay->spotDry    = {};
                                stay->seen.clear();
                                if (auto* recNow = recruitFor(PChar))
                                {
                                    recNow->spot   = next->center;
                                    recNow->atCamp = false;
                                }
                                bot.returnCamp  = Place{ PChar->getZone(), next->center };
                                bot.returnUntil = tick + kReturnCap;
                                bot.headingOut  = true;
                                publishOuting(PChar, Outing{ *bot.returnCamp, bot.returnUntil, next->id });
                                // PARTY_GATHER (S4142R): the walk to the next spot is a heading too. The Pull
                                // moves with the camp (moveCamp), so without a clock the first pull there went
                                // as soon as the leader stood on it. Off: not reached.
                                if (partyGatherOn() && PChar->PParty->GetLeader() == PChar)
                                {
                                    noteCampHeading(PChar->id, tick, gatherPartySize(PChar));
                                }
                                return;
                            }
                        }
                        else
                        {
                            stay->outgrown = true;
                            dryOut         = capDry;
                        }
                    }
                }
                else
                {
                    stay->spotDry = {};
                }
            }
            else if (!stay->outgrown)
            {
                const bool thin = stay->seen.size() < 2;
                stay->outgrown  = thin || capDry;
                dryOut          = !thin && capDry;
            }
            if (dryOut)
            {
                if (stay->spotId != 0)
                {
                    stay->leftDry.insert(stay->spotId);
                }
                // S415 R33: this row is left out of this party's camp picks for 30 min (CampAvoid::avoidsRow), so the next
                // camp's own dry mark does not send it back here.
                pullcap::noteDryRow(boundDryRows, PChar->id, stay->index, tickMs(tick));
            }
            if (!stay->outgrown)
            {
                stay->offered     = false;
                stay->headingSaid = false;
                stay->pin.reset();
            }
            else if (!stay->pin || stay->pin->index == stay->index)
            {
                // S415 R21: leave out the zones this party wiped in, as startHeadOut does.
                CampAvoid avoid{ PChar, level, tick, {}, true, {}, false };
                // S415 R29 (5): startHeadOut's fallback. The reach test is foot only (no ship or warp) and also cuts a zone
                // behind a briefly penalised line; if it left every next-band camp out, pick again without it (failed-walk
                // and wipe zones stay out), or the outgrown party never moves on.
                stay->pin = campreach::pickWithReachFallback(avoid, [&]() { return pickTableCamp(PChar, level, stay->index, &avoid); });
            }
            // S415 R33: said only when the dry mark outgrew the camp and another camp was found (no pin: the bound gives up
            // after 5 min in pull()).
            if (dryOut && stay->pin && !stay->capDrySaid)
            {
                stay->capDrySaid = true;
                ShowInfoFmt("bots: {}'s party: {} at this camp ({} spot(s) left dry), moves on to {}", PChar->getName(),
                            pullClockV2On() ? "camp clock: nothing pulled" : "only prey above the bounded window", stay->leftDry.size(),
                            campZoneText(PChar, stay->pin->place.zone));
            }
        }
    }
    if (!stay->outgrown || rec == nullptr || !rec->atCamp || busy || !partyRested(PChar) || !stay->pin)
    {
        return;
    }

    const auto where = campZoneText(PChar, stay->pin->place.zone);
    if (hasRealPlayer(PChar->PParty, botIds))
    {
        if (!stay->offered)
        {
            partySay(bot, fmt::format("We could move to {} now.", where));
            stay->offered = true;
        }
        return;
    }
    // Said from startHeadOut, after the pin is known to be claimable or to have a fallback.
    // Saying it here announced a move that a refused pin then abandoned.
    stay->go = true;
    markDepart(PChar);
}

// S415 R37 (PULL_CLOCK_V2). A bot leader of a bot-only party (or a farm) on a camp with no table stay whose
// camp-stay clock is due drops the camp (dropPartyCamp: the zone avoided 30 min), so the head-out re-picks (a table
// row, findCamps' low camp, or "no camp to head to"). Not while the party is fighting.
void watchPullClock(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || PChar->loc.zone == nullptr || PChar->isDead() ||
        !pullClockV2On())
    {
        return;
    }
    const auto st = pullClockState(PChar);
    if (!st || st->due == static_cast<int>(pullclock::Due::None) || st->kind != static_cast<int>(pullclock::MoveKind::Drop) || partyBusy(PChar))
    {
        return;
    }
    const auto place = campPlace(PChar);
    if (!place)
    {
        return;
    }
    // S415 R37b: a spot already dropped in the last 30 min (a camp rebuilt on it anyway) is not dropped again: hold.
    if (clockDropHeld(PChar, place->zone, place->pos, tick, true))
    {
        return;
    }
    // S415 R37c: a farm camp is recorded by its cluster's center (egPlace skips clusters by center).
    const auto center = egCampCenter(PChar);
    if (center && center->zone == place->zone && distance(center->pos, place->pos) <= 2.0f * pullclock::kDropSpotYalms)
    {
        noteClockDrop(PChar, center->zone, center->pos, tick);
    }
    noteClockDrop(PChar, place->zone, place->pos, tick);
    dropPartyCamp(bot, PChar, PChar->getZone(),
                  fmt::format("camp clock: nothing pulled for {} min (last: {}), no table camp here", st->idleMs / 60'000, st->reason), tick);
}

void kickFromParty(Bot& bot, PacketSystem& packets, const CCharEntity* PVictim);

// Leader id -> the camp zone they arrived in. Stops playerGo from starting another trip the moment
// arrival clears returnCamp. Not set when the trip starts: a failed walk has to be allowed to try again.
// Dropped when that leader is no longer in the zone, or the real player leaves.
auto playerHeadedOut() -> std::map<uint32, xi::ZoneId>&
{
    static std::map<uint32, xi::ZoneId> headed;
    return headed;
}

// Full (6), or a real player said to go, or the camp is outgrown. Not merely because the party is standing in town.
// One canned party line: where this bot-led party is camping and who pulls. Said once per party.
void tellCampPlan(Bot& bot, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || !partyHasRealPlayer(PChar->PParty))
    {
        return;
    }
    static std::set<uint32> told;
    if (told.size() > 64)
    {
        told.clear();
    }
    const auto partyId = PChar->PParty->GetPartyID();
    if (partyId == 0 || told.contains(partyId))
    {
        return;
    }

    std::optional<xi::ZoneId> where;
    if (bot.returnCamp && (bot.headingOut || bot.returnUntil != timer::time_point{}))
    {
        where = bot.returnCamp->zone;
    }
    else if (const auto place = campPlace(PChar))
    {
        where = place->zone;
    }
    else if (const auto* rec = recruitFor(PChar);
             rec != nullptr && !rec->farm && (rec->atCamp || rec->campAvg > 0) && static_cast<uint16>(rec->zone) != 0)
    {
        // The pull may be paused in another zone, or this leader may still be in town. Say that camp,
        // not the zone they are standing in. No zone yet: wait, and do not remember the party as told.
        where = rec->zone;
    }
    if (!where || static_cast<uint16>(*where) == 0)
    {
        return;
    }

    CBattleEntity* PPuller = nullptr;
    if (const auto id = pullerOf(PChar); id != 0)
    {
        if (auto* PWho = zoneutils::GetChar(id); PWho != nullptr)
        {
            PPuller = PWho;
        }
    }
    if (PPuller == nullptr)
    {
        for (auto* PMember : PChar->PParty->members)
        {
            if (PMember == nullptr || !isPoolChar(PMember->id))
            {
                continue;
            }
            if (PPuller == nullptr || pullerRank(PMember->GetMJob(), PMember->GetMLevel()) < pullerRank(PPuller->GetMJob(), PPuller->GetMLevel()))
            {
                PPuller = PMember;
            }
        }
    }
    if (PPuller == nullptr || PPuller->getName().empty())
    {
        return;
    }
    told.insert(partyId);
    partySay(bot, fmt::format("Camp is in {}. {} is pulling.", campZoneText(PChar, *where), PPuller->getName()));
}

// A camp this party still holds: they are marked at camp, the stay names a spot, or the
// party claim is up. A pull is separate (hasPull). Either one ends a stale town departure.
auto partyCampHeld(CCharEntity* PChar, const PartyRecruit* rec) -> bool
{
    if (rec != nullptr && rec->atCamp)
    {
        return true;
    }
    if (PChar == nullptr)
    {
        return false;
    }
    if (const auto* stay = stayOf(PChar->id); stay != nullptr && stay->active && (stay->spotId != 0 || stay->spotNext != 0))
    {
        return true;
    }
    if (PChar->PParty == nullptr)
    {
        return false;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    return key != 0 && campClaims().holds(CampClaims::Owner::party(key));
}

// startHeadOut's apart tables, keyed (leader, member). File scope since S415 R16 so prunePartyLocal (once a minute)
// reaches the rows of every leader, not only the one running startHeadOut.
struct ApartZone
{
    uint16            zone{};
    timer::time_point at{};  // the progress clock: the last zone change (or route advance)
    position_t        pos{}; // where it stood at the last progress sample
};
std::map<std::pair<uint32, uint32>, timer::time_point> apartSince;
std::map<std::pair<uint32, uint32>, ApartZone>         apartZone;

// S415 R18 PARTY_LOCAL_FIRST: a leader's apart rows end with the party it broke up; a member's end when it leaves.
// (R16's leftWithApart and R17's FollowUp marks are gone: a short party runs the apart check every tick instead.)
void endApartRows(const uint32 leaderId, const uint32 memberId)
{
    if (!partyLocalFirstOn())
    {
        return;
    }
    const auto ends = [&](const auto& row)
    { return (leaderId != 0 && row.first.first == leaderId) || (memberId != 0 && row.first.second == memberId); };
    std::erase_if(apartSince, ends);
    std::erase_if(apartZone, ends);
}
// A member of a party in a zone that counts as local for that party's recruit row (the camp zone or a meet zone).
auto apartWaiting(const CBattleEntity* PMember, const PartyRecruit* rec) -> bool
{
    if (rec == nullptr || PMember->loc.zone == nullptr)
    {
        return false;
    }
    const auto zone = static_cast<uint16>(PMember->getZone());
    return partylocal::localRecruit(zone, 0, static_cast<uint16>(rec->zone), static_cast<uint16>(rec->meetTown), static_cast<uint16>(rec->meetDoor),
                                    static_cast<uint16>(rec->meetDoor2));
}

// S415 R15 PARTY_LOCAL_FIRST: members (leader and real players included) standing in the leader's zone.
auto partyHere(const CCharEntity* PChar) -> int
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->loc.zone == nullptr)
    {
        return 0;
    }
    int here = 0;
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && PMember->loc.zone != nullptr && PMember->status != xi::Status::Disappear &&
            PMember->getZone() == PChar->getZone())
        {
            ++here;
        }
    }
    return here;
}

// A party still forming: a recruit row with no camp picked yet (not a farm). The rule PARTY_LOCAL_FIRST changes.
auto localForming(const CCharEntity* PChar, const PartyRecruit* rec) -> bool
{
    return rec != nullptr && !rec->farm && !rec->atCamp && rec->campAvg == 0 && PChar != nullptr && PChar->loc.zone != nullptr && PChar->PParty != nullptr;
}

// S415 R18 PARTY_LOCAL_FIRST (startHeadOut, every look of a leader; every tick with a recruit row): the apart clocks
// survive a leader change and a member's zone line, and end when the member arrives or leaves.
// - A listed pool member apart with no row under this leader takes the earliest row a former leader holds for it
//   (CParty::SetLeader renumbers the party, so the old rows are keyed by the old leader id). A row of a leader that
//   still leads a party of its own is stale and dropped.
// - A row of a member that is not listed (PopMember while it zones) stays while its party row is this party's and it
//   is not listed in another party; otherwise it left and the row ends.
template <typename Away>
void keepApartRows(const CCharEntity* PChar, const Away& memberAway)
{
    const auto partyId = PChar->PParty->GetPartyID();
    std::set<uint32> listed;
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr)
        {
            continue;
        }
        listed.insert(PMember->id);
        if (PMember == PChar || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        if (!memberAway(PMember))
        {
            // Seen in the leader's zone: every apart row of the member ends (a former leader's too, so a later
            // apart spell starts a new clock).
            const auto mine = [&](const auto& row) { return row.first.second == PMember->id; };
            std::erase_if(apartSince, mine);
            std::erase_if(apartZone, mine);
            continue;
        }
        const auto stillLeads = [&](const uint32 leaderId)
        {
            const auto* PLead = zoneutils::GetChar(leaderId);
            return PLead != nullptr && PLead->PParty != nullptr && PLead->PParty != PChar->PParty && PLead->PParty->GetLeader() == PLead;
        };
        if (const auto from = partylocal::carryApartRow(apartSince, PChar->id, PMember->id, stillLeads); from != 0)
        {
            partylocal::moveApartRow(apartZone, from, PChar->id, PMember->id);
            ShowInfoFmt("bots: {} keeps {}'s apart clock from the last leader", PChar->getName(), PMember->getName());
        }
    }
    std::vector<uint32> gone;
    for (const auto& [key, since] : apartSince)
    {
        if (key.first != PChar->id || listed.contains(key.second))
        {
            continue;
        }
        const auto* PWho            = zoneutils::GetChar(key.second);
        const bool  listedElsewhere = PWho != nullptr && PWho->PParty != nullptr && PWho->PParty != PChar->PParty;
        if (!partylocal::unlistedHolds(listedElsewhere, partyRowIdRecent(key.second), partyId))
        {
            gone.push_back(key.second);
        }
    }
    for (const auto memberId : gone)
    {
        apartSince.erase({ PChar->id, memberId });
        apartZone.erase({ PChar->id, memberId });
    }
}

void startHeadOut(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>& /*botIds*/, const timer::time_point tick)
{
    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar || bot.returnUntil != timer::time_point{})
    {
        return;
    }
    auto* rec = recruitFor(PChar);
    const bool tableGo = campTableOn() && tableGoing(PChar->id);
    const bool throttled = tick < bot.nextHeadOut && !tableGo;
    // S415 R18 PARTY_LOCAL_FIRST: a short party (recruit row, not a farm) runs its apart check every tick (below).
    const bool shortOn = partyLocalFirstOn() && !bot.egFarm && rec != nullptr && !rec->farm;
    if (throttled && !shortOn)
    {
        return;
    }

    const bool full = PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6;
    // A real player joined a bot-led party that has not camped. Go, even short of six. Once the walk
    // has set a camp average and this leader is in that zone, this stays false so arrival is not another head-out.
    // No recruit row: arrival remembers the camp zone. Leaving that zone, or losing the player, forgets it
    // so a failed walk or a later trip out of town is not stuck. A logout in another zone hits the same clear.
    auto&      headed   = playerHeadedOut();
    const bool inReturn = bot.returnCamp && PChar->loc.zone != nullptr && PChar->getZone() == bot.returnCamp->zone;
    if (const auto it = headed.find(PChar->id); it != headed.end() &&
                                                   (PChar->loc.zone == nullptr || PChar->getZone() != it->second || !partyHasRealPlayer(PChar->PParty)))
    {
        headed.erase(it);
    }
    if (rec == nullptr && inReturn && partyHasRealPlayer(PChar->PParty))
    {
        headed[PChar->id] = bot.returnCamp->zone;
    }
    const bool playerGo = partyHasRealPlayer(PChar->PParty) && !hasPull(PChar) &&
                          (rec == nullptr ? !headed.contains(PChar->id)
                                          : (!rec->farm && !rec->atCamp &&
                                             (rec->campAvg == 0 || (PChar->loc.zone != nullptr && PChar->getZone() != rec->zone))));
    bool depart = (rec != nullptr && rec->depart) || departSoon.contains(PChar->id) || playerGo;
    // Someone is still zoning to the party. Leaving now would pick the camp without them.
    const bool apart = std::ranges::any_of(PChar->PParty->members, [&](const CBattleEntity* PMember)
                                           {
                                               if (PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
                                               {
                                                   return false;
                                               }
                                               if (PMember->loc.zone == nullptr || PMember->status == xi::Status::Disappear)
                                               {
                                                   return true;
                                               }
                                               return PChar->loc.zone != nullptr && PMember->getZone() != PChar->getZone();
                                           });
    // S415 R15 PARTY_LOCAL_FIRST: a party still forming (recruit row, no camp yet) with three or more members in the
    // leader's zone heads out with them: full at once, short after partylocal::kShortWaitSec of recruiting. Apart
    // members follow to the camp (joinOuting, pfollow) instead of holding everyone in town. Off: false.
    const bool localOn       = partyLocalFirstOn() && !bot.egFarm && localForming(PChar, rec);
    const int  here          = localOn ? partyHere(PChar) : 0;
    const auto recruitingSec = rec != nullptr ? std::chrono::duration_cast<std::chrono::seconds>(tick - rec->since).count() : 0;
    const bool localGo       = localOn && partylocal::localHeadOut({ full, here, static_cast<std::int64_t>(recruitingSec) });
    const auto memberAway = [&](const CBattleEntity* PMember)
    {
        return PMember->loc.zone == nullptr || PMember->status == xi::Status::Disappear ||
               (PChar->loc.zone != nullptr && PMember->getZone() != PChar->getZone());
    };
    // S415 R18 PARTY_LOCAL_FIRST: whenever the party is short (forming, camped or heading out) and a listed member is
    // apart, the apart check runs every tick, past the throttle and the busy test. A member crossing a zone line is
    // not listed (PopMember): it is not judged that tick, and its apart clock stays while its party row is this
    // party's. Switch off: the 1bb8d68 gate (full || depart), throttled, after partyBusy.
    const bool localShort = shortOn && !full;
    if (partyLocalFirstOn() && !bot.egFarm)
    {
        keepApartRows(PChar, memberAway);
    }
    const partylocal::ApartGate gate{ full, depart, localGo, localOn, localShort, apart };
    if (!partylocal::apartCheckRuns(gate))
    {
        return;
    }
    // Only the apart check runs: between head-out looks, or a short party with no trigger to leave now.
    const bool onlyApart = partylocal::apartOnly(gate, throttled);
    if (throttled && !onlyApart)
    {
        return;
    }
    // A short party's apart check runs at camp too, where the party is fighting most of the time.
    if (!onlyApart && partyBusy(PChar))
    {
        return;
    }
    if (apart)
    {
        // A member who has not reached the party for kApartKick is dropped, the way a player leader gives up
        // on someone who never shows. Without this a full party waited in town for hours on one member.
        // A real player is not one of those members (apart ignores them) and is not kicked. Waiting here
        // forever used to freeze the camp walk the moment a player joined.
        // apartSince / apartZone: file scope (prunePartyLocal). PARTY_LOCAL_FIRST: apartZone is the member's last
        // zone and when it last progressed.
        // S415 R18: with the switch on, every listed member apart is judged by the R16 rules while the party is short
        // (or forming); a full party keeps the Timeout only.
        // S415 R17 (5): the leader is the one walking: outside rec->zone and every meet zone. Switch off: never.
        // S415 R18 (3): for at most partylocal::kLeaderWalksCapMs (apartDrop).
        const bool leaderWalks = partyLocalFirstOn() && !apartWaiting(PChar, rec);
        std::erase_if(apartSince, [&](const auto& row) { return row.first.first == PChar->id && tick - row.second > std::chrono::hours(2); });
        std::erase_if(apartZone, [&](const auto& row) { return row.first.first == PChar->id && !apartSince.contains(row.first); });
        // S415 R18 audit: when the LEADER is the one away (no pool member shares its zone while two or more stand
        // together elsewhere: a lead handed to the walker, or a leader idling off), the members are not the ones to
        // drop. And at most one drop per party per minute, so a misjudged clock can't dissolve a party in a few ticks.
        static std::unordered_map<uint32, timer::time_point> lastLocalDrop;
        bool dropsHeld = false;
        if (partyLocalFirstOn())
        {
            std::unordered_map<uint16, int> awayIn;
            int here = 0;
            for (auto* PMember : PChar->PParty->members)
            {
                if (PMember == PChar || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
                {
                    continue;
                }
                if (!memberAway(PMember))
                {
                    ++here;
                }
                else if (PMember->loc.zone != nullptr)
                {
                    ++awayIn[static_cast<uint16>(PMember->getZone())];
                }
            }
            const bool leaderOdd = here == 0 && std::ranges::any_of(awayIn, [](const auto& z) { return z.second >= 2; });
            const auto last      = lastLocalDrop.find(PChar->id);
            dropsHeld            = leaderOdd || (last != lastLocalDrop.end() && tick - last->second < std::chrono::minutes(1));
            if (lastLocalDrop.size() > 4096)
            {
                std::erase_if(lastLocalDrop, [&](const auto& row) { return tick - row.second > std::chrono::minutes(5); });
            }
        }
        for (auto* PMember : PChar->PParty->members)
        {
            if (PMember == PChar || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
            {
                continue;
            }
            const bool hopelessOn = localOn || localShort;
            const bool away       = memberAway(PMember);
            const auto key        = std::make_pair(PChar->id, PMember->id);
            if (!away)
            {
                apartSince.erase(key);
                apartZone.erase(key);
                continue;
            }
            const auto [it, added] = apartSince.try_emplace(key, tick);
            // Zoning (no zone) is progress: the clock restarts on the next zone it is seen in. S415 R16: so is a route
            // (hops in hand) that moved partylocal::kProgressMoveYalms since the last sample (a long one-zone walk).
            const auto memberZone = PMember->loc.zone != nullptr ? static_cast<uint16>(PMember->getZone()) : static_cast<uint16>(0);
            auto& seen = apartZone[key];
            if (seen.at == timer::time_point{} ||
                partylocal::apartProgress(seen.zone != memberZone, memberZone != 0 && routeStepping(PMember->id), distance(seen.pos, PMember->loc.p)))
            {
                seen.zone = memberZone;
                seen.at   = tick;
                seen.pos  = PMember->loc.p;
            }
            // S415 R16: a member standing in the camp or a meet zone is waiting there, and one on a ferry or airship
            // deck is riding: neither is "no progress" (the Timeout bound and the stuck rule still apply).
            const bool inWaitZone = apartWaiting(PMember, rec);
            const bool waiting    = inWaitZone || routeDeckWait(PMember->id);
            const partylocal::ApartFacts facts{
                std::chrono::duration_cast<std::chrono::milliseconds>(tick - it->second).count(),
                std::chrono::duration_cast<std::chrono::milliseconds>(tick - seen.at).count(),
                partylocal::walkTroubleCount(PMember->id, partyLocalMs(it->second)),
                waiting,
                leaderWalks && inWaitZone,
            };
            const auto drop = (added || dropsHeld) ? partylocal::ApartDrop::Keep : partylocal::apartDrop(facts, hopelessOn);
            if (drop != partylocal::ApartDrop::Keep && partyLocalFirstOn())
            {
                lastLocalDrop[PChar->id] = tick;
            }
            if (drop == partylocal::ApartDrop::Timeout)
            {
                ShowInfoFmt("bots: {} drops {} from the party: never reached {} ({} min)", PChar->getName(), PMember->getName(),
                            campZoneText(PChar, PChar->getZone()), std::chrono::duration_cast<std::chrono::minutes>(tick - it->second).count());
                partySay(bot, fmt::format("{} never showed, let's find someone else.", PMember->getName()));
                kickFromParty(bot, packets, static_cast<CCharEntity*>(PMember));
                // S415 R16: not invited back by this leader for 10 minutes.
                if (partyLocalFirstOn())
                {
                    partylocal::holdDropped(PChar->id, PMember->id, partyLocalMs(tick));
                }
                apartSince.erase(it);
                apartZone.erase(key);
                return;
            }
            if (drop == partylocal::ApartDrop::Stuck || drop == partylocal::ApartDrop::NoProgress)
            {
                // S415 R15 PARTY_LOCAL_FIRST: a member who cannot arrive is dropped before kApartKick, and the slot
                // refills from the local zones first.
                const auto why = drop == partylocal::ApartDrop::Stuck ? fmt::format("stuck {} times", facts.incidents)
                                                                      : std::string("no zone progress in 5 min");
                ShowInfoFmt("bots: {} drops {} from the party: can't reach {} ({}; apart {} min, in {})", PChar->getName(), PMember->getName(),
                            campZoneText(PChar, PChar->getZone()), why, std::chrono::duration_cast<std::chrono::minutes>(tick - it->second).count(),
                            PMember->loc.zone != nullptr ? campZoneText(PChar, PMember->getZone()) : std::string("a zone line"));
                partySay(bot, fmt::format("{} can't make it here, let's find someone closer.", PMember->getName()));
                kickFromParty(bot, packets, static_cast<CCharEntity*>(PMember));
                ++partylocal::localStats().drops;
                partylocal::holdDropped(PChar->id, PMember->id, partyLocalMs(tick)); // S415 R16: no invite back for 10 min
                apartSince.erase(it);
                apartZone.erase(key);
                return;
            }
        }
        // PARTY_LOCAL_FIRST: three or more here go anyway; the apart members follow to the camp.
        if (!localGo || onlyApart)
        {
            return;
        }
    }
    // A table move waits until the fight is over and nobody is under half. The old head-out does not.
    if (tableGo && !partyRested(PChar))
    {
        return;
    }

    const bool recamp = rec != nullptr && rec->campAvg > 0 && rec->atCamp;
    // A pull for a zone this party has left keeps hasPull true. Drop that one before deciding to stay.
    // A camp in this zone, and depart still false, is the party already where it should be.
    // A pull this party is leaving stays up until the head-out is a confirmed move. Breaking it
    // first left a Keep with no pull, and the departure trigger still set.
    dropCampIfLeft(PChar);
    const bool heldPull = hasPull(PChar);
    const bool heldCamp = partyCampHeld(PChar, rec);
    // A town "let's go" that already failed. Once this party holds a camp or a pull, that
    // request is done: the next head-out would break the camp they were led to.
    if (((rec != nullptr && rec->depart) || departSoon.contains(PChar->id)) &&
        departHeldClears(heldCamp, heldPull, departRefusalCount(PChar->id)))
    {
        departSoon.erase(PChar->id);
        if (rec != nullptr)
        {
            rec->depart = false;
        }
        departRefused.erase(PChar->id);
        depart = playerGo;
    }
    // Camped, and the stale request is gone. A full party with no pull still looks for a camp.
    // Anyone else stays: continuing here is the head-out that used to break the camp.
    if ((heldPull || !(full || localGo)) && !depart)
    {
        return;
    }
    // S415 R25 (PARTY_LOCAL_FIRST): a party heads out with a healer (a main job that casts Cure at its level, trusts
    // included; bot_party_comp.h). Without one it keeps recruiting (formParties looks for a healer first and keeps the last
    // seat for one) for up to partycomp::kHealerWaitSec, then goes anyway: its pulls are capped at the average at camp
    // (avg + 0) and it goes on recruiting one. A player's "let's go", a farm, a party with a real player: as before.
    static std::unordered_map<uint32, uint8> healerHoldSaid; // 1: the hold said, 2: the leave-without said
    if (partyLocalFirstOn() && !depart && !heldPull && rec != nullptr && !rec->farm && !bot.egFarm && !partyHasRealPlayer(PChar->PParty))
    {
        const auto comp = partyComp(PChar);
        // R26 audit: a full party has no seat for a healer; don't hold it in town for nothing.
        if (PChar->PParty->members.size() < 6 && partycomp::headOutWaitsForHealer(comp, static_cast<std::int64_t>(recruitingSec)))
        {
            noteIdleBlocker(PChar->id, "no healer / recruiting", tick); // S415 R27 item 4
            if (healerHoldSaid[PChar->id] != 1)
            {
                healerHoldSaid[PChar->id] = 1;
                ShowInfoFmt("bots: {}'s party holds its head-out: no healer yet ({} members, recruiting {} s; leaves without one after {} min)",
                            PChar->getName(), comp.members, recruitingSec, partycomp::kHealerWaitSec / 60);
            }
            return;
        }
        if (!comp.healer && healerHoldSaid[PChar->id] != 2)
        {
            healerHoldSaid[PChar->id] = 2;
            ShowInfoFmt("bots: {}'s party heads out without a healer after {} min: pulls capped at the average, still recruiting one", PChar->getName(),
                        recruitingSec / 60);
        }
        if (comp.healer)
        {
            healerHoldSaid.erase(PChar->id);
        }
    }
    const auto applyDepart = [&](const bool clear)
    {
        if (clear)
        {
            departSoon.erase(PChar->id);
            if (rec != nullptr)
            {
                rec->depart = false;
            }
            departRefused.erase(PChar->id);
            return;
        }
        rememberDepartRefusal(PChar->id);
    };
    const auto settleRefusedDepart = [&]()
    {
        applyDepart(departAfterRefuse(heldCamp, heldPull, departRefusalCount(PChar->id)) == DepartRefuse::Clear);
    };

    const int  average = averageLevel(PChar);
    // The camp ask uses the working cap. A party past 75 needs a row in that band, not the level-75 camps.
    const auto ask     = static_cast<int>(levelCap());
    const auto level   = static_cast<uint8>(std::clamp(average, 1, ask > 0 ? ask : 1));
    bot.nextHeadOut    = tick + kHeadOutWait;

    std::optional<Place> camp;
    std::optional<TablePin> table;
    bool                    storedPin = false;
    // Only a pick made below names a camp-choice reason. A stored pin or a farm place has none.
    lastPastCampWhy() = PastCampWhy::Off;
    const bool farmParty = bot.egFarm || (rec != nullptr && rec->farm);
    CampAvoid  avoid{ PChar, average, tick, {}, partyLocalFirstOn() && !farmParty, {}, false };
    if (farmParty)
    {
        camp = egPlace(PChar, tick);
        if (!camp)
        {
            return;
        }
    }
    const auto pickCamp = [&]()
    {
        if (campTableOn())
        {
            if (auto* stay = stayOf(PChar->id); stay != nullptr && stay->go && stay->pin && !avoid.avoids(stay->pin->place.zone))
            {
                table     = stay->pin;
                storedPin = true;
            }
            else
            {
                // S415 R20 (PARTY_LOCAL_FIRST): every zone this party wiped in within 30 min is left out of the pick.
                table = pickTableCamp(PChar, average, kNoTable, &avoid);
            }
            if (table)
            {
                camp = table->place;
            }
        }
        if (!camp)
        {
            camp = pickPartyCamp(PChar, level, farmParty ? nullptr : &avoid);
        }
    };
    if (!farmParty)
    {
        pickCamp();
    }
    for (const auto& [zone, left] : avoid.skipped)
    {
        ShowInfoFmt("bots: {}'s party skips camp in zone {} (unsafe after a wipe, {} min left, avg {})", PChar->getName(), zone, (left + 59999) / 60000,
                    average);
    }
    // S415 R28 Part B: the rejections are said once per leader and zone per 30 min.
    static std::map<std::pair<uint32, uint16>, timer::time_point> unreachSaid;
    for (const auto& [zone, why] : avoid.unreach)
    {
        auto& at = unreachSaid[{ PChar->id, zone }];
        if (at == timer::time_point{} || tick - at >= std::chrono::minutes(30))
        {
            at = tick;
            ShowInfoFmt("bots: {}'s party skips camp in zone {}: {} (from {}, avg {})", PChar->getName(), campZoneText(PChar, static_cast<xi::ZoneId>(zone)), why,
                        campZoneText(PChar, PChar->getZone()), average);
        }
    }
    if (unreachSaid.size() > 4096)
    {
        std::erase_if(unreachSaid, [&](const auto& row) { return tick - row.second > std::chrono::minutes(30); });
    }
    if (!farmParty && !camp && avoid.reachCut)
    {
        // Nothing in walking reach: the old pick (nearest by zone lines), still without camps whose walk failed.
        ShowInfoFmt("bots: {}'s party has no camp in walking reach (avg {}, from {}): picks without the reach test", PChar->getName(), average,
                    campZoneText(PChar, PChar->getZone()));
        avoid.reach = false;
        table.reset();
        storedPin = false;
        pickCamp();
    }
    if (!camp)
    {
        // No destination, and the claim is dropped. The pull cannot stay on a spot another party can take.
        if (heldPull)
        {
            breakCamp(PChar);
        }
        releaseCampSpot(PChar->id);
        erasePartyStay(PChar);
        settleRefusedDepart();
        ShowInfoFmt("bots: {}'s party has no camp to head to (avg {})", PChar->getName(), average);
        noteIdleBlocker(PChar->id, "no camp to head to", tick); // S415 R27 item 4
        return;
    }
    if (zoneLoopAvoids(bot, 0, camp->zone, tick))
    {
        bot.nextHeadOut = bot.zoneAvoidUntil;
        return;
    }
    // A table camp has to be a row for this level. A findCamps spot (the table is off, or no
    // row covered the level) is any camp zone that is not a starter field or a nation's city.
    // Rejecting those kept a full party in town. A farm or an errand keeps the spot it was given.
    // Drop the table stay too: while it is still "go", the five-minute wait above is skipped.
    if (!farmParty && !bot.egSit && !bot.mission && !bot.hourglass && !bot.bag && average >= 10)
    {
        const bool fromTable = table.has_value();
        const auto campId    = static_cast<uint16>(camp->zone);
        const bool allowed   = fromTable ? partyCampMatches(average, camp->zone)
                                         : (campId != 0 && partyCampZone(campId) && !partyQuietZone(camp->zone));
        if (!allowed)
        {
            // The camp was rejected and the claim is dropped. Same as no destination: do not keep pulling there.
            if (heldPull)
            {
                breakCamp(PChar);
            }
            releaseCampSpot(PChar->id);
            erasePartyStay(PChar);
            settleRefusedDepart();
            return;
        }
    }

    // The pin is claimed, or a fallback place is known, before anything is said and before
    // the old claim is released. A refused pin with nowhere to walk leaves the stay as it is.
    uint32 outingSpot = 0;
    if (table)
    {
        const bool hasSpot   = table->spotId != 0;
        const bool claimable = hasSpot && pinClaimable(PChar, table->spotId);
        const bool remote    = splitMode() && !bots::zoneLocal(table->place.zone);
        std::optional<Place> loose;
        std::optional<Place> land;
        if (hasSpot && !claimable)
        {
            if (remote)
            {
                // The zone is not loaded here, so there is no mob cluster. The landing is the
                // one bestRemoteCamp walks to when the row has no free spot. A blocked landing
                // is not that walk: bestRemoteCamp skips it, and so does this fallback.
                if (PChar->loc.zone != nullptr)
                {
                    const auto from     = PChar->getZone();
                    const auto approach = zoneReach(from, table->place.zone);
                    // An empty approach is not a landing, so campBlocked is not asked for one.
                    const bool blocked = approach.has_value() && campBlocked(table->place.zone, approach->land, PChar->id);
                    if (remoteLandOpen(approach.has_value(), blocked))
                    {
                        land = Place{ table->place.zone, approach->land };
                    }
                }
            }
            else if (table->index < camps::kCamps.size())
            {
                const auto& row  = camps::kCamps[table->index];
                const auto  zone = static_cast<xi::ZoneId>(row.zone);
                if (auto* PZone = zoneutils::GetZone(zone))
                {
                    std::vector<position_t> live;
                    const auto              fit = partyPreyFit(PChar, average); // S415 R35
                    snapshotLive(PZone,
                                 [&](CMobEntity* PMob)
                                 {
                                     if (campMob(PMob, row.targets, fit))
                                     {
                                         live.push_back(PMob->loc.p);
                                     }
                                 });
                    if (const auto at = clusterSpot(PChar, zone, live))
                    {
                        loose = Place{ zone, *at };
                    }
                }
            }
        }
        const auto* prior = stayOf(PChar->id);
        const bool  outgrownGo = prior != nullptr && prior->go && !prior->headingSaid;
        const auto  plan = headOutPlan(hasSpot, claimable, remote, loose.has_value(), land.has_value());
        const auto  side = headOutApply(plan.move, plan.announce, outgrownGo, heldPull, heldCamp, departRefusalCount(PChar->id));
        // Still camped. The claim and the spot stay. The stored pin does not: the next check
        // only replaces a pin that is empty or is this row, so the refused pin would be the
        // walk again and a free row would never be chosen. A camp or a pull clears the leave
        // request. A town party keeps it, and the third refusal expires it.
        // commitTable replaces the stay, so a headingSaid write on the stay being left is gone.
        // The new stay is the camp they are walking to, and it has not been outgrown. The line
        // is said from side.say once; the flag is not copied onto that stay.
        const auto parkStay = [&](const bool dropPin)
        {
            if (auto* staying = stayOf(PChar->id))
            {
                staying->go          = false;
                staying->headingSaid = false;
                staying->outgrown    = false;
                if (storedPin && dropPin)
                {
                    staying->pin.reset();
                }
            }
        };
        if (side.abandon)
        {
            parkStay(headOutDropsPin(plan.move));
            applyDepart(side.clearDepart);
            return;
        }
        if (plan.move == HeadOutMove::Spot)
        {
            outingSpot = commitTable(PChar->id, *table, zoneutils::GetZone(table->place.zone), average, tick);
            if (outingSpot == 0)
            {
                // The preview said the spot was free and the claim was refused. Nothing was released.
                // Drop the refused pin. A town departure retries until the third refusal.
                parkStay(true);
                settleRefusedDepart();
                return;
            }
        }
        else if (side.commit)
        {
            // No spot, or a refused spot with a cluster or a remote landing. spot id 0 releases
            // the camp they are leaving and stores the row. The walk is not the taken centre.
            TablePin bare = *table;
            bare.spotId   = 0;
            outingSpot    = commitTable(PChar->id, bare, zoneutils::GetZone(table->place.zone), average, tick);
            if (plan.move == HeadOutMove::RemoteLand && land)
            {
                camp = *land;
            }
            else if (plan.move == HeadOutMove::Cluster && loose)
            {
                camp = *loose;
            }
        }
        if (heldPull && side.breakPull)
        {
            breakCamp(PChar);
        }
        if (side.say)
        {
            partySay(bot, fmt::format("We've outgrown this place, heading to {}.", campZoneText(PChar, camp->zone)));
        }
        ShowInfoFmt("bots: party {} camps at {} for level {} (table {}-{}, {} targets in range)", PChar->getName(), campZoneText(PChar, camp->zone), average,
                    static_cast<int>(table->lo), static_cast<int>(table->hi), table->inRange);
    }
    else
    {
        // No table row. The party is still leaving, so the outgrown line is said here too.
        // The stay is erased below, so the line is not recorded on it.
        const auto* prior      = stayOf(PChar->id);
        const bool  outgrownGo = prior != nullptr && prior->go && !prior->headingSaid;
        if (heldPull)
        {
            breakCamp(PChar);
        }
        if (outgrownGo)
        {
            partySay(bot, fmt::format("We've outgrown this place, heading to {}.", campZoneText(PChar, camp->zone)));
        }
        releaseCampSpot(PChar->id);
        erasePartyStay(PChar);
    }

    bot.returnCamp  = *camp;
    bot.returnUntil = tick + kHeadOutCap;
    bot.headingOut  = true;
    publishOuting(PChar, Outing{ *camp, bot.returnUntil, outingSpot });
    if (splitMode() && !bots::zoneLocal(camp->zone))
    {
        ShowInfoFmt("bots: party {} heads to remote camp {} (map {})", PChar->getName(), static_cast<uint16>(camp->zone), zonePort(camp->zone));
    }
    departSoon.erase(PChar->id);
    departRefused.erase(PChar->id);
    if (rec != nullptr)
    {
        rec->campAvg = static_cast<uint8>(average);
        rec->center  = static_cast<uint8>(std::clamp(average, 1, static_cast<int>(levelCap()))); // replacements fit the party as it is now
        rec->atCamp  = false;
        rec->depart  = false;
        rec->zone    = camp->zone;
        rec->spot    = camp->pos;
        noteRecruitChanged();
        // The gathering towns were stored from the level the party started at. A party that
        // has since left that band has to invite from the new one.
        applyMeetZones(*rec, PChar);
    }
    if (farmParty && partyGatherOn())
    {
        // PARTY_GATHER (S4142R): a farm party walking to its farm place pulls through the same loop.
        // 303cbe3 stamped only the camp head-out, and with no clock the gate does not run. Off: not reached.
        noteCampHeading(PChar->id, tick, gatherPartySize(PChar));
    }
    if (!farmParty)
    {
        // PARTY_GATHER: the first pull at the new camp waits for the party from here. Off: no-op.
        noteCampHeading(PChar->id, tick, gatherPartySize(PChar));
        // S415 R28 Part B: said once per head-out. The same camp again within 30 min (a failed route retried a minute
        // later) is that head-out retried, and is quiet (switch off: every time, as before).
        static std::unordered_map<uint32, campreach::HeadSaid> headSaid;
        const bool sayHead = !partyLocalFirstOn() || campreach::headLineDue(headSaid[PChar->id], static_cast<uint16>(camp->zone), partyLocalMs(tick));
        if (headSaid.size() > 4096)
        {
            std::erase_if(headSaid, [&](const auto& row) { return partyLocalMs(tick) - row.second.atMs > campreach::kAvoidMs; });
        }
        if (sayHead && partyGatherOn())
        {
            if (const auto* why = pastCampText(lastPastCampWhy()); why[0] != '\0')
            {
                ShowInfoFmt("bots: {}'s party camp choice: zone {} ({}, from {})", PChar->getName(), campZoneText(PChar, camp->zone), why,
                            campZoneText(PChar, PChar->getZone()));
            }
        }
        if (!sayHead)
        {
        }
        else if (recamp)
        {
            ShowInfoFmt("bots: {}'s party heads to a new camp in zone {} (avg {})", PChar->getName(), campZoneText(PChar, camp->zone), average);
        }
        else if (localGo && (!full || apart))
        {
            // S415 R15 PARTY_LOCAL_FIRST: left with who's here.
            const auto size = static_cast<int>(PChar->PParty->members.size());
            ++partylocal::localStats().headOuts;
            // S415 R18: the apart members are re-checked every tick while the party is short (startHeadOut's gate).
            ShowInfoFmt("bots: {}'s party heads out with {} of {} here ({} apart follow), camp in zone {} (avg {}, recruiting {} s)", PChar->getName(), here, size,
                        size - here, campZoneText(PChar, camp->zone), average, recruitingSec);
        }
        else if (full)
        {
            ShowInfoFmt("bots: {}'s party is full, heading to camp in zone {} (avg {})", PChar->getName(), campZoneText(PChar, camp->zone), average);
        }
        else
        {
            ShowInfoFmt("bots: {}'s party heads to camp in zone {} (avg {})", PChar->getName(), campZoneText(PChar, camp->zone), average);
        }
    }
}

auto campsIn(const std::vector<Place>& camps, const xi::ZoneId zone) -> std::vector<Place>
{
    std::vector<Place> spots;
    for (const auto& camp : camps)
    {
        if (camp.zone == zone)
        {
            spots.push_back(camp);
        }
    }
    return spots;
}

// Another camp, preferably past hunt range so the walk is worth it. Same ring login uses.
auto pickPreySpot(const std::vector<Place>& spots, const position_t& from, const bool elsewhere) -> std::optional<Place>
{
    if (spots.empty())
    {
        return std::nullopt;
    }

    std::vector<Place> far;
    if (!elsewhere)
    {
        for (const auto& spot : spots)
        {
            if (distance(spot.pos, from) > kHuntRange)
            {
                far.push_back(spot);
            }
        }
    }

    const auto& pool = far.empty() ? spots : far;
    const auto& camp = pool[xirand::GetRandomNumber<std::size_t>(pool.size())];
    return Place{ camp.zone, spotNear(camp.zone, camp.pos, 5.0f, 25.0f, true).point };
}

// A free-time camp walk is still on the road. Southern San d'Oria is not a starting area, and it is
// the only way between the two Ronfaure fields.
auto preyWalkOn(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (!moveFreeOn() || PChar == nullptr || !bot.preySpot || PChar->getZone() == bot.preySpot->zone)
    {
        return false;
    }
    const auto goal = routeGoal(PChar->id);
    return goal && *goal == bot.preySpot->zone;
}

void dropPreyRoute(const uint32 charId)
{
    endFreeRoute(charId, "prey");
    endFreeRoute(charId, "roam");
}

auto activityName(Activity activity) -> const char*;

// The bazaar replay runs before the party block and the errand give-up. The trip can still be set
// on this tick and be about to drop. Closing then would take the prices down for a walk that never starts.
auto freeErrandGoing(const Bot& bot, const CCharEntity* PChar, const std::string_view why, const xi::ZoneId zone) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (why == "dynamis")
    {
        return true;
    }
    const bool party = bot.withPlayer || PChar->PParty != nullptr;
    if (why == "prey" || why == "roam")
    {
        return !party && bot.preySpot && bot.preySpot->zone == zone;
    }
    if (why == "fish")
    {
        if (!bot.fishing || bot.fishing->zone != zone)
        {
            return false;
        }
        if (!party)
        {
            return true;
        }
        const auto* PLead    = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
        const bool  poolLead = PLead != nullptr && isPoolChar(PLead->id);
        return !bot.withPlayer && poolLead && (bot.citizen || bstSoloer(PChar));
    }
    if (why == "craft")
    {
        return !party && bot.crafting && bot.crafting->zone == zone;
    }
    if (why == "shop")
    {
        if (!bot.shop || bot.shop->zone != zone)
        {
            return false;
        }
        // A real player's party, and a bot already with a player, are not a wage walk. The first
        // spell still crosses. notePlayerFollow stamps partyErrand after this check when a real
        // player leads. A member whose leader is still a bot has no stamp. The leader of a party
        // with another PC does not keep the hold.
        const bool inParty = PChar->PParty != nullptr;
        const bool coreLeave = coreShopTrip(bot) && !leadsFieldParty(PChar);
        WageZoneFacts zoneFacts;
        zoneFacts.wage          = bot.shop->wage;
        zoneFacts.partyErrand   = bot.shop->partyErrand;
        zoneFacts.coreLeave     = coreLeave;
        zoneFacts.partyTownSame = bot.shop->partyTown && PChar->getZone() == bot.shop->zone;
        zoneFacts.withPlayer    = bot.withPlayer;
        zoneFacts.inParty       = inParty;
        zoneFacts.realPlayer    = inParty && partyHasRealPlayer(PChar->PParty);
        return wageZoneHold(zoneFacts);
    }
    if (why == "bazaar")
    {
        if (!bot.bazaar || !bot.activitySpot || bot.activitySpot->zone != zone)
        {
            return false;
        }
        // A bazaar activity is dropped for a party. A farm sit has no activity and keeps walking.
        return bot.activity != Activity::Bazaar || !party;
    }
    if (why == "auction")
    {
        return !party && bot.auction && bot.auction->zone == zone;
    }
    if (why == "solo" || why == "seeking" || why == "farm" || why == "gather")
    {
        return !party && activityName(bot.activity) == why && bot.activitySpot && bot.activitySpot->zone == zone;
    }
    return false;
}

// Solo under SOLO_BELOW, in a starting area, with nothing in hunt range: walk to another camp in the zone.
// No camp that fits means the zone is outgrown: travel to the nation's other starting zone. At most one new
// spot per 2 minutes. A bot in a real player's party never reaches this.
// The camp walk seekPrey and roamStarting share. label is the route, swap, and travel name.
// walkTo stays "prey" for both: roamStarting already walked under "prey" while its routes said "roam".
// logMove: seekPrey logs "moves on to find prey". roamStarting does not.
// crowdAlways: seekPrey spreads whenever CROWD is on and does not fall through to findCamps.
// roamStarting spreads only in a starting area under SOLO_BELOW, then falls through when that picks nothing.
// The caller has already handled healing and engaged.
auto preyWalk(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const char* label, const bool logMove,
              const bool crowdAlways) -> bool
{
    // A cross-zone camp walks until it arrives or the hop fails. The 2 minute pick clock does not abandon it.
    if (moveFreeOn() && bot.preySpot && PChar->getZone() != bot.preySpot->zone)
    {
        if (errandBusy(bot) || moveSwapHeld(PChar, bot.preySpot->zone, label))
        {
            if (const auto goal = routeGoal(PChar->id); goal && *goal == bot.preySpot->zone)
            {
                endRoute(PChar->id);
            }
            dropPreyRoute(bot.charId);
            bot.preySpot.reset();
            return false;
        }
        const auto step = routeFree(PChar, bot.preySpot->zone, bot.preySpot->pos, label, tick, &bot, &packets);
        if (step == RouteMove::Failed)
        {
            bot.preySpot.reset();
            bot.nextPreyMove = tick + kPreyMove;
            bot.home         = PChar->loc.p;
            return false;
        }
        if (step != RouteMove::Arrived)
        {
            return true;
        }
        bot.home = bot.preySpot->pos;
        if (distance(PChar->loc.p, bot.preySpot->pos) > kPreyNear)
        {
            walkTo(PChar, bot.preySpot->pos, kPreyNear, tick, "prey");
            return true;
        }
        bot.preySpot.reset();
        bot.preyDrySince = tick;
        bot.home         = PChar->loc.p;
        return false;
    }

    if (bot.preySpot && tick < bot.nextPreyMove)
    {
        if (PChar->getZone() != bot.preySpot->zone)
        {
            if (errandBusy(bot) || moveSwapHeld(PChar, bot.preySpot->zone, label))
            {
                bot.preySpot.reset();
                return false;
            }
            travel(PChar, bot.preySpot->zone, bot.preySpot->pos, label);
            bot.preySpot.reset();
            return true;
        }
        if (distance(PChar->loc.p, bot.preySpot->pos) > kPreyNear)
        {
            walkTo(PChar, bot.preySpot->pos, kPreyNear, tick, "prey");
            return true;
        }
        bot.preySpot.reset();
        bot.preyDrySince = tick;
        bot.home         = PChar->loc.p;
        return false;
    }

    if (bot.preyDrySince == timer::time_point{})
    {
        bot.preyDrySince = tick;
        return false;
    }
    if (tick - bot.preyDrySince < kPreyDry || tick < bot.nextPreyMove)
    {
        return false;
    }

    const auto level = static_cast<uint8>(PChar->GetMLevel());
    const auto spread = [&]() -> std::optional<Place>
    {
        const auto region = regionNation(PChar->getZone());
        const auto nation = region ? *region : static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
        return spreadStarter(level, nation, PChar->getZone(), &PChar->loc.p);
    };
    const auto pickCamps = [&]() -> std::optional<Place>
    {
        const auto camps     = findCamps(level);
        auto       spots     = campsIn(camps, PChar->getZone());
        bool       elsewhere = false;
        if (spots.empty())
        {
            const auto region = regionNation(PChar->getZone());
            const auto nation = region ? *region : static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
            if (const auto other = otherStartingZone(nation, PChar->getZone()))
            {
                spots     = campsIn(camps, *other);
                elsewhere = true;
            }
        }
        return pickPreySpot(spots, PChar->loc.p, elsewhere);
    };

    std::optional<Place> picked;
    if (crowdAlways)
    {
        picked = crowdOn() ? spread() : pickCamps();
    }
    else
    {
        if (crowdOn() && inStartingArea(PChar->getZone()))
        {
            const auto soloBelow = soloBelowLevel();
            if (soloBelow > 0 && static_cast<uint32>(level) < soloBelow)
            {
                picked = spread();
            }
        }
        if (!picked)
        {
            picked = pickCamps();
        }
    }
    if (!picked)
    {
        // Nowhere that fits. Look again later, not every tick (findCamps walks every zone).
        bot.nextPreyMove = tick + kPreyMove;
        return false;
    }

    bot.nextPreyMove = tick + kPreyMove;
    bot.preyDrySince = tick;
    if (logMove)
    {
        ShowInfoFmt("bots: {} moves on to find prey (level {})", bot.name, static_cast<int>(level));
    }

    if (picked->zone != PChar->getZone())
    {
        if (errandBusy(bot) || moveSwapHeld(PChar, picked->zone, label))
        {
            bot.nextPreyMove = tick + std::chrono::minutes(1);
            return false;
        }
        if (moveFreeOn())
        {
            bot.preySpot    = picked;
            const auto step = routeFree(PChar, picked->zone, picked->pos, label, tick, &bot, &packets);
            if (step == RouteMove::Failed)
            {
                bot.preySpot.reset();
                bot.nextPreyMove = tick + kPreyMove;
                bot.home         = PChar->loc.p;
                return false;
            }
            if (step == RouteMove::Arrived && distance(PChar->loc.p, picked->pos) <= kPreyNear)
            {
                bot.preySpot.reset();
                bot.preyDrySince = tick;
                bot.home         = PChar->loc.p;
                return false;
            }
            if (step == RouteMove::Arrived)
            {
                bot.home = picked->pos;
                walkTo(PChar, picked->pos, kPreyNear, tick, "prey");
            }
            return true;
        }
        travel(PChar, picked->zone, picked->pos, label);
        bot.preyDrySince = {};
        return true;
    }

    bot.preySpot = picked;
    bot.home     = picked->pos;
    walkTo(PChar, picked->pos, kPreyNear, tick, "prey");
    return true;
}

auto seekPrey(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto soloBelow = soloBelowLevel();
    // The city between the two fields is not a starting area. A walk already on that road keeps going.
    const bool crossing = preyWalkOn(bot, PChar);
    if (bot.citizen || bot.withPlayer || PChar->PParty != nullptr || soloBelow == 0 || static_cast<uint32>(PChar->GetMLevel()) >= soloBelow ||
        (!inStartingArea(PChar->getZone()) && !crossing))
    {
        if (bot.preySpot)
        {
            dropPreyRoute(bot.charId);
        }
        bot.preySpot.reset();
        bot.preyDrySince = {};
        return false;
    }

    // Engaged or healing pauses the hop. The walk stays, and the next calm tick resumes it.
    if (PChar->PAI == nullptr || PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing) || PChar->PAI->IsEngaged())
    {
        return false;
    }
    return preyWalk(bot, packets, PChar, tick, "prey", true, true);
}

// Harvesting, logging, mining, excavation. The name is what prettyName makes of the NPC ("Harvesting_Point").
struct Helm
{
    const char* name;
    uint16      tool;
    const char* toolName;
};

constexpr Helm kHelm[] = {
    { "Harvesting Point", 1020, "sickle" },
    { "Logging Point", 1021, "hatchet" },
    { "Mining Point", 605, "pickaxe" },
    { "Excavation Point", 605, "pickaxe" },
};

auto toolCount(CCharEntity* PChar, const uint16 itemId) -> int32
{
    return static_cast<int32>(charutils::getItemCount(PChar, itemId));
}

// -1 when the bag isn't there (a character mid zone-in). Callers stop or skip rather than dereference it.
auto freeSlots(CCharEntity* PChar) -> int
{
    auto* PBag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    return PBag != nullptr ? static_cast<int>(PBag->GetFreeSlotsCount()) : -1;
}

// Inventory only. getItemCount sums the satchel and the safe, and a feed cannot trade those.
auto inventoryQty(CCharEntity* PChar, const uint16 itemId) -> int
{
    auto* bag = PChar != nullptr ? PChar->getStorage(xi::Container::Inventory) : nullptr;
    if (bag == nullptr || itemId == 0)
    {
        return 0;
    }
    int total = 0;
    for (const auto slot : bag->SearchItems(itemId))
    {
        if (slot == 0)
        {
            continue;
        }
        if (const auto* item = bag->GetItem(slot); item != nullptr)
        {
            total += static_cast<int>(item->getQuantity());
        }
    }
    return total;
}

auto activityName(const Activity activity) -> const char*
{
    switch (activity)
    {
        case Activity::Solo:    return "solo";
        case Activity::Farm:    return "farm";
        case Activity::Gather:  return "gather";
        case Activity::Fish:    return "fish";
        case Activity::Craft:   return "craft";
        case Activity::Seeking: return "seeking";
        case Activity::Bazaar:  return "bazaar";
        case Activity::Auction: return "auction";
        case Activity::None:    return "idle";
    }
    return "idle";
}

// A client ends a cutscene with 0x05B, and that handler drops a HELM offer the script never took.
// Zoning has already dropped the character: nothing is sent from there. An offer that never
// opened a cutscene has no cancel packet, so it is cleared the same way the event-end handler does.
void closeGatherHold(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear)
    {
        return;
    }
    if (PChar->currentEvent != nullptr && PChar->isInEvent() && PChar->currentEvent->eventId != kEntryEvent)
    {
        finishEvent(bot, packets, PChar);
    }
    if (PChar->isInEvent())
    {
        return;
    }
    if (auto* offer = PChar->activeTransaction<NpcTradeTransaction>())
    {
        PChar->removeTransaction(offer);
        if (PChar->TradeContainer != nullptr)
        {
            PChar->TradeContainer->Clean();
        }
    }
}

void stopGather(Bot& bot, PacketSystem& packets, const timer::time_point tick, const char* reason)
{
    if (!bot.gather)
    {
        return;
    }
    endFreeRoute(bot.charId, "gather");
    if (auto* PChar = bot.entity())
    {
        closeGatherHold(bot, packets, PChar);
    }
    const bool asActivity = bot.activity == Activity::Gather;
    bot.gather.reset();
    bot.nextGather = tick + kGatherRest;
    if (asActivity)
    {
        stopActivity(bot, tick, reason);
        return;
    }
    ShowInfoFmt("bots: {} stops gathering: {}", bot.name, reason);
}

// The yield is already in the inventory. End the cutscene the way any other one ends, then count it.
void finishGather(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    auto& trip     = *bot.gather;
    trip.waiting   = false;
    trip.tradedAt  = {};
    finishEvent(bot, packets, PChar);

    const auto left = toolCount(PChar, trip.tool);
    if (trip.tools - left == 1)
    {
        ShowInfoFmt("bots: {}'s {} broke", bot.name, trip.toolName);
    }
    ++trip.done;
    ShowInfoFmt("bots: {} gathered at {} ({} of 8)", bot.name, trip.pointName, static_cast<int>(trip.done));

    if (trip.done >= kGatherTrades)
    {
        stopGather(bot, packets, tick, "8 trades");
        return;
    }
    if (tick >= trip.until)
    {
        stopGather(bot, packets, tick, "5 minutes");
        return;
    }
    if (const auto slots = freeSlots(PChar); slots < 0 || slots < kGatherFree)
    {
        stopGather(bot, packets, tick, slots < 0 ? "no inventory" : "fewer than 3 free slots");
        return;
    }
    if (left <= 0)
    {
        stopGather(bot, packets, tick, "no tool left");
        return;
    }
    trip.tools     = left;
    trip.nextTrade = tick + kGatherGap;
}

auto helmOf(CNpcEntity* PNpc) -> const Helm*
{
    if (PNpc->status != xi::Status::Normal)
    {
        return nullptr;
    }
    const auto name = prettyName(PNpc->getName());
    for (const auto& point : kHelm)
    {
        if (name == point.name)
        {
            return &point;
        }
    }
    return nullptr;
}

auto helmVisible(CNpcEntity* PNpc) -> bool
{
    return PNpc != nullptr && PNpc->status == xi::Status::Normal;
}

auto npcById(CCharEntity* PChar, const uint32 id) -> CNpcEntity*
{
    if (PChar->loc.zone == nullptr)
    {
        return nullptr;
    }
    CNpcEntity* found = nullptr;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (found == nullptr && PNpc->id == id)
            {
                found = PNpc;
            }
        });
    return found;
}

struct HelmPick
{
    CNpcEntity* npc{};
    const Helm* kind{};
};

// The nearest visible point inside kGatherRange. Hidden points (relocating) are skipped.
auto nearestHelm(CCharEntity* PChar) -> HelmPick
{
    HelmPick best;
    if (PChar->loc.zone == nullptr)
    {
        return best;
    }
    float    bestDist = kGatherRange;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            const auto* kind = helmOf(PNpc);
            if (kind == nullptr)
            {
                return;
            }
            const float dist = distance(PChar->loc.p, PNpc->loc.p);
            if (dist <= kGatherRange && (best.npc == nullptr || dist < bestDist))
            {
                best.npc  = PNpc;
                best.kind = kind;
                bestDist  = dist;
            }
        });
    return best;
}

// Where seekPrey would run, once per hunt look that found nothing: sometimes walk to a point instead.
// The roll is that look, not every follow tick. No point within 80 yalms, or the roll misses: seekPrey runs as before.
auto startGather(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const bool asked = false) -> bool
{
    if (PChar->PAI == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return false;
    }
    if (bot.citizen || bot.withPlayer || PChar->PParty != nullptr || PChar->PAI->IsEngaged() ||
        PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        return false;
    }
    // A pilot ask skips the cooldown and the chance. The point and a free bag still have to be there.
    if (!asked && tick < bot.nextGather)
    {
        return false;
    }

    if (freeSlots(PChar) < kGatherFree)
    {
        return false;
    }

    const auto picked = nearestHelm(PChar);
    if (picked.npc == nullptr)
    {
        return false;
    }
    if (!asked && xirand::GetRandomNumber<uint32>(100) >= settingOr<uint32>("bots.GATHER_CHANCE", 15))
    {
        return false;
    }

    Gather trip;
    trip.pointId   = picked.npc->id;
    trip.targid    = picked.npc->targid;
    trip.pointName = picked.kind->name;
    trip.tool      = picked.kind->tool;
    trip.toolName  = picked.kind->toolName;
    trip.tools     = toolCount(PChar, trip.tool);
    trip.until     = tick + kGatherTrip;
    trip.nextTrade = tick;
    if (trip.tools <= 0)
    {
        trip.giveTool = trip.tool;
    }

    dropPreyRoute(bot.charId);
    bot.preySpot.reset();
    bot.preyDrySince = {};
    bot.gather       = std::move(trip);
    ShowInfoFmt("bots: {} goes gathering at {} in {}", bot.name, bot.gather->pointName, campZoneText(PChar, PChar->getZone()));
    return true;
}

// Walk to the point, trade one tool, and wait out the event. False once the trip has ended.
auto onGatherTrip(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    auto& trip = *bot.gather;
    if (PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return true;
    }
    if (tick >= trip.until)
    {
        stopGather(bot, packets, tick, "5 minutes");
        return false;
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        stopGather(bot, packets, tick, "resting");
        return false;
    }

    auto* PNpc = npcById(PChar, trip.pointId);
    if (trip.waiting)
    {
        if (tick - trip.tradedAt >= kGatherEvent)
        {
            const auto left = toolCount(PChar, trip.tool);
            if (trip.tools - left == 1)
            {
                ShowInfoFmt("bots: {}'s {} broke", bot.name, trip.toolName);
            }
            stopGather(bot, packets, tick, "no event");
            return false;
        }
        if (helmVisible(PNpc))
        {
            PChar->PAI->PathFind->Clear();
            PChar->PAI->PathFind->LookAt(PNpc->loc.p);
        }
        return true;
    }

    if (!helmVisible(PNpc))
    {
        stopGather(bot, packets, tick, PNpc == nullptr ? "point gone" : "point hidden");
        return false;
    }

    const auto have = toolCount(PChar, trip.tool);
    if (have <= 0 && trip.giveTool == 0)
    {
        stopGather(bot, packets, tick, "no tool left");
        return false;
    }

    // A real player on the point: stand on the far side of it, still inside the trade range.
    position_t  stand   = PNpc->loc.p;
    bool        shifted = false;
    if (interactionsOn())
    {
        if (const auto* POn = realPlayerAt(PChar->getZone(), PNpc->loc.p, 2.0f))
        {
            const float dx  = PNpc->loc.p.x - POn->loc.p.x;
            const float dz  = PNpc->loc.p.z - POn->loc.p.z;
            const float len = std::sqrt(dx * dx + dz * dz);
            const float ux  = len < 0.2f ? 1.0f : dx / len;
            const float uz  = len < 0.2f ? 0.0f : dz / len;
            stand.x         = PNpc->loc.p.x + ux * 3.5f;
            stand.z         = PNpc->loc.p.z + uz * 3.5f;
            shifted         = true;
            if (distance(PChar->loc.p, stand) > 1.5f && throttle(bot, 0xE1001u, POn->id, std::chrono::minutes(5), tick))
            {
                ShowInfoFmt("bots: {} yields spot with {}", bot.name, POn->getName());
                noteInteraction("spot");
            }
        }
    }
    const float within = shifted ? 1.5f : kGatherNear;
    if (distance(PChar->loc.p, stand) > within)
    {
        walkTo(PChar, stand, within, tick, "a gather point");
        return true;
    }

    if (PChar->PAI->PathFind->IsFollowingPath())
    {
        PChar->PAI->PathFind->Clear();
    }
    PChar->PAI->PathFind->LookAt(PNpc->loc.p);

    // The stack arrives from restock on the tick after the trip starts. The tool grant is not on the
    // 2 second clock. Stand here until then, and between trades.
    if (have <= 0 || tick < trip.nextTrade)
    {
        return true;
    }
    if (const auto slots = freeSlots(PChar); slots < 0 || slots < kGatherFree)
    {
        stopGather(bot, packets, tick, slots < 0 ? "no inventory" : "fewer than 3 free slots");
        return false;
    }
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
        return true;
    }
    if (PChar->isInEvent())
    {
        if (trip.waiting && PChar->currentEvent != nullptr && PChar->currentEvent->eventId != kEntryEvent)
        {
            finishGather(bot, packets, PChar, tick);
        }
        return true;
    }

    // Slot index for the trade, the same one useItem sends from SearchItem.
    auto*      PBag = PChar->getStorage(xi::Container::Inventory);
    const auto slot = PBag != nullptr ? PBag->SearchItem(trip.tool) : ERROR_SLOTID;
    if (slot == ERROR_SLOTID)
    {
        stopGather(bot, packets, tick, "no tool left");
        return false;
    }

    // A god ??? (qm1 and the rest) or a Sea ??? (qm_jailer_of_love and the rest) pops from a trade.
    if (eventZoneOn(PChar->getZone()))
    {
        const auto script = lowerCase(PNpc->getName());
        const auto packet = lowerCase(PNpc->packetName);
        const auto qm     = [](const std::string& name) { return name == "???" || name.starts_with("qm"); };
        if (qm(script) || qm(packet))
        {
            const char* why = "a god spawn";
            if (seaZone(PChar->getZone()))
            {
                why = "a ??? trade";
            }
            else if (dynamisZone(PChar->getZone()))
            {
                why = "a dynamis pop";
            }
            stopGather(bot, packets, tick, why);
            return false;
        }
    }

    trip.tools       = have;
    auto  packet     = makePacket<GP_CLI_COMMAND_ITEM_TRANSFER>();
    auto* trade      = packet->as<GP_CLI_COMMAND_ITEM_TRANSFER>();
    trade->UniqueNo  = PNpc->id;
    trade->ActIndex  = PNpc->targid;
    trade->ItemNum   = 1;
    for (uint8 i = 0; i < 10; ++i)
    {
        trade->ItemNumTbl[i]           = 0;
        trade->PropertyItemIndexTbl[i] = 0;
    }
    trade->ItemNumTbl[0]           = 1;
    trade->PropertyItemIndexTbl[0] = static_cast<uint8>(slot);
    send(bot, packets, *packet);
    trip.waiting  = true;
    trip.tradedAt = tick;

    // The handler usually opens the event before send returns. End it now; the next think does it if not.
    if (PChar->isInEvent() && PChar->currentEvent != nullptr && PChar->currentEvent->eventId != kEntryEvent)
    {
        finishGather(bot, packets, PChar, tick);
    }
    return true;
}

// A free bot picks one of these and keeps it until it ends. The pick is at most every few minutes.
// Party camps, pulls, and invites are unchanged. ACTIVITIES false never reaches here.

auto activitiesOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.ACTIVITIES", false); });
}

// No party, not recruiting, not heading out with one, not a citizen. The census counts these even mid-event.
auto freeBot(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (!activitiesOn() || PChar == nullptr || bot.citizen || PChar->PParty != nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (recruitByLeader(PChar->id) != nullptr || bot.headingOut || bot.returnUntil != timer::time_point{})
    {
        return false;
    }
    return true;
}

// The picker only runs while the character can walk. The census uses freeBot, so a cutscene still counts.
auto activityOwns(const Bot& bot, const CCharEntity* PChar) -> bool
{
    return freeBot(bot, PChar) && PChar->status == xi::Status::Normal && !PChar->isDead();
}

auto nameHash(const std::string& name) -> uint32
{
    uint32 hash = 2166136261u;
    for (const unsigned char c : name)
    {
        hash = (hash ^ c) * 16777619u;
    }
    return hash;
}

// Built-in shares of a free bot's next activity. Seeking stays about a third so a party can still fill.
// Fish and craft start Z2's trips. FISH_CHANCE and CRAFT_CHANCE stay on the old hunt look, and only while ACTIVITIES is off.
// ACTIVITY_WEIGHTS in settings replaces any key it sets, before the level and bag adjustments below.
struct ActivityWeights
{
    int solo{ 22 };
    int farm{ 14 };
    int gather{ 12 };
    int fish{ 8 };
    int craft{ 8 };
    int seeking{ 36 };
    int bazaar{ 10 }; // only while a finished trip left something to list; adjustedWeights zeros it otherwise
    int auction{ 10 }; // AH_ENABLED false zeros it. The key in ACTIVITY_WEIGHTS is "auction"
};

auto readWeight(sol::table table, const char* key, const int fallback) -> int
{
    const sol::object value = table[key];
    if (!value.valid() || value.get_type() != sol::type::number)
    {
        return fallback;
    }
    return std::max(0, static_cast<int>(value.as<double>()));
}

auto baseWeights() -> ActivityWeights
{
    static bool          ready = false;
    static uint64        seen  = 0;
    static ActivityWeights cached{};
    const auto           gen = settings::detail::generation.load();
    if (ready && seen == gen)
    {
        return cached;
    }
    ready         = true;
    seen          = gen;
    cached        = ActivityWeights{ 22, 14, 12, 8, 8, 36, 10, 10 };
    const sol::object xiObj = lua["xi"];
    if (!xiObj.is<sol::table>())
    {
        return cached;
    }
    const sol::object settingsObj = xiObj.as<sol::table>()["settings"];
    if (!settingsObj.is<sol::table>())
    {
        return cached;
    }
    const sol::object botsObj = settingsObj.as<sol::table>()["bots"];
    if (!botsObj.is<sol::table>())
    {
        return cached;
    }
    const sol::object tableObj = botsObj.as<sol::table>()["ACTIVITY_WEIGHTS"];
    if (!tableObj.is<sol::table>())
    {
        return cached;
    }
    auto table = tableObj.as<sol::table>();
    cached.solo      = readWeight(table, "solo", cached.solo);
    cached.farm      = readWeight(table, "farm", cached.farm);
    cached.gather    = readWeight(table, "gather", cached.gather);
    cached.fish      = readWeight(table, "fish", cached.fish);
    cached.craft     = readWeight(table, "craft", cached.craft);
    cached.seeking   = readWeight(table, "seeking", cached.seeking);
    cached.bazaar    = readWeight(table, "bazaar", cached.bazaar);
    cached.auction   = readWeight(table, "auction", cached.auction);
    return cached;
}

auto solosWell(const xi::Job job) -> bool
{
    return job == xi::Job::BST || job == xi::Job::RDM || job == xi::Job::NIN || job == xi::Job::BLU || job == xi::Job::SMN;
}

// Mob levels relative to the bot. Most jobs want an easy fight; these five can stand a little higher.
// A solo beastmaster takes a camp above its level: the pet fights the mob, not the bot.
auto soloGaps(const xi::Job job) -> std::pair<int, int>
{
    if (solosWell(job))
    {
        return { -1, 2 };
    }
    return { -3, 1 };
}

auto freeSoloCamp(const CCharEntity* PChar, const int level, const int loGap, const int hiGap) -> bool;

auto soloGaps(const CCharEntity* PChar) -> std::pair<int, int>
{
    if (bstSoloer(PChar))
    {
        const int  level = static_cast<int>(PChar->GetMLevel());
        const auto band  = bstCharmBand(level);
        if (freeSoloCamp(PChar, level, band.first, band.second))
        {
            return band;
        }
        // No camp in the charm band. A jug can take the usual solo band; an empty one leaves solo weight at 0.
        return { -1, 2 };
    }
    auto gaps = soloGaps(PChar != nullptr ? PChar->GetMJob() : xi::Job::NONE);
    // Easy prey is the levels under the bot. +1 is Tough and is what killed the spell-less BLMs.
    // A low mage's Decent Challenge is a level under it (gap -1). Even Match stays off the camp list,
    // except at level 1, where nothing is weaker and a same-level camp is the only fight.
    if (PChar != nullptr && PChar->PParty == nullptr && lowLevelMage(PChar))
    {
        const int cap = PChar->GetMLevel() <= 1 ? 0 : -1;
        gaps.second   = std::min(gaps.second, cap);
    }
    else if (spelllessMelee(PChar))
    {
        gaps.second = std::min(gaps.second, 0);
    }
    return gaps;
}

// soloGaps, then the Even Match cap. The hunt uses it, and so do the den, the solo
// start, and seeking: those three send the bot somewhere the hunt then picks from.
// Weights, supply, auction, grass, and the farm window stay on soloGaps.
auto soloPickGaps(const CCharEntity* PChar) -> std::pair<int, int>
{
    auto gaps = soloGaps(PChar);
    if (PChar != nullptr)
    {
        gaps.second = pickingHi(gaps.second, PChar->PParty == nullptr, safeSoloPicksOn());
    }
    return gaps;
}

auto charmedPickHi(const CCharEntity* PChar) -> int
{
    const bool unpartied = PChar != nullptr && PChar->PParty == nullptr;
    return charmedHi(unpartied, safeSoloPicksOn());
}

// The camp's own band starts at or under the bot and still reaches the solo window.
// A positive loGap is the beastmaster band: the camp may start above the bot.
auto campFitsSolo(const camps::Camp& row, const int level, const int loGap, const int hiGap) -> bool
{
    if (loGap > 0)
    {
        if (static_cast<int>(row.hi) < level + loGap || static_cast<int>(row.lo) > level + hiGap)
        {
            return false;
        }
        return !afterEra(row.zone);
    }
    if (static_cast<int>(row.lo) > level || static_cast<int>(row.hi) < level + loGap || static_cast<int>(row.lo) > level + hiGap)
    {
        return false;
    }
    return !afterEra(row.zone);
}

// campMob's checks, with the solo window instead of the party's +1 to +5.
// look.on drops a name the death book refuses in zone. The default look keeps the old answer.
auto soloMob(const CMobEntity* PMob, const std::string_view targets, const int level, const int loGap, const int hiGap, const DeathLook& look = {}, const uint16 zone = 0) -> bool
{
    if (PMob == nullptr || PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr || !PMob->isAlive() || PMob->PAI == nullptr || !PMob->PAI->IsSpawned())
    {
        return false;
    }
    const int lv = static_cast<int>(PMob->GetMLevel());
    if (lv < level + loGap || lv > level + hiGap)
    {
        return false;
    }
    if (look.on && !campPreyCounts(true, nameAvoided(look, zone, PMob->packetName, PMob->getName())))
    {
        return false;
    }
    // S415 R1: a spot beside where an NM hit an unpartied bot is not solo prey (look.on: SAFE_SOLO_PICKS, unpartied).
    if (look.on && zone != 0 && nmDangerBook().near(zone, PMob->loc.p.x, PMob->loc.p.z, look.tick))
    {
        return false;
    }
    return targets.empty() || matchesTargets(PMob, targets);
}

// Charmed BST hunts any mob in -4..+2. A dry-spot move has to use that window, not the row's.
struct SoloPrey
{
    std::string_view targets;
    int              lo{};
    int              hi{};
};

auto soloPreyOf(const CCharEntity* PChar, const uint16 row) -> SoloPrey
{
    const bool charmed = PChar != nullptr && bstSoloer(PChar) && PChar->PPet != nullptr && PChar->PPet->isCharmed;
    if (charmed)
    {
        // SAFE_SOLO_PICKS: unpartied stops at Even Match. +1 is Tough. Off, and a party, keep +2.
        return SoloPrey{ {}, -4, charmedPickHi(PChar) };
    }
    const auto gaps    = soloPickGaps(PChar);
    const auto targets = row < camps::kCamps.size() ? camps::kCamps[row].targets : std::string_view{};
    return { targets, gaps.first, gaps.second };
}

// The next built spot of this row that is free and has live solo prey. Empty when every other opening is dry or full.
auto pickLiveSoloSpot(CCharEntity* PChar, const uint16 row, const uint32 exceptId, const std::string_view targets, const int loGap, const int hiGap, const DeathLook& look = {}) -> std::optional<camps::Spot>
{
    if (PChar == nullptr || row >= camps::kCamps.size())
    {
        return std::nullopt;
    }
    const auto& campRow = camps::kCamps[row];
    auto*       PZone   = zoneutils::GetZone(static_cast<xi::ZoneId>(campRow.zone));
    if (PZone == nullptr)
    {
        return std::nullopt;
    }
    const int  level   = static_cast<int>(PChar->GetMLevel());
    const auto zoneId  = static_cast<uint16>(campRow.zone);
    // Same prey a solo low mage will actually take. A spot of Decent mobs or linkers is one it walks
    // to and then refuses, and the dry clock sends it to the next one.
    // lowMagePrey is the cheap filter. linkBeside walks the mob's party, so it is asked only of a
    // mob inside a free spot that could still win, not of every live mob in the zone.
    const bool lowMage = PChar->PParty == nullptr && lowLevelMage(PChar);
    const auto pick    = pickLiveSpot(PChar, PZone, campSpotsForRow(row), false,
                                      [&](CMobEntity* PMob)
                                      {
                                          if (!soloMob(PMob, targets, level, loGap, hiGap, look, zoneId))
                                          {
                                              return false;
                                          }
                                          if (!lowMage)
                                          {
                                              return true;
                                          }
                                          return lowMagePrey(PChar, PMob);
                                      },
                                      exceptId, lowMage ? linkBeside : nullptr);
    return pick.spot;
}

// Same claims, players, and Normal-type checks huntTarget already uses. Not pullable: that window is the party's.
auto skipMob(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    return PMob->isDead() || PMob->PAI == nullptr || !PMob->PAI->IsSpawned() || PMob->PAI->IsEngaged() || PMob->m_OwnerID.isSet() ||
           PMob->m_Type != xi::MobType::Normal || leaveForPlayers(PChar, PMob);
}

auto zoneRank(const xi::ZoneId here, const xi::ZoneId there) -> int
{
    if (here == there)
    {
        return 0;
    }
    for (const auto near : neighborZones(here))
    {
        if (near == there)
        {
            return 1;
        }
    }
    return 2;
}

auto fieldZone(const xi::ZoneId zone) -> bool
{
    auto* PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return false;
    }
    const auto type = static_cast<uint16>(PZone->GetTypeMask());
    if ((type & static_cast<uint16>(xi::ZoneType::Instanced)) != 0 || afterEra(static_cast<uint16>(zone)))
    {
        return false;
    }
    return (type & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) != 0;
}

// Under 10, a starting area still counts, so the bot is not treated as out of camps.
auto freeSoloCamp(const CCharEntity* PChar, const int level, const int loGap, const int hiGap) -> bool
{
    tickprof::Span camp(tickprof::Part::Camp);
    if (level < 10)
    {
        return true;
    }
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        const auto& row  = camps::kCamps[index];
        const auto  zone = static_cast<xi::ZoneId>(row.zone);
        // Same zone filter as pickSoloCamp. An instanced or indoor row is not a solo camp.
        if (!campRowSeen(row) || !campFitsSolo(row, level, loGap, hiGap) || !fieldZone(zone))
        {
            continue;
        }
        const auto spots = campSpotsForRow(index);
        if (!spots.empty())
        {
            // A party pulling anywhere in the zone is not a solo camp. Spot claims do not see
            // a real player's party, a set_camp order, or a party still on the old cluster.
            if (partiesCamping(zone, PChar->id) > 0)
            {
                continue;
            }
            // Same prey test as pickSoloCamp. A free spot with nothing alive is not a solo camp.
            auto* PZone = zoneutils::GetZone(zone);
            if (PZone == nullptr)
            {
                continue;
            }
            const auto pick = pickLiveSpot(PChar, PZone, spots, false, [&](CMobEntity* PMob)
                                           { return soloMob(PMob, row.targets, level, loGap, hiGap); });
            if (pick.spot)
            {
                return true;
            }
            // Dry is not a solo camp. All full is: pickSoloCamp stands on the live cluster then.
            if (!pick.dry && clusterSpot(PChar, zone, pick.prey))
            {
                return true;
            }
            continue;
        }
        if (partiesCamping(zone, PChar->id) == 0)
        {
            return true;
        }
    }
    return false;
}

struct SoloPin
{
    uint16 index{};
    uint32 spotId{};
    Place  place{};
};

// A refused built spot is not a place to stand. The row's no-spot camp is the live cluster.
auto soloLoosePlace(CCharEntity* PChar, const uint16 index, const int level, const int loGap, const int hiGap, const DeathLook& look = {}) -> std::optional<Place>
{
    if (PChar == nullptr || index >= camps::kCamps.size())
    {
        return std::nullopt;
    }
    const auto& row  = camps::kCamps[index];
    const auto  zone = static_cast<xi::ZoneId>(row.zone);
    auto*       PZone = zoneutils::GetZone(zone);
    if (PZone == nullptr)
    {
        return std::nullopt;
    }
    const auto              zoneId = static_cast<uint16>(zone);
    std::vector<position_t> live;
    snapshotLive(PZone,
                 [&](CMobEntity* PMob)
                 {
                     if (soloMob(PMob, row.targets, level, loGap, hiGap, look, zoneId))
                     {
                         live.push_back(PMob->loc.p);
                     }
                 });
    const auto stood = clusterSpot(PChar, zone, live);
    if (!stood)
    {
        return std::nullopt;
    }
    return Place{ zone, *stood };
}

auto pickSoloCamp(CCharEntity* PChar, const int level, const int loGap, const int hiGap, const uint16 except, const DeathLook& look = {}) -> std::optional<SoloPin>
{
    tickprof::Span camp(tickprof::Part::Camp);
    struct Cand
    {
        SoloPin pin;
        int     fit{};
        int     travel{};
    };
    std::vector<Cand> cands;
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        if (index == except)
        {
            continue;
        }
        const auto& row  = camps::kCamps[index];
        const auto  zone = static_cast<xi::ZoneId>(row.zone);
        if (!campRowSeen(row) || !campFitsSolo(row, level, loGap, hiGap) || !fieldZone(zone))
        {
            continue;
        }
        auto* PZone = zoneutils::GetZone(zone);
        if (PZone == nullptr)
        {
            continue;
        }
        std::optional<position_t> stood;
        uint32                    spotId = 0;
        const auto                built  = campSpotsForRow(index);
        if (!built.empty())
        {
            // Same skip as the cluster path: another party already pulling here owns the zone.
            if (partiesCamping(zone, PChar->id) > 0)
            {
                continue;
            }
            const auto zoneId = static_cast<uint16>(zone);
            const auto pick = pickLiveSpot(PChar, PZone, built, false, [&](CMobEntity* PMob)
                                           { return soloMob(PMob, row.targets, level, loGap, hiGap, look, zoneId); });
            if (pick.dry)
            {
                continue;
            }
            if (pick.spot)
            {
                stood  = pick.spot->center;
                spotId = pick.spot->id;
            }
        }
        // No built spots, or every one is full: stand on the live cluster, and stay out of a party's camp.
        // soloMob already refused a booked name, once. The list is positions, as it was before the book.
        if (!stood)
        {
            if (partiesCamping(zone, PChar->id) > 0)
            {
                continue;
            }
            const auto zoneId = static_cast<uint16>(zone);
            std::vector<position_t> live;
            snapshotLive(PZone,
                [&](CMobEntity* PMob)
                {
                    if (PMob != nullptr && soloMob(PMob, row.targets, level, loGap, hiGap, look, zoneId))
                    {
                        live.push_back(PMob->loc.p);
                    }
                });
            stood = clusterSpot(PChar, zone, live);
        }
        if (!stood)
        {
            continue;
        }
        const int mid  = (static_cast<int>(row.lo) + static_cast<int>(row.hi)) / 2;
        const int under = level - mid;
        const int fit   = under >= 1 && under <= 8 ? under : 50 + (under < 0 ? -under : under);
        SoloPin   pin;
        pin.index  = index;
        pin.spotId = spotId;
        pin.place  = Place{ zone, *stood };
        cands.push_back(Cand{ pin, fit, zoneRank(PChar->getZone(), zone) });
    }
    if (cands.empty())
    {
        return std::nullopt;
    }
    std::ranges::stable_sort(cands, [](const Cand& a, const Cand& b)
                             {
                                 if (a.fit != b.fit)
                                 {
                                     return a.fit < b.fit;
                                 }
                                 return a.travel < b.travel;
                             });
    const auto which = cands.size() >= 2 ? xirand::GetRandomNumber<std::size_t>(2) : 0;
    return cands[which].pin;
}

// Same ids neighborZones already uses for the three nations and Jeuno.
auto townFor(const uint8 nation) -> xi::ZoneId
{
    switch (nation)
    {
        case 0:  return static_cast<xi::ZoneId>(230); // Southern San d'Oria
        case 1:  return static_cast<xi::ZoneId>(235); // Bastok Markets
        case 2:  return static_cast<xi::ZoneId>(241); // Windurst Woods
        default: return static_cast<xi::ZoneId>(244); // Upper Jeuno
    }
}

auto townStand(const xi::ZoneId town) -> std::optional<position_t>
{
    auto* PZone = zoneutils::GetZone(town);
    if (PZone == nullptr)
    {
        return std::nullopt;
    }
    std::optional<position_t> found;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (found || PNpc->status != xi::Status::Normal || (PNpc->loc.p.x == 0.0f && PNpc->loc.p.z == 0.0f) ||
                skippedNpc(prettyName(PNpc->getName())))
            {
                return;
            }
            found = PNpc->loc.p;
        });
    if (!found)
    {
        return std::nullopt;
    }
    return spotNear(town, *found, 2.0f, 8.0f, true).point;
}

struct HelmSpot
{
    xi::ZoneId  zone{};
    position_t  pos{};
    uint16      tool{};
    const char* pointName{};
    const char* toolName{};
};

// Loaded zones only, and not every tick. A hidden point is still a place that has that kind of HELM.
auto helmSpots() -> const std::vector<HelmSpot>&
{
    static std::vector<HelmSpot> spots;
    static timer::time_point     at{};
    const auto                   now = timer::now();
    if (at != timer::time_point{} && now - at < kCensusEvery)
    {
        return spots;
    }
    at = now;
    spots.clear();
    zoneutils::ForEachZone(
        [&](CZone* PZone)
        {
            if (PZone == nullptr || !fieldZone(PZone->GetID()))
            {
                return;
            }
            PZone->ForEachNpc(
                [&](CNpcEntity* PNpc)
                {
                    if (PNpc->loc.p.x == 0.0f && PNpc->loc.p.z == 0.0f)
                    {
                        return;
                    }
                    const auto name = prettyName(PNpc->getName());
                    for (const auto& point : kHelm)
                    {
                        if (name != point.name)
                        {
                            continue;
                        }
                        HelmSpot spot;
                        spot.zone      = PZone->GetID();
                        spot.pos       = PNpc->loc.p;
                        spot.tool      = point.tool;
                        spot.pointName = point.name;
                        spot.toolName  = point.toolName;
                        spots.push_back(spot);
                        return;
                    }
                });
        });
    return spots;
}

auto holdsHelm(CCharEntity* PChar) -> bool
{
    for (const auto& point : kHelm)
    {
        if (toolCount(PChar, point.tool) > 0)
        {
            return true;
        }
    }
    return false;
}

auto helmAllowed(CCharEntity* PChar, const uint16 tool) -> bool
{
    if (!holdsHelm(PChar))
    {
        return true;
    }
    return toolCount(PChar, tool) > 0;
}

auto pickHelm(CCharEntity* PChar) -> std::optional<HelmSpot>
{
    tickprof::Span  spot(tickprof::Part::Spot);
    const auto& spots = helmSpots();
    const HelmSpot* best = nullptr;
    int             bestRank = 3;
    float           bestDist = 0.0f;
    for (const auto& spot : spots)
    {
        if (!helmAllowed(PChar, spot.tool) || zoneutils::GetZone(spot.zone) == nullptr)
        {
            continue;
        }
        const int   rank = zoneRank(PChar->getZone(), spot.zone);
        const float dist = PChar->getZone() == spot.zone ? distance(PChar->loc.p, spot.pos) : 0.0f;
        if (best == nullptr || rank < bestRank || (rank == bestRank && dist < bestDist))
        {
            best     = &spot;
            bestRank = rank;
            bestDist = dist;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return *best;
}

auto helmByKind(const uint8 kind) -> const Helm*
{
    const char* name = nullptr;
    switch (kind)
    {
        case helmdata::kHarvest:  name = "Harvesting Point"; break;
        case helmdata::kExcavate: name = "Excavation Point"; break;
        case helmdata::kLogging:  name = "Logging Point"; break;
        case helmdata::kMining:   name = "Mining Point"; break;
        default:                  return nullptr;
    }
    for (const auto& point : kHelm)
    {
        if (std::string_view(point.name) == name)
        {
            return &point;
        }
    }
    return nullptr;
}

// want limits the point to one HELM kind. Empty keeps today's nearest tool the bot already holds.
auto liveHelm(CCharEntity* PChar, const char* want) -> HelmPick
{
    HelmPick best;
    if (PChar->loc.zone == nullptr)
    {
        return best;
    }
    float bestDist = 0.0f;
    PChar->loc.zone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            const auto* kind = helmOf(PNpc);
            if (kind == nullptr)
            {
                return;
            }
            if (want != nullptr)
            {
                if (std::string_view(kind->name) != want)
                {
                    return;
                }
            }
            else if (!helmAllowed(PChar, kind->tool))
            {
                return;
            }
            const float dist = distance(PChar->loc.p, PNpc->loc.p);
            if (best.npc == nullptr || dist < bestDist)
            {
                best.npc  = PNpc;
                best.kind = kind;
                bestDist  = dist;
            }
        });
    return best;
}

struct CraftCol
{
    xi::SkillType skill;
    const char*   column;
};

constexpr std::array<CraftCol, 8> kCrafts{ {
    { xi::SkillType::Woodworking, "Wood" },
    { xi::SkillType::Smithing, "Smith" },
    { xi::SkillType::Goldsmithing, "Gold" },
    { xi::SkillType::Clothcraft, "Cloth" },
    { xi::SkillType::Leathercraft, "Leather" },
    { xi::SkillType::Bonecraft, "Bone" },
    { xi::SkillType::Alchemy, "Alchemy" },
    { xi::SkillType::Cooking, "Cook" },
} };

auto craftIndex(CCharEntity* PChar, const Bot& bot) -> int
{
    int    best      = -1;
    uint16 bestSkill = 0;
    for (int i = 0; i < static_cast<int>(kCrafts.size()); ++i)
    {
        const auto skill = PChar->GetSkill(kCrafts[static_cast<std::size_t>(i)].skill);
        if (skill > bestSkill)
        {
            bestSkill = skill;
            best      = i;
        }
    }
    if (best < 0)
    {
        best = static_cast<int>(nameHash(bot.name) % kCrafts.size());
    }
    return best;
}

struct FarmSpawn
{
    xi::ZoneId  zone{};
    uint8       minLevel{};
    uint8       maxLevel{};
    uint8       bandLo{};
    uint8       bandHi{};
    position_t  pos{};
    uint32      id{};
    std::string name;
    bool        nm{};
    bool        lottery{};
};

// item id -> the loaded normal mobs that drop it. Open-world loot is on the mob, not in mob_droplist.
struct FarmIndex
{
    bool                                     ready{ false };
    std::size_t                              zones{ 0 };
    timer::time_point                        built{};
    std::map<uint16, std::vector<FarmSpawn>> byItem;
};

// A kill drop. Steal is stored with a rate of 0. Despoil is not what a farm is killing for.
auto farmDrop(const DropItem_t& item) -> bool
{
    return item.ItemID != 0 && item.DropRate != 0 && (item.DropType == DROP_NORMAL || item.DropType == DROP_GROUPED);
}

auto foldFarm(const std::string_view text) -> std::string
{
    std::string out;
    out.reserve(text.size());
    for (unsigned char c : text)
    {
        if (c == '_' || std::isspace(c))
        {
            if (!out.empty() && out.back() != ' ')
            {
                out.push_back(' ');
            }
            continue;
        }
        if (std::ispunct(c) && c != '\'')
        {
            continue;
        }
        out.push_back(static_cast<char>(std::tolower(c)));
    }
    while (!out.empty() && out.back() == ' ')
    {
        out.pop_back();
    }
    return out;
}

struct NmBand
{
    uint8 lo{};
    uint8 hi{};
    bool  lottery{};
};

auto nmBand(const std::string& folded) -> NmBand
{
    static std::unordered_map<std::string, NmBand> table;
    if (table.empty())
    {
        for (const auto& nm : harem::kNms)
        {
            table.emplace(foldFarm(nm.name), NmBand{ nm.lo, nm.hi, nm.kind == 0 });
        }
    }
    if (const auto it = table.find(folded); it != table.end())
    {
        return it->second;
    }
    return {};
}

auto farmPos(const CMobEntity* mob) -> position_t
{
    if (mob == nullptr)
    {
        return {};
    }
    if (mob->m_SpawnPoint.x != 0.0f || mob->m_SpawnPoint.z != 0.0f)
    {
        return mob->m_SpawnPoint;
    }
    if (mob->loc.p.x != 0.0f || mob->loc.p.z != 0.0f)
    {
        return mob->loc.p;
    }
    return {};
}

auto farmPosOk(const position_t& pos) -> bool
{
    return pos.x != 0.0f || pos.z != 0.0f;
}

// A notorious or lottery NM is campable at the bot's level or above, or inside its lottery band.
// A real player already standing there does not remove the drop; the camp itself is refused later.
auto nmLevelOk(const int level, const FarmSpawn& spot) -> bool
{
    if (!spot.nm || spot.minLevel == 0)
    {
        return false;
    }
    if (level >= static_cast<int>(spot.minLevel))
    {
        return true;
    }
    const int hi = std::max(static_cast<int>(spot.bandHi), static_cast<int>(spot.minLevel));
    return spot.lottery && spot.bandLo > 0 && level >= static_cast<int>(spot.bandLo) && level <= hi;
}

// Built on the first farm lookup. A later tick reuses it until MISSION_CHECK_SECONDS, even when a zone
// loads and the list grows. A zone that has not loaded is not in the list, so it has no mobs and is not a candidate.
auto farmIndex() -> const FarmIndex&
{
    static FarmIndex index;
    const auto       zones = g_PZoneList.size();
    if (index.ready && index.zones == zones)
    {
        return index;
    }
    // A zone loop used to rebuild this on every tick, once per newly loaded zone. At most one rebuild per check.
    if (index.ready && timer::now() < index.built + std::chrono::seconds(missionCheckSeconds()))
    {
        return index;
    }

    index.byItem.clear();
    index.zones = zones;
    index.ready = true;
    index.built = timer::now();

    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        if (PZone == nullptr || !fieldZone(zoneId))
        {
            continue;
        }
        snapshotMobs(PZone,
            [&](CMobEntity* PMob)
            {
                // Pets, event, fished, and battlefield mobs are not a farm. Notorious and lottery NMs are.
                if (PMob == nullptr || PMob->PMaster != nullptr)
                {
                    return;
                }
                const auto kind = PMob->m_Type;
                if ((kind & (xi::MobType::Event | xi::MobType::Fished | xi::MobType::Battlefield)) != xi::MobType::Normal)
                {
                    return;
                }
                const bool notable = (kind & xi::MobType::Notorious) != xi::MobType::Normal;
                if (!notable && kind != xi::MobType::Normal)
                {
                    return;
                }
                const auto* drops = PMob->dropList();
                if (drops == nullptr)
                {
                    return;
                }
                std::string name = PMob->packetName.empty() ? PMob->getName() : PMob->packetName;
                if (name.empty())
                {
                    return;
                }

                std::vector<uint16> items;
                auto                add = [&](const DropItem_t& item)
                {
                    if (!farmDrop(item) || std::ranges::find(items, item.ItemID) != items.end())
                    {
                        return;
                    }
                    items.push_back(item.ItemID);
                };
                for (const auto& item : drops->Items)
                {
                    add(item);
                }
                for (const auto& group : drops->Groups)
                {
                    if (group.GroupRate == 0)
                    {
                        continue;
                    }
                    for (const auto& item : group.Items)
                    {
                        add(item);
                    }
                }
                if (items.empty())
                {
                    return;
                }

                if (!notable)
                {
                    // A region mob's point stays 0,0 until Spawn() picks one. That is not a place to stand.
                    if (PMob->m_maxLevel == 0 || !farmPosOk(PMob->m_SpawnPoint))
                    {
                        return;
                    }
                    FarmSpawn spot;
                    spot.zone     = zoneId;
                    spot.minLevel = PMob->m_minLevel;
                    spot.maxLevel = PMob->m_maxLevel;
                    spot.pos      = PMob->m_SpawnPoint;
                    spot.id       = PMob->id;
                    spot.name     = std::move(name);
                    for (const auto itemId : items)
                    {
                        index.byItem[itemId].push_back(spot);
                    }
                    return;
                }

                const auto band = nmBand(foldFarm(name));
                bool       lottery = band.lottery;
                struct Where
                {
                    position_t  pos{};
                    std::string name;
                    uint32      id{};
                };
                std::vector<Where> places;
                const auto         put = [&](CMobEntity* mob, std::string label)
                {
                    const auto pos = farmPos(mob);
                    if (!farmPosOk(pos) || label.empty())
                    {
                        return;
                    }
                    places.push_back(Where{ pos, std::move(label), mob->id });
                };
                put(PMob, name);
                if (const auto* slot = PMob->GetSpawnSlot())
                {
                    for (const auto& entry : slot->GetEntries())
                    {
                        if (entry.spawnChance > 0)
                        {
                            lottery = true;
                        }
                        if (entry.mob == nullptr || entry.mob == PMob)
                        {
                            continue;
                        }
                        std::string ph = entry.mob->packetName.empty() ? entry.mob->getName() : entry.mob->packetName;
                        const auto  pos = farmPos(entry.mob);
                        if (!farmPosOk(pos))
                        {
                            continue;
                        }
                        put(entry.mob, ph);
                        put(entry.mob, name);
                    }
                }
                if (places.empty() || PMob->m_minLevel == 0)
                {
                    return;
                }
                // Only an NM that spawns on its own: a placeholder lottery, or a respawn timer. A quest or ???
                // force-pop never comes up by itself, and a farm there would wait out the whole window for nothing.
                if (!lottery && !(PMob->m_AllowRespawn && PMob->m_RespawnTime > timer::duration::zero()))
                {
                    return;
                }
                for (auto& place : places)
                {
                    FarmSpawn spot;
                    spot.zone     = zoneId;
                    spot.minLevel = PMob->m_minLevel;
                    spot.maxLevel = PMob->m_maxLevel;
                    spot.bandLo   = band.lo;
                    spot.bandHi   = band.hi;
                    spot.pos      = place.pos;
                    spot.id       = place.id;
                    spot.name     = std::move(place.name);
                    spot.nm       = true;
                    spot.lottery  = lottery;
                    for (const auto itemId : items)
                    {
                        index.byItem[itemId].push_back(spot);
                    }
                }
            });
    }
    return index;
}

auto farmSpawns(const uint16 itemId) -> const std::vector<FarmSpawn>&
{
    static const std::vector<FarmSpawn> none;
    const auto&                         index = farmIndex();
    const auto                          it    = index.byItem.find(itemId);
    if (it == index.byItem.end())
    {
        return none;
    }
    return it->second;
}

// One compile-time query per craft column. A column name cannot be a bound parameter, and preparedStmt
// only accepts a query whose text is a literal. These are the ingredients. The live-mob index says which ones drop.
auto craftRows(const int index) -> std::unique_ptr<db::ResultSet>
{
    switch (index)
    {
        case 0:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Wood > 0"));
            }
        case 1:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Smith > 0"));
            }
        case 2:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Gold > 0"));
            }
        case 3:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Cloth > 0"));
            }
        case 4:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Leather > 0"));
            }
        case 5:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Bone > 0"));
            }
        case 6:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Alchemy > 0"));
            }
        case 7:
            {
                bots::BotDbTimer t;
                return db::preparedStmt(db::selected("SELECT r.Ingredient1 AS i1, r.Ingredient2 AS i2, r.Ingredient3 AS i3, r.Ingredient4 AS i4, "
                                                     "r.Ingredient5 AS i5, r.Ingredient6 AS i6, r.Ingredient7 AS i7, r.Ingredient8 AS i8 "
                                                     "FROM synth_recipes r WHERE r.Cook > 0"));
            }
        default:
            return {};
    }
}

// Ingredients of one craft that a loaded mob drops. The recipe query is cached per craft. The drop filter follows the index.
auto craftItems(const int index) -> const std::vector<uint16>&
{
    static std::array<std::vector<uint16>, 8> raw{};
    static std::array<bool, 8>                rawLoaded{};
    static std::array<std::vector<uint16>, 8> dropping{};
    static std::array<std::size_t, 8>         droppingZones{};
    static std::array<bool, 8>                droppingReady{};
    static const std::vector<uint16>          none;
    if (index < 0 || index >= static_cast<int>(raw.size()))
    {
        return none;
    }
    const auto slot = static_cast<std::size_t>(index);
    if (!rawLoaded[slot])
    {
        const auto rset = craftRows(index);
        if (!rset)
        {
            return none;
        }
        std::vector<uint16> ids;
        while (rset->next())
        {
            for (const char* column : { "i1", "i2", "i3", "i4", "i5", "i6", "i7", "i8" })
            {
                if (rset->isNull(column))
                {
                    continue;
                }
                if (const auto id = rset->get<uint16>(column); id != 0)
                {
                    ids.push_back(id);
                }
            }
        }
        std::ranges::sort(ids);
        ids.erase(std::ranges::unique(ids).begin(), ids.end());
        raw[slot]       = std::move(ids);
        rawLoaded[slot] = true;
    }

    const auto& mobs = farmIndex();
    if (droppingReady[slot] && droppingZones[slot] == mobs.zones)
    {
        return dropping[slot];
    }
    std::vector<uint16> ids;
    for (const auto id : raw[slot])
    {
        if (mobs.byItem.find(id) != mobs.byItem.end())
        {
            ids.push_back(id);
        }
    }
    dropping[slot]      = std::move(ids);
    droppingZones[slot] = mobs.zones;
    droppingReady[slot] = true;
    return dropping[slot];
}

auto spawnFits(const FarmSpawn& spot, const int lo, const int hi) -> bool
{
    return spot.maxLevel >= lo && spot.minLevel <= hi && spot.maxLevel <= hi + 3;
}

// Crane Flies are 20-21. The high side is the kill limit the farm already uses (hi, plus 3).
// A fly under that side is a fight this bot can take, including one it has outleveled.
// The low side of the solo window is for picking a craft camp, not for refusing this drop.
auto grassKillable(const FarmSpawn& spot, const int hi) -> bool
{
    // NM and placeholder rows (HH's drop index) are not the Crane Flies: runFarm refuses them for the grass farm.
    if (spot.nm || spot.zone != xi::ZoneId::MeriphataudMountains || !fieldZone(spot.zone))
    {
        return false;
    }
    return static_cast<int>(spot.minLevel) <= hi && static_cast<int>(spot.maxLevel) <= hi + 3;
}

// S415 R4 (SAFE_SOLO_PICKS): a zone where the item farm refused every dropper it saw (soloFarmRisk) is held for
// this bot and item, so the next startFarm does not walk it back to the same camps.
constexpr auto kFarmRiskHold = std::chrono::minutes(20);

struct FarmRiskHold
{
    uint16            zone{};
    timer::time_point until{};
};

auto farmRiskHolds() -> std::map<uint64, FarmRiskHold>&
{
    static std::map<uint64, FarmRiskHold> holds;
    return holds;
}

auto farmRiskKey(const uint32 charId, const uint16 itemId) -> uint64
{
    return (static_cast<uint64>(charId) << 16) | itemId;
}

auto farmRiskHeld(const uint32 charId, const uint16 itemId, const xi::ZoneId zone, const timer::time_point now) -> bool
{
    auto& holds = farmRiskHolds();
    const auto it = holds.find(farmRiskKey(charId, itemId));
    if (it == holds.end())
    {
        return false;
    }
    if (now >= it->second.until)
    {
        holds.erase(it);
        return false;
    }
    return it->second.zone == static_cast<uint16>(zone);
}

// S415 R4 (SAFE_SOLO_PICKS, bot_solo_pick.h soloFarmRisk): the item farm's check on one dropper, the mission farm's
// R2 rules without the con cap. scanAggro: also look for a higher aggressive mob beside it (a zone scan, so the
// place pick leaves it to the hunt). Off, a party, or an NM row: Ok, nothing is read.
auto soloFarmRiskOf(CCharEntity* PChar, CMobEntity* PMob, const bool nmRow, const bool scanAggro) -> FarmSpotRisk
{
    const bool safe  = safeSoloPicksOn();
    const bool party = PChar == nullptr || PChar->PParty != nullptr;
    if (!safe || party || nmRow || PMob == nullptr || PMob->loc.zone == nullptr)
    {
        return FarmSpotRisk::Ok;
    }
    const bool nmNear = nmDangerBook().near(static_cast<uint16>(PMob->getZone()), PMob->loc.p.x, PMob->loc.p.z, timer::now());
    const bool linker = !nmNear && linkBeside(PMob);
    const bool aggro  = scanAggro && !nmNear && !linker && higherAggroAt(PMob->loc.zone, static_cast<int>(PChar->GetMLevel()), PMob->loc.p);
    return soloFarmRisk(safe, party, nmRow, nmNear, linker, aggro);
}

auto pickFarmPlace(CCharEntity* PChar, const uint16 itemId, const int level, const int loGap, const int hiGap) -> std::optional<Place>
{
    tickprof::Span spot(tickprof::Part::Spot);
    const int lo = level + loGap;
    const int hi = level + hiGap;
    const float leeway = std::max(15.0f, static_cast<float>(settingOr<uint32>("bots.PLAYER_LEEWAY", 40)));
    // S415 R4 (SAFE_SOLO_PICKS, unpartied): a dropper in a linking camp or on an NM's beat is not a place to stand,
    // and a zone this bot's farm gave up on for this item is held (kFarmRiskHold). Off, or a party: unchanged.
    const bool safe = safeSoloPicksOn() && PChar != nullptr && PChar->PParty == nullptr;
    const auto now  = timer::now();
    std::map<xi::ZoneId, std::vector<position_t>> byZone;
    for (const auto& spawn : farmSpawns(itemId))
    {
        const bool normal  = !spawn.nm && spawnFits(spawn, lo, hi) && fieldZone(spawn.zone);
        const bool notable = spawn.nm && nmLevelOk(level, spawn) && fieldZone(spawn.zone);
        if (!normal && !notable)
        {
            continue;
        }
        // The hold is for ordinary droppers; an NM spawn is exempt from the risk rules, and from their hold.
        if (safe && normal && farmRiskHeld(PChar->id, itemId, spawn.zone, now))
        {
            continue;
        }
        if (safe && normal && spawn.id != 0)
        {
            auto* mob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(spawn.id, TYPE_MOB));
            if (mob != nullptr && soloFarmRiskOf(PChar, mob, false, false) != FarmSpotRisk::Ok)
            {
                continue;
            }
        }
        // A real player already at an NM camp: this bot does not take it. The drop still counts.
        if (notable && realPlayerAt(spawn.zone, spawn.pos, leeway) != nullptr)
        {
            continue;
        }
        byZone[spawn.zone].push_back(spawn.pos);
    }
    if (byZone.empty())
    {
        return std::nullopt;
    }
    bool anyOpen = false;
    for (const auto& [zone, positions] : byZone)
    {
        if (partiesCamping(zone, PChar->id) == 0)
        {
            anyOpen = true;
            break;
        }
    }
    xi::ZoneId bestZone{};
    int        bestRank = 99;
    bool       found    = false;
    for (const auto& [zone, positions] : byZone)
    {
        if (anyOpen && partiesCamping(zone, PChar->id) > 0)
        {
            continue;
        }
        const int rank = zoneRank(PChar->getZone(), zone);
        if (!found || rank < bestRank)
        {
            bestRank = rank;
            bestZone = zone;
            found    = true;
        }
    }
    if (!found)
    {
        return std::nullopt;
    }
    const auto& positions = byZone[bestZone];
    position_t  at        = positions.front();
    if (PChar->getZone() == bestZone)
    {
        float dist = distance(PChar->loc.p, at);
        for (const auto& pos : positions)
        {
            if (const auto away = distance(PChar->loc.p, pos); away < dist)
            {
                at   = pos;
                dist = away;
            }
        }
    }
    else
    {
        at = positions[xirand::GetRandomNumber<std::size_t>(positions.size())];
    }
    return Place{ bestZone, spotNear(bestZone, at, 5.0f, 25.0f, true).point };
}

auto farmLength() -> timer::duration
{
    const auto minutes = settingOr<uint32>("bots.FARM_MINUTES", 30);
    return std::chrono::minutes(minutes == 0 ? 30 : minutes);
}

void beginActivity(Bot& bot, CCharEntity* PChar, const Activity which, const char* reason, const timer::time_point until)
{
    bot.activity      = which;
    bot.activityUntil = until;
    const auto zone   = bot.activitySpot ? bot.activitySpot->zone : PChar->getZone();
    ShowInfoFmt("bots: {} takes up {} ({}) at {}", bot.name, activityName(which), reason, campZoneText(PChar, zone));
}

// True while the bot is still on the way. False once it is standing on the spot, or the zone is not loaded.
auto goToSpot(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const Place& spot, const timer::time_point tick) -> bool
{
    if (PChar->status == xi::Status::Disappear || PChar->requestedZoneChange)
    {
        return true;
    }
    if (PChar->getZone() != spot.zone)
    {
        if (zoneutils::GetZone(spot.zone) == nullptr)
        {
            endFreeRoute(PChar->id, activityName(bot.activity));
            return false;
        }
        // An errand already called travel(). Zoning back on the same tick is the other half of
        // the city/field loop. For a minute after the other group changed zone, this one waits.
        if (errandBusy(bot))
        {
            endFreeRoute(PChar->id, activityName(bot.activity));
            return true;
        }
        if (moveSwapHeld(PChar, spot.zone, activityName(bot.activity)))
        {
            return true;
        }
        bot.focusTarget = 0;
        if (moveFreeOn())
        {
            // A hop-cap hold is still on the way. False is only "standing on the spot" or
            // "zone not loaded", and every caller treats false as the walk ending.
            if (routeHopHeld(PChar->id, PChar->getZone(), spot.zone, tick))
            {
                return true;
            }
            const auto step = routeFree(PChar, spot.zone, spot.pos, activityName(bot.activity), tick, &bot, &packets);
            if (step == RouteMove::Failed)
            {
                return false;
            }
            if (step != RouteMove::Arrived)
            {
                return true;
            }
        }
        else
        {
            travel(PChar, spot.zone, spot.pos, activityName(bot.activity));
            return true;
        }
    }
    if (distance(PChar->loc.p, spot.pos) > kPreyNear)
    {
        walkTo(PChar, spot.pos, kPreyNear, tick, activityName(bot.activity));
        return true;
    }
    return false;
}

auto canHunt(const CCharEntity* PChar) -> bool
{
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    return huntFieldReady(PChar);
}

// Passes and lots this path recorded. Party bots never reach noteCensus, so think() calls this too.
int gLootPasses = 0;
int gLootLots   = 0;
int gSkyFollows  = 0;
int gSkyEngages  = 0;
int gSkyWaits    = 0;
int gSeaFollows  = 0;
int gSeaEngages  = 0;
int gSeaWaits    = 0;
int gDynaEnters  = 0;
int gDynaEngages = 0;
int gDynaWaits   = 0;
int gDynaLeaves  = 0;

void countEvent(const xi::ZoneId zone, int& skyCount, int& seaCount, int& dynaCount)
{
    if (seaZone(zone))
    {
        ++seaCount;
    }
    else if (dynamisZone(zone))
    {
        ++dynaCount;
    }
    else if (skyZone(zone))
    {
        ++skyCount;
    }
}

void clearEventCounts()
{
    gSkyFollows  = 0;
    gSkyEngages  = 0;
    gSkyWaits    = 0;
    gSeaFollows  = 0;
    gSeaEngages  = 0;
    gSeaWaits    = 0;
    gDynaEnters  = 0;
    gDynaEngages = 0;
    gDynaWaits   = 0;
    gDynaLeaves  = 0;
}

void eventCensus(const timer::time_point tick)
{
    if (!allianceOn())
    {
        clearEventCounts();
        return;
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + kCensusEvery;
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + kCensusEvery;
    ShowInfoFmt("bots: events: sky follows {} engages {} waits {}; sea follows {} engages {} waits {}; dynamis enters {} engages {} waits {} leaves {}",
                gSkyFollows, gSkyEngages, gSkyWaits, gSeaFollows, gSeaEngages, gSeaWaits, gDynaEnters, gDynaEngages, gDynaWaits, gDynaLeaves);
    clearEventCounts();
}

void lootPassCensus(const timer::time_point tick)
{
    if (!settingOr<bool>("bots.LOOT_PASS", false))
    {
        gLootPasses = 0;
        gLootLots   = 0;
        return;
    }
    static timer::time_point next{};
    if (next == timer::time_point{})
    {
        next = tick + kCensusEvery;
        return;
    }
    if (tick < next)
    {
        return;
    }
    next = tick + kCensusEvery;
    ShowInfoFmt("bots: loot pass: {}, lots {}", gLootPasses, gLootLots);
    gLootPasses = 0;
    gLootLots   = 0;
}

void noteCensus(const Bot& bot, const timer::time_point tick)
{
    noteBstCensus(bot, bot.entity(), tick);
    static timer::time_point     seenTick{};
    static timer::time_point     nextLog{};
    static std::array<int, 9>    totals{};
    static int                   seen = 0;
    if (seenTick != tick)
    {
        auctionCensus(tick);
        supplyCensus(tick);
        lootPassCensus(tick);
        eventCensus(tick);
        if (seenTick != timer::time_point{} && seen > 0 && nextLog != timer::time_point{} && tick >= nextLog)
        {
            ShowInfoFmt("bots: free bots: solo {}, farm {}, gather {}, fish {}, craft {}, seeking {}, bazaar {}, auction {}, idle {}", totals[1], totals[2],
                        totals[3], totals[4], totals[5], totals[6], totals[7], totals[8], totals[0]);
            nextLog = tick + kCensusEvery;
        }
        if (nextLog == timer::time_point{})
        {
            nextLog = tick + kCensusEvery;
        }
        seenTick = tick;
        seen     = 0;
        totals.fill(0);
    }
    const auto index = static_cast<std::size_t>(bot.activity);
    if (index < totals.size())
    {
        ++totals[index];
    }
    ++seen;
}

void clearWeight(ActivityWeights& weights, const Activity which)
{
    switch (which)
    {
        case Activity::Solo:    weights.solo = 0; break;
        case Activity::Farm:    weights.farm = 0; break;
        case Activity::Gather:  weights.gather = 0; break;
        case Activity::Fish:    weights.fish = 0; break;
        case Activity::Craft:   weights.craft = 0; break;
        case Activity::Seeking: weights.seeking = 0; break;
        case Activity::Bazaar:  weights.bazaar = 0; break;
        case Activity::Auction: weights.auction = 0; break;
        case Activity::None:    break;
    }
}

auto rollActivity(const ActivityWeights& weights) -> Activity
{
    tickprof::Span roll(tickprof::Part::Roll);
    const int sum = weights.solo + weights.farm + weights.gather + weights.fish + weights.craft + weights.bazaar + weights.auction + weights.seeking;
    if (sum <= 0)
    {
        return Activity::None;
    }
    int at = xirand::GetRandomNumber(sum);
    if (at < weights.solo)
    {
        return Activity::Solo;
    }
    at -= weights.solo;
    if (at < weights.farm)
    {
        return Activity::Farm;
    }
    at -= weights.farm;
    if (at < weights.gather)
    {
        return Activity::Gather;
    }
    at -= weights.gather;
    if (at < weights.fish)
    {
        return Activity::Fish;
    }
    at -= weights.fish;
    if (at < weights.craft)
    {
        return Activity::Craft;
    }
    at -= weights.craft;
    if (at < weights.bazaar)
    {
        return Activity::Bazaar;
    }
    at -= weights.bazaar;
    if (at < weights.auction)
    {
        return Activity::Auction;
    }
    return Activity::Seeking;
}

auto adjustedWeights(Bot& bot, CCharEntity* PChar) -> ActivityWeights
{
    tickprof::Span roll(tickprof::Part::Roll);
    settleSupply(bot, PChar, timer::now());
    auto       weights = baseWeights();
    int* const slots[] = { &weights.solo, &weights.farm, &weights.gather, &weights.fish, &weights.craft, &weights.seeking };
    *slots[nameHash(bot.name) % 6] += 10;

    const auto job   = PChar->GetMJob();
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    if (solosWell(job))
    {
        weights.solo += 12;
    }
    if (level < 10)
    {
        weights.solo += 50;
        weights.farm /= 2;
        weights.gather /= 2;
        weights.fish /= 2;
        weights.craft /= 2;
        // Parties gather from 10 (Selbina, the Dunes). A level-5 seeker stood at a field spot shouting LFP.
        weights.seeking = 0;
    }
    else if (!freeSoloCamp(PChar, level, gaps.first, gaps.second))
    {
        weights.seeking += weights.solo;
        weights.solo = 0;
    }
    // An auction plan uses wantedItem for the bid. It is not a farm.
    if (bot.wantedItem != 0 && !(bot.supply.source == kSupplyAh && settingOr<bool>("bots.CRAFT_SUPPLY", false)))
    {
        weights.farm += 24;
    }

    // restock throws loot away once the bag is this full, unless shopping can sell it. Farming and gathering wait.
    const auto slotsFree = freeSlots(PChar);
    if (slotsFree >= 0 && slotsFree < kBagNearlyFull)
    {
        weights.farm   = 0;
        weights.gather = 0;
    }
    if (bot.wantedItem != 0)
    {
        if (charutils::getItemCount(PChar, bot.wantedItem) >= 12)
        {
            weights.farm = 0;
        }
    }
    else if (craftItems(craftIndex(PChar, bot)).empty())
    {
        weights.farm = 0;
    }
    // The server refuses every cast while fishing is off (map.FISHING_ENABLE, false upstream) or under its level.
    if (!settings::get<bool>("map.FISHING_ENABLE") || PChar->GetMLevel() < settings::get<uint8>("map.FISHING_MIN_LEVEL"))
    {
        weights.fish = 0;
    }
    // A bazaar sit is only a choice after fish, craft, or gather left something the packets can price.
    if (!bazaarOn() || !bot.bazaarOffer)
    {
        weights.bazaar = 0;
    }
    // The house is off, this bot just got back, the minute is already full, or a fresh job is still in a starter area.
    const auto soloBelow = soloBelowLevel();
    if (!settingOr<bool>("bots.AH_ENABLED", false) || !auctionTripOpen() || timer::now() < bot.ahRest ||
        (soloBelow > 0 && static_cast<uint32>(level) < soloBelow))
    {
        weights.auction = 0;
    }
    // A player-book listing costs a fee up front. M1RV: broke bots (0-115 gil) took the trips and all failed on the fee.
    // A storehouse deposit pays the bot and charges nothing, so that floor does not apply.
    else if (auctionChargesFee())
    {
        if (const auto* PBag = PChar->getStorage(xi::Container::Inventory); PBag != nullptr)
        {
            const auto* PGil = PBag->GetItem(0);
            const auto  gil  = PGil != nullptr ? PGil->getQuantity() : 0u;
            if (gil < settingOr<uint32>("bots.AH_MIN_GIL", 1000))
            {
                weights.auction = 0;
            }
        }
    }
    if (bot.supply.source == kSupplyGather && weights.gather > 0 && settingOr<bool>("bots.CRAFT_SUPPLY", false))
    {
        weights.gather += 24;
    }
    if (bot.supply.source == kSupplyCraft && settingOr<bool>("bots.CRAFT_SUPPLY", false))
    {
        weights.craft += 24;
    }
    if (bot.supply.source == kSupplyAh && weights.auction > 0 && settingOr<bool>("bots.CRAFT_SUPPLY", false))
    {
        weights.auction += 24;
    }
    // GOALS off leaves goalSteer false, and this block does not run.
    // The main job has to be the goal's job. Until takeJob lands, a capped home job must not
    // move solo weight onto seeking for a support job that is still level 1.
    if (bot.goalSteer && bot.goalLeveling && bot.goalJob != 0 && static_cast<uint8>(PChar->GetMJob()) == bot.goalJob)
    {
        if (bot.goalStyle == 0)
        {
            weights.solo /= 2;
            weights.farm /= 2;
        }
        else if (bot.goalStyle >= 2)
        {
            weights.solo *= 2;
            weights.farm *= 2;
            weights.fish   = 0;
            weights.craft  = 0;
            weights.bazaar = 0;
        }
        // Level 10 and up, and not in a party (this roll only runs for a free bot): find a party.
        // Fish, craft, and gather keep the weights play_style just set.
        if (bot.goalSeek)
        {
            weights.seeking += weights.solo;
            weights.solo = 0;
        }
    }
    // After the camp and goal moves, so a beastmaster is not pushed back onto seeking.
    // No camp in the band soloGaps just chose: leave solo at 0 so fishing and cooking can win.
    if (bstSoloer(PChar))
    {
        weights.seeking = 0;
        if (freeSoloCamp(PChar, level, gaps.first, gaps.second))
        {
            weights.solo += 40;
        }
    }
    // Fishing and Cooking stay on the roll for every play style. Hardcore spends less, never none.
    // A hardcore level goal above has just zeroed both.
    if (bstSoloOn() && (PChar->GetMJob() == xi::Job::BST || cardJobOf(bot) == static_cast<uint8>(xi::Job::BST)))
    {
        const int fishFloor  = bot.goalStyle >= 2 ? 12 : bot.goalStyle == 1 ? 20 : 28;
        const int craftFloor = bot.goalStyle >= 2 ? 12 : bot.goalStyle == 1 ? 18 : 24;
        if (weights.fish < fishFloor)
        {
            weights.fish = fishFloor;
        }
        if (weights.craft < craftFloor)
        {
            weights.craft = craftFloor;
        }
        // A light bag is a fishing hour. A full one is already kept off farming above.
        if (slotsFree >= 10)
        {
            weights.fish += bot.goalStyle >= 2 ? 4 : 8;
        }
        // Ingredients and a crystal are already in the bag. Cook before the next solo hour, and stay under solo.
        if (bstCookReady(bot, PChar))
        {
            int ready = std::max(40, weights.solo / 2);
            if (weights.solo > 0)
            {
                ready = std::min(ready, weights.solo - 1);
            }
            if (weights.craft < ready)
            {
                weights.craft = ready;
            }
        }
    }
    if (!settings::get<bool>("map.FISHING_ENABLE") || PChar->GetMLevel() < settings::get<uint8>("map.FISHING_MIN_LEVEL"))
    {
        weights.fish = 0;
    }
    // After the job and goal bonuses, so a beastmaster cook or a supply farm does not win the roll back.
    if (soloFocusOn() && underSoloBand(static_cast<uint32>(std::max(level, 0))))
    {
        weights.farm    = 0;
        weights.gather  = 0;
        weights.fish    = 0;
        weights.craft   = 0;
        weights.seeking = 0;
        weights.bazaar  = 0;
        weights.auction = 0;
    }
    return weights;
}

// The walk seekPrey does, without the SOLO_BELOW gate, so a free bot under 10 still changes camps.
// PAI is checked here. seekPrey reads it without that check.
auto roamStarting(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing) || (PChar->PAI != nullptr && PChar->PAI->IsEngaged()))
    {
        return false;
    }
    return preyWalk(bot, packets, PChar, tick, "roam", false, false);
}

auto huntCamp(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (bot.activityCamp >= camps::kCamps.size() || !canHunt(PChar) || tick < bot.nextHunt)
    {
        return false;
    }
    bot.nextHunt = tick + std::chrono::seconds(xirand::GetRandomNumber(8, 25));
    const int  level   = static_cast<int>(PChar->GetMLevel());
    auto       gaps    = soloPickGaps(PChar);
    // The camp is Decent Challenge through Even Match (bstCharmBand: gap at or under the bot).
    // Once something is charmed, SAFE_SOLO_PICKS stops an unpartied hunt at Even Match. Off, and a party, keep +2.
    const bool charmed = bstSoloer(PChar) && PChar->PPet != nullptr && PChar->PPet->isCharmed;
    if (charmed)
    {
        gaps = { -4, charmedPickHi(PChar) };
    }
    const auto look   = deathLook(PChar, tick);
    const auto zoneId = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : static_cast<uint16>(0);
    const auto targets = charmed ? std::string_view{} : camps::kCamps[bot.activityCamp].targets;
    const auto box    = bot.campSpotId != 0 ? campSpotById(bot.campSpotId) : std::nullopt;
    // A removed mark, or any mark while CAMP_SPOTS is off, does not resolve. A hunt from where
    // the bot stands would count as prey and clear the dry clock, so this look is empty.
    if (bot.campSpotId != 0 && !box)
    {
        return false;
    }
    // A spot left over from another zone is not this hunt. Measure from where the bot stands.
    const bool boxed  = box && PChar->loc.zone != nullptr && PChar->getZone() == static_cast<xi::ZoneId>(box->zone);
    const auto origin = boxed ? box->center : PChar->loc.p;
    const float hunt  = boxed ? box->radius : kHuntRange;
    const float hunt2  = hunt * hunt;
    const bool  weak    = spelllessMelee(PChar);
    // A solo low-level mage uses the same prey rule as crowdPick/huntTarget (S42A/S42C): no Decent mob
    // without both nukes paid for, and no mob with a linker beside it. That pattern killed the Stone BLMs.
    const bool  lowMage = PChar->PParty == nullptr && lowLevelMage(PChar);
    CMobEntity* PBest  = nullptr;
    float       best2  = 0.0f;
    std::vector<CMobEntity*> near;
    snapshotLive(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr)
            {
                return;
            }
            const float away2 = distanceSquared(origin, PMob->loc.p);
            if (away2 > hunt2 || skipMob(PChar, PMob) || preySkipped(PChar->id, PMob->id, tick) || !soloMob(PMob, targets, level, gaps.first, gaps.second, look, zoneId))
            {
                return;
            }
            // soloMob already asked the book for this mob. Asking again folds the names twice.
            if (!unpartiedPreyOk(PChar, PMob, orderedThisMob(bot.orderedFocus, PMob->id), tick, false, askDeathBook(BookCaller::LivePick, true)))
            {
                return;
            }
            if (lowMage && !lowMagePrey(PChar, PMob))
            {
                return;
            }
            // S415 R4: SAFE_SOLO_PICKS asks the link of every unpartied bot (soloLinkRefused), not only weak / low mage.
            if (soloLinkRefused(weak, lowMage, safeSoloPicksOn(), PChar->PParty != nullptr, orderedThisMob(bot.orderedFocus, PMob->id)))
            {
                near.push_back(PMob);
                return;
            }
            if (PBest == nullptr || away2 < best2)
            {
                PBest = PMob;
                best2 = away2;
            }
        });
    // A spell-less or low-level mage (and, S415 R4, any unpartied bot with SAFE_SOLO_PICKS on) still skips a mob with a
    // linker beside it. Ask that of the nearest, then the next. A plain pick nearer than the nearest link-checked one wins.
    if (!near.empty())
    {
        std::ranges::sort(near, [&](const CMobEntity* a, const CMobEntity* b)
                          { return distanceSquared(origin, a->loc.p) < distanceSquared(origin, b->loc.p); });
        for (auto* PMob : near)
        {
            if (PBest != nullptr && distanceSquared(origin, PMob->loc.p) >= best2)
            {
                break;
            }
            if (soloPickLinks(PChar, PMob, weak, lowMage, false))
            {
                continue;
            }
            PBest = PMob;
            break;
        }
    }
    if (PBest == nullptr)
    {
        return false;
    }
    bot.focusTarget  = PBest->id;
    bot.preyDrySince = {};
    return true;
}

// A pool bot old enough to form a party is walked to its gathering zones. A solo or seeking
// camp outside those zones is stopped on the next pass and started again.
auto soloOutsideGather(const Bot& bot, const CCharEntity* PChar, const xi::ZoneId zone) -> bool
{
    if (bstSoloer(PChar))
    {
        return false;
    }
    if (!settingOr<bool>("bots.BOT_PARTIES", false) || PChar == nullptr)
    {
        return false;
    }
    // Below 10 a cohort still solos in the starting area. From 10 they use the same gathering zones as the pool.
    if (botCohort(bot) != 0 && static_cast<int>(PChar->GetMLevel()) < 10)
    {
        return false;
    }
    const auto soloBelow = soloBelowLevel();
    const int  level     = static_cast<int>(PChar->GetMLevel());
    if (soloBelow > 0 && static_cast<uint32>(level) < soloBelow)
    {
        return false;
    }
    const auto lv     = static_cast<uint8>(std::min(75, level));
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    // Zone 0 is not a meeting place, so "already standing here" does not pick a lower band.
    const auto meet = partyMeetFor(lv, nation, xi::ZoneId{});
    return !partyMeetZone(zone, meet);
}

// Packet and script names for one template. A suffix match needs both, the way matchesToken does.
struct BlueMobName
{
    std::string packet;
    std::string script;
};

// One place a loaded mob teaches a blue spell. Built from the mobs this process has loaded.
// names keeps every distinct template in the band, not only the first.
struct BlueDen
{
    uint16     spell{};
    uint16     skill{};
    uint16     family{};
    xi::ZoneId zone{};
    uint8      minLevel{};
    uint8      maxLevel{};
    position_t pos{};
    std::vector<BlueMobName> names;
    std::string              familyName;
};

struct BlueIndex
{
    bool                                      ready{ false };
    std::size_t                               zones{ 0 };
    timer::time_point                         built{};
    std::unordered_map<uint16, std::vector<BlueDen>> bySpell;
};

auto blueBitOn(const Bot& bot, const uint16 id) -> bool
{
    return id < 1024 && (bot.blueKnown[id >> 6] & (uint64_t{ 1 } << (id & 63))) != 0;
}

void blueBitSet(Bot& bot, const uint16 id)
{
    if (id < 1024)
    {
        bot.blueKnown[id >> 6] |= uint64_t{ 1 } << (id & 63);
    }
}

// "BEE" / "sea_monk" -> "Bee" / "Sea Monk". The enum file is the family's name.
auto bluePrettyKey(std::string raw) -> std::string
{
    for (char& c : raw)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return prettyName(raw);
}

auto blueFamilyNames() -> const std::unordered_map<uint16, std::string>&
{
    static std::unordered_map<uint16, std::string> names;
    static bool                                    tried = false;
    if (tried)
    {
        return names;
    }
    tried = true;
    std::ifstream in("scripts/enum/mob_family.codegen.lua");
    if (!in)
    {
        return names;
    }
    std::string line;
    while (std::getline(in, line))
    {
        const auto eq = line.find('=');
        if (eq == std::string::npos)
        {
            continue;
        }
        auto num = eq + 1;
        while (num < line.size() && std::isspace(static_cast<unsigned char>(line[num])))
        {
            ++num;
        }
        if (num >= line.size() || !std::isdigit(static_cast<unsigned char>(line[num])))
        {
            continue;
        }
        unsigned id = 0;
        for (; num < line.size() && std::isdigit(static_cast<unsigned char>(line[num])); ++num)
        {
            id = id * 10u + static_cast<unsigned>(line[num] - '0');
        }
        if (id == 0 || id > 65535)
        {
            continue;
        }
        auto end = eq;
        while (end > 0 && std::isspace(static_cast<unsigned char>(line[end - 1])))
        {
            --end;
        }
        auto start = end;
        while (start > 0 && (std::isalnum(static_cast<unsigned char>(line[start - 1])) || line[start - 1] == '_'))
        {
            --start;
        }
        if (start == end)
        {
            continue;
        }
        auto raw = line.substr(start, end - start);
        if (raw == "UNCLASSIFIED" || raw.find_first_of("abcdefghijklmnopqrstuvwxyz") != std::string::npos)
        {
            continue;
        }
        names.try_emplace(static_cast<uint16>(id), bluePrettyKey(std::move(raw)));
    }
    return names;
}

// Skill-list title, used when the family enum cannot be read. "CureRabbit" becomes "Cure Rabbit".
auto blueListLabel(std::string name) -> std::string
{
    std::string spaced;
    spaced.reserve(name.size() + 4);
    for (std::size_t i = 0; i < name.size(); ++i)
    {
        const auto c = static_cast<unsigned char>(name[i]);
        if (c == '_')
        {
            spaced.push_back(' ');
            continue;
        }
        if (i > 0 && std::isupper(c) && std::islower(static_cast<unsigned char>(name[i - 1])))
        {
            spaced.push_back(' ');
        }
        spaced.push_back(static_cast<char>(std::tolower(c)));
    }
    return prettyName(spaced);
}

auto blueListNames() -> const std::unordered_map<uint16, std::string>&
{
    static std::unordered_map<uint16, std::string> names;
    static bool                                    tried = false;
    if (tried)
    {
        return names;
    }
    tried = true;
    const auto rset = [&]
    {
        BotDbTimer t;
        return db::preparedStmt(db::selected("SELECT skill_list_id, skill_list_name FROM mob_skill_lists"));
    }();
    if (!rset)
    {
        return names;
    }
    while (rset->next())
    {
        if (rset->isNull("skill_list_name"))
        {
            continue;
        }
        const auto id = rset->get<uint16>("skill_list_id");
        if (!names.contains(id))
        {
            names.emplace(id, blueListLabel(rset->get<std::string>("skill_list_name")));
        }
    }
    return names;
}

auto blueFamilyLabel(const uint16 family, const uint16 listId) -> std::string
{
    if (const auto it = blueFamilyNames().find(family); it != blueFamilyNames().end())
    {
        return it->second;
    }
    if (const auto it = blueListNames().find(listId); it != blueListNames().end())
    {
        return it->second;
    }
    return "a mob";
}

auto mobSkillListId(const CMobEntity* PMob) -> uint16
{
    if (PMob == nullptr)
    {
        return 0;
    }
    const auto mod = PMob->getMobMod(xi::MobMod::SkillList);
    if (mod > 0)
    {
        return static_cast<uint16>(mod);
    }
    return PMob->m_MobSkillList;
}

auto mobTeaches(const CMobEntity* PMob, const uint16 skill, const uint16 family) -> bool
{
    if (PMob == nullptr || skill == 0)
    {
        return false;
    }
    if (family != 0 && PMob->m_Family != family)
    {
        return false;
    }
    const auto list = mobSkillListId(PMob);
    if (list == 0)
    {
        return false;
    }
    const auto& skills = battleutils::GetMobSkillList(list);
    return std::ranges::find(skills, skill) != skills.end();
}

// The plan spells, and the mob skill each one is learned from. Empty until the spell table is loaded.
auto bluePlanSkills() -> const std::unordered_map<uint16, uint16>&
{
    static std::unordered_map<uint16, uint16> skillToSpell;
    static bool                               ready = false;
    if (ready)
    {
        return skillToSpell;
    }
    if (spell::GetSpell(SpellID::Pollen) == nullptr)
    {
        return skillToSpell;
    }
    for (const auto& row : kBluePlan)
    {
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(row.spell));
        auto* PBlue  = dynamic_cast<CBlueSpell*>(PSpell);
        if (PBlue == nullptr || PBlue->getMonsterSkillId() == 0)
        {
            continue;
        }
        skillToSpell.emplace(PBlue->getMonsterSkillId(), row.spell);
    }
    ready = !skillToSpell.empty();
    return skillToSpell;
}

auto blueIndex() -> const BlueIndex&
{
    static BlueIndex index;
    if (bluePlanSkills().empty())
    {
        return index;
    }
    const auto zones = g_PZoneList.size();
    // The zone count does not change once the process is up, so this used to keep an empty build forever.
    // A build that found dens stays until that count changes. An empty one is not ready, and retries after the check.
    if (index.ready && index.zones == zones)
    {
        return index;
    }
    if (index.built != timer::time_point{} && timer::now() < index.built + std::chrono::seconds(missionCheckSeconds()))
    {
        return index;
    }

    index.bySpell.clear();
    index.zones = zones;
    index.ready = false;
    index.built = timer::now();
    const auto& wanted = bluePlanSkills();
    std::unordered_map<uint64_t, std::size_t> seen;
    for (auto& [zoneId, PZone] : g_PZoneList)
    {
        if (PZone == nullptr || !fieldZone(zoneId))
        {
            continue;
        }
        profiledMobs(PZone, [&](CMobEntity* PMob)
                     {
                         if (PMob == nullptr || PMob->m_Type != xi::MobType::Normal || PMob->PMaster != nullptr || PMob->m_maxLevel == 0 ||
                             (PMob->m_SpawnPoint.x == 0.0f && PMob->m_SpawnPoint.z == 0.0f))
                         {
                             return;
                         }
                         const auto list = mobSkillListId(PMob);
                         if (list == 0)
                         {
                             return;
                         }
                         const auto& skills = battleutils::GetMobSkillList(list);
                         for (const auto skill : skills)
                         {
                             const auto spell = wanted.find(skill);
                             if (spell == wanted.end())
                             {
                                 continue;
                             }
                             const auto band = static_cast<uint64_t>(PMob->m_minLevel / 5);
                             const auto key  = (static_cast<uint64_t>(spell->second) << 40) |
                                              (static_cast<uint64_t>(static_cast<uint16>(zoneId)) << 24) |
                                              (static_cast<uint64_t>(PMob->m_Family) << 8) | band;
                             auto&              dens   = index.bySpell[spell->second];
                             const std::string& packet = PMob->packetName;
                             const std::string& script = PMob->getName();
                             const auto         prior  = seen.find(key);
                             if (prior != seen.end())
                             {
                                 auto&      names = dens[prior->second].names;
                                 const bool have  = std::ranges::any_of(names, [&](const BlueMobName& mob)
                                                                        { return mob.packet == packet && mob.script == script; });
                                 if (!have)
                                 {
                                     names.push_back(BlueMobName{ packet, script });
                                 }
                                 continue;
                             }
                             BlueDen den;
                             den.spell      = spell->second;
                             den.skill      = skill;
                             den.family     = PMob->m_Family;
                             den.zone       = zoneId;
                             den.minLevel   = PMob->m_minLevel;
                             den.maxLevel   = PMob->m_maxLevel;
                             den.pos        = PMob->m_SpawnPoint;
                             den.names.push_back(BlueMobName{ packet, script });
                             den.familyName = blueFamilyLabel(PMob->m_Family, list);
                             dens.push_back(std::move(den));
                             seen.emplace(key, dens.size() - 1);
                         }
                     });
    }
    index.ready = !index.bySpell.empty();
    return index;
}

auto blueSpellIds() -> const std::vector<uint16>&
{
    static std::vector<uint16> ids;
    static bool                ready = false;
    if (ready || spell::GetSpell(SpellID::Pollen) == nullptr)
    {
        return ids;
    }
    for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
    {
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(id));
        if (PSpell != nullptr && PSpell->getSpellGroup() == SPELLGROUP_BLUE)
        {
            ids.push_back(id);
        }
    }
    ready = true;
    return ids;
}

auto blueBandsOverlap(const int lo, const int hi, const int wantLo, const int wantHi) -> bool
{
    return hi >= wantLo && lo <= wantHi;
}

// Same rule as matchesToken: an exact packet or script name, and a suffix only when those two names are the same.
auto blueNameListed(const std::string_view packet, const std::string_view script, std::string_view targets) -> bool
{
    while (!targets.empty())
    {
        const auto cut   = targets.find(',');
        const auto token = targets.substr(0, cut == std::string_view::npos ? targets.size() : cut);
        if (!token.empty() && (packet == token || script == token ||
                               (!packet.empty() && packet == script && token.size() > packet.size() + 1 && token.starts_with(packet) &&
                                token[packet.size()] == '_')))
        {
            return true;
        }
        if (cut == std::string_view::npos)
        {
            break;
        }
        targets.remove_prefix(cut + 1);
    }
    return false;
}

// The server learns when blue skill is within 29 of the spell's own cap, and the mage can set it at this level.
auto blueCanLearn(CCharEntity* PChar, CBlueSpell* PBlue) -> bool
{
    if (PChar == nullptr || PBlue == nullptr)
    {
        return false;
    }
    const auto lv = PBlue->getJob(xi::Job::BLU);
    if (lv == 0 || lv > PChar->GetMLevel() || PBlue->getMonsterSkillId() == 0)
    {
        return false;
    }
    const int cap  = battleutils::GetMaxSkill(xi::SkillType::BlueMagic, xi::Job::BLU, lv);
    const int have = static_cast<int>(PChar->GetSkill(xi::SkillType::BlueMagic));
    return have >= cap - 29;
}

auto blueBestDen(CCharEntity* PChar, const uint16 spellId, const camps::Camp* partyCamp) -> std::optional<BlueDen>
{
    const auto& index = blueIndex();
    const auto  found = index.bySpell.find(spellId);
    if (found == index.bySpell.end())
    {
        return std::nullopt;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    // Same high side runBlue hunts with. A den whose band sits above Even Match is not a trip.
    const auto gaps  = usesPickCap(GapCaller::Den) ? soloPickGaps(PChar) : soloGaps(PChar);
    const int  soloLo = std::max(1, level + gaps.first);
    const int  soloHi = level + gaps.second;

    const BlueDen* best     = nullptr;
    int            bestTravel = 99;
    int            bestFit    = 9999;
    bool           sawStart   = false;
    bool           sawOpen    = false;
    if (partyCamp == nullptr && level < 10)
    {
        for (const auto& den : found->second)
        {
            if (inStartingArea(den.zone) && blueBandsOverlap(den.minLevel, den.maxLevel, soloLo, soloHi))
            {
                sawStart = true;
                break;
            }
        }
    }
    if (partyCamp == nullptr)
    {
        for (const auto& den : found->second)
        {
            if (!blueBandsOverlap(den.minLevel, den.maxLevel, soloLo, soloHi))
            {
                continue;
            }
            if (sawStart && !inStartingArea(den.zone))
            {
                continue;
            }
            if (partiesCamping(den.zone, PChar->id) == 0)
            {
                sawOpen = true;
                break;
            }
        }
    }

    for (const auto& den : found->second)
    {
        if (zoneutils::GetZone(den.zone) == nullptr)
        {
            continue;
        }
        int wantLo = soloLo;
        int wantHi = soloHi;
        if (partyCamp != nullptr)
        {
            if (static_cast<uint16>(den.zone) != partyCamp->zone)
            {
                continue;
            }
            const bool listed = std::ranges::any_of(den.names, [&](const BlueMobName& mob)
                                                         {
                                                             return blueNameListed(mob.packet, mob.script, partyCamp->targets);
                                                         });
            if (!listed)
            {
                continue;
            }
            wantLo = partyCamp->lo;
            wantHi = partyCamp->hi;
        }
        else if (sawStart && !inStartingArea(den.zone))
        {
            continue;
        }
        else if (sawOpen && partiesCamping(den.zone, PChar->id) > 0)
        {
            continue;
        }
        if (!blueBandsOverlap(den.minLevel, den.maxLevel, wantLo, wantHi))
        {
            continue;
        }
        const int mid    = (static_cast<int>(den.minLevel) + static_cast<int>(den.maxLevel)) / 2;
        const int fit    = level > mid ? level - mid : mid - level;
        const int travel = partyCamp != nullptr ? 0 : zoneRank(PChar->getZone(), den.zone);
        if (best == nullptr || travel < bestTravel || (travel == bestTravel && fit < bestFit))
        {
            best       = &den;
            bestTravel = travel;
            bestFit    = fit;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return *best;
}

// Next spell for this level: a missing cure, then a missing damage spell, then a missing buff, then the lowest left.
auto blueChoose(CCharEntity* PChar, const camps::Camp* partyCamp) -> std::optional<BlueDen>
{
    if (PChar == nullptr || PChar->GetMJob() != xi::Job::BLU)
    {
        return std::nullopt;
    }
    int have[3]{};
    for (const auto& row : kBluePlan)
    {
        if (row.level > PChar->GetMLevel() || !charutils::hasSpell(PChar, row.spell))
        {
            continue;
        }
        ++have[static_cast<int>(row.role)];
    }
    const auto need = have[0] == 0 ? BlueRole::Cure : have[1] == 0 ? BlueRole::Damage : have[2] == 0 ? BlueRole::Buff : BlueRole::Cure;
    const bool any  = have[0] > 0 && have[1] > 0 && have[2] > 0;

    auto tryRows = [&](const bool restrict) -> std::optional<BlueDen>
    {
        std::optional<BlueDen> best;
        int                    bestLevel = 999;
        std::size_t            bestIndex = 999;
        for (std::size_t i = 0; i < kBluePlan.size(); ++i)
        {
            const auto& row = kBluePlan[i];
            if (restrict && !any && row.role != need)
            {
                continue;
            }
            if (charutils::hasSpell(PChar, row.spell))
            {
                continue;
            }
            auto* PBlue = dynamic_cast<CBlueSpell*>(spell::GetSpell(static_cast<SpellID>(row.spell)));
            if (!blueCanLearn(PChar, PBlue))
            {
                continue;
            }
            auto den = blueBestDen(PChar, row.spell, partyCamp);
            if (!den)
            {
                continue;
            }
            const int lv = PBlue->getJob(xi::Job::BLU);
            if (best && (lv > bestLevel || (lv == bestLevel && i >= bestIndex)))
            {
                continue;
            }
            bestLevel = lv;
            bestIndex = i;
            best      = std::move(den);
        }
        return best;
    };

    if (auto chosen = tryRows(true))
    {
        return chosen;
    }
    if (!any)
    {
        return tryRows(false);
    }
    return std::nullopt;
}

void blueLogWant(Bot& bot, CCharEntity* PChar, const BlueDen& den)
{
    const auto zone = static_cast<uint16>(den.zone);
    if (bot.blueNoted == den.spell && bot.blueNotedZone == zone && bot.blueNotedFamily == den.family)
    {
        return;
    }
    auto* PSpell = spell::GetSpell(static_cast<SpellID>(den.spell));
    if (PSpell == nullptr)
    {
        return;
    }
    bot.blueNoted       = den.spell;
    bot.blueNotedZone   = zone;
    bot.blueNotedFamily = den.family;
    ShowInfoFmt("bots: {} wants blue {} (from {} in {})", bot.name, prettyName(PSpell->getName()), den.familyName, campZoneText(PChar, den.zone));
}

// New blue spells since the last look. The first look only records what the character already knew.
void noteBlue(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->GetMJob() != xi::Job::BLU || !blueLearnOn() || PChar->isDead())
    {
        return;
    }
    const bool due = !bot.blueSeeded || tick >= bot.blueCheck;
    if (due)
    {
        const auto& ids = blueSpellIds();
        if (!bot.blueSeeded)
        {
            if (!ids.empty() || spell::GetSpell(SpellID::Pollen) != nullptr)
            {
                for (const auto id : ids)
                {
                    if (charutils::hasSpell(PChar, id))
                    {
                        blueBitSet(bot, id);
                    }
                }
                bot.blueSeeded = true;
                if (bot.blueSetLevel == 0)
                {
                    bot.blueDirty = true;
                }
            }
        }
        else
        {
            for (const auto id : ids)
            {
                if (!charutils::hasSpell(PChar, id) || blueBitOn(bot, id))
                {
                    continue;
                }
                blueBitSet(bot, id);
                bot.blueDirty = true;
                if (auto* PSpell = spell::GetSpell(static_cast<SpellID>(id)); PSpell != nullptr)
                {
                    ShowInfoFmt("bots: {} learns blue {}", bot.name, prettyName(PSpell->getName()));
                }
            }
        }
        bot.blueCheck = tick + std::chrono::seconds(5);
    }
    // Not mid-fight or mid-zone: unequipping the set rebuilds stats.
    const bool calm = PChar->status == xi::Status::Normal && !PChar->isInEvent() && !PChar->requestedZoneChange &&
                      (PChar->PAI == nullptr || !PChar->PAI->IsEngaged());
    if (calm && (bot.blueDirty || bot.blueSetLevel != PChar->GetMLevel()))
    {
        equipLearnedBlue(bot, PChar);
    }

    // A party Blue Mage learns from what that party kills. It does not pick a new camp.
    if (PChar->PParty == nullptr || tick < bot.bluePlanAt)
    {
        return;
    }
    bot.bluePlanAt = tick + std::chrono::seconds(30);
    auto* PLead    = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
    if (PLead == nullptr)
    {
        return;
    }
    const auto* stay = stayOf(PLead->id);
    if (stay == nullptr || !stay->active || stay->index >= camps::kCamps.size())
    {
        return;
    }
    if (const auto den = blueChoose(PChar, &camps::kCamps[stay->index]))
    {
        blueLogWant(bot, PChar, *den);
    }
}

void runBlue(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar->GetMJob() != xi::Job::BLU || !blueLearnOn())
    {
        stopActivity(bot, tick, "not blue");
        return;
    }
    if (charutils::hasSpell(PChar, bot.blueSpell))
    {
        stopActivity(bot, tick, "learned");
        return;
    }
    if (tick >= bot.activityUntil)
    {
        stopActivity(bot, tick, "time");
        return;
    }
    if (!bot.activitySpot)
    {
        stopActivity(bot, tick, "no mob");
        return;
    }
    if (PChar->getZone() != bot.activitySpot->zone || distance(PChar->loc.p, bot.activitySpot->pos) > kPreyNear)
    {
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
        {
            stopActivity(bot, tick, "zone unloaded");
        }
        return;
    }
    if (!canHunt(PChar) || tick < bot.nextHunt)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.nextHunt = tick + std::chrono::seconds(xirand::GetRandomNumber(8, 25));
    const int   level = static_cast<int>(PChar->GetMLevel());
    const auto  gaps  = soloPickGaps(PChar);
    const int   lo    = std::max(1, level + gaps.first);
    const int   hi    = level + gaps.second;
    const float hunt2 = kHuntRange * kHuntRange;
    CMobEntity* PBest = nullptr;
    float       best2 = 0.0f;
    // The zone's live list, not a second walk of every definition. A mob that pops after this tick's walk is next tick.
    snapshotLive(PChar->loc.zone, [&](CMobEntity* PMob)
                 {
                     if (PMob == nullptr)
                     {
                         return;
                     }
                     const float away2 = distanceSquared(PChar->loc.p, PMob->loc.p);
                     if (away2 > hunt2)
                     {
                         return;
                     }
                     const int lv = static_cast<int>(PMob->GetMLevel());
                     if (lv < lo || lv > hi || skipMob(PChar, PMob) || preySkipped(PChar->id, PMob->id, tick) || !mobTeaches(PMob, bot.blueSkill, bot.blueFamily))
                     {
                         return;
                     }
                     // The den did not read the book. Asking here walks back to it and swings at nothing.
                     if (!unpartiedPreyOk(PChar, PMob, orderedThisMob(bot.orderedFocus, PMob->id), tick, false, askDeathBook(BookCaller::Blue, false)))
                     {
                         return;
                     }
                     if (PBest == nullptr || away2 < best2)
                     {
                         PBest = PMob;
                         best2 = away2;
                     }
                 });
    if (PBest != nullptr)
    {
        bot.focusTarget = PBest->id;
        return;
    }
    if (tick < bot.activityMove)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.activityMove = tick + kPreyMove;
    const auto& index = blueIndex();
    const auto  dens  = index.bySpell.find(bot.blueSpell);
    const position_t* next = nullptr;
    float             dist = 0.0f;
    if (dens != index.bySpell.end())
    {
        for (const auto& den : dens->second)
        {
            if (den.zone != PChar->getZone() || (bot.blueFamily != 0 && den.family != bot.blueFamily))
            {
                continue;
            }
            const float away = distance(PChar->loc.p, den.pos);
            if (away <= kHuntRange)
            {
                continue;
            }
            if (next == nullptr || away < dist)
            {
                next = &den.pos;
                dist = away;
            }
        }
    }
    if (next == nullptr)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.activitySpot = Place{ PChar->getZone(), spotNear(PChar->getZone(), *next, 5.0f, 25.0f, true).point };
    walkTo(PChar, bot.activitySpot->pos, kPreyNear, tick, "solo");
}

auto startBlue(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!blueLearnOn() || PChar == nullptr || PChar->GetMJob() != xi::Job::BLU || PChar->PParty != nullptr || bot.blueSpell != 0)
    {
        return false;
    }
    if (tick < bot.blueRest || bot.citizen || bot.mission || bot.hourglass || bot.bag || bot.withPlayer || bot.egFarm || bot.egSit)
    {
        return false;
    }
    // A fish, craft, gather, or shop trip already owns movement. A hunt would walk off and leave it set.
    if (bot.fishing || bot.crafting || bot.gather || bot.shop)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent())
    {
        return false;
    }
    const auto den = blueChoose(PChar, nullptr);
    if (!den)
    {
        return false;
    }
    auto* PSpell = spell::GetSpell(static_cast<SpellID>(den->spell));
    if (PSpell == nullptr)
    {
        return false;
    }
    blueLogWant(bot, PChar, *den);
    bot.blueSpell    = den->spell;
    bot.blueSkill    = den->skill;
    bot.blueFamily   = den->family;
    bot.activityCamp = 0xFFFF;
    bot.activitySpot = Place{ den->zone, spotNear(den->zone, den->pos, 5.0f, 25.0f, true).point };
    const auto why   = fmt::format("blue {}", prettyName(PSpell->getName()));
    beginActivity(bot, PChar, Activity::Solo, why.c_str(), tick + farmLength());
    return true;
}

// Activities off: the same hunt, without the activity roll. A party is never moved.
auto pursueBlue(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (activitiesOn() || !blueLearnOn() || PChar == nullptr || PChar->GetMJob() != xi::Job::BLU || PChar->PParty != nullptr)
    {
        return false;
    }
    if (bot.citizen || bot.mission || bot.hourglass || bot.bag || bot.withPlayer || bot.egFarm || bot.egSit)
    {
        return false;
    }
    // A fish, craft, gather, or shop trip already owns movement. A hunt would walk off and leave it set.
    if (bot.fishing || bot.crafting || bot.gather || bot.shop)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent())
    {
        return false;
    }
    if (bot.blueSpell != 0)
    {
        runBlue(bot, packets, PChar, tick);
        return true;
    }
    if (bot.activity != Activity::None || tick < bot.blueRest)
    {
        return false;
    }
    if (bot.bluePlanAt == timer::time_point{})
    {
        bot.bluePlanAt = tick + std::chrono::seconds(nameHash(bot.name) % 180);
        return false;
    }
    if (tick < bot.bluePlanAt)
    {
        return false;
    }
    if (!startBlue(bot, PChar, tick))
    {
        bot.bluePlanAt = tick + std::chrono::seconds(30);
        return false;
    }
    return true;
}

// False leaves campSpotId, the next, and the home where they were. The caller re-picks or camps with no spot.
auto takeSoloSpot(Bot& bot, const camps::Spot& spot) -> bool
{
    if (!claimCampSpot(bot.charId, spot.id, false))
    {
        return false;
    }
    bot.campSpotId     = spot.id;
    bot.campSpotNext   = 0;
    bot.campSpotLogged = 0;
    bot.home           = spot.center;
    return true;
}

// Built spots keep "zone spot N (K targets)". A GM mark uses the name the GM gave it.
auto campSpotReport(const CCharEntity* PChar, const camps::Spot& spot) -> std::string
{
    const auto where = campZoneText(PChar, static_cast<xi::ZoneId>(spot.zone));
    if (campSpotIsGm(spot.id))
    {
        const auto label = campMarkLabel(spot.id);
        return fmt::format("{} ({})", label.empty() ? std::string("camp") : label, where);
    }
    return fmt::format("{} spot {} ({} targets)", where, static_cast<int>(spot.index) + 1, spot.targets);
}

void noteSoloCampArrival(Bot& bot, CCharEntity* PChar)
{
    if (bot.campSpotId == 0 || bot.campSpotLogged == bot.campSpotId || PChar == nullptr)
    {
        return;
    }
    const auto spot = campSpotById(bot.campSpotId);
    if (!spot)
    {
        return;
    }
    ShowInfoFmt("bots: {} camps at {}", bot.name, campSpotReport(PChar, *spot));
    bot.campSpotLogged = bot.campSpotId;
    bot.home           = spot->center;
}

void runSolo(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    // S415 R1: a fill that arrived late keeps hunting its zone until the stay is over, instead of ending
    // the 30-minute solo and going back to town. Only while it is still pinned there (presencePinned).
    if (tick >= bot.activityUntil && bot.presenceHoldUntil > tick && presencePinned(bot, tick) != 0)
    {
        bot.activityUntil = bot.presenceHoldUntil;
    }
    if (tick >= bot.activityUntil)
    {
        // A presence walk that ran out of time short of its zone is held like a failed walk.
        if (zonePresenceOn() && bots::presence::holdOnTimeStop(bot.presenceZone, static_cast<uint16>(PChar->getZone())))
        {
            presenceRefused(bot.charId, bot.presenceZone, tick);
        }
        stopActivity(bot, tick, "time");
        return;
    }
    // Presence aims at one zone. The starter roam below would stop in the first field on the way.
    // Once the bot is in that zone, the camp or starter hunt below owns the rest of the walk.
    // A dry camp re-pick below can move the solo to another zone. That bot no longer fills this floor.
    if (bot.presenceZone != 0 && bot.activitySpot && static_cast<uint16>(bot.activitySpot->zone) != bot.presenceZone)
    {
        bot.presenceZone  = 0;
        bot.presenceParty = false;
    }
    const auto presenceDest = static_cast<xi::ZoneId>(bot.presenceZone);
    if (zonePresenceOn() && bot.presenceZone != 0 && bot.activitySpot && PChar->getZone() != presenceDest)
    {
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick) && PChar->getZone() != bot.activitySpot->zone)
        {
            presenceRefused(bot.charId, bot.presenceZone, tick);
            stopActivity(bot, tick, "route failed");
        }
        return;
    }
    // S415 R1: the first tick in the zone starts the stay. Until then the fill is pinned only by its walk.
    if (zonePresenceOn() && bot.presenceZone != 0 && PChar->getZone() == presenceDest && bot.presenceHoldZone == bot.presenceZone &&
        bot.presenceHoldUntil == timer::time_point{})
    {
        bot.presenceHoldUntil = tick + std::chrono::minutes(bots::presence::kStayMinutes);
        ShowInfoFmt("bots: presence: {} arrives in {}, holds {} min", bot.name, bots::presence::zoneName(bot.presenceZone), bots::presence::kStayMinutes);
    }
    if (zonePresenceOn() && bot.presenceParty && bot.presenceZone != 0 && PChar->getZone() == presenceDest)
    {
        // One try on arrival, the same seed formParties makes at a band door. A later check sends another
        // leader if the party floor is still short. A cooling leader just keeps the solo.
        bot.presenceParty = false;
        if (PChar->PParty == nullptr && recruitByLeader(bot.charId) == nullptr && settingOr<bool>("bots.BOT_PARTIES", false) &&
            !leaderCooling(bot.charId, tick))
        {
            beginRecruit(PChar, tick);
            const auto [bandLo, bandHi] = partyBandRange(static_cast<int>(PChar->GetMLevel()));
            ShowInfoFmt("bots: presence: {} recruiting (band {}-{}) in {}", bot.name, bandLo, bandHi, static_cast<int>(PChar->getZone()));
            // The recruit owns the bot from here (freeBot is false). The solo would sit stale under it.
            stopActivity(bot, tick, "presence party");
            return;
        }
    }
    if (bot.activityCamp == 0xFFFF)
    {
        // roamStarting's walk crosses the city. Re-aiming here sends the bot back to the first field.
        // A fill that has already arrived stays in its zone instead of being pointed at a starter.
        const bool presenceHere = zonePresenceOn() && bot.presenceZone != 0 && PChar->getZone() == presenceDest;
        if (!presenceHere && !inStartingArea(PChar->getZone()) && !preyWalkOn(bot, PChar))
        {
            if (!bot.activitySpot)
            {
                const auto home   = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
                const auto nation = starterNation(PChar->getZone(), home);
                bot.activitySpot  = soloPlace(static_cast<uint8>(PChar->GetMLevel()), nation);
            }
            if (!bot.activitySpot)
            {
                stopActivity(bot, tick, "no starting area");
            }
            else if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick) && PChar->getZone() != bot.activitySpot->zone)
            {
                // The spot exists and this zone is not it. A loaded field means the walk failed.
                if (zoneutils::GetZone(bot.activitySpot->zone) == nullptr)
                {
                    stopActivity(bot, tick, "no starting area");
                }
                else
                {
                    stopActivity(bot, tick, "route failed");
                }
            }
            return;
        }
        if (auto* PPrey = huntTarget(bot, PChar, tick))
        {
            bot.focusTarget  = PPrey->id;
            bot.preyDrySince = {};
            return;
        }
        if (!roamStarting(bot, packets, PChar, tick))
        {
            wander(bot, packets, PChar, tick);
        }
        return;
    }

    if (!bot.activitySpot)
    {
        stopActivity(bot, tick, "no camp");
        return;
    }
    if (PChar->getZone() != bot.activitySpot->zone || distance(PChar->loc.p, bot.activitySpot->pos) > kPreyNear)
    {
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
        {
            stopActivity(bot, tick, "camp unloaded");
        }
        return;
    }
    if (bot.campSpotNext != 0)
    {
        const auto want = bot.campSpotNext;
        if (campSpotFree(want, bot.charId, false))
        {
            if (const auto spot = campSpotById(want))
            {
                const auto zone = static_cast<xi::ZoneId>(spot->zone);
                // Claimed only once the bot is standing on the centre. Until then the walk keeps going.
                if (PChar->getZone() != zone || distance(PChar->loc.p, spot->center) > kPreyNear)
                {
                    bot.activitySpot = Place{ zone, spot->center };
                    if (PChar->getZone() != zone)
                    {
                        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
                        {
                            stopActivity(bot, tick, "camp unloaded");
                        }
                    }
                    else
                    {
                        walkTo(PChar, spot->center, kPreyNear, tick, "solo");
                    }
                    return;
                }
                if (!takeSoloSpot(bot, *spot))
                {
                    // Refused at the centre. A full spot tries another opening, then the one already
                    // held. A party hold refuses every solo spot, so that re-pick never settles.
                    if (soloRefuseAfter(soloBlockedByParty(bot.charId)) == SoloAfterRefuse::Repick)
                    {
                        if (const auto prey = soloPreyOf(PChar, bot.activityCamp); const auto other = pickLiveSoloSpot(PChar, bot.activityCamp, want, prey.targets, prey.lo, prey.hi, deathLook(PChar, tick)))
                        {
                            bot.campSpotNext = other->id;
                            bot.activitySpot = Place{ static_cast<xi::ZoneId>(other->zone), other->center };
                            bot.preyDrySince = {};
                            walkTo(PChar, other->center, kPreyNear, tick, "solo");
                            return;
                        }
                        if (const auto held = bot.campSpotId != 0 ? campSpotById(bot.campSpotId) : std::nullopt)
                        {
                            bot.campSpotNext = 0;
                            bot.activitySpot = Place{ static_cast<xi::ZoneId>(held->zone), held->center };
                            walkTo(PChar, held->center, kPreyNear, tick, "solo");
                            return;
                        }
                    }
                    releaseSoloSpot(bot.charId);
                    bot.campSpotNext = 0;
                    bot.campSpotId   = 0;
                    const auto preyNow = soloPreyOf(PChar, bot.activityCamp);
                    if (const auto loose = soloLoosePlace(PChar, bot.activityCamp, static_cast<int>(PChar->GetMLevel()), preyNow.lo, preyNow.hi, deathLook(PChar, tick)))
                    {
                        bot.activitySpot = *loose;
                        if (PChar->getZone() != loose->zone || distance(PChar->loc.p, loose->pos) > kPreyNear)
                        {
                            walkTo(PChar, loose->pos, kPreyNear, tick, "solo");
                            return;
                        }
                    }
                    else
                    {
                        bot.activitySpot.reset();
                    }
                }
            }
            else
            {
                bot.campSpotNext = 0;
            }
        }
        else
        {
            bool walked = false;
            // A party hold refuses every solo spot. Re-picking only starts the arrival loop.
            if (soloRefuseAfter(soloBlockedByParty(bot.charId)) == SoloAfterRefuse::Repick)
            {
                if (const auto prey = soloPreyOf(PChar, bot.activityCamp); const auto other = pickLiveSoloSpot(PChar, bot.activityCamp, bot.campSpotId, prey.targets, prey.lo, prey.hi, deathLook(PChar, tick)))
                {
                    bot.campSpotNext = other->id;
                    bot.activitySpot = Place{ static_cast<xi::ZoneId>(other->zone), other->center };
                    bot.preyDrySince = {};
                    walkTo(PChar, other->center, kPreyNear, tick, "solo");
                    walked = true;
                }
                else if (const auto held = bot.campSpotId != 0 ? campSpotById(bot.campSpotId) : std::nullopt)
                {
                    bot.campSpotNext = 0;
                    bot.activitySpot = Place{ static_cast<xi::ZoneId>(held->zone), held->center };
                    walkTo(PChar, held->center, kPreyNear, tick, "solo");
                    walked = true;
                }
            }
            if (walked)
            {
                return;
            }
            // CAMP_SPOTS off, the mark is gone, or the party holds a camp key. Zeroing the id
            // used to leave the solo claim.
            releaseSoloSpot(bot.charId);
            bot.campSpotNext = 0;
            bot.campSpotId   = 0;
        }
    }
    if (bot.campSpotId == 0 && bot.campSpotLogged == 0 && bot.activityCamp < camps::kCamps.size())
    {
        ShowInfoFmt("bots: {} camps at {} row {}", bot.name, campZoneText(PChar, PChar->getZone()), static_cast<int>(bot.activityCamp) + 1);
        bot.campSpotLogged = 0xFFFFFFFFu;
    }
    noteSoloCampArrival(bot, PChar);
    const bool fighting = bot.focusTarget != 0 || (PChar->PAI != nullptr && PChar->PAI->IsEngaged());
    const bool healing  = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    if (fighting || healing)
    {
        bot.preyDrySince = {};
        return;
    }
    // huntCamp moves nextHunt, so the decision to look is taken before the call.
    const bool look = tick >= bot.nextHunt && canHunt(PChar);
    if (look && huntCamp(bot, PChar, tick))
    {
        return;
    }
    if (bot.campSpotId != 0)
    {
        // Looked, and nothing in the spot. The clock starts on that look, not on the waits between looks.
        if (look && bot.preyDrySince == timer::time_point{})
        {
            bot.preyDrySince = tick;
        }
        if (look && bot.preyDrySince != timer::time_point{} && tick - bot.preyDrySince >= kSpotDry)
        {
            // A party hold refuses the next spot too. Drop this one and hunt the cluster.
            if (soloRefuseAfter(soloBlockedByParty(bot.charId)) == SoloAfterRefuse::Repick)
            {
                if (const auto prey = soloPreyOf(PChar, bot.activityCamp); const auto next = pickLiveSoloSpot(PChar, bot.activityCamp, bot.campSpotId, prey.targets, prey.lo, prey.hi, deathLook(PChar, tick)))
                {
                    bot.campSpotNext = next->id;
                    bot.activitySpot = Place{ static_cast<xi::ZoneId>(next->zone), next->center };
                    bot.preyDrySince = {};
                    walkTo(PChar, next->center, kPreyNear, tick, "solo");
                    return;
                }
            }
            // No other spot in the row. The live cluster below is the old wander.
            releaseSoloSpot(bot.charId);
            bot.campSpotId     = 0;
            bot.campSpotNext   = 0;
            bot.campSpotLogged = 0;
        }
        else
        {
            return;
        }
    }
    if (bot.preyDrySince == timer::time_point{})
    {
        bot.preyDrySince = tick;
    }
    if (tick - bot.preyDrySince < kPreyDry || tick < bot.activityMove)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.activityMove = tick + kPreyMove;
    const int  level   = static_cast<int>(PChar->GetMLevel());
    auto       gaps    = soloPickGaps(PChar);
    const bool charmed = bstSoloer(PChar) && PChar->PPet != nullptr && PChar->PPet->isCharmed;
    if (charmed)
    {
        gaps = { -4, charmedPickHi(PChar) };
    }
    const auto deaths = deathLook(PChar, tick);
    if (auto* PZone = PChar->loc.zone)
    {
        std::vector<position_t> spots;
        const auto targets = charmed ? std::string_view{} : camps::kCamps[bot.activityCamp].targets;
        const auto zoneId  = static_cast<uint16>(PChar->getZone());
        snapshotLive(PZone,
            [&](CMobEntity* PMob)
            {
                if (PMob != nullptr && soloMob(PMob, targets, level, gaps.first, gaps.second, deaths, zoneId))
                {
                    spots.push_back(PMob->loc.p);
                }
            });
        if (const auto stood = clusterSpot(PChar, PChar->getZone(), spots))
        {
            bot.activitySpot = Place{ PChar->getZone(), *stood };
            bot.preyDrySince = tick;
            walkTo(PChar, *stood, kPreyNear, tick, "solo");
            return;
        }
    }
    // The charm is still running. Stay in this zone instead of walking off to an easier camp or ending the solo.
    if (charmed)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    if (const auto camp = pickSoloCamp(PChar, level, gaps.first, gaps.second, bot.activityCamp, deaths))
    {
        // S415 R1: a pinned fill does not re-pick a camp in another zone. It keeps wandering its own.
        if (const auto pin = presencePinned(bot, tick); pin != 0 && static_cast<uint16>(camp->place.zone) != pin)
        {
            wander(bot, packets, PChar, tick);
            return;
        }
        if (!soloOutsideGather(bot, PChar, camp->place.zone))
        {
            bot.activityCamp = camp->index;
            bool aimedSpot = camp->spotId == 0;
            if (camp->spotId != 0)
            {
                const auto spot = campSpotById(camp->spotId);
                aimedSpot = spot && takeSoloSpot(bot, *spot);
                if (!aimedSpot)
                {
                    releaseSoloSpot(bot.charId);
                    bot.campSpotId     = 0;
                    bot.campSpotNext   = 0;
                    bot.campSpotLogged = 0;
                }
            }
            else
            {
                releaseSoloSpot(bot.charId);
                bot.campSpotId     = 0;
                bot.campSpotNext   = 0;
                bot.campSpotLogged = 0;
            }
            if (aimedSpot)
            {
                bot.activitySpot = camp->place;
                bot.preyDrySince = {};
                return;
            }
            if (const auto loose = soloLoosePlace(PChar, camp->index, level, gaps.first, gaps.second, deaths))
            {
                bot.activitySpot = *loose;
                bot.preyDrySince = {};
                return;
            }
        }
    }
    stopActivity(bot, tick, "outgrown");
}

// S415 R4: the item farm's risk check (runFarm). kFarmRiskAsks droppers per scan; kFarmRiskScans scans in a row with
// only refused droppers stop the farm (farmRiskScans counts them per bot).
constexpr int kFarmRiskAsks  = 6;
constexpr int kFarmRiskScans = 2;

struct FarmCand
{
    CMobEntity* mob{};
    float       away2{};
};

auto farmRiskScans() -> std::map<uint32, int>&
{
    static std::map<uint32, int> scans;
    return scans;
}

void runFarm(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    // The wounds feed trades from the inventory. A craft farm of the same item still counts every container.
    const bool grass = bot.woundsFarm;
    const auto have  = grass ? inventoryQty(PChar, bot.farmItem) : static_cast<int>(charutils::getItemCount(PChar, bot.farmItem));
    if (bot.farmGoal > 0 && have >= static_cast<int>(bot.farmGoal))
    {
        const auto reason = fmt::format("have {}", have);
        stopActivity(bot, tick, reason.c_str());
        return;
    }
    const auto slots = freeSlots(PChar);
    if (slots >= 0 && slots < kBagNearlyFull)
    {
        stopActivity(bot, tick, "bag full");
        return;
    }
    if (tick >= bot.activityUntil)
    {
        stopActivity(bot, tick, "time");
        return;
    }
    if (!bot.activitySpot)
    {
        stopActivity(bot, tick, "no mob");
        return;
    }
    if (PChar->getZone() != bot.activitySpot->zone || distance(PChar->loc.p, bot.activitySpot->pos) > kPreyNear)
    {
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
        {
            stopActivity(bot, tick, "zone unloaded");
        }
        return;
    }
    if (!canHunt(PChar) || tick < bot.nextHunt)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.nextHunt = tick + std::chrono::seconds(xirand::GetRandomNumber(8, 25));
    const int  level = static_cast<int>(PChar->GetMLevel());
    // The same window startFarm, canFarmItem, and the grass start used. Capping it here
    // walks the bot to a Tough spawn and then stops the trip as "no mob".
    // The death book is not this fight. A supply or craft farm keeps going after a death,
    // and an NM camp still kills the placeholders the NM needs before it pops.
    const auto gaps  = soloGaps(PChar);
    const int  lo    = level + gaps.first;
    const int  hi    = level + gaps.second;
    // Gausebit is the Crane Fly drop. A bot above those flies still kills them. One below the
    // high side does not: grassKillable kept that bot from being stood here.
    // An NM or its placeholders (HH) count when nmLevelOk; an ordinary mob uses the solo window.
    const auto fits = [&](const FarmSpawn& spawn)
    {
        if (spawn.nm)
        {
            return !grass && nmLevelOk(level, spawn);
        }
        return grass ? grassKillable(spawn, hi) : spawnFits(spawn, lo, hi);
    };
    std::vector<std::string_view> names;
    std::vector<std::string_view> nmNames;
    bool                          nmCamp = false;
    for (const auto& spawn : farmSpawns(bot.farmItem))
    {
        if (spawn.zone != PChar->getZone() || !fits(spawn))
        {
            continue;
        }
        if (spawn.nm)
        {
            nmCamp = true;
            nmNames.push_back(spawn.name);
        }
        names.push_back(spawn.name);
    }
    CMobEntity* PBest   = nullptr;
    float       best2   = 0.0f;
    bool        blocked = false;
    const float hunt2   = kHuntRange * kHuntRange;
    // Not the wounds quest's grass farm (its own start never reads the hold).
    const bool  riskCheck = safeSoloPicksOn() && PChar->PParty == nullptr && !bot.woundsFarm;
    std::vector<FarmCand> risky;
    snapshotLive(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (PMob == nullptr)
            {
                return;
            }
            const float away2 = distanceSquared(PChar->loc.p, PMob->loc.p);
            if (away2 > hunt2)
            {
                return;
            }
            const bool nmNamed = std::ranges::any_of(nmNames, [&](const std::string_view name) { return matchesToken(PMob, name); });
            const bool named   = nmNamed || std::ranges::any_of(names, [&](const std::string_view name) { return matchesToken(PMob, name); });
            if (!named)
            {
                return;
            }
            if (!nmNamed)
            {
                const int lv = static_cast<int>(PMob->GetMLevel());
                if (lv > hi || (!grass && lv < lo))
                {
                    return;
                }
            }
            // A real player camping or fighting it: never take it. An NM camp that only finds those stops.
            if (leaveForPlayers(PChar, PMob))
            {
                blocked = true;
                return;
            }
            // skipMob only allows plain Normal mobs. The NM itself (nmNamed) gets the basic checks instead.
            if (nmNamed)
            {
                if (PMob->PAI == nullptr || PMob->isDead() || !PMob->PAI->IsSpawned() || PMob->PAI->IsEngaged() || PMob->m_OwnerID.isSet())
                {
                    return;
                }
            }
            else if (skipMob(PChar, PMob))
            {
                return;
            }
            if (preySkipped(PChar->id, PMob->id, tick))
            {
                return;
            }
            // The level window already accepted this mob, including a +1 that checks Tough.
            // The con gate is not applied again, and the death book is not this fight.
            // S415 R4 (SAFE_SOLO_PICKS, unpartied): an ordinary dropper is checked after the scan, nearest first.
            if (riskCheck && !nmNamed)
            {
                risky.push_back(FarmCand{ PMob, away2 });
                return;
            }
            if (PBest == nullptr || away2 < best2)
            {
                PBest = PMob;
                best2 = away2;
            }
        });
    // S415 R4 (SAFE_SOLO_PICKS, unpartied): the mission farm's R2 rules on the item farm (soloFarmRiskOf): a dropper on
    // an NM's beat, in a linking camp, or beside a higher aggressive mob is passed over. At most kFarmRiskAsks are
    // asked per scan (higherAggroAt walks the zone). A plain pick (an NM row) nearer than the first safe one wins.
    auto&       riskScans = farmRiskScans();
    std::string refusedName;
    std::sort(risky.begin(), risky.end(), [](const FarmCand& a, const FarmCand& b) { return a.away2 < b.away2; });
    int asked = 0;
    for (const auto& cand : risky)
    {
        if ((PBest != nullptr && cand.away2 >= best2) || asked >= kFarmRiskAsks)
        {
            break;
        }
        ++asked;
        if (const auto risk = soloFarmRiskOf(PChar, cand.mob, false, true); risk != FarmSpotRisk::Ok)
        {
            if (refusedName.empty())
            {
                refusedName = prettyName(cand.mob->getName()) + farmSpotRiskNote(risk);
            }
            continue;
        }
        PBest = cand.mob;
        best2 = cand.away2;
        break;
    }
    // A scan counts as refused only when every candidate was asked; an NM camp never stops on ordinary droppers.
    if (PBest == nullptr && !refusedName.empty() && !nmCamp && asked >= static_cast<int>(risky.size()))
    {
        // Two scans in a row that saw only refused droppers: the farm stops and the zone is held for this item.
        if (++riskScans[PChar->id] >= kFarmRiskScans)
        {
            riskScans.erase(PChar->id);
            farmRiskHolds()[farmRiskKey(PChar->id, bot.farmItem)] = FarmRiskHold{ static_cast<uint16>(PChar->getZone()), tick + kFarmRiskHold };
            static std::map<uint32, std::string> said;
            if (missionFarmHardSayDue(said[PChar->id], refusedName))
            {
                ShowInfoFmt("bots: {} farm too hard solo: {} in {} (item {})", bot.name, refusedName, campZoneText(PChar, PChar->getZone()), bot.farmItem);
            }
            stopActivity(bot, tick, "farm too hard solo");
            return;
        }
    }
    else
    {
        riskScans.erase(PChar->id);
    }
    if (PBest != nullptr)
    {
        bot.focusTarget = PBest->id;
        return;
    }
    if (tick < bot.activityMove)
    {
        wander(bot, packets, PChar, tick);
        return;
    }
    bot.activityMove = tick + kPreyMove;
    const position_t* next = nullptr;
    float             dist = 0.0f;
    for (const auto& spawn : farmSpawns(bot.farmItem))
    {
        if (spawn.zone != PChar->getZone() || !fits(spawn))
        {
            continue;
        }
        const float away = distance(PChar->loc.p, spawn.pos);
        if (away <= kHuntRange)
        {
            continue;
        }
        if (next == nullptr || away < dist)
        {
            next = &spawn.pos;
            dist = away;
        }
    }
    if (next == nullptr)
    {
        if (nmCamp && blocked)
        {
            stopActivity(bot, tick, "player camping");
            return;
        }
        if (nmCamp)
        {
            wander(bot, packets, PChar, tick);
            return;
        }
        stopActivity(bot, tick, "no mob");
        return;
    }
    bot.activitySpot = Place{ PChar->getZone(), spotNear(PChar->getZone(), *next, 5.0f, 25.0f, true).point };
    walkTo(PChar, bot.activitySpot->pos, kPreyNear, tick, "farm");
}

auto beginGatherAt(Bot& bot, CCharEntity* PChar, const HelmPick& picked, const timer::time_point tick) -> bool
{
    if (picked.npc == nullptr || picked.kind == nullptr || freeSlots(PChar) < kGatherFree)
    {
        return false;
    }
    Gather trip;
    trip.pointId   = picked.npc->id;
    trip.targid    = picked.npc->targid;
    trip.pointName = picked.kind->name;
    trip.tool      = picked.kind->tool;
    trip.toolName  = picked.kind->toolName;
    trip.tools     = toolCount(PChar, trip.tool);
    trip.until     = tick + kGatherTrip;
    trip.nextTrade = tick;
    if (trip.tools <= 0)
    {
        trip.giveTool = trip.tool;
    }
    bot.gather = std::move(trip);
    ShowInfoFmt("bots: {} goes gathering at {} in {}", bot.name, bot.gather->pointName, campZoneText(PChar, PChar->getZone()));
    return true;
}

void runGather(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (bot.gather)
    {
        onGatherTrip(bot, packets, PChar, tick);
        return;
    }
    if (tick >= bot.activityUntil)
    {
        stopActivity(bot, tick, "time");
        return;
    }
    if (!bot.activitySpot)
    {
        stopActivity(bot, tick, "no point");
        return;
    }
    if (PChar->getZone() != bot.activitySpot->zone || distance(PChar->loc.p, bot.activitySpot->pos) > kPreyNear)
    {
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
        {
            stopActivity(bot, tick, "point unloaded");
        }
        return;
    }
    const char* want = nullptr;
    const bool plannedGather = bot.supply.source == kSupplyGather && bot.supply.zone == static_cast<uint16>(PChar->getZone()) &&
                               (settingOr<bool>("bots.CRAFT_SUPPLY", false) ||
                                (playerItemsOn() && bot.wantItem != 0 && bot.supply.item == bot.wantItem));
    if (plannedGather)
    {
        if (const auto* kind = helmByKind(bot.supply.kind))
        {
            want = kind->name;
        }
    }
    const auto picked = liveHelm(PChar, want);
    if (picked.npc == nullptr)
    {
        stopActivity(bot, tick, "point hidden");
        return;
    }
    if (distance(PChar->loc.p, picked.npc->loc.p) > kGatherNear)
    {
        walkTo(PChar, picked.npc->loc.p, kGatherNear, tick, "a gather point");
        return;
    }
    if (freeSlots(PChar) < kGatherFree)
    {
        stopActivity(bot, tick, "bag full");
        return;
    }
    if (!beginGatherAt(bot, PChar, picked, tick) || !onGatherTrip(bot, packets, PChar, tick))
    {
        if (bot.activity == Activity::Gather)
        {
            stopActivity(bot, tick, "no tool");
        }
    }
}

void runSeeking(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (tick >= bot.activityUntil)
    {
        stopActivity(bot, tick, "time");
        return;
    }
    const bool town = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
    if (!town && bot.activitySpot && (PChar->getZone() != bot.activitySpot->zone || distance(PChar->loc.p, bot.activitySpot->pos) > kPreyNear))
    {
        const auto spotZone = bot.activitySpot->zone;
        if (!goToSpot(bot, packets, PChar, *bot.activitySpot, tick))
        {
            // goToSpot is false once the bot is standing on the spot. Still being in the
            // other zone means the route failed or the zone is not loaded. Clearing the
            // spot and leaving Seeking up is what stood a bot in the field until the timer.
            if (PChar->getZone() != spotZone)
            {
                stopActivity(bot, tick, "no route");
            }
        }
        return;
    }
    wander(bot, packets, PChar, tick);
}

auto startSolo(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const int  level = static_cast<int>(PChar->GetMLevel());
    // Same high side huntCamp fights with, so a camp of only +1 or +2 mobs is not a start.
    const auto gaps  = usesPickCap(GapCaller::SoloStart) ? soloPickGaps(PChar) : soloGaps(PChar);
    // A job JC just started is under SOLO_BELOW and belongs in a starting area. Party camps start at Valkurm, level 10.
    // A level-1 job is not sent there.
    const auto soloBelow = soloBelowLevel();
    if (soloBelow == 0 || static_cast<uint32>(level) >= soloBelow)
    {
        if (const auto camp = pickSoloCamp(PChar, level, gaps.first, gaps.second, 0xFFFF, deathLook(PChar, tick)))
        {
            if (!soloOutsideGather(bot, PChar, camp->place.zone))
            {
                // Know the outcome before the prey route, the old claim, or the camp row change.
                // A preview that passes and a take that fails still looks for the cluster. Keep
                // changes nothing, including a bot under level 10 that used to fall through and release.
                const auto spot      = camp->spotId != 0 ? campSpotById(camp->spotId) : std::nullopt;
                const bool previewOk = spot && !soloBlockedByParty(bot.charId) && campSpotFree(spot->id, bot.charId, false);
                const bool landed    = previewOk && spot && takeSoloSpot(bot, *spot);
                std::optional<Place> loose;
                if (camp->spotId != 0 && !landed)
                {
                    loose = soloLoosePlace(PChar, camp->index, level, gaps.first, gaps.second, deathLook(PChar, tick));
                }
                const auto plan = soloStartClaim(campClaims(), CampClaims::Owner::solo(bot.charId), camp->spotId != 0, previewOk, landed, loose.has_value());
                if (plan == SoloStart::Keep)
                {
                    return false;
                }
                dropPreyRoute(bot.charId);
                bot.preySpot.reset();
                bot.preyDrySince = {};
                if (plan == SoloStart::Spot)
                {
                    bot.activityCamp = camp->index;
                    bot.activitySpot = camp->place;
                    beginActivity(bot, PChar, Activity::Solo, "camp under level", tick + kActivityFor);
                    return true;
                }
                bot.campSpotId     = 0;
                bot.campSpotNext   = 0;
                bot.campSpotLogged = 0;
                bot.activityCamp   = camp->index;
                bot.activitySpot   = plan == SoloStart::Place ? camp->place : *loose;
                beginActivity(bot, PChar, Activity::Solo, "camp under level", tick + kActivityFor);
                return true;
            }
        }
        if (level >= 10)
        {
            return false;
        }
    }
    bot.activityCamp   = 0xFFFF;
    bot.campSpotId     = 0;
    bot.campSpotNext   = 0;
    bot.campSpotLogged = 0;
    releaseSoloSpot(bot.charId);
    dropPreyRoute(bot.charId);
    bot.preySpot.reset();
    if (!inStartingArea(PChar->getZone()))
    {
        const auto home   = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
        const auto nation = starterNation(PChar->getZone(), home);
        bot.activitySpot  = soloPlace(static_cast<uint8>(level), nation);
        if (!bot.activitySpot)
        {
            return false;
        }
    }
    beginActivity(bot, PChar, Activity::Solo, "starting area", tick + kActivityFor);
    return true;
}

auto startFarm(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    std::vector<uint16> items;
    if (bot.wantedItem != 0)
    {
        items.push_back(bot.wantedItem);
    }
    else
    {
        const auto& drops = craftItems(craftIndex(PChar, bot));
        items.assign(drops.begin(), drops.end());
    }
    if (items.empty())
    {
        return false;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    farmRiskScans().erase(PChar->id); // S415 R4: a new farm starts its refused-scan count afresh
    const auto start = xirand::GetRandomNumber<std::size_t>(items.size());
    const auto tries = std::min<std::size_t>(items.size(), 8);
    for (std::size_t n = 0; n < tries; ++n)
    {
        const auto item = items[(start + n) % items.size()];
        const int  goal = xirand::GetRandomNumber(6, 13);
        if (static_cast<int>(charutils::getItemCount(PChar, item)) >= goal)
        {
            continue;
        }
        const auto place = pickFarmPlace(PChar, item, level, gaps.first, gaps.second);
        if (!place)
        {
            continue;
        }
        bot.farmItem     = item;
        bot.farmGoal     = static_cast<uint8>(goal);
        bot.activitySpot = place;
        const auto reason = fmt::format("item {}", item);
        beginActivity(bot, PChar, Activity::Farm, reason.c_str(), tick + farmLength());
        return true;
    }
    return false;
}

// The planned HELM kind, in the planned zone. Today's pickHelm is the caller when there is no plan.
auto supplyHelmSpot(CCharEntity* PChar, const Bot& bot) -> std::optional<HelmSpot>
{
    tickprof::Span spot(tickprof::Part::Spot);
    const auto* kind = helmByKind(bot.supply.kind);
    if (kind == nullptr || bot.supply.zone == 0)
    {
        return std::nullopt;
    }
    const auto      zone = static_cast<xi::ZoneId>(bot.supply.zone);
    const HelmSpot* best = nullptr;
    float           bestDist = 0.0f;
    for (const auto& spot : helmSpots())
    {
        if (spot.zone != zone || spot.pointName == nullptr || std::string_view(spot.pointName) != kind->name)
        {
            continue;
        }
        if (zoneutils::GetZone(spot.zone) == nullptr)
        {
            continue;
        }
        const float dist = PChar->getZone() == spot.zone ? distance(PChar->loc.p, spot.pos) : 0.0f;
        if (best == nullptr || dist < bestDist)
        {
            best     = &spot;
            bestDist = dist;
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    return *best;
}

auto startGathering(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (freeSlots(PChar) < kGatherFree)
    {
        return false;
    }
    const bool plannedGather = bot.supply.source == kSupplyGather &&
                               (settingOr<bool>("bots.CRAFT_SUPPLY", false) ||
                                (playerItemsOn() && bot.wantItem != 0 && bot.supply.item == bot.wantItem));
    const auto helm = plannedGather ? supplyHelmSpot(PChar, bot) : pickHelm(PChar);
    if (!helm || zoneutils::GetZone(helm->zone) == nullptr)
    {
        return false;
    }
    // A point no zone line reaches from here (Yuhtunga Jungle from the Bastok cities): the free walk escaped
    // through every Bastok exit, stalled, the point unloaded, and the same gather was taken again three minutes
    // later. The roll picks something else instead.
    if (moveFreeOn() && PChar->loc.zone != nullptr && helm->zone != PChar->getZone() && !zoneReach(PChar->getZone(), helm->zone).has_value())
    {
        return false;
    }
    bot.activitySpot = Place{ helm->zone, spotNear(helm->zone, helm->pos, 2.0f, 6.0f, true).point };
    beginActivity(bot, PChar, Activity::Gather, helm->toolName, tick + kGatherTrip + std::chrono::minutes(2));
    return true;
}

auto startSeeking(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    const auto town   = townFor(nation);
    const bool inTown = (static_cast<uint16>(PChar->loc.zone->GetTypeMask()) & static_cast<uint16>(xi::ZoneType::City)) != 0;
    // A short band zone replaces the town park. Off, or no zone under its floor, seeking stays put.
    if (inTown && zonePresenceOn() && presenceSeek(bot, PChar, tick))
    {
        return true;
    }
    if (!inTown)
    {
        if (const auto stand = townStand(town); stand && !soloOutsideGather(bot, PChar, town))
        {
            bot.activitySpot = Place{ town, *stand };
            beginActivity(bot, PChar, Activity::Seeking, "town", tick + kActivityFor);
            return true;
        }
        const int  level = static_cast<int>(PChar->GetMLevel());
        // Same high side the solo hunt uses. A spot the hunt will not take is not a place to stand.
        const auto gaps  = usesPickCap(GapCaller::Seeking) ? soloPickGaps(PChar) : soloGaps(PChar);
        // The level cap matches the hunt. The death book does not: seeking is not a solo fight.
        if (const auto camp = pickSoloCamp(PChar, level, gaps.first, gaps.second, 0xFFFF))
        {
            if (!soloOutsideGather(bot, PChar, camp->place.zone))
            {
                bot.activitySpot = camp->place;
                beginActivity(bot, PChar, Activity::Seeking, "camp entrance", tick + kActivityFor);
                return true;
            }
        }
    }
    bot.activitySpot.reset();
    beginActivity(bot, PChar, Activity::Seeking, inTown ? "town" : "staying put", tick + kActivityFor);
    return true;
}

auto startChosen(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const Activity which, const timer::time_point tick) -> bool
{
    switch (which)
    {
        case Activity::Solo:    return startSolo(bot, PChar, tick);
        case Activity::Farm:    return startFarm(bot, PChar, tick);
        case Activity::Gather:  return startGathering(bot, PChar, tick);
        case Activity::Fish:
            if (!startFishing(bot, PChar, tick) || !bot.fishing)
            {
                return false;
            }
            bot.tripReason.clear();
            bot.activitySpot = Place{ bot.fishing->zone, bot.fishing->spot };
            beginActivity(bot, PChar, Activity::Fish, "fishing", tick + kActivityFor);
            return true;
        case Activity::Craft:
            if (!startCrafting(bot, PChar, tick) || !bot.crafting)
            {
                return false;
            }
            bot.tripReason.clear();
            bot.activitySpot = Place{ bot.crafting->zone, bot.crafting->placed ? bot.crafting->spot : bot.crafting->anchor };
            beginActivity(bot, PChar, Activity::Craft, "crafting", tick + kActivityFor);
            return true;
        case Activity::Seeking: return startSeeking(bot, PChar, tick);
        // A town-life sit shares bot.bazaar. It closes first, or this roll does not start the trip.
        case Activity::Bazaar:  return townBazaarYield(bot, packets, PChar) && startBazaar(bot, PChar, tick);
        case Activity::Auction: return startAuction(bot, PChar, tick);
        case Activity::None:    return false;
    }
    return false;
}

void runActivity(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>& botIds, const timer::time_point tick)
{
    switch (bot.activity)
    {
        case Activity::Solo:
            if (bot.blueSpell != 0)
            {
                runBlue(bot, packets, PChar, tick);
            }
            else
            {
                runSolo(bot, packets, PChar, tick);
            }
            return;
        case Activity::Farm:
            runFarm(bot, packets, PChar, tick);
            return;
        case Activity::Gather:
            runGather(bot, packets, PChar, tick);
            return;
        case Activity::Fish:
            if (!onFishingTrip(bot, packets, PChar, botIds, tick) && bot.activity == Activity::Fish)
            {
                stopActivity(bot, tick, bot.tripReason.empty() ? "done" : bot.tripReason.c_str());
            }
            return;
        case Activity::Craft:
            if (!onCraftingTrip(bot, packets, PChar, botIds, tick) && bot.activity == Activity::Craft)
            {
                stopActivity(bot, tick, bot.tripReason.empty() ? "done" : bot.tripReason.c_str());
            }
            return;
        case Activity::Seeking:
            runSeeking(bot, packets, PChar, tick);
            return;
        case Activity::Bazaar:
            if (!onBazaarSit(bot, packets, PChar, tick) && bot.activity == Activity::Bazaar)
            {
                stopActivity(bot, tick, bot.tripReason.empty() ? "done" : bot.tripReason.c_str());
            }
            return;
        case Activity::Auction:
            if (!onAuctionTrip(bot, packets, PChar, tick) && bot.activity == Activity::Auction)
            {
                stopActivity(bot, tick, bot.tripReason.empty() ? "done" : bot.tripReason.c_str());
            }
            return;
        case Activity::None:
            break;
    }

    if (bot.nextActivity == timer::time_point{})
    {
        // A hash of 0 used to roll on the login tick, on top of the character load.
        // A few seconds, staggered by charId, puts that roll on a later tick. A zone-fill
        // pass, an arrival, and a citizen login can share one tick, so the wait uses ten slots.
        const auto byId  = std::chrono::seconds(2 + static_cast<int>(bot.charId % 10));
        bot.nextActivity = tick + byId;
    }
    if (tick < bot.nextActivity)
    {
        wander(bot, packets, PChar, tick);
        return;
    }

    bot.nextActivity = tick + kActivityGap;
    // A missing blue spell is the next trip. After it times out, blueRest lets the roll run.
    if (startBlue(bot, PChar, tick))
    {
        return;
    }
    auto weights     = adjustedWeights(bot, PChar);
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const auto which = rollActivity(weights);
        if (which == Activity::None)
        {
            break;
        }
        if (startChosen(bot, packets, PChar, which, tick))
        {
            return;
        }
        if (bot.shop)
        {
            return;
        }
        clearWeight(weights, which);
    }
    wander(bot, packets, PChar, tick);
}

// The loaded leader, or the name stored for the party when that character is on another map.
auto partyLeaderName(CParty* PParty) -> std::string
{
    if (PParty == nullptr)
    {
        return {};
    }
    if (const auto* PLead = PParty->GetLeader())
    {
        if (!PLead->getName().empty())
        {
            return PLead->getName();
        }
    }
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT chars.charname FROM accounts_parties "
                                "JOIN chars ON chars.charid = accounts_parties.charid "
                                "WHERE accounts_parties.partyid = ? AND (accounts_parties.partyflag & ?) != 0 LIMIT 1",
                                PParty->GetPartyID(), PARTY_LEADER);
    }());
    if (rset && rset->rowsCount() && rset->next())
    {
        return rset->get<std::string>("charname");
    }
    return {};
}

// One bit per classic Dynamis zone, set when a real alliance member is standing in it.
// Defined with the gate table. The bits are kDynaGates[].bit.
auto dynamisBit(const xi::ZoneId zone) -> uint16;

// One walk of this bot's alliance. Empty when ALLIANCE is off, or this party is not in one.
// In an allowed event zone, the same walk records the mob a real member is already fighting.
struct AllianceLook
{
    bool           player{};
    int            bots{};
    std::string    name;
    CCharEntity*   mainLeader{};
    CBattleEntity* eventMob{};
    std::string    eventWith;
    uint16         dynamisReal{}; // classic Dynamis zones a real member is standing in
    std::string    dynamisWith;   // a real member inside one of those zones
};

uint32            gLookId{};
timer::time_point gLookTick{};
AllianceLook      gLook{};

// The last real player seen in an alliance, so the "continues without" line is logged once.
struct AllianceStay
{
    std::string player;
    bool        told{};
    bool        leaderTold{};
};

std::map<uint32, AllianceStay> allianceStays;

// One answer per alliance id per zone for this think. Every bot in that party used to walk the member list.
// The id, not the CAlliance*: a dissolved alliance is freed, and a new one can reuse that address this tick.
struct AllianceMemo
{
    uint32       allianceId{};
    uint16       zone{};
    AllianceLook look{};
};

timer::time_point         gMemoTick{};
std::vector<AllianceMemo> gMemos;

// A join, leave, kick, or breakup changes who the walk would see. Drop the memo and this bot's copy.
void forgetAllianceLook()
{
    gMemos.clear();
    gLookId   = 0;
    gLookTick = {};
    gLook     = {};
}

auto lookAlliance(CCharEntity* PChar) -> AllianceLook
{
    if (PChar != nullptr && gEventTick != timer::time_point{} && gLookId == PChar->id && gLookTick == gEventTick)
    {
        return gLook;
    }

    AllianceLook seen;
    if (!allianceOn() || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->m_PAlliance == nullptr)
    {
        return seen;
    }
    auto*      PAlliance  = PChar->PParty->m_PAlliance;
    const auto zoneId     = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->getZone()) : static_cast<uint16>(0);
    const auto allianceId = PAlliance->m_AllianceID;
    if (gEventTick != timer::time_point{})
    {
        if (gMemoTick != gEventTick)
        {
            gMemos.clear();
            gMemoTick = gEventTick;
        }
        for (const auto& memo : gMemos)
        {
            if (memo.allianceId == allianceId && memo.zone == zoneId)
            {
                gLookId   = PChar->id;
                gLookTick = gEventTick;
                gLook     = memo.look;
                return memo.look;
            }
        }
    }
    auto* PMain = PAlliance->getMainParty();
    // One zone classification per think. The fight is whoever this walk already sees, not a zone scan.
    const bool watchFight = PChar->loc.zone != nullptr && eventZoneOn(PChar->getZone());
    struct EventHit
    {
        CBattleEntity* mob{};
        std::string    who;
        bool           lead{};
    };
    std::vector<uint32>   ids;
    std::vector<EventHit> hits;
    for (auto* PParty : PAlliance->partyList)
    {
        if (PParty == nullptr)
        {
            continue;
        }
        if (PParty == PMain)
        {
            seen.mainLeader = dynamic_cast<CCharEntity*>(PParty->GetLeader());
        }
        for (const auto* PMember : PParty->members)
        {
            if (PMember->objtype != TYPE_PC)
            {
                continue;
            }
            if (watchFight)
            {
                ids.push_back(PMember->id);
            }
            if (isPoolChar(PMember->id))
            {
                ++seen.bots;
            }
            else
            {
                if (!seen.player)
                {
                    seen.player = true;
                    seen.name   = PMember->getName();
                }
                if (const auto bit = dynamisBit(PMember->getZone()); bit != 0)
                {
                    seen.dynamisReal |= bit;
                    const bool lead = seen.mainLeader != nullptr && PMember->id == seen.mainLeader->id;
                    if (seen.dynamisWith.empty() || lead)
                    {
                        seen.dynamisWith = PMember->getName();
                    }
                }
            }
            if (!watchFight || isPoolChar(PMember->id) || PMember->PAI == nullptr || !PMember->PAI->IsEngaged() || PMember->isDead() ||
                PMember->getZone() != PChar->getZone())
            {
                continue;
            }
            auto* PMob = PMember->GetBattleTarget();
            if (PMob == nullptr || PMob->objtype != TYPE_MOB || PMob->isDead() || PMob->getZone() != PChar->getZone())
            {
                continue;
            }
            const bool lead = seen.mainLeader != nullptr && PMember->id == seen.mainLeader->id;
            hits.push_back(EventHit{ PMob, std::string(PMember->getName()), lead });
        }
    }
    if (watchFight && seen.player)
    {
        const auto inAlliance = [&](const uint32 id)
        {
            for (const auto member : ids)
            {
                if (member == id)
                {
                    return true;
                }
            }
            return false;
        };
        // The real member is already engaged (that is why this mob is in hits). Join once the claim sits inside
        // the alliance, or the mob is already targeting a real member. An unclaimed mob the player has only
        // selected is left alone, so a bot does not take the claim. A claim outside the alliance is left alone.
        // A claim that the server then moves onto a bot in this alliance stays, while that player is still engaged.
        const auto started = [&](const CBattleEntity* PMob)
        {
            if (PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo != 0)
            {
                return inAlliance(PMob->m_OwnerID.UniqueNo);
            }
            const auto* on = PMob->GetBattleTarget();
            return on != nullptr && !isPoolChar(on->id) && inAlliance(on->id);
        };
        for (const auto& hit : hits)
        {
            if (!started(hit.mob))
            {
                continue;
            }
            if (seen.eventMob == nullptr || hit.lead)
            {
                seen.eventMob  = hit.mob;
                seen.eventWith = hit.who;
                if (hit.lead)
                {
                    break;
                }
            }
        }
    }
    if (gEventTick != timer::time_point{})
    {
        gLookId   = PChar->id;
        gLookTick = gEventTick;
        gLook     = seen;
        gMemos.push_back(AllianceMemo{ allianceId, zoneId, seen });
    }
    return seen;
}

// True when this think must not zone into Sky, Sea, or Dynamis. Staying put is the hold: no new path.
// Dynamis is never a travel destination while a real ally is in the alliance. The Trail Markings are the entry.
auto refuseEvent(Bot& bot, CCharEntity* PChar, const xi::ZoneId dest) -> bool
{
    if (PChar == nullptr || PChar->getZone() == dest || !eventZone(dest))
    {
        bot.eventWaitZone = 0;
        return false;
    }
    // KEY_BOTS: a normal pool bot does not follow into Sky, Sea, or Dynamis while that switch is on.
    // A switch that is off still takes the wait-outside path below.
    if (keyBotsOn() && !endgameBot(bot) && eventZoneOn(dest))
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return true;
    }
    // Homepointed out of an allowed event zone. Follow again only once the leader is in this zone, including a later entry together.
    // The hold blocks a destination whose own switch is on. A switch that is off still waits outside that family below.
    if (bot.eventHold && eventZoneOn(dest))
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return true;
    }
    if (!allianceOn())
    {
        return false;
    }
    const auto look = lookAlliance(PChar);
    // travel() is not how anyone enters Dynamis. With the switch on, approachDynamis walks to the markings instead.
    if (dynamisZone(dest) && look.player)
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        if (!dynamisOn())
        {
            const auto id = static_cast<uint16>(dest);
            if (bot.eventWaitZone != id)
            {
                bot.eventWaitZone = id;
                ShowInfoFmt("bots: {} waits outside {} (DYNAMIS off)", bot.name, campZoneText(PChar, dest));
                ++gDynaWaits;
            }
        }
        return true;
    }
    // The duty switch is on. The cohort still needs six members at 75, and this member has to be one of them.
    // A pool bot (no cohort) is unchanged. ENDGAME_WAKE off does not enter here.
    if (endgameWakeOn() && eventZoneOn(dest))
    {
        const char* duty = "dynamis";
        if (skyZone(dest))
        {
            duty = "sky";
        }
        else if (seaZone(dest))
        {
            duty = "sea";
        }
        const auto cohort = botCohort(bot);
        if (cohort != 0 && (!endgameDutyReady(cohort, duty, kEndgameLevel) || PChar->GetMLevel() < kEndgameLevel))
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return true;
        }
    }
    // A bot-only run enters Sky, Sea, or Dynamis only during that group's slot.
    // A real player in the alliance is still followed on any night.
    if (eventScheduleOn() && !look.player && eventZoneOn(dest))
    {
        const char* duty = "dynamis";
        if (skyZone(dest))
        {
            duty = "sky";
        }
        else if (seaZone(dest))
        {
            duty = "sea";
        }
        const auto cohort = botCohort(bot);
        // Already inside that event (Ru'Aun to the Shrine, a death and back): the alliance finishes.
        const auto here   = PChar->loc.zone != nullptr ? PChar->getZone() : xi::ZoneId{};
        const bool inside = PChar->loc.zone != nullptr && ((skyZone(dest) && skyZone(here)) || (seaZone(dest) && seaZone(here)) || (dynamisZone(dest) && dynamisZone(here)));
        if (cohort != 0 && !inside && (!eventRunning(cohort, duty) || !eventAttends(bot.charId, cohort)))
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return true;
        }
    }
    if (!look.player || eventZoneOn(dest))
    {
        bot.eventWaitZone = 0;
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    const auto id = static_cast<uint16>(dest);
    if (bot.eventWaitZone != id)
    {
        bot.eventWaitZone = id;
        if (seaZone(dest))
        {
            ShowInfoFmt("bots: {} waits outside {} (SEA off)", bot.name, campZoneText(PChar, dest));
        }
        else
        {
            ShowInfoFmt("bots: {} waits outside {} (SKY off)", bot.name, campZoneText(PChar, dest));
        }
        countEvent(dest, gSkyWaits, gSeaWaits, gDynaWaits);
    }
    return true;
}

void noteEventFollow(Bot& bot, CCharEntity* PChar, CCharEntity* PLeader)
{
    if (PLeader == nullptr)
    {
        return;
    }
    const auto dest = PLeader->getZone();
    // Dynamis is not a follow-in. The enter log is written once the bot is inside with the status.
    if (!eventZoneOn(dest) || dynamisZone(dest) || !lookAlliance(PChar).player)
    {
        return;
    }
    const auto id = static_cast<uint16>(dest);
    if (bot.eventFollowZone == id)
    {
        return;
    }
    bot.eventFollowZone = id;
    ShowInfoFmt("bots: {} follows {} into {}", bot.name, PLeader->getName(), campZoneText(PChar, dest));
    countEvent(dest, gSkyFollows, gSeaFollows, gDynaEnters);
}

// Talk to a pincerstone only when the follow target is standing on that stone. Anything else is not sent.
auto blockPincerstone(Bot& bot, const CBaseEntity* PTarget) -> bool
{
    if (!skyOn() || PTarget == nullptr || PTarget->objtype != TYPE_NPC)
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->getZone() != xi::ZoneId::RuaunGardens || lowerCase(PTarget->getName()) != "pincerstone")
    {
        return false;
    }
    const auto look = lookAlliance(PChar);
    if (!look.player)
    {
        return false;
    }
    CCharEntity* guide = nullptr;
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && look.mainLeader != nullptr && look.mainLeader != PChar)
    {
        guide = look.mainLeader;
    }
    else
    {
        guide = leaderOf(PChar);
    }
    if (guide != nullptr && guide->loc.zone != nullptr && guide->getZone() == PChar->getZone() && distance(guide->loc.p, PTarget->loc.p) <= kPincerNear)
    {
        return false;
    }
    return true;
}

// A Sea click that stays the player's: the Limbus vortex, the way back out of Al'Taieu, and the Ru'Hmet Dawn and Brand doors.
auto blockSeaClick(Bot& bot, const CBaseEntity* PTarget) -> bool
{
    if (!seaOn() || PTarget == nullptr || PTarget->objtype != TYPE_NPC)
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || !seaZone(PChar->getZone()))
    {
        return false;
    }
    const auto named = [](const std::string& text)
    {
        const auto key = lowerCase(text);
        return key == "swirling_vortex" || key == "swirling vortex" || key == "auroral_updraft" || key == "auroral updraft" ||
               key == "dimensional_portal" || key == "dimensional portal";
    };
    if (named(PTarget->getName()) || named(PTarget->packetName))
    {
        return true;
    }
    // Dawn is trigger area 1 and Brand is trigger area 2. The door entities that sit on those cuboids are not clicked.
    if (PChar->getZone() != xi::ZoneId::TheGardenOfRuhmet)
    {
        return false;
    }
    const auto key = lowerCase(PTarget->getName());
    if (key == "_iz1" || key == "warp_1f")
    {
        return true;
    }
    const float x     = PTarget->loc.p.x;
    const float z     = PTarget->loc.p.z;
    const bool  dawn  = x >= -421.0f && x <= -417.0f && z >= 377.0f && z <= 381.0f;
    const bool  brand = x >= -422.0f && x <= -418.0f && z >= -422.0f && z <= -418.0f;
    return dawn || brand;
}

auto eventClaims(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || !eventZoneOn(PChar->getZone()))
    {
        return false;
    }
    return lookAlliance(PChar).player;
}

// What the Trail Markings menu also requires, besides the Prismatic Hourglass (dynamis.lua entryNpcOnTrigger).
enum class DynaReq : uint8
{
    None,
    Beaucedine,
    Xarcabard,
    Cop,
    Tavnazia,
};

struct DynaGate
{
    xi::ZoneId inside;
    xi::ZoneId entry;
    uint32     npc;
    position_t at;
    uint16     menu;  // csMenu. option 0 enters (entryNpcOnEventFinish)
    uint16     first; // csFirst. finishing it also enters
    DynaReq    req;
    bool       vial; // a city shrouded-sand cutscene can play instead of the menu
    uint16     bit;
};

// Positions and ids are the Trail Markings / Hieroglyphics rows in each entry zone's npcs.yaml.
// Dreamland zones name that NPC Hieroglyphics. It calls the same entry function.
const DynaGate kDynaGates[] = {
    { xi::ZoneId::DynamisSanDoria, xi::ZoneId::SouthernSanDoria, 17719536, { 137.208f, -2.121f, 122.202f, 0, 137 }, 961, 692, DynaReq::None, true, 1u << 0 },
    { xi::ZoneId::DynamisBastok, xi::ZoneId::BastokMines, 17735798, { 98.655f, 0.996f, -66.299f, 0, 254 }, 597, 209, DynaReq::None, true, 1u << 1 },
    { xi::ZoneId::DynamisWindurst, xi::ZoneId::WindurstWalls, 17756306, { -217.534f, -0.363f, -92.010f, 0, 68 }, 513, 459, DynaReq::None, true, 1u << 2 },
    { xi::ZoneId::DynamisJeuno, xi::ZoneId::RuludeGardens, 17772629, { 34.945f, 9.000f, -49.667f, 0, 111 }, 10176, 10020, DynaReq::None, true, 1u << 3 },
    { xi::ZoneId::DynamisBeaucedine, xi::ZoneId::BeaucedineGlacier, 17232242, { -279.424f, -40.059f, -415.980f, 0, 57 }, 229, 128, DynaReq::Beaucedine, false, 1u << 4 },
    { xi::ZoneId::DynamisXarcabard, xi::ZoneId::Xarcabard, 17236333, { 572.933f, -2.023f, -273.348f, 0, 179 }, 205, 26, DynaReq::Xarcabard, false, 1u << 5 },
    { xi::ZoneId::DynamisValkurm, xi::ZoneId::ValkurmDunes, 17199743, { 115.965f, -10.015f, 133.359f, 0, 181 }, 58, 33, DynaReq::Cop, false, 1u << 6 },
    { xi::ZoneId::DynamisBuburimu, xi::ZoneId::BuburimuPeninsula, 17261191, { 164.238f, 0.464f, -175.149f, 0, 215 }, 64, 40, DynaReq::Cop, false, 1u << 7 },
    { xi::ZoneId::DynamisQufim, xi::ZoneId::QufimIsland, 17293763, { 14.622f, -20.532f, 163.894f, 0, 170 }, 48, 22, DynaReq::Cop, false, 1u << 8 },
    { xi::ZoneId::DynamisTavnazia, xi::ZoneId::TavnazianSafehold, 16883868, { 3.674f, -7.278f, -27.856f, 0, 0 }, 624, 614, DynaReq::Tavnazia, false, 1u << 9 },
};

constexpr float  kDynaNear = 4.0f;   // standing at the markings; the client accepts a talk from here
constexpr uint32 kDynaTalk = 0xD2000;

auto dynaByInside(const xi::ZoneId zone) -> const DynaGate*
{
    for (const auto& gate : kDynaGates)
    {
        if (gate.inside == zone)
        {
            return &gate;
        }
    }
    return nullptr;
}

auto dynamisBit(const xi::ZoneId zone) -> uint16
{
    const auto* gate = dynaByInside(zone);
    return gate != nullptr ? gate->bit : 0;
}

auto dynaByEntry(const xi::ZoneId zone) -> const DynaGate*
{
    for (const auto& gate : kDynaGates)
    {
        if (gate.entry == zone)
        {
            return &gate;
        }
    }
    return nullptr;
}

// The menu opens only when dynamis.lua's checks pass. Talking otherwise prints a message and does not enter.
// The shrouded-sand cutscene is not finished here: that finish grants a key item, and this job does not.
auto dynaMenu(const CCharEntity* PChar, const DynaGate& gate) -> bool
{
    const auto floor = settings::get<uint32>("main.DYNA_LEVEL_MIN");
    if (floor != 0 && PChar->GetMLevel() < floor)
    {
        return false;
    }
    const auto hours = settings::get<uint32>("main.BETWEEN_2DYNA_WAIT_TIME");
    const auto stamp = static_cast<int64>(PChar->getCharVar("dynaWaitxDay"));
    const auto now   = static_cast<int64>(earth_time::timestamp());
    if (stamp + static_cast<int64>(hours) * 60 * 60 >= now)
    {
        return false;
    }
    if (gate.vial && (PChar->getCharVar("Dynamis_Status") & 1) != 0 && !charutils::hasKeyItem(PChar, xi::KeyItem::VialOfShroudedSand))
    {
        // That cutscene grants the vial. Only a bot already on the hourglass errand finishes it.
        if (!hourglassWantsVial(PChar))
        {
            return false;
        }
    }
    const auto ki = [&](const xi::KeyItem id) { return charutils::hasKeyItem(PChar, id); };
    switch (gate.req)
    {
        case DynaReq::Beaucedine:
            return ki(xi::KeyItem::HydraCorpsCommandScepter) && ki(xi::KeyItem::HydraCorpsEyeglass) && ki(xi::KeyItem::HydraCorpsLantern) &&
                   ki(xi::KeyItem::HydraCorpsTacticalMap);
        case DynaReq::Xarcabard:
            return ki(xi::KeyItem::HydraCorpsInsignia);
        case DynaReq::Cop:
            // hasCompletedMission(CoP, DARKNESS_NAMED): current > 358 (missions.lua, lua_base_entity.cpp).
            return settings::get<uint32>("main.FREE_COP_DYNAMIS") == 1 ||
                   PChar->m_missionLog[static_cast<uint8_t>(MissionLog::CoP)].current > 358;
        case DynaReq::Tavnazia:
            return ki(xi::KeyItem::DynamisBuburimuSliver) && ki(xi::KeyItem::DynamisQufimSliver) && ki(xi::KeyItem::DynamisValkurmSliver);
        case DynaReq::None:
            return true;
    }
    return false;
}

// The follow target is already inside. Walk to that zone's markings and talk. Never travel into the zone.
// A bot does not enter before a real member is inside, except the key-alliance leader when no real player is
// present (KEY_ALLIANCE). Each character still enters on their own hourglass.
void approachDynamis(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PLeader, const timer::time_point tick)
{
    if (keyBotsOn() && !endgameBot(bot))
    {
        return;
    }
    // Six of this cohort at 75, and this member one of them. Otherwise no Trail Markings walk.
    if (endgameWakeOn())
    {
        const auto cohort = botCohort(bot);
        if (cohort != 0 && (PChar == nullptr || !endgameDutyReady(cohort, "dynamis", kEndgameLevel) || PChar->GetMLevel() < kEndgameLevel))
        {
            if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return;
        }
    }
    const DynaGate* gate = nullptr;
    if (PLeader != nullptr && PLeader->loc.zone != nullptr && dynamisZone(PLeader->getZone()))
    {
        gate = dynaByInside(PLeader->getZone());
    }
    else if (PLeader == PChar && keyAllianceOn() && PChar != nullptr && PChar->loc.zone != nullptr)
    {
        gate = dynaByEntry(PChar->getZone());
    }
    if (gate == nullptr || PChar == nullptr || PChar->isDead() || PChar->isInEvent())
    {
        return;
    }
    const auto clear = [&]()
    {
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
    };
    if (bot.eventHold)
    {
        clear();
        return;
    }
    const auto look       = lookAlliance(PChar);
    const bool realInside = look.player && (look.dynamisReal & gate->bit) != 0;
    // No real player: the alliance leader may open the markings, and everyone else only once that leader is inside.
    const bool keyRun = keyAllianceOn() && !look.player && PLeader != nullptr &&
                        (PLeader == PChar || (PLeader->loc.zone != nullptr && dynamisZone(PLeader->getZone())));
    if (!realInside && !keyRun)
    {
        clear();
        return;
    }
    // The markings walk is the group's own Dynamis. Following a real player who is already inside stays open.
    if (eventScheduleOn() && keyRun && !realInside)
    {
        const auto cohort = botCohort(bot);
        if (!eventRunning(cohort, "dynamis") || !eventAttends(bot.charId, cohort))
        {
            clear();
            return;
        }
    }
    if (!charutils::hasKeyItem(PChar, xi::KeyItem::PrismaticHourglass))
    {
        clear();
        const auto id = static_cast<uint16>(gate->inside);
        if (bot.dynamisNoGlass != id)
        {
            bot.dynamisNoGlass = id;
            ShowInfoFmt("bots: {} waits outside Dynamis (no hourglass)", bot.name);
            ++gDynaWaits;
        }
        return;
    }
    bot.dynamisNoGlass = 0;
    if (PChar->getZone() != gate->entry)
    {
        if (moveFreeOn())
        {
            // A failed hop waits a minute. Planning again every tick would spend the plan budget.
            static std::map<uint32, timer::time_point> again;
            if (const auto it = again.find(PChar->id); it != again.end() && tick < it->second)
            {
                return;
            }
            const auto step = routeFree(PChar, gate->entry, gate->at, "dynamis", tick, &bot, &packets);
            if (step == RouteMove::Failed)
            {
                auto waitUntil = tick + std::chrono::seconds(60);
                if (const auto until = routeHopUntil(PChar->id, PChar->getZone(), gate->entry); until != timer::time_point{} && until > waitUntil)
                {
                    waitUntil = until;
                }
                again[PChar->id] = waitUntil;
                clear();
                return;
            }
            if (step != RouteMove::Arrived)
            {
                return;
            }
            again.erase(PChar->id);
        }
        else
        {
            travel(PChar, gate->entry, gate->at, "dynamis");
            return;
        }
    }
    if (distance(PChar->loc.p, gate->at) > kDynaNear)
    {
        walkTo(PChar, gate->at, kDynaNear, tick, "dynamis", &bot, &packets);
        return;
    }
    if (!dynaMenu(PChar, *gate))
    {
        clear();
        return;
    }
    auto* PNpc = dynamic_cast<CNpcEntity*>(zoneutils::GetEntity(gate->npc, TYPE_NPC));
    if (PNpc == nullptr || PNpc->loc.zone == nullptr || PNpc->getZone() != PChar->getZone())
    {
        return;
    }
    clear();
    if (!throttle(bot, kDynaTalk, PNpc->id, std::chrono::seconds(5), tick))
    {
        return;
    }
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Talk, PNpc);
}

// Follow, unless the guide is in classic Dynamis: that zone is the markings, not a travel.
void followOrDynamis(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* PGuide, const timer::time_point tick)
{
    if (PGuide == nullptr)
    {
        return;
    }
    if (keyBotsOn() && !endgameBot(bot) && PGuide->loc.zone != nullptr && eventZoneOn(PGuide->getZone()) && PGuide->getZone() != PChar->getZone())
    {
        return;
    }
    if (dynamisOn() && PGuide->loc.zone != nullptr && dynamisZone(PGuide->getZone()) && PGuide->getZone() != PChar->getZone())
    {
        approachDynamis(bot, packets, PChar, PGuide, tick);
        return;
    }
    follow(PChar, PGuide, tick, &packets);
}

// The client's Release: talk to the trust (0x01A Talk). The server removes it about two seconds later.
// Talk is refused while a line is out, a synth is running, or a bazaar menu is open, so those close first.
void releaseOwnTrusts(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PTrusts.empty())
    {
        return;
    }
    if (PChar->isFishing())
    {
        releaseRod(bot, packets, PChar);
        return;
    }
    if (PChar->isCrafting())
    {
        stopCrafting(bot, tick, "alliance");
        return;
    }
    if (PChar->hasBazaar() || PChar->isSettingBazaarPrices)
    {
        if (interactionsOn())
        {
            bazaarShut(bot, packets, PChar);
        }
        else
        {
            bazaarCloseMenu(bot, packets, PChar);
        }
        return;
    }
    for (auto* PTrust : PChar->PTrusts)
    {
        if (PTrust != nullptr && !PTrust->released())
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Talk, PTrust);
        }
    }
}

// True once this party can accept an alliance. Bots release their own trusts first.
// A trust a real player summoned cannot be released on this path, so the invite is declined.
auto allianceTrustsClear(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (PChar->PParty == nullptr || !PChar->PParty->HasTrusts())
    {
        bot.allianceTrustsAt = {};
        return true;
    }
    releaseOwnTrusts(bot, packets, PChar, tick);

    bool botStill = false;
    bool other    = false;
    for (auto* PMember : PChar->PParty->members)
    {
        auto* POwner = dynamic_cast<CCharEntity*>(PMember);
        if (POwner == nullptr || POwner->PTrusts.empty())
        {
            continue;
        }
        if (isPoolChar(POwner->id))
        {
            botStill = true;
        }
        else
        {
            other = true;
        }
    }

    const auto decline = [&](const char* why)
    {
        if (auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo); PFrom != nullptr)
        {
            ShowInfoFmt("bots: {} declines alliance with {}: {}", bot.name, PFrom->getName(), why);
        }
        else
        {
            ShowInfoFmt("bots: {} declines an alliance invite: {}", bot.name, why);
        }
        declineInvite(bot, packets);
        bot.allianceTrustsAt = {};
    };
    if (other && !botStill)
    {
        decline("a party member's trust cannot be released");
        return false;
    }
    if (botStill || other)
    {
        if (bot.allianceTrustsAt == timer::time_point{})
        {
            bot.allianceTrustsAt = tick;
        }
        else if (tick - bot.allianceTrustsAt > std::chrono::seconds(6))
        {
            decline(other ? "a party member's trust cannot be released" : "trusts did not release");
        }
        return false;
    }
    bot.allianceTrustsAt = {};
    return true;
}

void kickFromParty(Bot& bot, PacketSystem& packets, const CCharEntity* PVictim)
{
    if (PVictim == nullptr)
    {
        return;
    }
    auto  packet   = makePacket<GP_CLI_COMMAND_GROUP_STRIKE>();
    auto* kick     = packet->as<GP_CLI_COMMAND_GROUP_STRIKE>();
    kick->UniqueNo = 0;
    kick->ActIndex = 0;
    kick->Kind     = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_STRIKE_KIND::Party);
    std::memset(kick->sName, 0, sizeof(kick->sName));
    const auto& name = PVictim->getName();
    std::memcpy(kick->sName, name.data(), std::min(name.size(), sizeof(kick->sName)));
    send(bot, packets, *packet);
    partylocal::forgetOrigin(bot.charId, PVictim->id); // S415 R17: the kicked member's invite origin ends
}

// Lowest level bot who is not the leader. On a tie, the one furthest down the member list, who joined last.
// The lowest level pool bot that is not the leader; the newest seat breaks a tie. The make-room lines say "lowest level".
auto spareBot(CCharEntity* PChar) -> CCharEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    CCharEntity* PSpare = nullptr;
    int          level  = 0;
    std::size_t  at     = 0;
    std::size_t  bestAt = 0;
    for (auto* PMember : PChar->PParty->members)
    {
        const auto index = at++;
        if (PMember == nullptr || PMember == PChar->PParty->GetLeader() || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        auto*     PBot = static_cast<CCharEntity*>(PMember);
        const int lv   = static_cast<int>(PBot->GetMLevel());
        if (PSpare == nullptr || lv < level || (lv == level && index >= bestAt))
        {
            PSpare = PBot;
            level  = lv;
            bestAt = index;
        }
    }
    return PSpare;
}

// The reserve lasts until this bot is no longer going after that mob. Dying, zoning, logging out,
// or fighting something else used to leave it blocked for the rest of the 45 seconds.
void dropCrowdHold(const uint32 charId)
{
    auto& holds = crowdHolds();
    std::erase_if(holds, [&](const auto& item) { return item.second.by == charId; });
}

void syncCrowdHold(const Bot& bot, const CCharEntity* PChar)
{
    auto& holds = crowdHolds();
    if (holds.empty())
    {
        return;
    }
    const bool           gone = PChar == nullptr || PChar->isDead() || PChar->loc.zone == nullptr || charZoning(PChar);
    const CBattleEntity* fighting = nullptr;
    if (!gone && PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        fighting = PChar->GetBattleTarget();
    }
    std::erase_if(holds, [&](const auto& item)
                  {
                      if (item.second.by != bot.charId)
                      {
                          return false;
                      }
                      if (gone || item.first != bot.focusTarget)
                      {
                          return true;
                      }
                      return fighting != nullptr && fighting->id != item.first;
                  });
}

} // namespace

// S415 R16 PARTY_LOCAL_FIRST: once a minute (bot_module.cpp), across all leaders: apart rows older than two hours
// (a leader still checking would have dropped the member at kApartKick), and the header's drop holds and invite
// origins. S415 R18: with the switch on, also the apart rows of a member that is loaded, settled (not zoning, not in
// the zone-in gap) and in no party: it left. A leader that no longer leads keeps its rows for the new leader to carry.
void prunePartyLocal(const timer::time_point tick)
{
    std::erase_if(apartSince, [&](const auto& row) { return tick - row.second > std::chrono::hours(2); });
    if (partyLocalFirstOn())
    {
        std::erase_if(apartSince,
                      [&](const auto& row)
                      {
                          const auto* PWho = zoneutils::GetChar(row.first.second);
                          return PWho != nullptr && PWho->PParty == nullptr && !charZoning(PWho) && !partyGapOpen(PWho->id) && !partyRowRecent(PWho->id);
                      });
    }
    std::erase_if(apartZone, [&](const auto& row) { return !apartSince.contains(row.first); });
    partylocal::pruneLocalTables(partyLocalMs(tick));
}

auto preySkipped(const uint32 charId, const uint32 mobId, const timer::time_point tick) -> bool
{
    const auto it = gPreySkip.find(charId);
    if (it == gPreySkip.end())
    {
        return false;
    }
    auto& rows = it->second;
    std::erase_if(rows, [&](const auto& row) { return row.until <= tick; });
    if (rows.empty())
    {
        gPreySkip.erase(it);
        return false;
    }
    return std::ranges::any_of(rows, [&](const auto& row) { return row.mob == mobId; });
}

void rememberPreySkip(const uint32 charId, const uint32 mobId, const std::string& name, const timer::time_point tick)
{
    auto& rows = gPreySkip[charId];
    std::erase_if(rows, [&](const auto& row) { return row.until <= tick || row.mob == mobId; });
    if (rows.size() >= 8)
    {
        rows.erase(rows.begin());
    }
    rows.push_back(PreySkip{ mobId, name, tick + kPreySkipFor });
}

// A solo hunt that is not closing on its mob. A cliff or a river bank gives up sooner. A mob that
// is already hitting this bot stays. The caller drops the focus so the next look picks another.
auto dropStuckPrey(Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PTarget == nullptr)
    {
        return false;
    }
    // Not stuck: the mob is on this bot or its pet, the bot already claimed it, or it is kneeling for MP mid-fight.
    const auto* PMobTarget = PTarget->GetBattleTarget();
    const bool  onUs       = PMobTarget == PChar || (PChar->PPet != nullptr && PMobTarget == PChar->PPet);
    const auto* PMob       = dynamic_cast<CMobEntity*>(PTarget);
    const bool  ours       = PMob != nullptr && PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo == PChar->id;
    const bool  resting    = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    if (PChar->PParty != nullptr || bot.orderedFocus != 0 || bot.helpMob != 0 || bot.focusTarget != PTarget->id || onUs || ours || resting)
    {
        gPreyApproach.erase(PChar->id);
        return false;
    }
    const auto  job          = PChar->GetMJob();
    const bool  lowMageMelee = lowLevelMage(PChar);
    const bool  casterStand  = !lowMageMelee && ((isCaster(job) && !knowsNoSpells(PChar) && job != xi::Job::GEO && job != xi::Job::WHM) || isRanged(PChar));
    // keepRange treats range+3 as already in band. Inside that band the bot is fighting, not stuck.
    const float stand        = isRanged(PChar) ? kArcherDistance : kCasterDistance;
    const float reach        = casterStand ? stand + 3.0f : std::max(4.0f, PChar->GetMeleeRange(PTarget));
    const float gap          = distance(PChar->loc.p, PTarget->loc.p);
    if (gap <= reach)
    {
        gPreyApproach.erase(PChar->id);
        return false;
    }
    auto& row = gPreyApproach[PChar->id];
    if (row.mob != PTarget->id)
    {
        const auto name = prettyName(PTarget->getName());
        row             = PreyApproach{};
        row.mob         = PTarget->id;
        row.name        = name;
        row.since       = tick;
        row.dist        = gap;
        row.foot        = PChar->loc.p;
        return false;
    }
    const bool cliff  = std::fabs(PChar->loc.p.y - PTarget->loc.p.y) >= kPreyFloor;
    const bool closer = row.dist - gap >= 2.0f;
    const float moved = distance(PChar->loc.p, row.foot, true);
    const bool walkOn = !cliff && moved >= 5.0f && (!row.hasPrev || distance(PChar->loc.p, row.prev, true) > distance(row.foot, row.prev, true));
    if (closer || walkOn)
    {
        row.dist    = std::min(row.dist, gap);
        row.prev    = row.foot;
        row.hasPrev = true;
        row.foot    = PChar->loc.p;
        row.since   = tick;
        return false;
    }
    if (tick - row.since < (cliff ? kPreyCliff : kPreyGiveUp))
    {
        return false;
    }
    const auto givenUp = prettyName(PTarget->getName());
    ShowInfoFmt("bots: {} gives up {} (no path)", bot.name, givenUp);
    rememberPreySkip(PChar->id, PTarget->id, givenUp, tick);
    gPreyApproach.erase(PChar->id);
    // Cleared before the later noteSoloFight(nullptr), so the give-up is the only line.
    bot.soloMob = 0;
    bot.soloMobName.clear();
    bot.soloMobLv = 0;
    bot.soloHp    = 0;
    bot.soloMp    = 0;
    bot.soloCasts = 0;
    bot.soloAdd   = 0;
    bot.soloAt    = {};
    bot.nextHunt  = tick;
    return true;
}

void forgetPreyApproach(const uint32 charId)
{
    gPreyApproach.erase(charId);
}

auto preyDebug(const uint32 charId) -> std::string
{
    if (const auto it = gPreyApproach.find(charId); it != gPreyApproach.end() && it->second.mob != 0)
    {
        const auto secs = it->second.since == timer::time_point{} ? 0 : std::chrono::duration_cast<std::chrono::seconds>(timer::now() - it->second.since).count();
        const auto name = it->second.name.empty() ? std::to_string(it->second.mob) : it->second.name;
        return fmt::format("closing on {} for {}s ({:.0f} yalms)", name, secs, it->second.dist);
    }
    const auto skipped = gPreySkip.find(charId);
    if (skipped == gPreySkip.end())
    {
        return "none";
    }
    const auto now = timer::now();
    std::erase_if(skipped->second, [&](const auto& row) { return row.until <= now; });
    if (skipped->second.empty())
    {
        gPreySkip.erase(skipped);
        return "none";
    }
    std::string names;
    for (const auto& row : skipped->second)
    {
        if (!names.empty())
        {
            names += ", ";
        }
        names += row.name.empty() ? std::to_string(row.mob) : row.name;
    }
    return fmt::format("gave up {}", names);
}

void forgetPreyState(const uint32 charId)
{
    gPreyApproach.erase(charId);
    gPreySkip.erase(charId);
}

// The party-id map lives with the stays. This is the name other files call.
// S415 R33: bots.h. CAMP_TABLE on and this party has an active TableStay.
auto tableStayActive(const CCharEntity* PChar) -> bool
{
    return stayActiveFor(PChar);
}

// S415 R35b: the tier this party's active table stay was picked for (stay.fit, the whole party: partyPreyFit), as an int
// (preywin::Tier), and (R35c) the stay's serial; nullopt: no active stay.
auto tableStayTier(const CCharEntity* PChar) -> std::optional<StayTier>
{
    if (!campTableOn() || PChar == nullptr || PChar->PParty == nullptr)
    {
        return std::nullopt;
    }
    const auto key = campKeyForParty(PChar->PParty->GetPartyID());
    if (key == 0)
    {
        return std::nullopt;
    }
    const auto stay = tableStays.find(key);
    if (stay == tableStays.end() || !stay->second.active)
    {
        return std::nullopt;
    }
    return StayTier{ static_cast<int>(stay->second.fit.tier), stay->second.serial };
}

auto campKeyForParty(const uint32 partyId) -> uint32
{
    if (partyId == 0)
    {
        return 0;
    }
    const auto it = partyCamp.find(partyId);
    return it == partyCamp.end() ? 0 : it->second;
}

auto realMemberName(const CParty* PParty) -> std::string
{
    const auto* PMember = namedRealMember(PParty);
    return PMember != nullptr ? PMember->getName() : std::string{};
}

auto partyHasRealPlayer(const CParty* PParty) -> bool
{
    if (PParty == nullptr)
    {
        return false;
    }
    if (namedRealMember(PParty) != nullptr)
    {
        return true;
    }
    if (PParty->m_PAlliance == nullptr)
    {
        return false;
    }
    for (const auto* POther : PParty->m_PAlliance->partyList)
    {
        if (namedRealMember(POther) != nullptr)
        {
            return true;
        }
    }
    return false;
}

// Once per party id and reason. A later tick of the same party does not log again.
std::map<uint32, std::set<std::string>> partyKeepsLogged;

void notePartyKeeps(CParty* PParty, const char* why)
{
    if (PParty == nullptr || why == nullptr || PParty->GetPartyID() == 0)
    {
        return;
    }
    auto& seen = partyKeepsLogged[PParty->GetPartyID()];
    if (!seen.emplace(why).second)
    {
        return;
    }
    auto leader = partyLeaderName(PParty);
    if (leader.empty())
    {
        leader = "a bot";
    }
    auto player = realMemberName(PParty);
    if (player.empty() && PParty->m_PAlliance != nullptr)
    {
        for (const auto* POther : PParty->m_PAlliance->partyList)
        {
            player = realMemberName(POther);
            if (!player.empty())
            {
                break;
            }
        }
    }
    if (player.empty())
    {
        player = "a player";
    }
    ShowInfoFmt("bots: {}'s party keeps {} ({})", leader, player, why);
}

// A party stop does not wait the hour. Logout and a map handoff end the session, so they do not arm it either.
static auto grassStopSkipsHour(const char* reason) -> bool
{
    const auto why = std::string_view(reason != nullptr ? reason : "");
    // A party, a call for help, a logout or a handoff only interrupts the hunt; it didn't fail.
    return why == "party" || why == "joined a party" || why == "party invite" || why == "logout" || why == "handoff" || why == "call for help";
}

// The one end of the wounds grass farm. The marker is cleared first, so the activity teardown cannot re-enter.
void endWoundsFarm(Bot& bot, const timer::time_point tick, const char* reason)
{
    if (!bot.woundsFarm)
    {
        return;
    }
    bot.woundsFarm = false;
    int grassNow   = 0;
    if (auto* who = bot.entity())
    {
        grassNow = inventoryQty(who, kGausebitWildgrass);
    }
    if (bot.wantedItem == kGausebitWildgrass)
    {
        bot.wantedItem = 0;
    }
    if (bot.wantItem == kGausebitWildgrass)
    {
        bot.wantItem = 0;
    }
    if (bot.farmItem == kGausebitWildgrass)
    {
        bot.farmItem = 0;
        bot.farmGoal = 0;
    }
    // A job trip the farm was holding. A nation walk or a limit break that is taking the bot stays.
    if (bot.mission && bot.mission->job && !bot.mission->lb && !bot.mission->subjob)
    {
        endRoute(bot.charId);
        bot.mission.reset();
    }
    // Nothing to feed. The hunt failed, so both runners wait the hour instead of starting it again.
    // A clump already in the inventory is the feed. A party stop does not wait.
    if (!grassStopSkipsHour(reason) && grassNow < 1)
    {
        noteGrassHour(bot, tick);
    }
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, reason);
    }
}

// Ends the free-bot activity. A gather trip that belongs to it is dropped here too, so the two cannot diverge.
// A wounds grass farm ends through endWoundsFarm, which drops the 534 want and arms the hour when nothing was gained.
void stopActivity(Bot& bot, const timer::time_point tick, const char* reason)
{
    // The fill ends with the activity. A stop that finds no activity still drops a stale flag,
    // or the next party meet would keep treating the bot as already sent.
    bot.presenceZone  = 0;
    bot.presenceParty = false;
    if (bot.activity == Activity::None)
    {
        return;
    }
    if (bot.woundsFarm)
    {
        endWoundsFarm(bot, tick, reason);
        return;
    }
    if (auto* PChar = bot.entity())
    {
        settleSupply(bot, PChar, tick);
    }
    const auto which = bot.activity;
    if (which == Activity::Bazaar)
    {
        ShowInfoFmt("bots: {} closes the bazaar: {}", bot.name, reason);
        bazaarRelease(bot.charId);
        if (std::string_view(reason) == "sold out" || std::string_view(reason) == "nothing to sell")
        {
            bot.bazaarOffer  = false;
            bot.bazaarRicher = false;
            bot.bazaarQuote.clear();
        }
        if (std::string_view(reason) == "time")
        {
            bot.bazaarSat  = true;
            bot.bazaarRest = tick + kActivityGap;
        }
    }
    ShowInfoFmt("bots: {} stops {}: {}", bot.name, activityName(which), reason);
    endFreeRoute(bot.charId, activityName(which));
    if (which == Activity::Solo)
    {
        endFreeRoute(bot.charId, "roam");
        endFreeRoute(bot.charId, "prey");
    }
    if (which == Activity::Auction)
    {
        const auto minutes = settingOr<uint32>("bots.AH_TRIP_MINUTES", 30);
        bot.ahRest         = tick + std::chrono::minutes(minutes == 0 ? 30 : minutes);
    }
    bot.activity       = Activity::None;
    bot.activityUntil  = {};
    bot.activityMove   = {};
    bot.campSpotId     = 0;
    bot.campSpotNext   = 0;
    bot.campSpotLogged = 0;
    releaseSoloSpot(bot.charId);
    // A town-life sit that has begun is not this activity. Leaving its spot and trip keeps the bazaar up.
    // Before townBazaarBegin there is no town trip, and the spot is the stopped activity's own.
    const bool townSit = bot.townBazaar && bot.bazaar && bot.bazaar->fixed && which != Activity::Bazaar;
    if (!townSit)
    {
        bot.activitySpot.reset();
    }
    bot.activityCamp = 0xFFFF;
    bot.farmItem     = 0;
    bot.farmGoal     = 0;
    // Learned is the stop that may pick the next spell at once. Any other stop waits, so a hunt
    // that cannot begin does not start again on this same tick.
    if (bot.blueSpell != 0 && std::string_view(reason) != "learned")
    {
        bot.blueRest = tick + std::chrono::minutes(15);
    }
    bot.blueSpell  = 0;
    bot.blueSkill  = 0;
    bot.blueFamily = 0;
    if (!townSit)
    {
        bot.bazaar.reset();
    }
    bot.auction.reset();
    if (which == Activity::Fish || which == Activity::Craft || which == Activity::Gather)
    {
        noteBazaarStock(bot, which, reason);
    }
    // The next pick waits, so a trip that ends on this tick is not replaced before the think is over.
    // A casual bot on a level goal waits that same gap again. Hardcore and regular keep the one gap.
    auto gap = kActivityGap;
    if (bot.goalSteer && bot.goalLeveling && bot.goalStyle == 0)
    {
        gap += kActivityGap;
    }
    if (bot.nextActivity < tick + gap)
    {
        bot.nextActivity = tick + gap;
    }
    if (bot.gather)
    {
        bot.gather.reset();
        bot.nextGather = tick + kGatherRest;
    }
    bot.wearCheck = true;
}

auto bagNearlyFull(CCharEntity* PChar) -> bool
{
    const auto slots = freeSlots(PChar);
    return slots >= 0 && slots < kBagNearlyFull;
}

auto gausebitFlies(CCharEntity* PChar) -> int
{
    if (PChar == nullptr)
    {
        return -1;
    }
    // The death book is not read here. startGausebitFarm uses the same answer, so a fly
    // death does not make the ask say killable and the start then fail.
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    const int  hi    = level + gaps.second;
    bool       any   = false;
    for (const auto& spawn : farmSpawns(kGausebitWildgrass))
    {
        if (spawn.zone != xi::ZoneId::MeriphataudMountains || !fieldZone(spawn.zone))
        {
            continue;
        }
        any = true;
        if (grassKillable(spawn, hi))
        {
            return 1;
        }
    }
    return any ? 0 : -1;
}

auto startGausebitFarm(Bot& bot, CCharEntity* PChar, const uint8 goal, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || goal == 0)
    {
        return false;
    }
    if (bot.woundsFarm && bot.activity == Activity::Farm)
    {
        return true;
    }
    // A limit break or a subjob quest already owns the trip. Taking it over would retarget that walk.
    // A nation walk or a job trip is stopped below, once this start is going to succeed, so travel() can zone.
    if (bot.mission && (bot.mission->lb || bot.mission->subjob))
    {
        return false;
    }
    // The feed trades from the inventory. A clump in the satchel or the safe does not finish the step.
    if (inventoryQty(PChar, kGausebitWildgrass) >= static_cast<int>(goal))
    {
        return false;
    }
    // runFarm would stop this on the same tick. Starting it only reprints the two lines.
    if (bagNearlyFull(PChar))
    {
        return false;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    const int  hi    = level + gaps.second;
    std::vector<position_t> positions;
    for (const auto& spawn : farmSpawns(kGausebitWildgrass))
    {
        if (!grassKillable(spawn, hi))
        {
            continue;
        }
        // gausebitFlies does not read the book, and neither does this start.
        positions.push_back(spawn.pos);
    }
    if (positions.empty())
    {
        return false;
    }
    position_t at = positions.front();
    if (PChar->getZone() == xi::ZoneId::MeriphataudMountains)
    {
        float dist = distance(PChar->loc.p, at);
        for (const auto& pos : positions)
        {
            if (const auto away = distance(PChar->loc.p, pos); away < dist)
            {
                at   = pos;
                dist = away;
            }
        }
    }
    else
    {
        at = positions[xirand::GetRandomNumber<std::size_t>(positions.size())];
    }
    // A bazaar, a solo, or another farm must close its own state. beginActivity only overwrites the enum.
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "gausebit");
    }
    // dropFocus would zero the farm item this start is about to set. End the route and drop the trip only.
    if (bot.mission)
    {
        endRoute(bot.charId);
        bot.mission.reset();
    }
    bot.woundsFarm   = true;
    bot.wantedItem   = kGausebitWildgrass;
    bot.wantItem     = kGausebitWildgrass;
    bot.farmItem     = kGausebitWildgrass;
    bot.farmGoal     = goal;
    bot.activitySpot = Place{ xi::ZoneId::MeriphataudMountains, spotNear(xi::ZoneId::MeriphataudMountains, at, 5.0f, 25.0f, true).point };
    const auto reason = fmt::format("item {}", kGausebitWildgrass);
    beginActivity(bot, PChar, Activity::Farm, reason.c_str(), tick + farmLength());
    return true;
}

// The anonymous invite() for callers outside this file. S415 R26: true when it was sent.
auto inviteChar(Bot& bot, PacketSystem& packets, const uint32 charId, const uint16 targId) -> bool
{
    return invite(bot, packets, charId, targId);
}

// S415 R26: the inviter's zoning hold, for callers outside this file that kick or mark before inviting.
auto invitesHeld(const Bot& bot) -> bool
{
    return invitesHeldByZoning(bot, bot.entity());
}

void followStep(CCharEntity* PChar, const timer::time_point tick)
{
    // The walker is file-local. This name is the one town life calls.
    stepCurrentPath(PChar, tick);
}

// A fight already started, hate already recorded, or a mob that has this character as its battle
// target. Aggro engages before anyone is on the hate list, which is the gap hasEnmity misses.
auto underAttack(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        return true;
    }
    if (PChar->GetBattleTarget() != nullptr)
    {
        return true;
    }
    if (PChar->PNotorietyContainer != nullptr && PChar->PNotorietyContainer->hasEnmity())
    {
        return true;
    }
    return mobTargetsChar(PChar, kThreatRange);
}

void releaseCrowdHold(const uint32 charId)
{
    dropCrowdHold(charId);
}

void noteRemoteParty(CCharEntity* PChar)
{
    if (!splitMode() || PChar == nullptr || PChar->loc.zone == nullptr ||
        !listedCamp(static_cast<uint16>(PChar->getZone()), static_cast<int>(PChar->GetMLevel())))
    {
        return;
    }
    const auto zone = PChar->getZone();
    const auto rset = ([&]()
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT p.partyid, p.charid, p.partyflag, c.charname "
                                "FROM accounts_parties mine "
                                "JOIN accounts_parties p ON p.partyid = mine.partyid "
                                "JOIN chars c ON c.charid = p.charid "
                                "WHERE mine.charid = ?",
                                PChar->id);
    }());
    if (!rset)
    {
        return;
    }
    uint32      partyId   = 0;
    int         members   = 0;
    int         here      = 0;
    bool        selfLeads = false;
    std::string leader;
    while (rset->next())
    {
        partyId = rset->get<uint32>("partyid");
        ++members;
        const auto charId = rset->get<uint32>("charid");
        const auto flag   = rset->get<uint16>("partyflag");
        if ((flag & static_cast<uint16>(PARTY_LEADER)) != 0)
        {
            leader = rset->get<std::string>("charname");
            selfLeads = selfLeads || charId == PChar->id;
        }
        if (const auto* PMember = zoneutils::GetChar(charId); PMember != nullptr && PMember->loc.zone != nullptr && PMember->getZone() == zone)
        {
            ++here;
        }
    }
    // PARTY_GATHER (S4142R): the leader's heading clock lives on the map it left. Landing in a camp
    // zone on this map is that heading here, with the size across maps. Off: not reached.
    if (partyGatherOn() && selfLeads && partyId != 0 && members >= 2)
    {
        noteCampHeading(PChar->id, timer::now(), members);
    }
    if (partyId == 0 || members < 2 || here < 1)
    {
        return;
    }
    if (leader.empty())
    {
        leader = PChar->getName();
    }
    // Keyed by party and zone. A later landing in the same zone logs again once the count drops or this expires.
    constexpr auto kArrivalLog = std::chrono::minutes(30);
    const auto     now         = timer::now();
    const auto     key         = std::make_pair(partyId, static_cast<uint16>(zone));
    static std::map<std::pair<uint32, uint16>, std::pair<int, timer::time_point>> logged;
    std::erase_if(logged, [&](const auto& item) { return now - item.second.second >= kArrivalLog; });
    if (const auto it = logged.find(key); it != logged.end() && here < it->second.first)
    {
        logged.erase(it);
    }
    if (const auto it = logged.find(key); it != logged.end() && here <= it->second.first)
    {
        return;
    }
    logged[key] = { here, now };
    ShowInfoFmt("bots: party {} arrived at {} ({}/{} members, partyid {})", leader, static_cast<uint16>(zone), here, members, partyId);
}

// Walked lines and warps share travel()'s loop counter. A refused swap must not come through here:
// travel() checks moveSwapHeld before it calls zoneLoopBlocked.
auto walkZoneHeld(CCharEntity* PChar, const xi::ZoneId dest, const char* source) -> bool
{
    if (PChar == nullptr)
    {
        return true;
    }
    if (zoneMoveHold(PChar, source) != ZoneMoveHold::Clear)
    {
        return true;
    }
    return zoneLoopBlocked(PChar, dest, source);
}

// True while this name should not be invited: the ask is still open, or a no-show is inside the hold.
// A pool bot holds 10 minutes. A cohort bot holds 1, so one missed Famiglia invite does not eat the hour.
// Accepting clears both, so a member who then leaves can be asked again.
auto inviteCooling(const std::string& name, const timer::time_point now) -> bool
{
    constexpr auto kAnswer = std::chrono::seconds(20);
    if (const auto asked = inviteAskedAt.find(name); asked != inviteAskedAt.end() && now - asked->second >= kAnswer)
    {
        uint8 side = 0;
        if (const auto it = inviteSide.find(name); it != inviteSide.end())
        {
            side = it->second;
        }
        inviteBackoffUntil[name] = now + (side != 0 ? std::chrono::minutes(1) : std::chrono::minutes(10));
        inviteAskedAt.erase(asked);
    }
    if (const auto hold = inviteBackoffUntil.find(name); hold != inviteBackoffUntil.end())
    {
        if (now < hold->second)
        {
            return true;
        }
        inviteBackoffUntil.erase(hold);
    }
    return inviteAskedAt.contains(name);
}

// A bot on a zone-line or warp walk gets one navmesh path query a second. FollowPath between those
// is the cached plan. Everyone else, including follow and combat with the move switches off, is unchanged.
// The clock is stamped by noteMesh() only after a query actually runs, so a defer tries again next tick.
// With the path budget off, moveToward stamps it on the same tick the query runs, which is the old clock.
auto meshClock() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> last;
    return last;
}

auto meshDue(const uint32 id, const timer::time_point tick) -> bool
{
    const auto& last = meshClock();
    const auto  at   = last.find(id);
    return at == last.end() || at->second == timer::time_point{} || tick - at->second >= std::chrono::seconds(1);
}

void noteMesh(const uint32 id, const timer::time_point tick)
{
    meshClock()[id] = tick;
}

auto moveToward(CCharEntity* PChar, const position_t& pos, const float within, const timer::time_point tick) -> MoveTry
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->PAI->PathFind == nullptr)
    {
        return {};
    }
    auto& path = *PChar->PAI->PathFind;

    bool deferred = false;
    bool queried  = false;
    if (distance(PChar->loc.p, pos) > within)
    {
        const bool route = routeActive(PChar->id);
        const bool need  = !path.IsFollowingPath() || (distance(path.GetDestination(), pos) > within && !viaHeading(PChar->id, path.GetDestination()));
        const bool query = need && (!route || meshDue(PChar->id, tick));
        if (query)
        {
            const auto tried = pathNear(PChar, pos, within * 0.75f);
            if (tried == PathTry::Deferred)
            {
                deferred = true;
                if (!path.IsFollowingPath())
                {
                    stepStraightIfClose(PChar, pos);
                }
            }
            else
            {
                queried = true;
                if (route)
                {
                    noteMesh(PChar->id, tick);
                }
                if (tried == PathTry::Miss)
                {
                    notePathResult(PChar->id, "no path");
                    stepSafely(PChar, pos);
                }
                else if (tried == PathTry::Found)
                {
                    notePathResult(PChar->id, "path");
                }
            }
        }
    }
    else if (path.IsFollowingPath())
    {
        path.Clear();
    }

    if (path.IsFollowingPath())
    {
        followStep(PChar, tick);
    }
    return { deferred, queried };
}

// S415 R2: the capped leg's whole check on one dropper: the con cap, then the NM book, a camp member that
// would link, and a higher aggressive mob beside it (bot_solo_pick.h missionFarmRisk). Not capped: Ok.
auto missionFarmRiskOf(CCharEntity* PChar, CBattleEntity* PMob, const bool capped) -> FarmSpotRisk
{
    if (!capped)
    {
        return FarmSpotRisk::Ok;
    }
    if (PChar == nullptr || PMob == nullptr)
    {
        return FarmSpotRisk::TooHard;
    }
    FarmSpotFacts facts;
    facts.capped = true;
    facts.con    = static_cast<uint8>(charutils::CheckMob(PChar->GetMLevel(), PMob));
    if (!missionFarmConOk(true, facts.con))
    {
        return missionFarmRisk(facts);
    }
    auto* mob = dynamic_cast<CMobEntity*>(PMob);
    if (mob != nullptr && mob->loc.zone != nullptr)
    {
        facts.nmNear      = nmDangerBook().near(static_cast<uint16>(mob->getZone()), mob->loc.p.x, mob->loc.p.z, timer::now());
        facts.linker      = !facts.nmNear && linkBeside(mob);
        facts.higherAggro = !facts.nmNear && !facts.linker && higherAggroAt(mob->loc.zone, static_cast<int>(PChar->GetMLevel()), mob->loc.p);
    }
    return missionFarmRisk(facts);
}

auto missionFarmMobOk(CCharEntity* PChar, CBattleEntity* PMob, const bool capped) -> bool
{
    return missionFarmRiskOf(PChar, PMob, capped) == FarmSpotRisk::Ok;
}

// A field mob that drops this item, ignoring the solo level window. The current zone wins. Otherwise the first
// loaded field spawn this process actually runs. No zone is walked to find one: the farm index is the cache.
auto missionFarmSpot(CCharEntity* PChar, const uint16 itemId, MissionFarmLook* look) -> std::optional<MissionFarmSpot>
{
    if (PChar == nullptr || itemId == 0)
    {
        return std::nullopt;
    }
    const bool  capped = look != nullptr && look->capped;
    const auto& spawns = farmSpawns(itemId);
    const auto  here   = PChar->loc.zone != nullptr ? PChar->getZone() : xi::ZoneId::Unknown;
    const FarmSpawn* best = nullptr;
    for (const auto& spawn : spawns)
    {
        // NM and placeholder rows belong to the NM camp code (nmLevelOk, a real player camping). A mission errand skips them.
        if (spawn.nm)
        {
            continue;
        }
        if (!fieldZone(spawn.zone) || !zoneLocal(spawn.zone))
        {
            continue;
        }
        // S415 R3: once a pick is held, only a dropper in the bot's own zone can replace it, so another zone's
        // dropper is not looked at (no linkBeside / higherAggroAt zone scan for a row that can never win).
        if (best != nullptr && spawn.zone != here)
        {
            continue;
        }
        // SAFE_SOLO_PICKS, unpartied: Even Match or easier, the engage line's con. A dropper above that is
        // named once in look->tooHard so the leg can say why it gives up. Not capped: nothing is read here.
        if (capped)
        {
            auto* mob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(spawn.id, TYPE_MOB));
            // A despawned mob's level is stale (or 0) until it respawns: its con can't be judged, so it
            // is not a capped pick. Otherwise the leg can shuttle between dead spawns that respawn Tough.
            if (mob == nullptr || mob->PAI == nullptr || !mob->PAI->IsSpawned() || mob->isDead())
            {
                continue;
            }
            // S415 R2: Even Match is not enough on its own: a linking camp, an NM's beat, or a higher
            // aggressive mob beside the dropper passes it over too. The first refusal names the line's mob.
            if (const auto risk = missionFarmRiskOf(PChar, mob, true); risk != FarmSpotRisk::Ok)
            {
                if (look->tooHard.empty())
                {
                    look->tooHard = prettyName(spawn.name) + farmSpotRiskNote(risk);
                }
                continue;
            }
        }
        if (spawn.zone == here)
        {
            best = &spawn;
            break;
        }
        if (best == nullptr)
        {
            best = &spawn;
        }
    }
    if (best == nullptr || best->id == 0)
    {
        return std::nullopt;
    }
    MissionFarmSpot spot;
    spot.zone  = best->zone;
    spot.pos   = best->pos;
    spot.mobId = best->id;
    return spot;
}

// A living drop in the preferred zone, then any living drop, then a spawn point in that zone
// (a night pop that is down). The solo level window is not applied: the quest names the item.
auto farmSpotPrefer(CCharEntity* PChar, const uint16 itemId, const uint16 preferZone) -> std::optional<MissionFarmSpot>
{
    if (PChar == nullptr || itemId == 0)
    {
        return std::nullopt;
    }
    const auto& spawns = farmSpawns(itemId);
    const auto  prefer = static_cast<xi::ZoneId>(preferZone);
    const auto  here   = PChar->loc.zone != nullptr ? PChar->getZone() : xi::ZoneId::Unknown;
    const FarmSpawn* best = nullptr;
    int              rank = 99;
    for (const auto& spawn : spawns)
    {
        if (spawn.nm)
        {
            continue;
        }
        if (!fieldZone(spawn.zone) || !zoneLocal(spawn.zone) || spawn.id == 0)
        {
            continue;
        }
        auto* mob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(spawn.id, TYPE_MOB));
        const bool up = mob != nullptr && !mob->isDead() && mob->PAI != nullptr && mob->PAI->IsSpawned();
        int r = 4;
        if (up && spawn.zone == prefer)
        {
            r = 0;
        }
        else if (up && spawn.zone == here)
        {
            r = 1;
        }
        else if (up)
        {
            r = 2;
        }
        else if (spawn.zone == prefer)
        {
            r = 3;
        }
        else
        {
            // Down, and not the preferred zone. A far dead spawn is not a camp.
            continue;
        }
        if (best == nullptr || r < rank)
        {
            best = &spawn;
            rank = r;
            if (r == 0)
            {
                break;
            }
        }
    }
    if (best == nullptr)
    {
        return std::nullopt;
    }
    MissionFarmSpot spot;
    spot.zone  = best->zone;
    spot.pos   = best->pos;
    spot.mobId = best->id;
    return spot;
}

// Counts for the interactions census. One line every ten minutes, from the first bot of that tick.
struct InteractCounts
{
    int trade{};
    int invite{};
    int emote{};
    int claim{};
    int spot{};
    int pass{};
};

InteractCounts        gInteract{};
timer::time_point     gInteractNext{};

void noteInteraction(const std::string_view which)
{
    if (!interactionsOn())
    {
        return;
    }
    if (which == "trade")
    {
        ++gInteract.trade;
    }
    else if (which == "invite")
    {
        ++gInteract.invite;
    }
    else if (which == "emote")
    {
        ++gInteract.emote;
    }
    else if (which == "claim")
    {
        ++gInteract.claim;
    }
    else if (which == "spot")
    {
        ++gInteract.spot;
    }
    else if (which == "pass")
    {
        ++gInteract.pass;
    }
}

void flushInteractions(const timer::time_point tick)
{
    if (!interactionsOn())
    {
        return;
    }
    if (gInteractNext == timer::time_point{})
    {
        gInteractNext = tick + std::chrono::minutes(10);
        return;
    }
    if (tick < gInteractNext)
    {
        return;
    }
    ShowInfoFmt("bots: interactions: trade {}, invite {}, emote {}, claim {}, spot {}, pass {}", gInteract.trade, gInteract.invite, gInteract.emote,
                gInteract.claim, gInteract.spot, gInteract.pass);
    gInteract     = {};
    gInteractNext = tick + std::chrono::minutes(10);
}

// A cutscene holds the cancel for one tick. The next think sends it anyway, so the window does not sit there.
std::unordered_set<uint32> gTradeHeld;

// The client's cancel. A bot never sends Make, so a gift cannot move.
// INTERACTIONS does not gate this: a trade left open blocks the next one for 60 seconds.
void declineTrade(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (PChar->TradePending.entity.ActIndex == 0 && PChar->activePlayerTradeTransaction() == nullptr)
    {
        gTradeHeld.erase(PChar->id);
        return;
    }
    auto* POther = PChar->tradePartner();
    if (POther == nullptr || isPoolChar(POther->id))
    {
        return;
    }
    // The server refuses the trade response during an event (0x033 is blockedBy InEvent). Hold it until
    // the cutscene ends; sending would only log a decline that never happened.
    if (PChar->isInEvent())
    {
        gTradeHeld.insert(PChar->id);
        return;
    }
    gTradeHeld.erase(PChar->id);

    auto packet = makePacket<GP_CLI_COMMAND_TRADE_RES>();
    packet->as<GP_CLI_COMMAND_TRADE_RES>()->Kind = static_cast<uint32_t>(GP_CLI_COMMAND_TRADE_RES_KIND::Cancell);
    send(bot, packets, *packet);
    ShowInfoFmt("bots: {} declines trade with {}", bot.name, POther->getName());
    noteInteraction("trade");
}

namespace
{

// The tick's online bots. Set around the think loop so a lot can see who else wants the drop.
std::vector<Bot>* gOnline = nullptr;

// char id -> bot, and how many bots are on each call-for-help mob. Rebuilt when the vector moves.
std::unordered_map<uint32, Bot*> gBotById;
const Bot*                       gBotData = nullptr;
std::size_t                      gBotSize = 0;
std::unordered_map<uint32, int>  gHelpCount;

bool                            gInviteDirty = true;
std::unordered_set<std::string> gInviteNames;

void rebuildBotIndex()
{
    gBotById.clear();
    gHelpCount.clear();
    if (gOnline == nullptr)
    {
        gBotData = nullptr;
        gBotSize = 0;
        return;
    }
    gBotById.reserve(gOnline->size());
    for (auto& other : *gOnline)
    {
        gBotById.emplace(other.charId, &other);
        if (other.helpMob != 0)
        {
            ++gHelpCount[other.helpMob];
        }
    }
    gBotData = gOnline->data();
    gBotSize = gOnline->size();
}

void ensureBotIndex()
{
    if (gOnline == nullptr)
    {
        if (gBotData != nullptr || !gBotById.empty())
        {
            gBotById.clear();
            gHelpCount.clear();
            gBotData = nullptr;
            gBotSize = 0;
        }
        return;
    }
    if (gOnline->data() != gBotData || gOnline->size() != gBotSize)
    {
        rebuildBotIndex();
    }
}

auto entityById(const uint32 charId) -> CCharEntity*
{
    if (charId == 0)
    {
        return nullptr;
    }
    if (gOnline != nullptr)
    {
        ensureBotIndex();
        if (const auto it = gBotById.find(charId); it != gBotById.end() && it->second != nullptr)
        {
            if (auto* PChar = it->second->entity())
            {
                return PChar;
            }
        }
    }
    return zoneutils::GetChar(charId);
}

void setHelpMob(Bot& bot, const uint32 mobId)
{
    ensureBotIndex();
    if (bot.helpMob == mobId)
    {
        return;
    }
    if (bot.helpMob != 0)
    {
        if (const auto it = gHelpCount.find(bot.helpMob); it != gHelpCount.end() && --it->second <= 0)
        {
            gHelpCount.erase(it);
        }
    }
    bot.helpMob = mobId;
    if (mobId != 0)
    {
        ++gHelpCount[mobId];
    }
}

void ensureInviteNames()
{
    if (!gInviteDirty)
    {
        return;
    }
    gInviteNames.clear();
    ensureBotIndex();
    for (const auto& [id, rec] : recruits)
    {
        (void)rec;
        const auto leader = gBotById.find(id);
        if (leader == gBotById.end())
        {
            continue;
        }
        for (const auto& name : leader->second->invites)
        {
            gInviteNames.insert(name);
        }
    }
    gInviteDirty = false;
}

// What the real players in this pool have done with one slot.
enum class RealAnswer : uint8
{
    Wait,   // at least one has not answered
    Lotted, // all have answered, and one of them lotted
    Passed, // every one of them passed
};

auto dropName(const uint16 id) -> std::string
{
    const auto* PItem = xi::items::lookup(id);
    return PItem != nullptr && !PItem->getName().empty() ? prettyName(PItem->getName()) : std::to_string(id);
}

// True when a helper this module already has treats the drop as something this bot would take.
// No match, or an item those helpers cannot see, is not wanted.
auto wantsDrop(const Bot& bot, const uint16 id) -> bool
{
    if (id == 0)
    {
        return false;
    }
    if (bot.wantedItem == id || (bot.farmItem == id && bot.farmGoal > 0))
    {
        return true;
    }
    if (ownsCraftMaterial(bot, id))
    {
        return true;
    }
    // A live craft-supply plan for this item. A give-up (kSupplyNone) and an expired plan are not.
    if (settingOr<bool>("bots.CRAFT_SUPPLY", false) && bot.supply.item == id && bot.supply.source != 0 && bot.supply.source != kSupplyNone &&
        timer::now() < bot.supply.until)
    {
        return true;
    }
    return canSellId(id);
}

// lotItem refuses a full inventory, and a Rare the character already holds (treasure_pool.cpp).
auto canHoldDrop(CCharEntity* PChar, const uint16 id) -> bool
{
    if (PChar == nullptr || freeSlots(PChar) <= 0)
    {
        return false;
    }
    const auto* PItem = xi::items::lookup(id);
    if (PItem == nullptr)
    {
        return false;
    }
    return !PItem->hasFlag(xi::ItemFlag::Rare) || !charutils::HasItem(PChar, id);
}

auto realAnswer(CTreasurePool* PPool, const uint8 slot) -> RealAnswer
{
    bool any    = false;
    bool lotted = false;
    for (auto* PMember : PPool->getMembers())
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC || isPoolChar(PMember->id))
        {
            continue;
        }
        any = true;
        // Present in Lotters means they answered. A pass is that entry with lot 0.
        if (!PPool->hasLottedItem(PMember, slot))
        {
            return RealAnswer::Wait;
        }
        if (!PPool->hasPassedItem(PMember, slot))
        {
            lotted = true;
        }
    }
    // Nobody real, or somebody lotted: do not lot. The caller passes.
    if (!any || lotted)
    {
        return RealAnswer::Lotted;
    }
    return RealAnswer::Passed;
}

// Lowest char id among pool bots that want this drop and can hold it. 0 when none can.
// A full bag cannot lot, so that bot does not take the slot from one that can.
auto lowestLotter(CTreasurePool* PPool, const uint16 id) -> uint32
{
    if (gOnline == nullptr || PPool == nullptr)
    {
        return 0;
    }
    uint32 best = 0;
    for (auto* PMember : PPool->getMembers())
    {
        if (PMember == nullptr || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        ensureBotIndex();
        const auto found = gBotById.find(PMember->id);
        const Bot* other = found != gBotById.end() ? found->second : nullptr;
        if (other == nullptr || other->leaving || !wantsDrop(*other, id) || !canHoldDrop(PMember, id))
        {
            continue;
        }
        if (best == 0 || PMember->id < best)
        {
            best = PMember->id;
        }
    }
    return best;
}

// Drops of the mob a call for help is about. The pool itself does not remember which mob put an item there.
struct HelpKill
{
    uint32                                callerId{};
    std::array<uint16, TREASUREPOOL_SIZE> seen{};
    std::vector<uint16>                   drops;
};

std::map<uint32, HelpKill> gHelpKills;

void noteHelpKill(const Bot& bot, CMobEntity* PMob, CCharEntity* PChar)
{
    HelpKill row;
    row.callerId = bot.helpCaller;
    if (PChar != nullptr && PChar->PTreasurePool != nullptr)
    {
        const auto& items = PChar->PTreasurePool->getItems();
        for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
        {
            row.seen[slot] = items[slot].ID;
        }
    }
    if (PMob != nullptr)
    {
        if (const auto* list = PMob->dropList())
        {
            for (const auto& item : list->Items)
            {
                if (item.ItemID != 0)
                {
                    row.drops.push_back(item.ItemID);
                }
            }
            for (const auto& group : list->Groups)
            {
                for (const auto& item : group.Items)
                {
                    if (item.ItemID != 0)
                    {
                        row.drops.push_back(item.ItemID);
                    }
                }
            }
        }
        for (const auto seal : PMob->GetEligibleSeals())
        {
            if (seal != 0 && std::ranges::find(row.drops, seal) == row.drops.end())
            {
                row.drops.push_back(seal);
            }
        }
    }
    gHelpKills[bot.charId] = std::move(row);
}

void forgetHelpKill(const uint32 charId)
{
    gHelpKills.erase(charId);
}

// True for a slot that showed up during this call and is one of that mob's drops.
// No drop list: only a new slot in the caller's own pool, never the helper's other loot.
auto helpKillItem(const Bot& bot, CCharEntity* PChar, CTreasurePool* PPool, const uint8 slot, const uint16 id) -> bool
{
    if (id == 0 || PPool == nullptr || slot >= TREASUREPOOL_SIZE)
    {
        return false;
    }
    const auto it = gHelpKills.find(bot.charId);
    if (it == gHelpKills.end() || it->second.seen[slot] == id)
    {
        return false;
    }
    const bool listed = std::ranges::find(it->second.drops, id) != it->second.drops.end();
    if (!it->second.drops.empty())
    {
        return listed;
    }
    auto* PCaller = zoneutils::GetChar(it->second.callerId);
    return PCaller != nullptr && PCaller->PTreasurePool == PPool && PPool->isMember(PChar);
}

} // namespace

auto ownerPartyId(const uint32 charId) -> uint32
{
    const auto* PChar = entityById(charId);
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return 0;
    }
    return PChar->PParty->GetPartyID();
}

auto leadsItsParty(const uint32 charId) -> bool
{
    auto* PChar = entityById(charId);
    return PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar;
}

// The navmesh keeps the last camp path after returnCamp is cleared. Stop that path too.
void haltCampWalk(Bot& bot)
{
    bot.returnCamp.reset();
    endReturnWindow(bot, bot.entity());
    bot.headingOut = false;
    if (movePartyOn() && (routeNamed(bot.charId, "camp") || routeNamed(bot.charId, "pfollow")))
    {
        endRoute(bot.charId);
    }
    if (auto* PChar = bot.entity(); PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

void haltSoloWalk(Bot& bot)
{
    endFreeRoute(bot.charId, "solo");
    if (auto* PChar = bot.entity(); PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
}

// A wipe return is not a head-out. Clear that return and its camp route. A follow path stays.
void dropCampReturn(Bot& bot)
{
    const bool campRoute = routeNamed(bot.charId, "camp");
    bot.returnCamp.reset();
    endReturnWindow(bot, bot.entity());
    bot.headingOut  = false;
    if (campRoute && movePartyOn())
    {
        endRoute(bot.charId);
    }
    if (campRoute)
    {
        if (auto* PChar = bot.entity(); PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
    }
}

auto campLeader(const uint32 key) -> CCharEntity*
{
    if (gOnline == nullptr || key == 0)
    {
        return nullptr;
    }
    for (auto& bot : *gOnline)
    {
        auto* PChar = bot.entity();
        if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
            campKeyForParty(PChar->PParty->GetPartyID()) == key)
        {
            return PChar;
        }
    }
    return nullptr;
}

// Point every walker of this camp key at `at`. The recruit yank uses the same centre.
void aimPartyWalk(const uint32 key, CCharEntity* leader, const Place& at, const uint32 spotId)
{
    // R38 final audit: a redirect mid-walk keeps a later deadline (a camp head-out's kHeadOutCap) instead of cutting it to 10 min.
    auto until = timer::now() + kReturnCap;
    if (const auto old = campWalks.find(key); old != campWalks.end() && old->second.until > until)
    {
        until = old->second.until;
    }
    campWalks[key]   = Outing{ at, until, spotId, key, false };
    for (auto& outing : outings)
    {
        if (outing.second.campKey != key)
        {
            continue;
        }
        outing.second.place   = at;
        outing.second.spotId  = spotId;
        outing.second.until   = until;
        outing.second.arrived = false;
    }
    if (gOnline != nullptr)
    {
        for (auto& bot : *gOnline)
        {
            const auto it = outings.find(bot.charId);
            if (it == outings.end() || it->second.campKey != key || !bot.headingOut)
            {
                continue;
            }
            bot.returnCamp  = at;
            bot.returnUntil = until;
        }
    }
    if (leader != nullptr)
    {
        if (const auto rec = recruits.find(leader->id); rec != recruits.end())
        {
            rec->second.zone   = at.zone;
            rec->second.spot   = at.pos;
            rec->second.atCamp = false;
        }
    }
    // The walk's cap was replaced. Grace from the window this aim ended does not carry.
    if (key != 0)
    {
        campClaims().clearArrivalGrace(CampClaims::Owner::party(key));
    }
    noteOutingZones();
}

// pickLivePartySpot, then the claim mend uses: commit when the stand is dead, dryMove when it is not.
// Empty when the leader is missing, the spot is the one just refused, or the claim does not land.
auto claimLiveReplacement(CCharEntity* leader, const TableStay& stay, const uint32 key, const uint32 exceptId) -> std::optional<camps::Spot>
{
    if (leader == nullptr || key == 0)
    {
        return std::nullopt;
    }
    const auto next = pickLivePartySpot(leader, stay.index, exceptId, &stay.leftDry);
    if (!next || next->id == exceptId || !campSpotById(next->id))
    {
        return std::nullopt;
    }
    const bool stoodDead = stay.spotId == 0 || !campSpotById(stay.spotId);
    const bool claimed   = stoodDead ? claimCampSpot(leader->id, next->id, true, true, key) : claimNextSpot(leader->id, next->id, key);
    if (!claimed)
    {
        return std::nullopt;
    }
    return next;
}

// A walk whose spot campSpotById will not answer is pointed at another live spot of the row.
// The spot the party still holds is only the fallback when nothing else is free. Otherwise
// the walk is dropped, so no process keeps walking to a removed or switched-off mark.
void mendDeadCampWalks()
{
    if (gOnline == nullptr)
    {
        return;
    }
    // One pass over the walks, then one over the outings. A stay does not scan every walker.
    std::unordered_map<uint32, uint32> deadByKey;
    std::unordered_set<uint32>         covered;
    for (const auto& walk : campWalks)
    {
        covered.insert(walk.first);
        if (walk.second.spotId != 0 && !campSpotById(walk.second.spotId))
        {
            deadByKey.emplace(walk.first, walk.second.spotId);
        }
    }
    for (const auto& outing : outings)
    {
        const auto key = outing.second.campKey;
        if (key == 0 || covered.contains(key))
        {
            continue;
        }
        if (outing.second.spotId != 0 && !campSpotById(outing.second.spotId))
        {
            deadByKey.emplace(key, outing.second.spotId);
        }
    }
    for (auto& entry : tableStays)
    {
        const auto found = deadByKey.find(entry.first);
        if (found == deadByKey.end())
        {
            continue;
        }
        const auto key  = entry.first;
        auto&      stay = entry.second;
        const auto dead = found->second;
        bool heading = false;
        CCharEntity* leader = nullptr;
        for (auto& bot : *gOnline)
        {
            auto* PChar = bot.entity();
            if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
                campKeyForParty(PChar->PParty->GetPartyID()) == key)
            {
                leader = PChar;
            }
            if (!bot.headingOut)
            {
                continue;
            }
            const auto it = outings.find(bot.charId);
            if (it != outings.end() && it->second.campKey == key)
            {
                heading = true;
            }
        }
        if (!heading)
        {
            // Already there. Drop the walk record so a member who joins does not copy the dead place.
            std::erase_if(outings, [&](const auto& row) { return row.second.campKey == key && row.second.spotId == dead; });
            if (const auto walk = campWalks.find(key); walk != campWalks.end() && walk->second.spotId == dead)
            {
                campWalks.erase(walk);
            }
            noteOutingZones();
            for (auto& bot : *gOnline)
            {
                auto* PChar = bot.entity();
                if (PChar == nullptr || PChar->PParty == nullptr || campKeyForParty(PChar->PParty->GetPartyID()) != key)
                {
                    continue;
                }
                if (bot.returnCamp || bot.returnUntil != timer::time_point{})
                {
                    dropCampReturn(bot);
                }
            }
            if (leader != nullptr && stay.index < camps::kCamps.size() && leader->loc.zone != nullptr &&
                leader->getZone() == static_cast<xi::ZoneId>(camps::kCamps[stay.index].zone))
            {
                if (const auto rec = recruits.find(leader->id); rec != recruits.end())
                {
                    rec->second.atCamp = true;
                    rec->second.spot   = leader->loc.p;
                }
            }
            continue;
        }
        const auto aimWalk = [&](const Place& at, const uint32 spotId)
        {
            aimPartyWalk(key, leader, at, spotId);
        };
        // Another live spot of the row, not the one this walk just lost and not a return
        // to the camp they were leaving when that next spot died. A refused claim does not
        // publish that spot: a live stand keeps its own claim, a dead one walks only if the
        // replacement commit lands.
        if (const auto next = claimLiveReplacement(leader, stay, key, stay.spotId))
        {
            const bool stoodDead = !campSpotById(stay.spotId);
            stay.spotNext = next->id;
            stay.seen.clear();
            stay.spotLive = 0;
            if (stoodDead)
            {
                stay.spotDry = {};
            }
            aimWalk(Place{ static_cast<xi::ZoneId>(next->zone), next->center }, next->id);
            continue;
        }
        if (const auto held = stay.spotId != 0 ? campSpotById(stay.spotId) : std::nullopt)
        {
            // Back to the spot underfoot. Drop a pending next the stay is no longer walking to.
            if (stay.spotNext != 0)
            {
                clearCampNext(key);
            }
            stay.spotNext = 0;
            aimWalk(Place{ static_cast<xi::ZoneId>(held->zone), held->center }, stay.spotId);
            continue;
        }
        // The stand is dead and the new spot was refused. A next already claimed still walks.
        const auto pendingId = campClaims().next(CampClaims::Owner::party(key));
        if (const auto pending = pendingId != 0 ? campSpotById(pendingId) : std::nullopt)
        {
            stay.spotNext = pendingId;
            aimWalk(Place{ static_cast<xi::ZoneId>(pending->zone), pending->center }, pendingId);
            continue;
        }
        // Before returnUntil is cleared. The yank walks to rec->spot the moment that timer is empty.
        if (leader != nullptr && leader->loc.zone != nullptr)
        {
            if (const auto rec = recruits.find(leader->id); rec != recruits.end())
            {
                const bool inCamp = stay.index < camps::kCamps.size() &&
                                    leader->getZone() == static_cast<xi::ZoneId>(camps::kCamps[stay.index].zone);
                if (inCamp)
                {
                    rec->second.atCamp = true;
                    rec->second.spot   = leader->loc.p;
                }
                else
                {
                    rec->second.atCamp = false;
                    rec->second.zone   = leader->getZone();
                    rec->second.spot   = leader->loc.p;
                }
            }
        }
        for (auto& bot : *gOnline)
        {
            auto* PChar = bot.entity();
            const bool inParty = PChar != nullptr && PChar->PParty != nullptr && campKeyForParty(PChar->PParty->GetPartyID()) == key;
            const auto it      = outings.find(bot.charId);
            const bool own     = it != outings.end() && it->second.campKey == key;
            if (!inParty && !own)
            {
                continue;
            }
            if (bot.headingOut && own)
            {
                haltCampWalk(bot);
            }
            else if (bot.returnCamp || bot.returnUntil != timer::time_point{})
            {
                dropCampReturn(bot);
            }
        }
        std::erase_if(outings, [&](const auto& row) { return row.second.campKey == key; });
        campWalks.erase(key);
        noteOutingZones();
    }
}

// A spot campSpotById will not answer: the mark was removed or switched off, a built spot was
// switched off, or CAMP_SPOTS is off and the id is a mark. The stay keeps spotId so the dry
// clock still runs. noteSeen treats that look as empty, and a clock that has not started is
// already due, so the party takes another spot of the row. The claim and the walk do not stay.
void noteDeadCampMarks()
{
    for (auto& entry : tableStays)
    {
        auto& stay = entry.second;
        const bool deadNext = stay.spotNext != 0 && !campSpotById(stay.spotNext);
        const bool deadId   = stay.spotId != 0 && !campSpotById(stay.spotId);
        if (deadNext)
        {
            // The stay no longer names the walk, so the pending claim has to go with it.
            // Leaving it would keep the mark taken after CAMP_SPOTS goes off or the mark is gone.
            stay.spotNext = 0;
            clearCampNext(entry.first);
        }
        if (!deadId)
        {
            continue;
        }
        stay.seen.clear();
        stay.spotLive = 0;
        if (stay.spotNext == 0 && stay.spotDry == timer::time_point{})
        {
            // The move check compares this with the tick, which was taken before now.
            stay.spotDry = timer::now() - kSpotDry - std::chrono::seconds(2);
        }
        // Walking from a dead spot to a live next. The claim is still on the dead id, and
        // the walk itself still resolves, so nothing else moves the claim onto the next spot.
        // A refused commit tries one more live spot (the same picker mend uses) before the
        // walk is dropped. No leader is the same halt when the next is not already held.
        // This pass runs every tick while spotId is still dead. A tick with no leader must
        // not drop a next the party claimed on an earlier tick.
        // A free replacement nobody is walking to is not claimed, and the dry clock stays due.
        if (stay.spotNext != 0 && campSpotById(stay.spotNext))
        {
            const auto key          = entry.first;
            const auto owner        = CampClaims::Owner::party(key);
            const bool alreadyHeld  = campClaims().next(owner) == stay.spotNext || campClaims().standing(owner) == stay.spotNext;
            auto*      leader       = campLeader(key);
            const bool leaderOnline = leader != nullptr;
            bool       claimed      = false;
            if (leaderOnline && !alreadyHeld)
            {
                claimed = claimCampSpot(leader->id, stay.spotNext, true, true, key);
            }
            const bool hasWalk = campWalks.contains(key);
            std::optional<camps::Spot> replacement;
            if (leaderOnline && !alreadyHeld && !claimed)
            {
                if (const auto next = pickLivePartySpot(leader, stay.index, stay.spotNext, &stay.leftDry))
                {
                    if (next->id != stay.spotNext && campSpotById(next->id).has_value())
                    {
                        replacement = next;
                    }
                }
            }
            // deadMarkAim only runs when a replacement is free. Held and Kept never read this.
            bool hasOuting = false;
            if (replacement)
            {
                for (const auto& row : outings)
                {
                    if (row.second.campKey == key)
                    {
                        hasOuting = true;
                        break;
                    }
                }
            }
            const auto plan = noteDeadMarkNext(leaderOnline, alreadyHeld, claimed, replacement.has_value(), hasWalk, hasOuting);
            const auto haltRefused = [&]()
            {
                const auto refused = stay.spotNext;
                stay.spotNext      = 0;
                clearCampNext(key);
                // The spot still resolves, so the dead-walk pass will not drop this outing.
                // Erase it here or the party keeps walking onto a spot it does not hold.
                const bool walkHit   = campWalks.contains(key) && campWalks[key].spotId == refused;
                bool       outingHit = false;
                for (const auto& row : outings)
                {
                    if (row.second.campKey == key && row.second.spotId == refused)
                    {
                        outingHit = true;
                        break;
                    }
                }
                if (walkHit)
                {
                    campWalks.erase(key);
                }
                if (outingHit)
                {
                    std::erase_if(outings, [&](const auto& row) { return row.second.campKey == key && row.second.spotId == refused; });
                }
                if ((walkHit || outingHit) && gOnline != nullptr)
                {
                    for (auto& bot : *gOnline)
                    {
                        auto* PChar = bot.entity();
                        if (PChar == nullptr || PChar->PParty == nullptr || campKeyForParty(PChar->PParty->GetPartyID()) != key)
                        {
                            continue;
                        }
                        if (bot.headingOut)
                        {
                            haltCampWalk(bot);
                        }
                    }
                    noteOutingZones();
                }
            };
            if (plan.act == DeadMarkAct::Aim && replacement && leader != nullptr)
            {
                // The stood id is dead, so this is a commit, the same one claimLiveReplacement makes.
                // ClaimOnly never reaches here, so a party with no walk does not take the spot.
                if (claimCampSpot(leader->id, replacement->id, true, true, key))
                {
                    stay.spotNext = replacement->id;
                    stay.seen.clear();
                    stay.spotLive = 0;
                    if (plan.resetDry)
                    {
                        stay.spotDry = {};
                    }
                    if (plan.aim)
                    {
                        aimPartyWalk(key, leader, Place{ static_cast<xi::ZoneId>(replacement->zone), replacement->center }, replacement->id);
                    }
                }
                else
                {
                    haltRefused();
                }
            }
            else if (plan.act == DeadMarkAct::Aim)
            {
                haltRefused();
            }
            else if (plan.act == DeadMarkAct::Release)
            {
                // walkCut drops the pending next (clearCampNext). The dry clock is stamped
                // due even when one is already running, so the party does not wait out a
                // fresh interval on a spot nobody is walking to.
                const bool clockRunning = stay.spotDry != timer::time_point{};
                const auto released     = releaseDeadNext(campClaims(), owner, clockRunning);
                stay.spotNext           = released.spotNext;
                if (released.dryDue)
                {
                    stay.spotDry = timer::now() - kSpotDry - std::chrono::seconds(2);
                }
            }
            else if (plan.act == DeadMarkAct::Halt)
            {
                haltRefused();
            }
        }
        // A wipe return is not headingOut. Drop it while this id is dead, including when the
        // party walk itself has already moved on. joinOuting copies a live walk afterwards.
        if (gOnline != nullptr)
        {
            for (auto& bot : *gOnline)
            {
                auto* PChar = bot.entity();
                if (PChar == nullptr || PChar->PParty == nullptr || campKeyForParty(PChar->PParty->GetPartyID()) != entry.first)
                {
                    continue;
                }
                if (bot.headingOut)
                {
                    continue;
                }
                if (bot.returnCamp || bot.returnUntil != timer::time_point{})
                {
                    dropCampReturn(bot);
                }
            }
        }
    }
    mendDeadCampWalks();
    // A zeroed id used to leave the old coordinates. joinOuting copies place, so the record has to go.
    std::vector<uint32> goneOutings;
    for (const auto& entry : outings)
    {
        if (entry.second.spotId != 0 && !campSpotById(entry.second.spotId))
        {
            goneOutings.push_back(entry.first);
        }
    }
    for (const auto id : goneOutings)
    {
        const auto it = outings.find(id);
        if (it == outings.end())
        {
            continue;
        }
        const auto campKey = it->second.campKey;
        const auto walk    = campKey != 0 ? campWalks.find(campKey) : campWalks.end();
        const bool liveWalk = walk != campWalks.end() && walk->second.spotId != 0 && campSpotById(walk->second.spotId);
        outings.erase(it);
        if (gOnline == nullptr)
        {
            continue;
        }
        if (liveWalk)
        {
            for (auto& bot : *gOnline)
            {
                if (bot.charId != id || !bot.headingOut)
                {
                    continue;
                }
                bot.returnCamp  = walk->second.place;
                bot.returnUntil = walk->second.until;
                break;
            }
            continue;
        }
        for (auto& bot : *gOnline)
        {
            if (bot.charId != id)
            {
                continue;
            }
            if (bot.headingOut)
            {
                haltCampWalk(bot);
            }
            else if (bot.returnCamp || bot.returnUntil != timer::time_point{})
            {
                dropCampReturn(bot);
            }
            break;
        }
    }
    std::vector<uint32> goneWalks;
    for (const auto& entry : campWalks)
    {
        if (entry.second.spotId != 0 && !campSpotById(entry.second.spotId))
        {
            goneWalks.push_back(entry.first);
        }
    }
    for (const auto key : goneWalks)
    {
        campWalks.erase(key);
    }
    if (!goneOutings.empty() || !goneWalks.empty())
    {
        noteOutingZones();
    }
    releaseUnresolvedCampClaims();
    if (gOnline == nullptr)
    {
        return;
    }
    for (auto& bot : *gOnline)
    {
        const bool deadNext = bot.campSpotNext != 0 && !campSpotById(bot.campSpotNext);
        const bool deadId   = bot.campSpotId != 0 && !campSpotById(bot.campSpotId);
        if (deadNext)
        {
            bot.campSpotNext = 0;
            if (bot.activity == Activity::Solo && !deadId)
            {
                if (const auto held = bot.campSpotId != 0 ? campSpotById(bot.campSpotId) : std::nullopt)
                {
                    bot.activitySpot = Place{ static_cast<xi::ZoneId>(held->zone), held->center };
                }
                else
                {
                    bot.activitySpot.reset();
                }
                haltSoloWalk(bot);
            }
        }
        if (!deadId)
        {
            continue;
        }
        releaseSoloSpot(bot.charId);
        if (bot.activity == Activity::Solo)
        {
            bool aimed = false;
            if (auto* PChar = bot.entity(); PChar != nullptr && bot.activityCamp < camps::kCamps.size())
            {
                const auto prey = soloPreyOf(PChar, bot.activityCamp);
                if (const auto next = pickLiveSoloSpot(PChar, bot.activityCamp, bot.campSpotId, prey.targets, prey.lo, prey.hi, deathLook(PChar, timer::now())))
                {
                    // The old id must not stay. Next tick would see it as dead and halt this walk.
                    // A refused claim leaves the id clear so the wander below runs instead.
                    if (claimCampSpot(bot.charId, next->id, false))
                    {
                        bot.campSpotId     = next->id;
                        bot.campSpotNext   = 0;
                        bot.campSpotLogged = 0;
                        bot.activitySpot   = Place{ static_cast<xi::ZoneId>(next->zone), next->center };
                        bot.preyDrySince   = {};
                        aimed              = true;
                    }
                }
            }
            if (!aimed)
            {
                // No other spot. Stay in the solo and wander from here. Clearing activitySpot
                // would stop the activity before that wander runs.
                bot.campSpotId     = 0;
                bot.campSpotNext   = 0;
                bot.campSpotLogged = 0;
                if (auto* PChar = bot.entity(); PChar != nullptr && PChar->loc.zone != nullptr)
                {
                    bot.activitySpot = Place{ PChar->getZone(), PChar->loc.p };
                }
                else
                {
                    bot.activitySpot.reset();
                }
                if (bot.preyDrySince == timer::time_point{})
                {
                    bot.preyDrySince = timer::now() - kPreyDry - std::chrono::seconds(2);
                }
            }
            // Once. The id no longer names a dead mark, so the next tick leaves this path alone.
            haltSoloWalk(bot);
        }
        else if (bot.preyDrySince == timer::time_point{})
        {
            // The move check compares this with the tick, which was taken before now.
            bot.preyDrySince = timer::now() - kSpotDry - std::chrono::seconds(2);
        }
    }
}

// A removed mark no longer answers campSpotById. The claim goes now, so list and near drop it.
// The stay and the solo keep the id. Clearing it would skip the dry clock. noteDeadCampMarks
// makes that clock due, and a look at a spot that does not resolve finds no prey.
void dropRemovedCampSpot(const uint32 runtimeId)
{
    if (runtimeId == 0)
    {
        return;
    }
    releaseClaimsOnSpot(runtimeId);
    noteDeadCampMarks();
}

void setLootBots(std::vector<Bot>& online)
{
    gOnline      = &online;
    gInviteDirty = true;
    rebuildBotIndex();
    // Zone AI between ticks can build the real-player list a tick early. Drop it so this tick collects again.
    clearRealPlayers();
    // Move camp keys onto the party ids this tick can see, before anything is released.
    // A bot with no party has nothing to retarget. Skipping it keeps the pass off the recruit map.
    for (auto& bot : online)
    {
        if (auto* PChar = bot.entity(); PChar != nullptr && PChar->PParty != nullptr)
        {
            recruitFor(PChar);
        }
    }
    // The only release of a claim whose party or solo owner is gone. Not a side effect of a lookup.
    // Removing a mark releases that spot's claims on its own; this sweep does not.
    std::unordered_set<uint32> parties;
    std::unordered_set<uint32> solos;
    for (const auto& bot : online)
    {
        solos.insert(bot.charId);
        auto* PChar = bot.entity();
        if (PChar != nullptr && PChar->PParty != nullptr)
        {
            if (const auto partyId = PChar->PParty->GetPartyID(); partyId != 0)
            {
                parties.insert(partyId);
            }
        }
    }
    std::unordered_set<uint32> liveKeys;
    for (const auto& [partyId, key] : partyCamp)
    {
        if (parties.contains(partyId))
        {
            liveKeys.insert(key);
        }
    }
    for (auto it = partyCamp.begin(); it != partyCamp.end();)
    {
        if (parties.contains(it->first))
        {
            ++it;
            continue;
        }
        const auto key    = it->second;
        const bool orphan = !liveKeys.contains(key);
        it = partyCamp.erase(it);
        if (orphan)
        {
            eraseCampRecords(key);
        }
    }
    std::erase_if(tableStays, [&](const auto& row) { return !liveKeys.contains(row.first); });
    std::erase_if(campWalks, [&](const auto& row) { return !liveKeys.contains(row.first); });
    noteOutingZones();
    sweepCampClaims(liveKeys, solos);
    // Other map processes pick up a GM edit from bot_camp_rev, then the dead-mark pass
    // drops claims and walks that still name a spot this process can no longer resolve.
    // No database round trip on the tick thread while CAMP_SPOTS is off: the marks load when it is on.
    if (campSpotsOn())
    {
        refreshCampMarks();
    }
    noteDeadCampMarks();
}

auto tickBots() -> std::vector<Bot>*
{
    return gOnline;
}

void noteInvitesChanged()
{
    gInviteDirty = true;
}

auto missionBot(const uint32 charId) -> Bot*
{
    if (gOnline == nullptr)
    {
        return nullptr;
    }
    ensureBotIndex();
    const auto it = gBotById.find(charId);
    return it != gBotById.end() ? it->second : nullptr;
}

auto countPoolMissionStep(const uint8 nation, const uint16 fact) -> int
{
    if (gOnline == nullptr || fact == 0xFFFF)
    {
        return 0;
    }
    int count = 0;
    for (const auto& other : *gOnline)
    {
        if (!poolErrandBot(other) || !other.mission || other.mission->job || other.mission->subjob || other.mission->lb || other.mission->rank || other.mission->act == MissionAct::Follow)
        {
            continue;
        }
        if (other.mission->nation == nation && other.mission->fact == fact)
        {
            ++count;
        }
    }
    return count;
}

void clearLootBots()
{
    gOnline = nullptr;
    gBotById.clear();
    gHelpCount.clear();
    gBotData = nullptr;
    gBotSize = 0;
    gInviteNames.clear();
    gInviteDirty = true;
    clearRealPlayers();
}

// Set when this bot sends a lot or a pass. Cleared at the start of its loot section, so a mission
// lot later in the same think does not answer a second slot.
uint32                     gLootAnswered = 0;
std::unordered_set<uint32> gLootCutscene;

void markLootAnswered(const uint32 charId)
{
    gLootAnswered = charId;
}

void beginLootAnswers()
{
    gLootAnswered = 0;
}

auto answeredLoot(const uint32 charId) -> bool
{
    return charId != 0 && gLootAnswered == charId;
}

auto poolPlayer(CCharEntity* PChar) -> const CCharEntity*
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr)
    {
        return nullptr;
    }
    for (const auto* PMember : PChar->PTreasurePool->getMembers())
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            return PMember;
        }
    }
    return nullptr;
}

// One log per cutscene, and only when a drop is actually waiting. Not every tick.
void noteLootCutscene(Bot& bot, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || poolPlayer(PChar) == nullptr)
    {
        return;
    }
    const auto& items   = PChar->PTreasurePool->getItems();
    bool        pending = false;
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        if (items[slot].ID != 0 && !PChar->PTreasurePool->hasLottedItem(PChar, slot) && !PChar->PTreasurePool->hasPassedItem(PChar, slot))
        {
            pending = true;
            break;
        }
    }
    if (pending && gLootCutscene.insert(PChar->id).second)
    {
        ShowInfoFmt("bots: {} cannot pass loot in a cutscene", bot.name);
    }
}

// The pass packet, the answered mark, and the "passes X for Y" line. who is the name in that line.
// False means the server did not record the pass.
auto recordPass(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint8 slot, const uint16 id, const std::string& who) -> bool
{
    auto*       PPool = PChar->PTreasurePool;
    const auto& items = PPool->getItems();
    auto        packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
    packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
    send(bot, packets, *packet);
    markLootAnswered(PChar->id);
    // Refused (still unanswered, same item): stay quiet and try this slot again next tick.
    if (!PPool->hasPassedItem(PChar, slot) && items[slot].ID == id)
    {
        return false;
    }
    ShowInfoFmt("bots: {} passes {} for {}", bot.name, dropName(id), who);
    ++gLootPasses;
    return true;
}

auto passDrop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint8 slot) -> bool
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || slot >= TREASUREPOOL_SIZE)
    {
        return false;
    }
    auto*       PPool = PChar->PTreasurePool;
    const auto& items = PPool->getItems();
    const auto  id    = items[slot].ID;
    if (id == 0 || PPool->hasLottedItem(PChar, slot) || PPool->hasPassedItem(PChar, slot))
    {
        return false;
    }
    const auto* PWho = poolPlayer(PChar);
    if (PWho == nullptr)
    {
        return false;
    }
    return recordPass(bot, packets, PChar, slot, id, PWho->getName());
}

// A real player is a member of this treasure pool (party or alliance, whoever the pool lists).
// One answer a tick, on one slot this bot has not answered. A real player in the pool is a pass
// whether or not LOOT_PASS is on, until they have passed or the drop is 4 minutes old.
// LOOT_PASS and LOOT_AFTER_PASS still decide a lot after every real player has passed.
void passLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    // Dead is allowed on purpose: 0x041 and 0x042 only block InEvent, and a dead bot that never
    // answers stays in the random-award set.
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || poolPlayer(PChar) == nullptr)
    {
        return;
    }
    if (PChar->isInEvent())
    {
        noteLootCutscene(bot, PChar);
        return;
    }
    gLootCutscene.erase(PChar->id);
    // One loot answer a tick: passHelpLoot may already have sent one.
    if (answeredLoot(PChar->id))
    {
        return;
    }

    auto*       PPool = PChar->PTreasurePool;
    const auto* PWho  = poolPlayer(PChar);
    if (PWho == nullptr)
    {
        return;
    }
    const bool        lootPass  = settingOr<bool>("bots.LOOT_PASS", false);
    const bool        afterPass = settingOr<bool>("bots.LOOT_AFTER_PASS", false);
    const auto&       items     = PPool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || PPool->hasLottedItem(PChar, slot) || PPool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        // A king drop a player reserved: every bot passes, so the one in line (or another player) can lot it.
        if (hnmReservedPass(PChar, id))
        {
            passDrop(bot, packets, PChar, slot);
            return;
        }
        const auto  answer = realAnswer(PPool, slot);
        const auto& stamp  = items[slot].TimeStamp;
        // No stamp, or younger than 4 minutes (the drop lives 5): the player is still deciding.
        // Pass now. Staying silent is what left this bot in the random-award set.
        const bool young    = !stamp.has_value() || timer::now() - *stamp < 4min;
        const bool waiting  = answer == RealAnswer::Wait && young;
        // Released (every real player passed) or about to expire: no pass from here. LOOT_AFTER_PASS may
        // lot it below; otherwise the normal lots (missions, subjob items) and the random award decide.
        if (!waiting && !(lootPass && afterPass && answer == RealAnswer::Passed))
        {
            continue;
        }
        // Still waiting on the player, and LOOT_AFTER_PASS may want it later: leave the slot open.
        // A pass can't be taken back, so passing now would make the after-pass lot impossible.
        if (waiting && lootPass && afterPass && wantsDrop(bot, id) && !helpKillItem(bot, PChar, PPool, slot, id))
        {
            continue;
        }
        // After every real player has passed, LOOT_PASS and LOOT_AFTER_PASS keep their meaning.
        // A help-mob drop is never lotted. A drop the player has not released is a pass.
        if (!waiting && lootPass && afterPass && answer == RealAnswer::Passed && !huntHelpActive(bot.charId) && !helpKillItem(bot, PChar, PPool, slot, id) &&
            wantsDrop(bot, id) && canHoldDrop(PChar, id) && bot.charId == lowestLotter(PPool, id))
        {
            auto  packet = makePacket<GP_CLI_COMMAND_TROPHY_ENTRY>();
            auto* lot    = packet->as<GP_CLI_COMMAND_TROPHY_ENTRY>();
            lot->TrophyItemIndex   = slot;
            lot->PropertyItemIndex = 0;
            send(bot, packets, *packet);
            markLootAnswered(PChar->id);
            // Refused (still unanswered, same item): stay quiet and try this slot again next tick.
            if (!PPool->hasLottedItem(PChar, slot) && items[slot].ID == id)
            {
                return;
            }
            ShowInfoFmt("bots: {} lots {} after {} passed", bot.name, dropName(id), PWho->getName());
            ++gLootLots;
            return;
        }
        if (!waiting)
        {
            continue;
        }
        passDrop(bot, packets, PChar, slot);
        return;
    }
}

// A real player in this pool hasn't answered this slot yet and the drop is young: bots yield it.
auto lootHeldForPlayer(CCharEntity* PChar, const uint8 slot) -> bool
{
    if (PChar == nullptr || PChar->PTreasurePool == nullptr || poolPlayer(PChar) == nullptr || slot >= TREASUREPOOL_SIZE)
    {
        return false;
    }
    const auto& item  = PChar->PTreasurePool->getItems()[slot];
    const bool  young = !item.TimeStamp.has_value() || timer::now() - *item.TimeStamp < 4min;
    return realAnswer(PChar->PTreasurePool, slot) == RealAnswer::Wait && young;
}

auto politeEmote(const xi::Emote emote) -> bool
{
    return emote == xi::Emote::Wave || emote == xi::Emote::Bow || emote == xi::Emote::Cheer || emote == xi::Emote::Dance;
}

// True when a farm trip could walk to a loaded mob that drops it. The window is the one startFarm uses.
// A name in the death book still counts. Supply, the auction, crafting, and selling do not change after a death.
// No such mob means the auction house may buy the ingredient instead.
auto canFarmItem(CCharEntity* PChar, const uint16 itemId) -> bool
{
    if (PChar == nullptr || itemId == 0)
    {
        return false;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    const int  lo    = level + gaps.first;
    const int  hi    = level + gaps.second;
    for (const auto& spawn : farmSpawns(itemId))
    {
        if (!fieldZone(spawn.zone))
        {
            continue;
        }
        if ((spawn.nm && nmLevelOk(level, spawn)) || (!spawn.nm && spawnFits(spawn, lo, hi)))
        {
            // The level window is soloGaps. The death book is not: one death must not move this to the auction.
            return true;
        }
    }
    return false;
}

// A loaded HELM point whose table drop is this item, skipping a zone whose aggro floor is more than 5 above the bot.
auto gatherSupply(CCharEntity* PChar, const uint16 itemId) -> std::optional<SupplySpot>
{
    if (PChar == nullptr || itemId == 0 || helmdata::kDrops.empty())
    {
        return std::nullopt;
    }
    const int   level = static_cast<int>(PChar->GetMLevel());
    const auto& spots = helmSpots();
    struct ByItem
    {
        auto operator()(const helmdata::Drop& row, const uint16 id) const -> bool
        {
            return row.item < id;
        }
        auto operator()(const uint16 id, const helmdata::Drop& row) const -> bool
        {
            return id < row.item;
        }
    };
    const auto range = std::equal_range(helmdata::kDrops.begin(), helmdata::kDrops.end(), itemId, ByItem{});
    SupplySpot chosen{};
    int        bestRank = 99;
    bool       found    = false;
    for (auto it = range.first; it != range.second; ++it)
    {
        const auto& drop = *it;
        if (drop.floor != 0 && static_cast<int>(drop.floor) > level + 5)
        {
            continue;
        }
        if (afterEra(drop.zone))
        {
            continue;
        }
        const auto* kind = helmByKind(drop.kind);
        if (kind == nullptr)
        {
            continue;
        }
        bool loaded = false;
        for (const auto& spot : spots)
        {
            if (static_cast<uint16>(spot.zone) == drop.zone && spot.pointName != nullptr && std::string_view(spot.pointName) == kind->name)
            {
                loaded = true;
                break;
            }
        }
        if (!loaded)
        {
            continue;
        }
        const auto zone = static_cast<xi::ZoneId>(drop.zone);
        const int  rank = zoneRank(PChar->getZone(), zone);
        if (!found || rank < bestRank)
        {
            found       = true;
            bestRank    = rank;
            chosen.zone = zone;
            chosen.kind = drop.kind;
            chosen.tool = kind->tool;
        }
    }
    if (!found)
    {
        return std::nullopt;
    }
    return chosen;
}

auto farmSupplyZone(CCharEntity* PChar, const uint16 itemId) -> std::optional<xi::ZoneId>
{
    if (PChar == nullptr || itemId == 0)
    {
        return std::nullopt;
    }
    const int  level = static_cast<int>(PChar->GetMLevel());
    const auto gaps  = soloGaps(PChar);
    // Supply asks where the farm would stand. A death does not move that zone.
    const auto place = pickFarmPlace(PChar, itemId, level, gaps.first, gaps.second);
    if (!place)
    {
        return std::nullopt;
    }
    return place->zone;
}

auto tableCampActive(const CCharEntity* PChar) -> bool
{
    if (!campTableOn() || PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == nullptr)
    {
        return false;
    }
    const auto* stay = stayOf(PChar->PParty->GetLeader()->id);
    return stay != nullptr && stay->active && stay->index < camps::kCamps.size();
}

auto tableSpotOf(const CCharEntity* PChar) -> std::optional<camps::Spot>
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == nullptr)
    {
        return std::nullopt;
    }
    auto* PLead = PChar->PParty->GetLeader();
    const auto* stay = stayOf(PLead->id);
    if (stay == nullptr || stay->spotId == 0 || PLead->loc.zone == nullptr)
    {
        return std::nullopt;
    }
    const auto spot = campSpotById(stay->spotId);
    if (!spot || PLead->getZone() != static_cast<xi::ZoneId>(spot->zone))
    {
        return std::nullopt;
    }
    return spot;
}

auto tableSpotCenter(const CCharEntity* PChar) -> std::optional<position_t>
{
    if (const auto spot = tableSpotOf(PChar))
    {
        return spot->center;
    }
    return std::nullopt;
}

auto tableSpotRadius(const CCharEntity* PChar) -> float
{
    if (const auto spot = tableSpotOf(PChar))
    {
        return spot->radius;
    }
    return 0.0f;
}

auto campPreferredMob(const CCharEntity* PChar, const CMobEntity* PMob) -> bool
{
    if (!tableCampActive(PChar) || PMob == nullptr)
    {
        return false;
    }
    // S415 R35: the row's families inside the stay's prey window (partyPreyFit; PARTY_LOCAL_FIRST off: the average +1..+5).
    // S415 R35b: the narrow camp window (mobRanks): preference ranks; liveness is the pull window (mobFits).
    const auto* stay = stayOf(PChar->PParty->GetLeader()->id);
    if (stay == nullptr || !preywin::mobRanks(stay->fit, static_cast<int>(PMob->GetMLevel()), packedMob(PMob)))
    {
        return false;
    }
    return matchesTargets(PMob, camps::kCamps[stay->index].targets);
}

auto takeMoveOffer(const std::string& text, CCharEntity* PSpeaker) -> bool
{
    if (!campTableOn() || PSpeaker == nullptr || isPoolChar(PSpeaker->id) || PSpeaker->PParty == nullptr || !isMoveOnLine(text))
    {
        return false;
    }
    auto* PLead = dynamic_cast<CCharEntity*>(PSpeaker->PParty->GetLeader());
    if (PLead != nullptr)
    {
        recruitFor(PLead);
    }
    auto* stay = PLead != nullptr ? stayOf(PLead->id) : nullptr;
    if (PLead == nullptr || stay == nullptr || !stay->offered || !stay->pin)
    {
        return false;
    }
    stay->go = true;
    markDepart(PLead);
    return true;
}

void dropOuting(const uint32 charId)
{
    uint32 key = 0;
    if (const auto it = outings.find(charId); it != outings.end())
    {
        key = it->second.campKey;
    }
    outings.erase(charId);
    noteOutingZones();
    // A member dropping their own walk does not drop the party's camp. The leader does.
    releaseSoloSpot(charId);
    if (!leadsItsParty(charId))
    {
        return;
    }
    const auto partyId = ownerPartyId(charId);
    if (partyId != 0 && campKeyForParty(partyId) != 0)
    {
        forgetCamp(partyId);
        return;
    }
    if (key != 0)
    {
        dropCampKey(key);
    }
}

void noteRecruitChanged()
{
    recruitShapeDirty = true;
    // recruitNamed's set is the invite lists of leaders that still have a row.
    noteInvitesChanged();
}

auto recruitLeadersIn(const xi::ZoneId zone) -> const std::vector<uint32>&
{
    ensureRecruitShape();
    static const std::vector<uint32> none;
    const auto                       it = recruitLeadersByZone.find(static_cast<uint16>(zone));
    return it == recruitLeadersByZone.end() ? none : it->second;
}

auto partySpread() -> int
{
    return static_cast<int>(bots::settingOr<uint32>("bots.PARTY_LEVEL_SPREAD", 3));
}

// The whole party stays inside the window centred on the leader's level at the start, and no wider than twice the spread.
auto fitsBand(const int center, const int lo, const int hi, const int level) -> bool
{
    const int spread = partySpread();
    const int gap    = level > center ? level - center : center - level;
    if (gap > spread)
    {
        return false;
    }
    if (lo > hi)
    {
        return true;
    }
    return std::max(hi, level) - std::min(lo, level) <= spread * 2;
}

// Classic meeting places. Positions are zone-line arrivals and the Lower Jeuno / Whitegate auction counters
// (server zone.yaml and npcs.yaml). A bot already standing in one of a band's zones stays there.
struct MeetBand
{
    uint8      lo{};
    uint8      hi{};
    uint16     town{};
    position_t at{};
    uint16     door{};
    uint16     door2{};
    bool       windy{}; // Mhaura, only when this nation is still on the dunes band
};

const std::array<MeetBand, 6> kMeetBands{ {
    MeetBand{ 10, 18, 248, { 57.496f, -15.273f, 20.229f, 0, 60 }, 103, 0, false },    // Selbina (Valgeir), Valkurm entrance
    MeetBand{ 12, 18, 249, { -47.161f, -4.096f, 35.298f, 0, 61 }, 118, 0, true },     // Mhaura (Pikini-Mikini), Buburimu entrance
    MeetBand{ 18, 31, 245, { -16.089f, -0.101f, -32.041f, 0, 250 }, 126, 0, false },   // Lower Jeuno, Qufim entrance
    MeetBand{ 32, 49, 245, { -16.089f, -0.101f, -32.041f, 0, 250 }, 197, 200, false }, // Lower Jeuno, Crawlers' Nest and Garlaige
    MeetBand{ 50, 64, 245, { -16.089f, -0.101f, -32.041f, 0, 250 }, 0, 0, false },
    MeetBand{ 65, 75, 50, { -137.709f, -6.999f, 73.858f, 0, 127 }, 0, 0, false },      // Aht Urhgan Whitegate
} };

auto bandHolds(const MeetBand& band, const xi::ZoneId zone) -> bool
{
    const auto id = static_cast<uint16>(zone);
    return id != 0 && (id == band.town || id == band.door || (band.door2 != 0 && id == band.door2));
}

auto meetFrom(const MeetBand& band) -> PartyMeet
{
    PartyMeet meet;
    meet.town  = static_cast<xi::ZoneId>(band.town);
    meet.door  = static_cast<xi::ZoneId>(band.door);
    meet.door2 = static_cast<xi::ZoneId>(band.door2);
    meet.spot  = Place{ meet.town, band.at };
    return meet;
}

auto partyMeetFor(const uint8 level, const uint8 nation, const xi::ZoneId here) -> PartyMeet
{
    const auto lv = level > 75 ? static_cast<uint8>(75) : level;
    const MeetBand* stayed = nullptr;
    const MeetBand* windy  = nullptr;
    const MeetBand* best   = nullptr;
    for (const auto& band : kMeetBands)
    {
        if (lv < band.lo || lv > band.hi)
        {
            continue;
        }
        if (bandHolds(band, here) && (stayed == nullptr || band.lo >= stayed->lo))
        {
            stayed = &band;
        }
        if (band.windy)
        {
            windy = &band;
        }
        else if (best == nullptr || band.lo >= best->lo)
        {
            best = &band;
        }
    }
    // Stay only on the highest band that contains this level. A lower band that also
    // holds the zone (an 18 still standing in Selbina or Valkurm) does not win.
    if (stayed != nullptr && (best == nullptr || stayed->lo >= best->lo))
    {
        return meetFrom(*stayed);
    }
    if (nation == 2 && windy != nullptr && lv < 18)
    {
        return meetFrom(*windy);
    }
    if (best != nullptr)
    {
        return meetFrom(*best);
    }
    return {};
}

auto partyMeetZone(const xi::ZoneId zone, const PartyMeet& meet) -> bool
{
    const auto id = static_cast<uint16>(zone);
    if (id == 0)
    {
        return false;
    }
    return zone == meet.town || zone == meet.door || (static_cast<uint16>(meet.door2) != 0 && zone == meet.door2);
}

// Starter fields, plus San d'Oria, Bastok, and Windurst (230-242). Jeuno, Selbina, Mhaura, and Whitegate are not these.
auto partyQuietZone(const xi::ZoneId zone) -> bool
{
    if (inStartingArea(zone))
    {
        return true;
    }
    const auto id = static_cast<uint16>(zone);
    return id >= 230 && id <= 242;
}

auto partyBandCenter(const CCharEntity* PChar) -> int
{
    if (PChar == nullptr)
    {
        return 1;
    }
    int live = std::max(1, static_cast<int>(PChar->GetMLevel()));
    if (PChar->PParty != nullptr)
    {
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
        if (n > 0)
        {
            // Same rounding as averageLevel. Truncating 59/6 to 9 kept a party of five level 10s under the city rules.
            live = std::max(1, (sum + n / 2) / n);
        }
    }
    // The stored centre is the band the party is filling. A party that formed under 10 and is still
    // under 10 keeps it. Once the members have reached a band, the level they are now is the centre.
    if (const auto* rec = recruitFor(PChar); rec != nullptr && rec->center > 0)
    {
        const int stored = static_cast<int>(rec->center);
        if (stored >= 10 || live < 10)
        {
            return stored;
        }
    }
    return live;
}

auto partyBandRange(const int center) -> std::pair<int, int>
{
    // LC: the band follows LEVEL_CAP. The center is clamped first, and the high end is never below the low end.
    const int spread = partySpread();
    const int cap    = std::max(1, static_cast<int>(levelCap()));
    const int mid    = std::min(center, cap);
    const int lo     = std::max(1, mid - spread);
    return { lo, std::max(lo, std::min(cap, mid + spread)) };
}

// A camp-table row for this level, skipping starter fields and the three solo plateaus.
auto partyCampMatches(const int level, const xi::ZoneId zone) -> bool
{
    const auto id = static_cast<uint16>(zone);
    // Zone 0 is not a camp. partyCampZone already refuses starter fields and the three plateaus.
    if (id == 0 || !partyCampZone(id))
    {
        return false;
    }
    for (const auto& row : camps::kCamps)
    {
        if (row.zone == id && level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi))
        {
            return true;
        }
    }
    return false;
}

auto partyStrangerZone(const CCharEntity* PLeader, const xi::ZoneId zone) -> bool
{
    if (PLeader == nullptr || partyQuietZone(zone))
    {
        return false;
    }
    const int center = partyBandCenter(PLeader);
    if (center < 10)
    {
        return false;
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PLeader->profile.nation));
    const auto lv     = static_cast<uint8>(std::min(75, center));
    // The nation's own town and doors. Passing the zone under test would let a Sandoria
    // party treat Mhaura as its gathering spot, because that band's low end is higher.
    const auto meet = partyMeetFor(lv, nation, xi::ZoneId{});
    if (partyMeetZone(zone, meet))
    {
        return true;
    }
    // Stay only in the leader's own zone, and only when that zone's band is the one partyMeetFor keeps.
    if (PLeader->loc.zone != nullptr && zone == PLeader->getZone() && partyMeetZone(zone, partyMeetFor(lv, nation, zone)))
    {
        return true;
    }
    return partyCampMatches(center, zone);
}

// The player's zone, not every camp row for the band. A party in Selbina does not tell someone
// standing in another zone that merely has a level-10 row. The leader still has to be somewhere
// this band may ask from, so a party in a starter field stays quiet.
auto partySeekerZone(const CCharEntity* PLeader, const xi::ZoneId zone) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || partyQuietZone(zone) || partyBandCenter(PLeader) < 10)
    {
        return false;
    }
    // The leader has to be at the band's gathering spot or camp, or at the camp this party picked
    // (a findCamps spot has no kCamps row, so partyStrangerZone alone refuses it).
    if (!partyStrangerZone(PLeader, PLeader->getZone()) && !partyAtOwnCamp(PLeader))
    {
        return false;
    }
    if (const auto* rec = recruitFor(PLeader); rec != nullptr)
    {
        const auto listed = [&](const xi::ZoneId meet)
        {
            return static_cast<uint16>(meet) != 0 && zone == meet;
        };
        const bool camp = (rec->atCamp || rec->campAvg > 0) && zone == rec->zone;
        // The stored meet zones follow the centre the row was opened at. A party that has since reached
        // a higher band (and kept its row: a player, an errand) also gathers where that live band does.
        const auto live = partyMeetFor(static_cast<uint8>(std::min(75, partyBandCenter(PLeader))),
                                       static_cast<uint8>(static_cast<std::size_t>(PLeader->profile.nation)), xi::ZoneId{});
        return listed(rec->meetTown) || listed(rec->meetDoor) || listed(rec->meetDoor2) || listed(live.town) || camp;
    }
    return zone == PLeader->getZone();
}

// Standing in the camp startHeadOut already stored. partyStrangerZone only accepts a kCamps row,
// so a findCamps spot would be pointed back at the town on the tick the walk ends.
auto partyAtOwnCamp(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    const auto* rec = recruitFor(PChar);
    // A row marked at camp with no average (an alliance kept after its player left) is at its camp too.
    if (rec == nullptr || rec->farm || (rec->campAvg == 0 && !rec->atCamp) || PChar->getZone() != rec->zone)
    {
        return false;
    }
    const auto id = static_cast<uint16>(rec->zone);
    // partyCampZone refuses starter fields and the three solo plateaus. Zone 0 is not a camp.
    // Cities stay quiet through partyQuietZone, which partyCampZone itself allows.
    return id != 0 && partyCampZone(id) && !partyQuietZone(rec->zone);
}

// True when a real player is in this party. The band walk does not take them out of the player's zone.
auto partyHoldsPlayer(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    return realInParty(PChar->PParty);
}

void holdPartyToBand(Bot& bot, CCharEntity* PChar)
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return;
    }
    if (bot.headingOut || bot.returnUntil != timer::time_point{} || bot.withPlayer || bot.egFarm || bot.egSit || bot.mission || bot.hourglass || bot.bag)
    {
        return;
    }
    if (partyHoldsPlayer(PChar))
    {
        return;
    }
    // A hunt already wrote the NM zone onto the row. The town walk would replace it while the party waits to leave.
    if (haremLeading(PChar->id))
    {
        return;
    }
    const int band = partyBandCenter(PChar);
    if (band < 10)
    {
        return;
    }
    // Formed under 10 and since reached the band: shouts and invites read the stored centre.
    if (auto* rec = recruitFor(PChar); rec != nullptr && !rec->farm && rec->center > 0 && rec->center < 10)
    {
        rec->center = static_cast<uint8>(std::min(75, band));
        applyMeetZones(*rec, PChar);
        noteRecruitChanged();
    }
    // Already in a gathering zone, or in the camp this party picked (including a findCamps spot with no table row).
    if (partyStrangerZone(PChar, PChar->getZone()) || partyAtOwnCamp(PChar))
    {
        // A dropped hunt can leave the row pointing at its old NM zone (a starter field). Standing in a
        // gathering zone, keep the party here: otherwise the recruit yank walks it back out to that zone.
        if (auto* rec = recruitFor(PChar); rec != nullptr && !rec->farm && rec->zone != PChar->getZone() && !rec->atCamp && rec->campAvg == 0 &&
                                           !partyStrangerZone(PChar, rec->zone))
        {
            rec->zone  = PChar->getZone();
            rec->spot  = PChar->loc.p;
            rec->since = timer::now();
            applyMeetZones(*rec, PChar);
            noteRecruitChanged();
        }
        return;
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    const auto center = static_cast<uint8>(std::min(75, band));
    // Empty `here` so a lower band that also contains the level (an 18 still in Selbina) does not win.
    const auto meet = partyMeetFor(center, nation, xi::ZoneId{});
    if (static_cast<uint16>(meet.town) == 0)
    {
        return;
    }
    // No row: this party was not opened by formParties. Creating one here starts the short-party
    // disband and ignores the leader's cooldown. A farm row is that farm's camp, not the town.
    auto* rec = recruitFor(PChar);
    if (rec == nullptr || rec->farm || rec->zone == meet.town)
    {
        return;
    }
    rec->zone    = meet.town;
    rec->spot    = meet.spot.pos;
    rec->atCamp  = false;
    rec->depart  = false;
    rec->campAvg = 0;
    rec->since   = timer::now();
    applyMeetZones(*rec, PChar);
    noteRecruitChanged();
}

// Three failed walks, then the gather waits out the hop cap (MEET_FIX: travels instead). formParties would set the meet again in a few seconds.
namespace
{
// kPartyMeetFails is in bot_meet.h.
struct MeetGiveUp
{
    uint8             fails{};
    timer::time_point until{};
    bool              startLogged{}; // one "meet walk starts" per assignment
    MeetHopClock      noHop{};       // MEET_FIX: wall time with no hop list in hand (ten minutes travel()s), and in the search queue (three)
    const char*       waitWhy{};     // MEET_FIX: the "meet waiting:" reason already logged; a literal
};

auto meetGiveUps() -> std::map<uint32, MeetGiveUp>&
{
    static std::map<uint32, MeetGiveUp> rows;
    return rows;
}

// A shop, fish, craft, auction, bazaar, or farm trip. Mission, hourglass, and bag are the caller's.
auto tripOwnsBot(const Bot& bot) -> bool
{
    return bot.shop || bot.fishing || bot.crafting || bot.auction || bot.bazaar || bot.activity == Activity::Farm ||
           bot.activity == Activity::Gather || bot.activity == Activity::Fish || bot.activity == Activity::Craft ||
           bot.activity == Activity::Bazaar || bot.activity == Activity::Auction;
}
} // namespace

void setPartyMeet(Bot& bot, const Place& spot)
{
    // S415 R1: a pinned ZONE_PRESENCE fill with no party is not walked to a band town.
    if (auto* PSelf = bot.entity(); PSelf != nullptr && PSelf->PParty == nullptr && presencePinned(bot, timer::now()) != 0)
    {
        return;
    }
    // A level-75 Sage stays where it helps from; it does not walk to a party meet.
    // A city-group bot parties in its own city: a meet outside it (Whitegate for 65-75) and the cohort walk home
    // ping-ponged Cyrha between Whitegate and Lower Jeuno all day.
    if (static_cast<uint16>(spot.zone) == 0 || sageFull(bot) || (botCohort(bot) != 0 && !cohortGathered(botCohort(bot), spot.zone)))
    {
        return;
    }
    if (const auto it = meetGiveUps().find(bot.charId); it != meetGiveUps().end() && it->second.until != timer::time_point{} && timer::now() < it->second.until)
    {
        return;
    }
    if (bot.partyMeet && bot.partyMeet->zone == spot.zone)
    {
        return;
    }
    if (bot.partyMeet)
    {
        endRoute(bot.charId);
    }
    bot.partyMeet = spot;
    // A new assignment. The no-hop clock and the log lines start again. fails and until are 225ec8d's.
    auto& give       = meetGiveUps()[bot.charId];
    give.startLogged = false;
    give.noHop       = {};
    give.waitWhy     = nullptr;
    // MEET_FIX: the no-hop clock runs from the assignment, not from the first visit to the walk.
    if (meetFixOn())
    {
        meetClockStart(give.noHop, static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(timer::now().time_since_epoch()).count()));
    }
    if (auto* PChar = bot.entity())
    {
        ShowInfoFmt("bots: {} heads to {} to form a party (level {})", bot.name, campZoneText(PChar, spot.zone), static_cast<int>(PChar->GetMLevel()));
    }
}

void retargetPartyMeet(Bot& bot)
{
    // A presence fill owns the walk. Retargeting the meet would send them back to the band town.
    // S415 R1: so does a fill that arrived and is still inside its stay.
    if (zonePresenceOn() && (bot.presenceZone != 0 || presencePinned(bot, timer::now()) != 0))
    {
        return;
    }
    if (!bot.partyMeet)
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr)
    {
        return;
    }
    // The same trips formParties and onPartyMeet leave alone. setPartyMeet and clearPartyMeet
    // both call endRoute, and that route belongs to the farm, shop, or mission, not the meet.
    const bool busy = tripOwnsBot(bot);
    if (busy || bot.mission || bot.hourglass || bot.bag)
    {
        return;
    }
    const auto level     = static_cast<uint8>(std::min(75, static_cast<int>(PChar->GetMLevel())));
    const auto soloBelow = soloBelowLevel();
    // Under 10 there is no band. Under SOLO_BELOW, formParties will not take them, and a meet
    // set here is what the next pass skips without clearing.
    if (level < 10 || (soloBelow > 0 && static_cast<uint32>(level) < soloBelow))
    {
        clearPartyMeet(bot);
        return;
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    const auto meet   = partyMeetFor(level, nation, PChar->getZone());
    if (static_cast<uint16>(meet.spot.zone) == 0)
    {
        return;
    }
    // Already somewhere this band accepts. A door is not a walk into town: the next formParties
    // pass would clear it. Still inside the town, the walk to the stand stays.
    if (partyMeetZone(PChar->getZone(), meet))
    {
        if (!(bot.partyMeet && PChar->getZone() == bot.partyMeet->zone))
        {
            clearPartyMeet(bot);
        }
        return;
    }
    // This process does not run that town. travel() there would repeat every tick.
    if (splitMode() && !zoneLocal(meet.spot.zone))
    {
        clearPartyMeet(bot);
        return;
    }
    setPartyMeet(bot, meet.spot);
}

void clearPartyMeet(Bot& bot)
{
    if (!bot.partyMeet)
    {
        return;
    }
    endRoute(bot.charId);
    bot.partyMeet.reset();
}

void applyMeetZones(PartyRecruit& rec, const CCharEntity* PChar)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    const auto meet   = partyMeetFor(rec.center, nation, rec.zone);
    rec.meetTown      = meet.town;
    rec.meetDoor      = meet.door;
    rec.meetDoor2     = meet.door2;
}

void beginRecruit(CCharEntity* PLeader, const timer::time_point now)
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return;
    }
    PartyRecruit rec;
    rec.leaderId   = PLeader->id;
    rec.partyId    = PLeader->PParty != nullptr ? PLeader->PParty->GetPartyID() : 0;
    rec.center     = static_cast<uint8>(PLeader->GetMLevel());
    rec.zone       = PLeader->getZone();
    rec.spot       = PLeader->loc.p;
    rec.since      = now;
    rec.nextInvite = now;
    // S415 R29 (6): a row begun while the leader bot is on a mission trip (a cohort or battlefield party forming) is not a
    // camp party's: onMission does not drop the leader's trip for it.
    if (const auto* who = missionBot(PLeader->id); who != nullptr && who->mission)
    {
        rec.onTrip = true;
    }
    applyMeetZones(rec, PLeader);
    recruits[PLeader->id] = rec;
    releaseSoloSpot(PLeader->id);
    releaseCampParty(PLeader->PParty != nullptr ? PLeader->PParty->GetPartyID() : 0, PLeader->id);
    noteRecruitChanged();
}

void endRecruit(const uint32 leaderId, const timer::time_point now)
{
    const auto partyId = [&]() -> uint32
    {
        if (const auto* rec = recruitByLeader(leaderId); rec != nullptr && rec->partyId != 0)
        {
            return rec->partyId;
        }
        return ownerPartyId(leaderId);
    }();
    recruits.erase(leaderId);
    noteRecruitChanged();
    departSoon.erase(leaderId);
    departRefused.erase(leaderId);
    releaseSoloSpot(leaderId);
    releaseCampParty(partyId, leaderId);
    const auto minutes = bots::settingOr<uint32>("bots.PARTY_RECRUIT_MINUTES", 20);
    leadCooldown[leaderId] = now + std::chrono::minutes(minutes == 0 ? 1 : minutes);
}

void dropRecruit(const uint32 charId)
{
    // A member has no recruit row. Handoff still calls this, and that member is still in the party.
    // Only the owner of the row may drop the party's claim and stay.
    uint32     partyId = 0;
    const bool owns    = recruitByLeader(charId) != nullptr;
    if (owns)
    {
        if (const auto* rec = recruitByLeader(charId); rec->partyId != 0)
        {
            partyId = rec->partyId;
        }
        else
        {
            partyId = ownerPartyId(charId);
        }
    }
    recruits.erase(charId);
    noteRecruitChanged();
    departSoon.erase(charId);
    departRefused.erase(charId);
    releaseSoloSpot(charId);
    if (!owns)
    {
        return;
    }
    releaseCampParty(partyId, charId);
}

auto leaderCooling(const uint32 charId, const timer::time_point now) -> bool
{
    const auto it = leadCooldown.find(charId);
    if (it == leadCooldown.end())
    {
        return false;
    }
    if (now >= it->second)
    {
        leadCooldown.erase(it);
        return false;
    }
    return true;
}

auto recruitLeaderIds() -> std::vector<uint32>
{
    std::vector<uint32> ids;
    ids.reserve(recruits.size());
    for (const auto& [id, rec] : recruits)
    {
        ids.push_back(id);
    }
    return ids;
}

auto recruitByLeader(const uint32 leaderId) -> PartyRecruit*
{
    const auto it = recruits.find(leaderId);
    return it != recruits.end() ? &it->second : nullptr;
}

// The row is this character's when they are still the solo recruiter, or still in its party.
// A leader who already left keeps the key until formParties moves it, and must not be handed the old party.
auto attached(const CCharEntity* PChar, const PartyRecruit& rec) -> bool
{
    if (PChar->PParty == nullptr)
    {
        return rec.partyId == 0 && rec.leaderId == PChar->id;
    }
    if (rec.partyId != 0 && rec.partyId == PChar->PParty->GetPartyID())
    {
        return true;
    }
    const auto* PLeader = PChar->PParty->GetLeader();
    return PLeader != nullptr && rec.leaderId == PLeader->id;
}

void clearTripMarks(const uint32 leaderId)
{
    if (const auto it = recruits.find(leaderId); it != recruits.end())
    {
        it->second.onTrip = false;
    }
    clearPullTripMark(leaderId);
}

auto recruitFor(const CCharEntity* PChar) -> PartyRecruit*
{
    if (PChar == nullptr)
    {
        return nullptr;
    }
    if (auto it = recruits.find(PChar->id); it != recruits.end())
    {
        if (!attached(PChar, it->second))
        {
            if (PChar->PParty == nullptr)
            {
                return nullptr;
            }
        }
        else
        {
            if (PChar->PParty != nullptr)
            {
                adoptPartyId(it->second, PChar->PParty->GetPartyID(), PChar);
            }
            return &it->second;
        }
    }
    if (PChar->PParty == nullptr)
    {
        return nullptr;
    }

    const auto partyId = PChar->PParty->GetPartyID();
    auto*      PLeader = PChar->PParty->GetLeader();
    // Smallest leader key that is this party or this leader. recruitPartyLeader is that row.
    ensureRecruitShape();
    auto pick = recruits.end();
    {
        uint32 first = 0;
        bool   have  = false;
        if (partyId != 0)
        {
            if (const auto at = recruitPartyLeader.find(partyId); at != recruitPartyLeader.end())
            {
                first = at->second;
                have  = true;
            }
        }
        if (PLeader != nullptr && recruits.contains(PLeader->id) && (!have || PLeader->id < first))
        {
            first = PLeader->id;
            have  = true;
        }
        if (have)
        {
            pick = recruits.find(first);
        }
    }
    const auto indexed = [&](const std::map<uint32, PartyRecruit>::iterator it) -> bool
    {
        if (it == recruits.end())
        {
            return false;
        }
        const bool sameParty = it->second.partyId != 0 && it->second.partyId == partyId;
        const bool sameLead  = PLeader != nullptr && it->first == PLeader->id;
        return sameParty || sameLead;
    };
    // SetLeader replaces the party id. The camp row is still keyed by a member, so the lookup is the
    // party, not the recruit map. The smallest key is the row the old walk stopped on.
    auto heldCamp = recruits.end();
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr)
        {
            continue;
        }
        const auto it = recruits.find(member->id);
        if (it == recruits.end() || it->second.partyId == 0 || it->second.partyId == partyId)
        {
            continue;
        }
        if (heldCamp == recruits.end() || it->first < heldCamp->first)
        {
            heldCamp = it;
        }
    }
    if (heldCamp != recruits.end())
    {
        pick = heldCamp;
    }
    else if (!indexed(pick))
    {
        pick = recruits.end();
    }
    if (pick == recruits.end())
    {
        bindCampFromParty(PChar);
        return nullptr;
    }
    auto it = pick;
    if (PLeader != nullptr && it->first != PLeader->id && PChar->id == PLeader->id)
    {
        const auto oldId    = it->first;
        const auto oldParty = it->second.partyId;
        auto       node     = recruits.extract(it);
        node.key()             = PLeader->id;
        node.mapped().leaderId = PLeader->id;
        node.mapped().partyId  = partyId;
        auto inserted          = recruits.insert(std::move(node));
        noteRecruitChanged();
        // The camp key does not change. Only the party id that names it does.
        retargetCamp(oldParty, partyId, PChar);
        if (campKeyForParty(partyId) == 0)
        {
            bindCampFromParty(PChar);
        }
        if (!inserted.inserted)
        {
            // That leader already has a row. Put this party back on its old key.
            inserted.node.key() = oldId;
            auto restored       = recruits.insert(std::move(inserted.node));
            return restored.inserted ? &restored.position->second : &inserted.position->second;
        }
        if (const auto tried = departRefused.find(oldId); tried != departRefused.end())
        {
            // Copy first. operator[] can rehash, and erase on that iterator would be wrong.
            const uint8 count = tried->second;
            departRefused.erase(oldId);
            departRefused[PLeader->id] = count;
        }
        // The new leader still needs the spot on their own walk. The party walk stays under the camp key.
        if (const auto walk = outings.find(oldId); walk != outings.end())
        {
            const auto have = outings.find(PLeader->id);
            if (have == outings.end() || have->second.spotId == 0)
            {
                outings[PLeader->id] = walk->second;
            }
            noteOutingZones();
        }
        return &inserted.position->second;
    }
    adoptPartyId(it->second, partyId, PChar);
    return &it->second;
}

void recruitInvited(const uint32 leaderId, const timer::time_point now)
{
    if (auto* rec = recruitByLeader(leaderId))
    {
        rec->nextInvite = now + std::chrono::seconds(4);
    }
}

void askHeadOut(CCharEntity* PMember)
{
    if (PMember == nullptr)
    {
        return;
    }
    if (auto* rec = recruitFor(PMember))
    {
        noteDepartAsked(rec->leaderId != 0 ? rec->leaderId : PMember->id);
        rec->depart = true;
        return;
    }
    if (PMember->PParty != nullptr && PMember->PParty->GetLeader() != nullptr)
    {
        noteDepartAsked(PMember->PParty->GetLeader()->id);
        departSoon.insert(PMember->PParty->GetLeader()->id);
    }
}

void emote(Bot& bot, PacketSystem& packets, const xi::Emote emote, const CBaseEntity* PTarget)
{
    auto  packet       = makePacket<GP_CLI_COMMAND_MOTION>();
    auto* motion       = packet->as<GP_CLI_COMMAND_MOTION>();
    // No target for an emote at nobody: aimed at itself it reads "looks at <name>".
    motion->UniqueNo   = PTarget != nullptr ? PTarget->id : 0;
    motion->ActIndex   = PTarget != nullptr ? PTarget->targid : 0;
    motion->Number     = static_cast<uint8_t>(emote);
    motion->Mode       = static_cast<uint8_t>(xi::EmoteMode::All);
    send(bot, packets, *packet);
}

void setSitting(Bot& bot, PacketSystem& packets, const bool sitting)
{
    auto packet                            = makePacket<GP_CLI_COMMAND_SIT>();
    packet->as<GP_CLI_COMMAND_SIT>()->Mode = static_cast<uint32_t>(sitting ? GP_CLI_COMMAND_SIT_MODE::On : GP_CLI_COMMAND_SIT_MODE::Off);
    send(bot, packets, *packet);
    bot.sitting = sitting;
}

auto Bot::entity() const -> CCharEntity*
{
    return session ? session->PChar.get() : nullptr;
}

void send(Bot& bot, PacketSystem& packets, CBasicPacket& packet)
{
    auto*      PChar = bot.entity();
    const auto type  = packet.getType();
    packets.dispatch(type, bot.session.get(), PChar, packet);
    PChar->flushEquipChanges();
    // Joining, leaving, kicking, or breaking a party changes the alliance answer for the rest of the think.
    const auto accept = type == static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_SOLICIT_RES) &&
                        packet.as<GP_CLI_COMMAND_GROUP_SOLICIT_RES>()->Res == static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_SOLICIT_RES_RES::Accept);
    if (accept || type == static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_LEAVE) ||
        type == static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_BREAKUP) ||
        type == static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_GROUP_STRIKE))
    {
        forgetAllianceLook();
    }
}

void castSpell(Bot& bot, PacketSystem& packets, const SpellID spellId, const CBaseEntity* PTarget)
{
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::CastMagic, PTarget, static_cast<uint32>(spellId));
}

void useAbility(Bot& bot, PacketSystem& packets, const uint16 abilityId, const CBaseEntity* PTarget)
{
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::JobAbility, PTarget, abilityId);
}

// An item from the inventory on a target; false when the bot has none.
auto useItem(Bot& bot, PacketSystem& packets, const uint16 itemId, const CBaseEntity* PTarget) -> bool
{
    auto*      PChar = bot.entity();
    const auto slot  = PChar->getStorage(xi::Container::Inventory)->SearchItem(itemId);
    if (slot == ERROR_SLOTID)
    {
        return false;
    }

    auto  packet            = makePacket<GP_CLI_COMMAND_ITEM_USE>();
    auto* use               = packet->as<GP_CLI_COMMAND_ITEM_USE>();
    use->UniqueNo           = PTarget->id;
    use->ActIndex           = PTarget->targid;
    use->PropertyItemIndex  = slot;
    use->Category           = static_cast<uint32>(xi::Container::Inventory);
    send(bot, packets, *packet);
    return true;
}

void rangedAttack(Bot& bot, PacketSystem& packets, const CBaseEntity* PTarget)
{
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Shoot, PTarget);
}

void engage(Bot& bot, PacketSystem& packets, const CBaseEntity* PTarget)
{
    if (throttle(bot, kAttackKey, PTarget->id, std::chrono::seconds(3), timer::now()))
    {
        sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Attack, PTarget);
    }
}

void disengage(Bot& bot, PacketSystem& packets)
{
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, bot.entity());
}

// The path's waypoints are private, so the bot's own position is the part of the walk that can be seen.
// A closed door within 3 yalms, and still ahead, is clicked with the same talk packet a client sends.
// A script, an elevator door, or a door that cannot be targeted is left shut: those clicks start a cutscene,
// take gil, or fight the lift. One click per bot every 5 seconds. It stands until the animation opens, or two seconds pass.
namespace
{

constexpr float  kDoorReach = 3.0f;
constexpr auto   kDoorGap   = std::chrono::seconds(5);
constexpr auto   kDoorWait  = std::chrono::seconds(2);
constexpr uint32 kDoorKey   = 0xD1000;

auto holdDoor(Bot* route, PacketSystem* packets, CCharEntity* PChar, const position_t& pos, const timer::time_point tick) -> bool
{
    if (!settingOr<bool>("bots.DOORS", false) || route == nullptr || packets == nullptr || PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr)
    {
        return false;
    }

    const bool blocked = PChar->isDead() || PChar->isCrafting() || PChar->isFishing() || PChar->isMounted() || PChar->m_Costume != 0 ||
                         PChar->isInEvent() || PChar->isNpcLocked() || PChar->PAI->IsEngaged() ||
                         (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing));
    if (blocked)
    {
        route->doorWait     = 0;
        route->doorWaitTarg = 0;
        return false;
    }

    if (route->doorWait != 0)
    {
        auto*      PDoor = dynamic_cast<CNpcEntity*>(PChar->GetEntity(route->doorWaitTarg, TYPE_NPC));
        const bool gone  = PDoor == nullptr || PDoor->id != route->doorWait;
        const bool open  = !gone && PDoor->animation == xi::Animation::OpenDoor;
        const bool late  = tick - route->doorWaitFrom >= kDoorWait;
        if (gone || open || late)
        {
            route->doorWait     = 0;
            route->doorWaitTarg = 0;
        }
        else
        {
            return true;
        }
    }

    auto*       PZone = PChar->loc.zone;
    const float gx    = pos.x - PChar->loc.p.x;
    const float gz    = pos.z - PChar->loc.p.z;
    CNpcEntity* PBest = nullptr;
    float       best  = kDoorReach;
    PZone->ForEachNpc(
        [&](CNpcEntity* PNpc)
        {
            if (PNpc == nullptr || PNpc->status != xi::Status::Normal || PNpc->PAI == nullptr || !PNpc->PAI->IsSpawned() || PNpc->contentDisabled())
            {
                return;
            }
            if (PNpc->look.size != MODEL_DOOR || !PNpc->door_id || PNpc->animation != xi::Animation::CloseDoor || PNpc->GetUntargetable() || PNpc->alwaysRelevant())
            {
                return;
            }
            const float dist = distance(PChar->loc.p, PNpc->loc.p);
            if (dist > kDoorReach || (PBest != nullptr && dist >= best))
            {
                return;
            }
            const float dx = PNpc->loc.p.x - PChar->loc.p.x;
            const float dz = PNpc->loc.p.z - PChar->loc.p.z;
            if (dx * gx + dz * gz <= 0.0f)
            {
                return;
            }
            const auto filename = fmt::format("./scripts/zones/{}/npcs/{}.lua", PZone->getName(), PNpc->getName());
            if (luautils::getCachedFileFunction(filename, "onTrigger").valid() || blockSeaClick(*route, PNpc))
            {
                return;
            }
            best  = dist;
            PBest = PNpc;
        });
    if (PBest == nullptr || !throttle(*route, kDoorKey, 0, kDoorGap, tick))
    {
        return false;
    }

    const std::string& doorName = PBest->packetName.empty() ? PBest->getName() : PBest->packetName;
    ShowInfoFmt("bots: {} opens {} in {}", PChar->getName(), doorName, prettyName(PZone->getName()));
    sendAction(*route, *packets, GP_CLI_COMMAND_ACTION_ACTIONID::Talk, PBest);
    route->doorWait     = PBest->id;
    route->doorWaitTarg = PBest->targid;
    route->doorWaitFrom = tick;
    return true;
}

} // namespace

void walkTo(CCharEntity* PChar, const position_t& pos, const float within, const timer::time_point tick, const std::string_view what, Bot* route, PacketSystem* packets)
{
    if (holdDoor(route, packets, PChar, pos, tick))
    {
        return;
    }
    if (!pathGuard())
    {
        moveToward(PChar, pos, within, tick);
        return;
    }
    const auto goal = guardWalk(PChar, pos, within, tick, what);
    if (goal.take != WalkTake::Stop)
    {
        moveToward(PChar, goal.point, within, tick);
    }
}

void weaponSkill(Bot& bot, PacketSystem& packets, const uint16 skillId, const CBaseEntity* PTarget)
{
    sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::Weaponskill, PTarget, skillId);
}

// The same request setPos makes; the zone hands the bot over on its next tick.
// A zone another map process runs is not zoned here: that would disappear the bot with nowhere to land.
// This does not walk to a zone line and it is not a teleport spell. The character is placed at `pos`
// and the map moves them on the next zone tick (enterZone loads them there). Same path for a mission.

namespace
{

// float(7,3). 9999.999f is the largest value the column comparison uses.
constexpr float kCharsLimit = 9999.999f;

auto charsAxisOk(const float v) -> bool
{
    return std::isfinite(v) && std::fabs(v) <= kCharsLimit;
}

void zeroCharsAxis(float& v)
{
    if (!charsAxisOk(v))
    {
        v = 0.0f;
    }
}

// Axes zeroed so a later write fits the column. That value is not a place to stand: copying it
// puts the bot at the origin, and the next death does too. A later real home point differs, and is used.
auto synthesizedHome() -> std::map<uint32, position_t>&
{
    static std::map<uint32, position_t> homes;
    return homes;
}

auto homeSynthesized(const uint32 id, const position_t& home) -> bool
{
    const auto it = synthesizedHome().find(id);
    if (it == synthesizedHome().end())
    {
        return false;
    }
    if (it->second.x == home.x && it->second.y == home.y && it->second.z == home.z)
    {
        return true;
    }
    synthesizedHome().erase(it);
    return false;
}

} // namespace

auto positionOk(const position_t& pos) -> bool
{
    return std::isfinite(pos.x) && std::isfinite(pos.y) && std::isfinite(pos.z) && std::fabs(pos.x) <= 100000.0f && std::fabs(pos.y) <= 100000.0f &&
           std::fabs(pos.z) <= 100000.0f;
}

auto charsPosOk(const position_t& pos) -> bool
{
    return charsAxisOk(pos.x) && charsAxisOk(pos.y) && charsAxisOk(pos.z);
}

void noteBadPosition(CCharEntity* PChar, const position_t& pos, const char* source)
{
    if (PChar == nullptr || source == nullptr)
    {
        return;
    }
    static std::set<std::pair<uint32, std::string>> seen;
    if (!seen.emplace(PChar->id, source).second)
    {
        return;
    }
    ShowInfoFmt("bots: {} bad position <{},{},{}> from {}", PChar->getName(), pos.x, pos.y, pos.z, source);
}

auto keepPosition(CCharEntity* PChar, position_t& pos, xi::ZoneId& zone, const char* source) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    // positionOk is the ±100000 walk check. A saved y has to fit the chars column, or the handoff
    // and the zone save both refuse a height that check still allows.
    if (charsPosOk(pos))
    {
        return true;
    }
    noteBadPosition(PChar, pos, source);
    const auto& home = PChar->profile.home_point;
    // A home point zeroed to fit the column is not a destination. A real home point set later differs.
    if (homeSynthesized(PChar->id, home.p) || !charsPosOk(home.p))
    {
        return false;
    }
    pos = home.p;
    if (home.destination != xi::ZoneId::Unknown && static_cast<uint16>(home.destination) != 0)
    {
        zone = home.destination;
    }
    return true;
}

void repairPosition(CCharEntity* PChar, const char* source)
{
    if (PChar == nullptr)
    {
        return;
    }
    auto&      home       = PChar->profile.home_point;
    const bool homeWasBad = !charsPosOk(home.p);
    if (homeWasBad)
    {
        noteBadPosition(PChar, home.p, "home point");
    }

    const auto publish = [&]()
    {
        // The server homepoint copies this memory value. A zeroed home would send the next death to the origin.
        // In the home zone, keep the spot the bot is actually standing on. Otherwise zero only the bad axis
        // and remember those coordinates so they are never copied into loc.p.
        const bool here = PChar->loc.zone != nullptr && home.destination == PChar->getZone();
        const bool real = charsPosOk(PChar->loc.p) && (PChar->loc.p.x != 0.0f || PChar->loc.p.y != 0.0f || PChar->loc.p.z != 0.0f);
        if (here && real)
        {
            home.p.x        = PChar->loc.p.x;
            home.p.y        = PChar->loc.p.y;
            home.p.z        = PChar->loc.p.z;
            home.p.rotation = PChar->loc.p.rotation;
            synthesizedHome().erase(PChar->id);
            return;
        }
        zeroCharsAxis(home.p.x);
        zeroCharsAxis(home.p.y);
        zeroCharsAxis(home.p.z);
        synthesizedHome()[PChar->id] = home.p;
    };

    if (charsPosOk(PChar->loc.p))
    {
        if (homeWasBad)
        {
            publish();
        }
        return;
    }

    const position_t before = PChar->loc.p;
    noteBadPosition(PChar, PChar->loc.p, source != nullptr ? source : "stood");

    const bool xzFine = charsAxisOk(PChar->loc.p.x) && charsAxisOk(PChar->loc.p.z);
    // A home repaired this call, or on an earlier one, is not a standing spot. Another zone's numbers stay out.
    const bool homeUsable = !homeWasBad && !homeSynthesized(PChar->id, home.p) && charsPosOk(home.p) && PChar->loc.zone != nullptr &&
                            home.destination == PChar->getZone();

    auto take = [&](const position_t& from, const bool rotation)
    {
        PChar->loc.p.x = from.x;
        PChar->loc.p.y = from.y;
        PChar->loc.p.z = from.z;
        if (rotation)
        {
            PChar->loc.p.rotation = from.rotation;
        }
    };

    auto tryMesh = [&]() -> bool
    {
        if (PChar->loc.zone == nullptr || PChar->loc.zone->navMesh() == nullptr || !std::isfinite(PChar->loc.p.x) || !std::isfinite(PChar->loc.p.z))
        {
            return false;
        }
        position_t seed = PChar->loc.p;
        if (!std::isfinite(seed.y))
        {
            seed.y = 0.0f;
        }
        // A bad position is repaired even when the budget is spent. The time still counts.
        const auto near = navClosest(PChar->loc.zone->navMesh(), seed, true);
        if (!near.point || !charsPosOk(*near.point))
        {
            return false;
        }
        take(*near.point, false);
        return true;
    };

    auto tryHome = [&]() -> bool
    {
        if (!homeUsable)
        {
            return false;
        }
        take(home.p, true);
        return true;
    };

    auto trySettled = [&]() -> bool
    {
        Bot* stood = missionBot(PChar->id);
        if (stood == nullptr && gEventBot != nullptr && gEventBot->entity() == PChar)
        {
            stood = gEventBot;
        }
        // settledAt starts at the origin and stays there until settle runs. That origin is not a last spot.
        // A spot from the previous zone is far from this x/z, so it is not copied in either.
        const float dx      = PChar->loc.p.x - (stood != nullptr ? stood->settledAt.x : 0.0f);
        const float dz      = PChar->loc.p.z - (stood != nullptr ? stood->settledAt.z : 0.0f);
        const bool  settled = stood != nullptr && charsPosOk(stood->settledAt) && std::isfinite(PChar->loc.p.x) && std::isfinite(PChar->loc.p.z) &&
                             (stood->settledAt.x != 0.0f || stood->settledAt.y != 0.0f || stood->settledAt.z != 0.0f) && dx * dx + dz * dz <= 200.0f * 200.0f;
        if (!settled)
        {
            return false;
        }
        take(stood->settledAt, true);
        return true;
    };

    // x and z are fine: stay on the route. A bad y used to teleport to the home point first.
    const bool fixed = xzFine ? (tryMesh() || trySettled() || tryHome()) : (tryHome() || tryMesh() || trySettled());
    if (!fixed)
    {
        zeroCharsAxis(PChar->loc.p.x);
        zeroCharsAxis(PChar->loc.p.y);
        zeroCharsAxis(PChar->loc.p.z);
    }
    if (PChar->loc.p.x != before.x || PChar->loc.p.y != before.y || PChar->loc.p.z != before.z || PChar->loc.p.rotation != before.rotation)
    {
        PChar->updatemask |= UPDATE_POS;
    }
    if (homeWasBad)
    {
        publish();
    }
}

// refuseEvent and the harem hunt gate. nullopt means the move may continue.
// A null character is a refusal: travelRefused returns true for it. travel() has already used PChar.
namespace
{
auto travelRefusal(CCharEntity* PChar, const xi::ZoneId dest, const char* source) -> std::optional<TravelResult>
{
    if (PChar == nullptr)
    {
        return TravelResult::Failed;
    }
    if (gEventBot != nullptr && gEventBot->entity() == PChar && refuseEvent(*gEventBot, PChar, dest))
    {
        return TravelResult::RefusedEvent;
    }
    if (endgameWakeOn() && gEventBot != nullptr && gEventBot->entity() == PChar && botCohort(*gEventBot) == 4)
    {
        if (const auto gate = haremHuntGate(PChar, dest, source))
        {
            if (!endgameDutyReady(4, gate->name, gate->level) || PChar->GetMLevel() < gate->level)
            {
                if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
                {
                    PChar->PAI->PathFind->Clear();
                }
                return TravelResult::RefusedHarem;
            }
        }
    }
    return std::nullopt;
}
} // namespace

auto travelRefused(CCharEntity* PChar, const xi::ZoneId dest, const char* source) -> bool
{
    return travelRefusal(PChar, dest, source).has_value();
}

auto travel(CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* source) -> TravelResult
{
    auto       dest = zone;
    position_t at   = pos;
    if (!keepPosition(PChar, at, dest, source != nullptr ? source : "travel"))
    {
        return TravelResult::Failed;
    }

    // (0, 0) is the default of an unset position and is usually outside the playable map. Refuse it.
    if (at.x == 0.0f && at.z == 0.0f)
    {
        ShowWarningFmt("bots: {} not sent to zone {} at the origin (no real spot)", PChar->getName(), static_cast<uint16>(dest));
        return TravelResult::Failed;
    }

    // A dropped zone loop blocks every caller for 30 minutes. The old avoid only matched one leader
    // and one camp, so a bot in neither party kept zoning as soon as the 60 second hold ended.
    // Following a real player, after two loops in 10 minutes: the leader's zone still goes through.
    // Own trips do not, and they are not counted as another loop. The party is not dropped.
    switch (zoneMoveHold(PChar, source))
    {
        case ZoneMoveHold::Travel:
            return TravelResult::RefusedZoneTravel;
        case ZoneMoveHold::Follow:
            return TravelResult::RefusedFollow;
        case ZoneMoveHold::Clear:
            break;
    }

    // The mission trip is the only instant zone move while it is set. Follow, a camp head-out,
    // the party gather, an alliance follow, a wipe return, rescue, and a logout relocation all
    // come through here. The trip passes "mission". The hourglass errand passes "hourglass".
    // The Gobbiebag walk passes "bag". A real player in the party or alliance still wins.
    const auto tripMove = source != nullptr && (std::strcmp(source, "mission") == 0 || std::strcmp(source, "hourglass") == 0 || std::strcmp(source, "bag") == 0);
    if (!tripMove && !realNear(PChar))
    {
        Bot* owner = missionBot(PChar->id);
        if (owner == nullptr && gEventBot != nullptr && gEventBot->entity() == PChar)
        {
            owner = gEventBot;
        }
        if (owner != nullptr && owner->mission)
        {
            return TravelResult::RefusedMission;
        }
    }

    // SKY, SEA, or DYNAMIS off: an allied bot stays where it is instead of zoning into that event.
    // DYNAMIS on still refuses travel. The Trail Markings are the only way in.
    // After a homepoint, the same hold applies while that switch is on until the leader is reachable outside.
    // A Harem member below their own party's HNM or king hunt is not pulled into that zone.
    // Another party's hunt in the same zone does not block a camp or a quest.
    if (const auto refused = travelRefusal(PChar, dest, source))
    {
        return *refused;
    }

    // A priced bazaar is cleared with the same packets before the zone change. travel() is called again once that is done.
    if (bazaarHoldZone(PChar, dest, at, source != nullptr ? source : "travel"))
    {
        return TravelResult::RefusedBazaar;
    }

    // A remote map takes the handoff. zonePassHolds stays first on that path: the swap and the
    // loop counter must not run while the pass may still hold them.
    const bool remote  = splitMode() && !zoneLocal(dest);
    const auto toPort  = remote ? zonePort(dest) : static_cast<uint16>(0);
    const bool handoff = remote && toPort != 0 && toPort != mapPort();
    if (handoff && zonePassHolds(PChar->id))
    {
        // The handoff waits while the zone pass may still hold them. Writing the new coordinates
        // now would leave this zone saved at the other map's position until that wait ends.
        return TravelResult::RefusedPass;
    }
    // An errand and an activity do not reverse each other's zone change inside a minute.
    // A refused swap is not a hop: counting it here is a false zone loop.
    if (moveSwapHeld(PChar, dest, source))
    {
        return TravelResult::RefusedSwap;
    }
    // Five zone changes in 30 seconds is a loop. Stay here for a minute instead of zoning again.
    if (zoneLoopBlocked(PChar, dest, source))
    {
        return TravelResult::RefusedZoneLoop;
    }
    noteMoveSwap(PChar, dest, source);
    if (handoff)
    {
        PChar->loc.p           = at;
        PChar->loc.destination = dest;
        queueHandoff(PChar->id, dest, at);
        return TravelResult::Moved;
    }

    PChar->loc.p               = at;
    PChar->loc.destination     = dest;
    PChar->loc.boundary        = 0;
    PChar->m_moghouseID        = 0;
    PChar->status              = xi::Status::Disappear;
    PChar->requestedZoneChange = true;

    if (PChar->shouldPetPersistThroughZoning())
    {
        PChar->setPetZoningInfo();
    }
    return TravelResult::Moved;
}

auto charZoning(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    return PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->status == xi::Status::Shutdown || PChar->requestedZoneChange;
}

auto groupedWith(const CCharEntity* PLeader, const uint32 charId) -> bool
{
    if (PLeader == nullptr || charId == 0 || PLeader->id == charId)
    {
        return charId != 0 && PLeader != nullptr && PLeader->id == charId;
    }
    const auto listed = [](const CParty* PParty, const uint32 id)
    {
        if (PParty == nullptr)
        {
            return false;
        }
        for (const auto* PMember : PParty->members)
        {
            if (PMember != nullptr && PMember->id == id)
            {
                return true;
            }
        }
        return false;
    };
    if (PLeader->PParty != nullptr)
    {
        if (listed(PLeader->PParty, charId))
        {
            return true;
        }
        if (const auto* PAlliance = PLeader->PParty->m_PAlliance)
        {
            for (const auto* PParty : PAlliance->partyList)
            {
                if (listed(PParty, charId))
                {
                    return true;
                }
            }
        }
    }
    // Zone-in destroys the character and PopMember drops the in-memory slot. The row stays,
    // so AddMember's INSERT hits the primary key. Any row is already a party.
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT partyid, allianceid FROM accounts_parties WHERE charid = ? LIMIT 1", charId);
    }());
    if (!rset || rset->rowsCount() == 0 || !rset->next())
    {
        return false;
    }
    const auto partyId    = rset->get<uint32>("partyid");
    const auto allianceId = rset->get<uint32>("allianceid");
    if (partyId == 0 && allianceId == 0)
    {
        return false;
    }
    // A loaded character with no party, after the zone-in gap, still had this row. Drop it
    // before treating them as grouped, or the invite is never sent.
    if (auto* PWho = zoneutils::GetChar(charId); PWho != nullptr && PWho->PParty == nullptr && releaseStaleParty(PWho))
    {
        return false;
    }
    if (PLeader->PParty == nullptr)
    {
        return true;
    }
    if (partyId != 0 && partyId == PLeader->PParty->GetPartyID())
    {
        return true;
    }
    if (allianceId != 0 && PLeader->PParty->m_PAlliance != nullptr && allianceId == PLeader->PParty->m_PAlliance->m_AllianceID)
    {
        return true;
    }
    // A row for any other party still uses this charid as the primary key, so the insert would fail the same way.
    return true;
}

auto partyRow(const uint32 charId) -> bool
{
    if (charId == 0)
    {
        return false;
    }
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT charid FROM accounts_parties WHERE charid = ? LIMIT 1", charId);
    }());
    return rset && rset->rowsCount() > 0;
}

namespace
{

struct PartyRowCache
{
    bool              hit{};
    uint32            partyId{}; // S415 R18: accounts_parties.partyid of the row (0: none)
    timer::time_point until{};
};

auto partyRowCache() -> std::map<uint32, PartyRowCache>&
{
    static std::map<uint32, PartyRowCache> cached;
    return cached;
}

auto partyGaps() -> std::map<uint32, timer::time_point>&
{
    static std::map<uint32, timer::time_point> gaps;
    return gaps;
}

} // namespace

// A hit is remembered so the zone-in gap is not a query on every later tick.
// A miss is remembered for a second: a home walk with no row must not SELECT every think.
namespace
{
auto partyRowCached(const uint32 charId) -> PartyRowCache
{
    auto&      cached = partyRowCache();
    const auto now    = timer::now();
    if (const auto it = cached.find(charId); it != cached.end())
    {
        if (now < it->second.until)
        {
            return it->second;
        }
        cached.erase(it);
    }
    PartyRowCache row;
    if (charId != 0)
    {
        const auto rset = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT partyid FROM accounts_parties WHERE charid = ? LIMIT 1", charId);
        }());
        if (rset && rset->rowsCount() > 0 && rset->next())
        {
            row.hit     = true;
            row.partyId = rset->get<uint32>("partyid");
        }
    }
    if (cached.size() > 256)
    {
        std::erase_if(cached, [&](const auto& item) { return now >= item.second.until; });
    }
    row.until      = now + std::chrono::seconds(row.hit ? 2 : 1);
    cached[charId] = row;
    return row;
}
} // namespace

auto partyRowRecent(const uint32 charId) -> bool
{
    return partyRowCached(charId).hit;
}

// S415 R18: the party id of that row (0: no row), same cache.
auto partyRowIdRecent(const uint32 charId) -> uint32
{
    return partyRowCached(charId).partyId;
}

// A member row, or a party that is not the alliance main, is not this character leading.
auto partyRowLeads(const uint32 charId) -> bool
{
    if (charId == 0)
    {
        return false;
    }
    const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT partyid, allianceid FROM accounts_parties "
                                "WHERE charid = ? AND (partyflag & ?) != 0 LIMIT 1",
                                charId, PARTY_LEADER);
    }());
    if (!rset || rset->rowsCount() == 0 || !rset->next())
    {
        return false;
    }
    const auto partyId    = rset->get<uint32>("partyid");
    const auto allianceId = rset->get<uint32>("allianceid");
    if (partyId == 0)
    {
        return false;
    }
    return allianceId == 0 || partyId == allianceId;
}

void notePartyGap(const uint32 charId)
{
    if (charId == 0)
    {
        return;
    }
    partyGaps()[charId] = timer::now() + std::chrono::seconds(2);
    inviterZoneIns()[charId] = timer::now(); // S415 R25: the inviter's hold (invitesHeldByZoning)
    // A miss cached on the way out would hide the row that is still there.
    partyRowCache().erase(charId);
}

auto partyGapOpen(const uint32 charId) -> bool
{
    auto&      gaps = partyGaps();
    const auto it   = gaps.find(charId);
    if (it == gaps.end())
    {
        return false;
    }
    if (timer::now() >= it->second)
    {
        gaps.erase(it);
        return false;
    }
    return true;
}

// The zone-in gap is ReloadParty attaching a real party. After that, a null party pointer
// and a leftover row is the insert that blocks the next Famiglia invite.
// Real players are never deleted. A party with anyone still loaded on this map is left alone.
// A leader's id is the next party's id, so that release takes the other rows with it.
auto releaseStaleParty(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty != nullptr || charZoning(PChar) || partyGapOpen(PChar->id))
    {
        return false;
    }
    if (!isPoolChar(PChar->id))
    {
        return false;
    }
    uint32 partyId = 0;
    {
        const auto row = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT partyid FROM accounts_parties WHERE charid = ? LIMIT 1", PChar->id);
        }());
        if (!row || row->rowsCount() == 0 || !row->next())
        {
            return false;
        }
        partyId = row->get<uint32>("partyid");
    }
    std::vector<uint32> others;
    bool                playerRow = false;
    if (partyId != 0)
    {
        const auto members = ([&]
        {
            bots::BotDbTimer t;
            return db::preparedStmt("SELECT charid FROM accounts_parties WHERE partyid = ?", partyId);
        }());
        if (!members)
        {
            return false;
        }
        while (members->next())
        {
            const auto id = members->get<uint32>("charid");
            if (id == 0 || id == PChar->id)
            {
                continue;
            }
            // Still on this map. The party is live even if this bot's pointer is null.
            if (zoneutils::GetChar(id) != nullptr)
            {
                return false;
            }
            if (!isPoolChar(id))
            {
                playerRow = true;
                continue;
            }
            others.push_back(id);
        }
    }
    // A leader row's party id is reused by the next party. Do not drop it while a real player's row still points at it.
    if (partyId != 0 && partyId == PChar->id)
    {
        if (playerRow)
        {
            return false;
        }
        db::preparedStmt("DELETE FROM accounts_parties WHERE partyid = ?", partyId);
        for (const auto id : others)
        {
            partyRowCache().erase(id);
        }
    }
    else
    {
        db::preparedStmt("DELETE FROM accounts_parties WHERE charid = ?", PChar->id);
    }
    partyRowCache().erase(PChar->id);
    ShowInfoFmt("bots: {} drops a leftover party row", PChar->getName());
    return true;
}

// !bot <name>: what a bot is up to and why, a line each.
auto inspect(const Bot& bot) -> std::vector<std::string>
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return { fmt::format("{} isn't online.", bot.name) };
    }

    static constexpr std::array<const char*, static_cast<std::size_t>(OrderKind::Charm) + 1> orders = {
        "cast", "provoke", "attack", "stop", "rest", "stay", "follow", "pull", "stop pulling", "camp", "assist", "ability", "head out", "charm",
    };
    static_assert(orders.back() != nullptr, "one name per OrderKind");

    auto* PLeader = leaderOf(PChar);
    auto* PTarget = PChar->GetBattleTarget();

    std::string doing;
    if (PChar->isDead())
    {
        doing = "dead";
    }
    else if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        doing = "resting";
    }
    else if (!PChar->PAI->CanChangeState())
    {
        doing = "casting or using an ability";
    }
    else if (PChar->PAI->IsEngaged() && PTarget != nullptr)
    {
        doing = fmt::format("fighting {}", prettyName(PTarget->getName()));
    }
    else if (PChar->PAI->PathFind->IsFollowingPath())
    {
        doing = "moving";
    }
    else
    {
        doing = "standing";
    }

    std::vector<std::string> lines;
    lines.push_back(fmt::format("{} {}{}: HP {}% MP {}% TP {}, {}, {}", bot.name, static_cast<int>(PChar->GetMJob()), PChar->GetSJob() != xi::Job::NONE ? "+sub" : "",
                                PChar->GetHPP(), PChar->GetMPP(), PChar->health.tp, prettyName(PChar->loc.zone->getName()),
                                PChar->PParty == nullptr ? "no party" : PLeader != nullptr ? fmt::format("following {}", PLeader->getName()) : "leading"));
    const auto named = [](const uint32 id, const char* what)
    {
        const auto* POther = id != 0 ? zoneutils::GetChar(id) : nullptr;
        return POther != nullptr ? fmt::format(", {} {}", what, POther->getName()) : std::string();
    };
    lines.push_back(fmt::format("Now: {}{}{}{}{}", doing, bot.stay ? ", told to stay" : "", named(bot.followId, "following"), named(bot.assistId, "assisting"),
                                bot.withPlayer ? ", in a player's party" : ""));
    lines.push_back(bot.order ? fmt::format("Order: {}{}", orders[static_cast<std::size_t>(bot.order->kind)], bot.queued.empty() ? "" : fmt::format(" (+{} queued)", bot.queued.size()))
                              : "Order: none");
    uint32 spotId = bot.campSpotId;
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != nullptr)
    {
        if (const auto* stay = stayOf(PChar->PParty->GetLeader()->id); stay != nullptr && stay->spotId != 0)
        {
            spotId = stay->spotId;
        }
    }
    if (const auto spot = spotId != 0 ? campSpotById(spotId) : std::nullopt)
    {
        if (campSpotIsGm(spot->id))
        {
            const auto label = campMarkLabel(spot->id);
            lines.push_back(fmt::format("Camp spot: {} ({}, radius {:.0f})", label.empty() ? std::string("camp") : label,
                                        campZoneText(PChar, static_cast<xi::ZoneId>(spot->zone)), spot->radius));
        }
        else
        {
            lines.push_back(fmt::format("Camp spot: {} spot {} ({} targets, radius {:.0f})", campZoneText(PChar, static_cast<xi::ZoneId>(spot->zone)),
                                        static_cast<int>(spot->index) + 1, spot->targets, spot->radius));
        }
    }
    else
    {
        lines.push_back("Camp spot: none");
    }
    if (PChar->PParty != nullptr)
    {
        lines.push_back(pullStatus(PChar));
    }
    lines.push_back(hateStatus(PChar, PTarget));
    lines.push_back(fmt::format("Heal wanted: {}; rests below {}% HP or at or below {}% MP; in a fight, below {}% until {}%",
                                healingWanted(PChar) ? "yes" : "no", kRestHPP, restMpPct(), restFightMpPct(), restFightStandPct()));
    lines.push_back(fmt::format("Path: {}; route: {}; prey: {}", pathDebug(PChar->id), routeDebug(PChar->id), preyDebug(PChar->id)));
    return lines;
}

void leaveParty(Bot& bot, PacketSystem& packets)
{
    clearLeaderReach(bot);
    if (bot.entity()->PParty != nullptr)
    {
        leaveOrBreakUp(bot, packets, false);
        bot.wearCheck = true;
    }
}

auto holdsCohortParty(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->members.size() < 2)
    {
        return false;
    }
    const auto side = botCohort(bot);
    // A pool camp party has no cohort. Gobbiebag and an unlock fetch used to walk out of it.
    if (side == 0)
    {
        if (!poolErrandBot(bot))
        {
            return false;
        }
        for (const auto* member : PChar->PParty->members)
        {
            if (member == nullptr || member == PChar || member->objtype != TYPE_PC || !isPoolChar(member->id))
            {
                continue;
            }
            const auto* other = missionBot(member->id);
            if (other != nullptr && poolErrandBot(*other))
            {
                return true;
            }
        }
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member == nullptr || member == PChar || member->objtype != TYPE_PC || !isPoolChar(member->id))
        {
            continue;
        }
        if (poolCohort(member->id) == side)
        {
            return true;
        }
    }
    return false;
}

void leaveAlliance(Bot& bot, PacketSystem& packets)
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->m_PAlliance == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return;
    }
    sendAllianceLeave(bot, packets);
}

void sendAllianceInvite(Bot& bot, PacketSystem& packets, const uint32 charId, const uint16 targId)
{
    solicit(bot, packets, charId, targId, PartyKind::Alliance);
}

void disbandParty(Bot& bot, PacketSystem& packets)
{
    if (bot.entity() != nullptr && bot.entity()->PParty != nullptr)
    {
        leaveOrBreakUp(bot, packets, true);
    }
}

// Fishing, crafting, and gathering always. The flags add the shop walk, the auction walk, the
// activity, and an order clear. auctionAlways calls stopAuctionTrip even with no auction trip,
// which still closes an open delivery box. gatherNeedsChar skips a gather when the character is
// gone. fishPhase0 reels in only the walk to the spot, not a line already in the water.
namespace
{
struct TripStops
{
    bool shop            = false;
    bool auction         = false;
    bool auctionAlways   = false;
    bool activity        = false;
    bool orders          = false;
    bool gatherNeedsChar = false;
    bool fishPhase0      = false;
};

void stopTrips(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const char* reason, const TripStops& which)
{
    if (bot.fishing && (!which.fishPhase0 || bot.fishing->phase == 0))
    {
        stopFishing(bot, packets, tick, reason);
    }
    if (bot.crafting)
    {
        stopCrafting(bot, tick, reason);
    }
    if (bot.gather && (!which.gatherNeedsChar || PChar != nullptr))
    {
        stopGather(bot, packets, tick, reason);
    }
    if (which.shop && bot.shop)
    {
        stopShopTrip(bot, packets, PChar, reason);
    }
    if (which.auction && (which.auctionAlways || bot.auction))
    {
        stopAuctionTrip(bot, packets, PChar, reason);
    }
    if (which.activity && bot.activity != Activity::None)
    {
        stopActivity(bot, tick, reason);
    }
    if (which.orders)
    {
        bot.order.reset();
        bot.queued.clear();
    }
}
} // namespace

// PATH_GUARD gave the walk up. Drop the errand so the bot picks again. A party walk keeps the block
// and stands until its own cap (the pull deadline, the head-out timer).
void abandonStuck(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    if (!pathGuard() || !takeStuck(bot.charId))
    {
        return;
    }

    // A farm sit has no activity. Ending the clock makes onBazaarSit close it; the spot stays blocked.
    if (bot.egSit && bot.activity == Activity::None)
    {
        bot.activityUntil = tick;
        return;
    }

    const bool errand = bot.citizen || bot.shop || bot.fishing || bot.crafting || bot.gather || (bot.bazaar && !bot.townBazaar) || bot.auction ||
                        bot.preySpot.has_value() || bot.activity != Activity::None;
    if (!errand)
    {
        // Party, pull, and follow walks keep the block and wait out their own timer.
        return;
    }

    clearStuck(bot.charId);
    auto* PChar = bot.entity();
    if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }

    if (bot.citizen)
    {
        citizenSkip(bot);
    }
    // A line already in the water is not a stuck walk. The give-up is the walk to the spot (phase 0).
    TripStops stuck;
    stuck.fishPhase0 = true;
    stopTrips(bot, packets, PChar, tick, "stuck", stuck);
    if (bot.shop)
    {
        releaseShop(bot, "stuck");
        bot.shopSellAfter = tick + std::chrono::minutes(3);
    }
    if (bot.preySpot)
    {
        dropPreyRoute(bot.charId);
        bot.preySpot.reset();
        bot.preyDrySince = {};
        bot.nextPreyMove = tick + std::chrono::minutes(2);
    }
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "stuck");
    }
    else if (bot.bazaar && !bot.townBazaar)
    {
        bazaarRelease(bot.charId);
        bot.bazaar.reset();
        bot.activitySpot.reset();
    }
    if (bot.nextActivity < tick + std::chrono::minutes(3))
    {
        bot.nextActivity = tick + std::chrono::minutes(3);
    }
}

// Free slots on a JP leader this process can ask to invite. Mid-zone and event zones are not a place to hand a player.
auto jpOpenSlots(const Bot& bot, const bool skipEvent) -> int
{
    if (!bot.jpBot)
    {
        return -1;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || charZoning(PChar))
    {
        return -1;
    }
    if (!skipEvent && PChar->loc.zone != nullptr && eventZone(PChar->getZone()))
    {
        return -1;
    }
    if (PChar->PParty == nullptr)
    {
        return 5;
    }
    if (PChar->PParty->GetLeader() != PChar || PChar->PParty->members.size() >= 6)
    {
        return -1;
    }
    const auto size = std::max(static_cast<uint32>(PChar->PParty->members.size()), PChar->PParty->LoadPartySize());
    if (size >= 6)
    {
        return -1;
    }
    return static_cast<int>(6 - size);
}

enum class Take : uint8
{
    Started,
    NoSource,
    Later,
};

auto wantLabel(const uint16 id) -> std::string
{
    if (const auto* PItem = xi::items::lookup(id); PItem != nullptr && !PItem->getName().empty())
    {
        return prettyName(PItem->getName());
    }
    return fmt::format("item {}", id);
}

void noteNoSource(Bot& bot, const uint16 id, const char* reason, const timer::time_point tick)
{
    int slot = -1;
    for (std::size_t i = 0; i < kWantNoted; ++i)
    {
        const bool fresh = bot.wantNoted[i] != 0 && tick < bot.wantNotedAt[i] + std::chrono::hours(1);
        if (fresh && bot.wantNoted[i] == id)
        {
            return;
        }
        if (!fresh && (slot < 0 || bot.wantNotedAt[i] <= bot.wantNotedAt[slot]))
        {
            slot = static_cast<int>(i);
        }
    }
    if (slot < 0)
    {
        return;
    }
    bot.wantNoted[slot]   = id;
    bot.wantNotedAt[slot] = tick;
    // The per-bot slots above reset on every login, level-up and job change, so the same reward/quest
    // piece was logged again and again (about 3,000 lines an hour at 150 bots). The bot already skips it
    // (rememberSkip). Log each bot and item once a day for the life of the process.
    static std::unordered_map<uint64, timer::time_point> loggedDay;
    const auto key = (static_cast<uint64>(bot.charId) << 16) | id;
    if (const auto it = loggedDay.find(key); it != loggedDay.end() && tick < it->second + std::chrono::hours(24))
    {
        return;
    }
    if (loggedDay.size() > 200000)
    {
        loggedDay.clear();
    }
    loggedDay[key] = tick;
    // One line per bot and item was still ~8,000 lines per restart (every distinct pair once). Count them and
    // print one summary every 10 minutes: the total and the five items most bots are missing.
    static std::unordered_map<uint16, uint32> pending;
    static uint32                             pendingBots = 0;
    static timer::time_point                  nextSummary{};
    static std::string                        firstReason;
    ++pending[id];
    ++pendingBots;
    if (firstReason.empty() && reason != nullptr)
    {
        firstReason = reason;
    }
    if (nextSummary == timer::time_point{})
    {
        nextSummary = tick + std::chrono::minutes(10);
        return;
    }
    if (tick < nextSummary)
    {
        return;
    }
    std::vector<std::pair<uint16, uint32>> top(pending.begin(), pending.end());
    std::ranges::sort(top, [](const auto& a, const auto& b) { return a.second > b.second || (a.second == b.second && a.first < b.first); });
    std::string list;
    for (std::size_t i = 0; i < top.size() && i < 5; ++i)
    {
        list += fmt::format("{}{} x{}", i == 0 ? "" : ", ", wantLabel(top[i].first), top[i].second);
    }
    ShowInfoFmt("bots: {} wants with no player source yet in 10 min ({} items; top {}; e.g. {})", pendingBots, pending.size(), list, firstReason);
    pending.clear();
    pendingBots = 0;
    firstReason.clear();
    nextSummary = tick + std::chrono::minutes(10);
}

// Kept until a level-up or a job change. Dropping an older id would put that piece back in front of one the bot can get.
auto rememberSkip(Bot& bot, const uint16 id) -> bool
{
    if (id == 0)
    {
        return false;
    }
    for (const auto have : bot.skipIds)
    {
        if (have == id)
        {
            return false;
        }
    }
    if (bot.skipIds.size() >= 96)
    {
        return false;
    }
    bot.skipIds.push_back(id);
    return true;
}

auto stackQty(const uint16 id) -> uint16
{
    const auto* PItem = xi::items::lookup(id);
    const int   stack = PItem != nullptr ? static_cast<int>(PItem->getStackSize()) : 1;
    return static_cast<uint16>(std::min(std::max(stack, 1), 99));
}

auto hasSource(CCharEntity* PChar, const uint16 id, const bool ammoOnly) -> bool
{
    if (id == 0 || PChar == nullptr)
    {
        return false;
    }
    if (shopSells(id))
    {
        return true;
    }
    const auto craft = playerCraft(PChar, id);
    if (craft.ready || craft.matsElsewhere)
    {
        return true;
    }
    if (ammoOnly)
    {
        return false;
    }
    return gatherSupply(PChar, id).has_value() || knownFish(id) || canFarmItem(PChar, id);
}

auto itemHasPlayerSource(CCharEntity* PChar, const uint16 itemId) -> bool
{
    return hasSource(PChar, itemId, false);
}

auto whyNone(const bool ammoOnly) -> const char*
{
    return ammoOnly ? "no vendor or craft" : "no vendor, can't craft, no gather, no drop";
}

auto takeItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 item, const uint16 qty, const bool ammoOnly, const timer::time_point tick, const int depth) -> Take
{
    if (item == 0 || depth > 2 || PChar == nullptr)
    {
        return Take::NoSource;
    }
    const auto craft = playerCraft(PChar, item);
    if (shopSells(item))
    {
        std::vector<ShopBuy> wants{ ShopBuy{ item, std::max<uint16>(qty, 1) } };
        uint16               unsold = 0;
        if (shopForSupplies(bot, PChar, wants, unsold, true))
        {
            bot.wantItem = item;
            return Take::Started;
        }
        if (!craft.ready && !craft.matsElsewhere && (ammoOnly || (!gatherSupply(PChar, item) && !knownFish(item) && !canFarmItem(PChar, item))))
        {
            // The vendor is closed, the rank is short, or the gil is. The source is still a vendor.
            return Take::Later;
        }
    }
    if (craft.ready)
    {
        bot.wantRecipe = craft.recipe;
        bot.wantItem   = item;
        if (startChosen(bot, packets, PChar, Activity::Craft, tick))
        {
            return Take::Started;
        }
        bot.wantRecipe = 0;
        return Take::Later;
    }
    if (craft.matsElsewhere && craft.gap != 0 && craft.gap != item && depth < 2)
    {
        return takeItem(bot, packets, PChar, craft.gap, 1, false, tick, depth + 1);
    }
    if (!ammoOnly)
    {
        if (const auto spot = gatherSupply(PChar, item))
        {
            bot.supply.source = kSupplyGather;
            bot.supply.item   = item;
            bot.supply.zone   = static_cast<uint16>(spot->zone);
            bot.supply.kind   = spot->kind;
            bot.supply.tool   = spot->tool;
            bot.supply.until  = tick + std::chrono::minutes(30);
            bot.wantItem      = item;
            if (startGathering(bot, PChar, tick))
            {
                return Take::Started;
            }
            return Take::Later;
        }
        if (knownFish(item) && startChosen(bot, packets, PChar, Activity::Fish, tick))
        {
            bot.wantItem = item;
            return Take::Started;
        }
        if (canFarmItem(PChar, item))
        {
            bot.wantedItem = item;
            bot.wantItem   = item;
            if (startFarm(bot, PChar, tick))
            {
                return Take::Started;
            }
            if (bot.wantedItem == item)
            {
                bot.wantedItem = 0;
            }
            return Take::Later;
        }
    }
    return shopSells(item) ? Take::Later : Take::NoSource;
}

auto seekPlayerItem(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const uint16 itemId, const uint16 qty, const timer::time_point tick) -> int
{
    if (itemId == 0 || qty == 0 || PChar == nullptr)
    {
        return -1;
    }
    const auto took = takeItem(bot, packets, PChar, itemId, qty, false, tick, 0);
    if (took == Take::Started)
    {
        return 1;
    }
    if (took == Take::Later)
    {
        return 0;
    }
    return -1;
}

auto takeAmmo(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (bot.bareRanged)
    {
        return false;
    }
    uint16 plan[16]{};
    playerPlan(bot, PChar, plan);
    const auto* PRanged = xi::items::lookup<CItemWeapon>(plan[SLOT_RANGED]);
    const bool  missile = PRanged != nullptr && (PRanged->getSkillType() == xi::SkillType::Archery || PRanged->getSkillType() == xi::SkillType::Marksmanship);
    if (!missile)
    {
        const auto ammo = plan[SLOT_AMMO];
        if (ammo == 0 || charutils::getItemCount(PChar, ammo) > 0 || auctionHoldsAmmo(bot, PChar))
        {
            return false;
        }
        const auto took = takeItem(bot, packets, PChar, ammo, stackQty(ammo), false, tick, 0);
        if (took == Take::NoSource)
        {
            noteNoSource(bot, ammo, whyNone(false), tick);
        }
        return took == Take::Started;
    }
    if (auctionHoldsAmmo(bot, PChar))
    {
        return false;
    }
    for (int tier = 0; tier < 4; ++tier)
    {
        playerPlan(bot, PChar, plan);
        const auto ammo = plan[SLOT_AMMO];
        if (ammo == 0)
        {
            break;
        }
        if (charutils::getItemCount(PChar, ammo) > 0)
        {
            return false;
        }
        const auto took = takeItem(bot, packets, PChar, ammo, stackQty(ammo), true, tick, 0);
        if (took == Take::Started)
        {
            return true;
        }
        if (took == Take::Later)
        {
            return false;
        }
        noteNoSource(bot, ammo, whyNone(true), tick);
        rememberSkip(bot, ammo);
        askRegear(bot, "ammo", ammo);
    }
    bot.bareRanged = true;
    askRegear(bot, "ammo", 0);
    return false;
}

// A scroll item teaches one spell. Built once spells and items are loaded. Empty until then, and tried again.
struct ScrollBook
{
    struct Row
    {
        uint16 spell{};
        uint16 item{};
    };

    std::vector<Row>                   rows;
    std::unordered_map<uint16, uint16> spellByItem;
};

auto scrollItemFor(CSpell* PSpell) -> uint16
{
    if (PSpell == nullptr)
    {
        return 0;
    }
    const auto& name = PSpell->getName();
    if (name.empty())
    {
        return 0;
    }
    auto hyphen = name;
    for (auto& ch : hyphen)
    {
        if (ch == '_')
        {
            ch = '-';
        }
    }
    const std::string keys[] = {
        "scroll_of_" + name,
        "scroll_of_" + hyphen,
        name + "_schema",
        name + "_pact",
        "plate_of_" + hyphen,
    };
    for (const auto& key : keys)
    {
        const auto id = xi::items::lookupIdByName(key);
        if (!id)
        {
            continue;
        }
        const auto* PItem = xi::items::lookup(*id);
        if (PItem == nullptr || !PItem->hasFlag(xi::ItemFlag::Scroll) || PItem->hasFlag(xi::ItemFlag::Exclusive))
        {
            continue;
        }
        return *id;
    }
    return 0;
}

auto scrollBook() -> const ScrollBook&
{
    static ScrollBook book;
    static bool       ready = false;
    if (ready)
    {
        return book;
    }
    ScrollBook built;
    for (uint16 id = 1; id < MAX_SPELL_ID; ++id)
    {
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(id));
        if (PSpell == nullptr)
        {
            continue;
        }
        const auto group = PSpell->getSpellGroup();
        if (group == SPELLGROUP_NONE || group == SPELLGROUP_TRUST || group == SPELLGROUP_BLUE)
        {
            continue;
        }
        const auto item = scrollItemFor(PSpell);
        if (item == 0)
        {
            continue;
        }
        built.rows.push_back(ScrollBook::Row{ id, item });
        built.spellByItem.emplace(item, id);
    }
    // charCreate hands out Cure EX, Dia EX, and Stone EX. Those names are exclusive, so the lookup
    // above skips them, and readScroll never used the scroll a level-1 mage already had.
    if (!built.rows.empty())
    {
        for (const uint16 spellId : { static_cast<uint16>(1), static_cast<uint16>(23), static_cast<uint16>(159) })
        {
            const auto ex = starterScrollItem(spellId);
            if (ex != 0)
            {
                built.spellByItem.emplace(ex, spellId);
            }
        }
    }
    if (!built.rows.empty())
    {
        book  = std::move(built);
        ready = true;
    }
    return book;
}

// Merit, addendum, and unbridled spells are not on a scroll the bot can read yet.
auto jobCanCast(CCharEntity* PChar, CSpell* PSpell) -> bool
{
    if (PChar == nullptr || PSpell == nullptr)
    {
        return false;
    }
    const auto req = PSpell->getRequirements();
    if ((req & (SPELLREQ_MERIT | SPELLREQ_ADDENDUM_BLACK | SPELLREQ_ADDENDUM_WHITE | SPELLREQ_TABULA_RASA | SPELLREQ_UNBRIDLED_LEARNING)) != 0)
    {
        return false;
    }
    const auto fits = [&](const xi::Job job, const uint8 level)
    {
        if (job == xi::Job::NONE || level == 0)
        {
            return false;
        }
        const auto need = PSpell->getJob(job);
        return need > 0 && need <= level;
    };
    if (fits(PChar->GetMJob(), PChar->GetMLevel()))
    {
        return true;
    }
    if ((req & SPELLREQ_MAIN_JOB_ONLY) != 0)
    {
        return false;
    }
    return fits(PChar->GetSJob(), PChar->GetSLevel());
}

// 0 is the role's own kit. 1 is a cure, an enfeeble, or a nuke for someone else. 2 is the rest.
auto scrollTier(CSpell* PSpell, const xi::Job job) -> uint8
{
    const bool cure  = PSpell->isCure();
    const bool enf   = PSpell->isDebuff();
    const bool nuke  = PSpell->dealsDamage();
    const auto group = PSpell->getSpellGroup();
    const auto skill = PSpell->getSkillType();
    bool       own   = false;
    switch (job)
    {
        case xi::Job::WHM:
        case xi::Job::SCH:
            own = cure;
            break;
        case xi::Job::RDM:
            own = enf;
            break;
        case xi::Job::BLM:
            own = nuke && skill == xi::SkillType::ElementalMagic;
            break;
        case xi::Job::BRD:
            own = group == SPELLGROUP_SONG;
            break;
        case xi::Job::SMN:
            own = group == SPELLGROUP_SUMMONING;
            break;
        case xi::Job::GEO:
            own = group == SPELLGROUP_GEOMANCY;
            break;
        case xi::Job::NIN:
            own = group == SPELLGROUP_NINJUTSU;
            break;
        case xi::Job::PLD:
        case xi::Job::RUN:
            own = cure || skill == xi::SkillType::DivineMagic;
            break;
        default:
            break;
    }
    if (own)
    {
        return 0;
    }
    if (cure || enf || nuke)
    {
        return 1;
    }
    return 2;
}

void noteScroll(Bot& bot, CSpell* PSpell, const uint16 zone, const timer::time_point tick)
{
    const auto id = static_cast<uint16>(PSpell->getID());
    if (bot.scrollNoted == id && bot.scrollNotedAt != timer::time_point{} && tick < bot.scrollNotedAt + std::chrono::hours(1))
    {
        return;
    }
    bot.scrollNoted   = id;
    bot.scrollNotedAt = tick;
    ShowInfoFmt("bots: {} wants scroll {} ({})", bot.name, prettyName(PSpell->getName()), zonePlaceName(static_cast<xi::ZoneId>(zone)));
}

// A scroll the server refused to read, ignored until scrollSkipAt. The skip is temporary:
// a core scroll in the bag is still owed, so the next buy waits. A job that cannot cast it is not.
auto scrollSkipped(const Bot& bot, const uint16 item, const timer::time_point tick) -> bool
{
    if (item == 0)
    {
        return false;
    }
    for (std::size_t i = 0; i < kScrollSkip; ++i)
    {
        if (bot.scrollSkip[i] == item && bot.scrollSkipAt[i] != timer::time_point{} && tick < bot.scrollSkipAt[i])
        {
            return true;
        }
    }
    return false;
}

namespace
{

void rememberScrollSkip(Bot& bot, const uint16 item, const timer::time_point tick)
{
    if (item == 0)
    {
        return;
    }
    const auto until = tick + std::chrono::minutes(5);
    int        slot  = -1;
    for (std::size_t i = 0; i < kScrollSkip; ++i)
    {
        const bool live = bot.scrollSkip[i] != 0 && bot.scrollSkipAt[i] != timer::time_point{} && tick < bot.scrollSkipAt[i];
        if (live && bot.scrollSkip[i] == item)
        {
            bot.scrollSkipAt[i] = until;
            return;
        }
        if (!live && slot < 0)
        {
            slot = static_cast<int>(i);
        }
    }
    if (slot < 0)
    {
        slot = 0;
        for (std::size_t i = 1; i < kScrollSkip; ++i)
        {
            if (bot.scrollSkipAt[i] < bot.scrollSkipAt[static_cast<std::size_t>(slot)])
            {
                slot = static_cast<int>(i);
            }
        }
    }
    bot.scrollSkip[static_cast<std::size_t>(slot)]   = item;
    bot.scrollSkipAt[static_cast<std::size_t>(slot)] = until;
}

// The scroll taught the spell. Drop the want that was farming or buying copies of it.
void releaseScrollFarm(Bot& bot, const uint16 item, const timer::time_point tick)
{
    if (item == 0)
    {
        return;
    }
    if (bot.farmItem == item)
    {
        if (bot.activity == Activity::Farm)
        {
            stopActivity(bot, tick, "scroll known");
        }
        else
        {
            bot.farmItem = 0;
            bot.farmGoal = 0;
        }
    }
    if (bot.wantedItem == item)
    {
        bot.wantedItem = 0;
    }
    if (bot.wantItem == item)
    {
        bot.wantItem   = 0;
        bot.wantRecipe = 0;
    }
}

void forgetKnownScrolls(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr)
    {
        return;
    }
    const auto& book   = scrollBook();
    const uint16 ids[] = { bot.farmItem, bot.wantedItem, bot.wantItem };
    for (std::size_t i = 0; i < 3; ++i)
    {
        const auto item = ids[i];
        if (item == 0)
        {
            continue;
        }
        bool earlier = false;
        for (std::size_t j = 0; j < i; ++j)
        {
            if (ids[j] == item)
            {
                earlier = true;
                break;
            }
        }
        if (earlier)
        {
            continue;
        }
        const auto found = book.spellByItem.find(item);
        if (found == book.spellByItem.end() || charutils::hasSpell(PChar, found->second) == 0)
        {
            continue;
        }
        releaseScrollFarm(bot, item, tick);
    }
}

// Engaged, claimed by a mob, or a mob already swinging at this bot. A fresh aggro can set the battle target before hate does.
auto scrollThreatened(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    if (PChar->PAI != nullptr && (PChar->PAI->IsEngaged() || PChar->GetBattleTarget() != nullptr))
    {
        return true;
    }
    if (PChar->PNotorietyContainer != nullptr)
    {
        for (auto* entity : *PChar->PNotorietyContainer)
        {
            if (entity == nullptr || entity->isDead())
            {
                continue;
            }
            if (entity->GetBattleTarget() == PChar)
            {
                return true;
            }
            if (entity->objtype == TYPE_MOB)
            {
                const auto* PMob = static_cast<const CMobEntity*>(entity);
                if (PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo == PChar->id)
                {
                    return true;
                }
            }
        }
    }
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    bool hit = false;
    snapshotHot(PChar->loc.zone,
        [&](CMobEntity* PMob)
        {
            if (hit || PMob == nullptr || PMob->isDead())
            {
                return;
            }
            if (PMob->GetBattleTarget() == PChar || (PMob->m_OwnerID.isSet() && PMob->m_OwnerID.UniqueNo == PChar->id))
            {
                hit = true;
            }
        });
    return hit;
}

// The use would be refused for every item: another state still owns the bot, or the cast lock has not opened.
auto scrollUseBlocked(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PAI == nullptr || !PChar->PAI->CanChangeState())
    {
        return true;
    }
    auto* PController = dynamic_cast<CPlayerController*>(PChar->PAI->GetController());
    return PController != nullptr && !PController->canAct();
}

} // namespace

// One missing spell. A scroll the vendor the bot would actually walk to sells, and that the bot can pay for, comes first.
// Then a drop, then a scroll to save for. A trip that does not start yields to the next scroll.
auto considerScrolls(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    forgetKnownScrolls(bot, PChar, tick);
    const auto& book = scrollBook();
    if (book.rows.empty())
    {
        return false;
    }

    constexpr uint8 kBuy  = 0;
    constexpr uint8 kFarm = 1;
    constexpr uint8 kSave = 2;
    struct Pick
    {
        uint16 spell{};
        uint16 item{};
        uint8  tier{ 255 };
        uint8  source{ 255 };
        uint32 price{ 0xFFFFFFFFu };
        uint16 zone{};
    };
    const auto budget = shopGilBudget(PChar);
    const auto job    = PChar->GetMJob();
    std::vector<Pick> picks;
    for (const auto& row : book.rows)
    {
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(row.spell));
        if (PSpell == nullptr || charutils::hasSpell(PChar, row.spell) || !jobCanCast(PChar, PSpell))
        {
            continue;
        }
        if (charutils::getItemCount(PChar, row.item) > 0)
        {
            continue;
        }
        // The exclusive starter scroll teaches this spell. A refused one, or one this job cannot cast, does not block the shop scroll.
        if (const auto ex = starterScrollItem(row.spell); ex != 0 && charutils::getItemCount(PChar, ex) > 0 && !scrollSkipped(bot, ex, tick) &&
                                                          jobCanCast(PChar, PSpell))
        {
            continue;
        }
        uint32     tripPrice = 0;
        uint16     tripZone  = 0;
        const bool trip      = supplyShelf(PChar, row.item, tripPrice, tripZone);
        uint32     cheap     = 0;
        uint16     cheapZone = 0;
        bool       open      = false;
        const bool sold      = cheapestShelf(PChar, row.item, cheap, cheapZone, open);
        static_cast<void>(open);
        Pick       cand{ row.spell, row.item, scrollTier(PSpell, job), 255, 0xFFFFFFFFu, 0 };
        if (trip && tripPrice > 0 && tripPrice <= budget)
        {
            cand.source = kBuy;
            cand.price  = tripPrice;
            cand.zone   = tripZone;
        }
        else if (!sold && canFarmItem(PChar, row.item))
        {
            cand.source = kFarm;
        }
        else if (sold)
        {
            cand.source = kSave;
            cand.price  = cheap;
            cand.zone   = cheapZone;
        }
        else
        {
            continue;
        }
        picks.push_back(cand);
    }
    if (picks.empty())
    {
        return false;
    }
    // Something the bot can get now beats a scroll it has to save for. Among those, the role's spells, then the cheaper one.
    std::sort(picks.begin(), picks.end(), [kSave](const Pick& a, const Pick& b)
    {
        const bool aNow = a.source < kSave;
        const bool bNow = b.source < kSave;
        if (aNow != bNow)
        {
            return aNow;
        }
        if (a.tier != b.tier)
        {
            return a.tier < b.tier;
        }
        if (a.source != b.source)
        {
            return a.source < b.source;
        }
        if (a.price != b.price)
        {
            return a.price < b.price;
        }
        return a.spell < b.spell;
    });

    Pick save{};
    bool haveSave = false;
    for (const auto& cand : picks)
    {
        if (cand.source == kSave)
        {
            if (!haveSave)
            {
                save     = cand;
                haveSave = true;
            }
            continue;
        }
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(cand.spell));
        if (PSpell == nullptr)
        {
            continue;
        }
        if (takeItem(bot, packets, PChar, cand.item, 1, false, tick, 0) != Take::Started)
        {
            // A failed farm leaves the want set. Drop it so the next scroll is not stuck behind this one.
            if (bot.wantItem == cand.item)
            {
                bot.wantItem   = 0;
                bot.wantRecipe = 0;
            }
            if (bot.wantedItem == cand.item)
            {
                bot.wantedItem = 0;
            }
            continue;
        }
        // The line names the vendor the walk just chose. A farm trip does not use it.
        if (cand.source == kBuy && bot.shop)
        {
            noteScroll(bot, PSpell, static_cast<uint16>(bot.shop->zone), tick);
        }
        return true;
    }
    if (haveSave)
    {
        if (auto* PSpell = spell::GetSpell(static_cast<SpellID>(save.spell)); PSpell != nullptr)
        {
            noteScroll(bot, PSpell, save.zone, tick);
        }
    }
    return false;
}

// The scroll is already in the bag. Use it, the same item packet a player sends.
// Stand only while that item state is still running and nothing is fighting the bot.
auto readScroll(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!naturalMagicOn() || PChar == nullptr || bot.citizen)
    {
        return false;
    }
    forgetKnownScrolls(bot, PChar, tick);
    const bool owed = bot.scrollOwedItem != 0 && bot.scrollOwedUntil != timer::time_point{} && tick < bot.scrollOwedUntil;
    if (bot.scrollOwedUntil != timer::time_point{} && tick >= bot.scrollOwedUntil)
    {
        bot.scrollOwedItem  = 0;
        bot.scrollOwedUntil = {};
        bot.scrollOwedNpc   = 0;
    }
    if (bot.learnSpell != 0)
    {
        if (charutils::hasSpell(PChar, bot.learnSpell))
        {
            if (auto* PSpell = spell::GetSpell(static_cast<SpellID>(bot.learnSpell)); PSpell != nullptr)
            {
                ShowInfoFmt("bots: {} learns {}", bot.name, prettyName(PSpell->getName()));
            }
            releaseScrollFarm(bot, bot.learnItem, tick);
            bot.learnSpell      = 0;
            bot.learnItem       = 0;
            bot.learnSent       = {};
            bot.scrollOwedItem  = 0;
            bot.scrollOwedUntil = {};
            bot.scrollOwedNpc   = 0;
            bot.coreSpellUntil  = {};
            bot.coreReadUntil   = {};
            return false;
        }
        const bool reading = PChar->PAI != nullptr && PChar->PAI->IsCurrentState<CItemState>();
        const bool threat  = scrollThreatened(PChar);
        if (reading && !threat)
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
            return true;
        }
        // The read ended, or a fight started. Stop holding. A fight does not burn the scroll; a finished miss does.
        const auto item = bot.learnItem;
        bot.learnSpell  = 0;
        bot.learnItem   = 0;
        if (threat)
        {
            return false;
        }
        rememberScrollSkip(bot, item, tick);
    }
    else if (bot.learnSent != timer::time_point{} && tick < bot.learnSent)
    {
        // A core scroll bought this minute stays on the read. Returning false here let the hunt start.
        return owed;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->PAI == nullptr || PChar->PAI->IsEngaged() ||
        PChar->PAI->IsCurrentState<CItemState>() || charZoning(PChar) || errandBusy(bot) || PChar->isMounted() || bot.mission || bot.hourglass ||
        bot.order)
    {
        return false;
    }
    // After the mission, errand, and order guards. Only the vendor menu is closed, and only while the
    // bought scroll is still owed. A mission cutscene and an errand stay up. Regine's 603 cannot be
    // finished with a packet (every option completes Flyers), so it is aborted the way the shop trip does.
    // Option 0 on csid 510 opens the page again, so that one is left for the shop trip.
    if (PChar->isInEvent())
    {
        const auto eventId = PChar->currentEvent != nullptr ? PChar->currentEvent->eventId : -1;
        if (regineCutscene(PChar) && eventId == 603)
        {
            abortOpenEvent(PChar);
        }
        else if (owed && shopMenuToClose(PChar, bot.scrollOwedNpc))
        {
            finishEvent(bot, packets, PChar);
            return true;
        }
        else if (PChar->isInEvent())
        {
            // Not the vendor's menu. Don't end it, and don't hold the tick: the bot keeps hunting.
            return false;
        }
    }

    const auto& book = scrollBook();
    auto*       PBag = PChar->getStorage(xi::Container::Inventory);
    if (PBag == nullptr || book.spellByItem.empty())
    {
        return false;
    }
    struct Cand
    {
        uint16 spell{};
        uint16 item{};
        uint8  tier{};
    };
    std::vector<Cand> cands;
    const auto        job = PChar->GetMJob();
    for (uint8 slot = 1; slot <= PBag->GetSize(); ++slot)
    {
        const auto* PItem = PBag->GetItem(slot);
        if (PItem == nullptr || PItem->isBusy() || (scrollSkipped(bot, PItem->getID(), tick) && !(owed && PItem->getID() == bot.scrollOwedItem)))
        {
            continue;
        }
        const auto found = book.spellByItem.find(PItem->getID());
        if (found == book.spellByItem.end())
        {
            continue;
        }
        auto* PSpell = spell::GetSpell(static_cast<SpellID>(found->second));
        if (PSpell == nullptr || charutils::hasSpell(PChar, found->second) || !jobCanCast(PChar, PSpell))
        {
            continue;
        }
        if (!spell::CanUseSpell(PChar, PSpell))
        {
            // jobCanCast allowed it and the server will not. Remember it so the next scroll is read.
            rememberScrollSkip(bot, PItem->getID(), tick);
            continue;
        }
        cands.push_back(Cand{ found->second, PItem->getID(), scrollTier(PSpell, job) });
    }
    if (cands.empty())
    {
        return false;
    }
    std::sort(cands.begin(), cands.end(), [&](const Cand& a, const Cand& b)
    {
        const bool aOwed = owed && a.item == bot.scrollOwedItem;
        const bool bOwed = owed && b.item == bot.scrollOwedItem;
        if (aOwed != bOwed)
        {
            return aOwed;
        }
        if (a.tier != b.tier)
        {
            return a.tier < b.tier;
        }
        return a.spell < b.spell;
    });
    if (scrollThreatened(PChar))
    {
        return false;
    }
    if (scrollUseBlocked(PChar))
    {
        // Not this scroll's fault. A scroll bought this minute is tried again in a moment, not in five minutes.
        bot.learnSent = tick + (owed ? std::chrono::seconds(2) : std::chrono::minutes(5));
        return owed;
    }
    if (PChar->PAI->PathFind != nullptr)
    {
        PChar->PAI->PathFind->Clear();
    }
    for (const auto& cand : cands)
    {
        if (scrollSkipped(bot, cand.item, tick) && !(owed && cand.item == bot.scrollOwedItem))
        {
            continue;
        }
        if (scrollUseBlocked(PChar))
        {
            bot.learnSent = tick + (owed ? std::chrono::seconds(2) : std::chrono::minutes(5));
            return owed;
        }
        if (!useItem(bot, packets, cand.item, PChar) || !PChar->PAI->IsCurrentState<CItemState>())
        {
            // The server refused this scroll (check failed, or the item is locked). Leave the rest of the bag usable.
            // A core scroll bought this minute is not that refusal: the menu may still be closing.
            if (owed && cand.item == bot.scrollOwedItem)
            {
                bot.learnSent = tick + std::chrono::seconds(2);
                return true;
            }
            rememberScrollSkip(bot, cand.item, tick);
            continue;
        }
        bot.learnSpell = cand.spell;
        bot.learnItem  = cand.item;
        bot.learnSent  = tick;
        return true;
    }
    return false;
}

// Once per five minutes, and only while this bot is idle. One trip at a time, so a missing piece never stalls it.
auto considerWants(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    tickprof::Span errand(tickprof::Part::Errand);
    const bool items = playerItemsOn();
    const bool magic = naturalMagicOn();
    if ((!items && !magic) || PChar == nullptr || PChar->PParty != nullptr || bot.citizen || bot.bag || bot.bagSeek != 0)
    {
        return false;
    }
    if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->PAI == nullptr || PChar->PAI->IsEngaged() || PChar->isInEvent())
    {
        return false;
    }
    if (bot.fishing || bot.crafting || bot.gather || bot.shop || bot.bazaar || bot.auction || bot.mission || bot.hourglass || bot.order ||
        bot.activity != Activity::None)
    {
        return false;
    }
    if (tick < bot.nextWant)
    {
        return false;
    }
    bot.nextWant = tick + std::chrono::minutes(5);

    if (bot.wantItem != 0 && charutils::getItemCount(PChar, bot.wantItem) > 0)
    {
        if (bot.wantedItem == bot.wantItem)
        {
            bot.wantedItem = 0;
        }
        bot.wantItem   = 0;
        bot.wantRecipe = 0;
    }

    // NATURAL_MAGIC on its own still looks for a scroll. Gear, ammo, and medicine stay behind PLAYER_ITEMS.
    if (!items)
    {
        return considerScrolls(bot, packets, PChar, tick);
    }

    // An empty main hand is the want. Jewellery and a mantle were being noted, and bought, ahead of it.
    if (claimMainWeapon(bot, packets, PChar))
    {
        return static_cast<bool>(bot.shop);
    }
    // The weapon above is the one buy that still happens. Scrolls, ammo, and armour wait.
    if (soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel())))
    {
        return false;
    }

    uint16 plan[16]{};
    const auto held = auctionHeldGear(bot, PChar);
    // A few passes so one idle check walks past pieces with no source to the next one in that slot.
    for (int round = 0; round < 4; ++round)
    {
        playerPlan(bot, PChar, plan);
        bool stepped = false;
        for (uint8 slot = 0; slot < 16; ++slot)
        {
            if (slot == SLOT_AMMO)
            {
                continue;
            }
            const auto id = plan[slot];
            if (id == 0 || id == held || charutils::getItemCount(PChar, id) > 0 || hasSource(PChar, id, false))
            {
                continue;
            }
            noteNoSource(bot, id, whyNone(false), tick);
            if (rememberSkip(bot, id))
            {
                stepped = true;
                askRegear(bot, "skip", id);
            }
        }
        if (!stepped)
        {
            break;
        }
    }

    if (takeAmmo(bot, packets, PChar, tick))
    {
        return true;
    }

    playerPlan(bot, PChar, plan);
    const auto heldNow = auctionHeldGear(bot, PChar);
    for (uint8 slot = 0; slot < 16; ++slot)
    {
        if (slot == SLOT_AMMO)
        {
            continue;
        }
        const auto id = plan[slot];
        if (id == 0 || id == heldNow || charutils::getItemCount(PChar, id) > 0 || !hasSource(PChar, id, false))
        {
            continue;
        }
        if (takeItem(bot, packets, PChar, id, 1, false, tick, 0) == Take::Started)
        {
            return true;
        }
        break;
    }

    if (bot.wantTool != 0)
    {
        if (charutils::getItemCount(PChar, bot.wantTool) > 0)
        {
            bot.wantTool = 0;
        }
        else
        {
            const auto took = takeItem(bot, packets, PChar, bot.wantTool, 1, false, tick, 0);
            if (took == Take::Started)
            {
                return true;
            }
            if (took == Take::NoSource)
            {
                noteNoSource(bot, bot.wantTool, whyNone(false), tick);
            }
        }
    }

    constexpr uint16 kShihei = 1179;
    const bool       ninja   = PChar->GetMJob() == xi::Job::NIN || PChar->GetSJob() == xi::Job::NIN;
    if (ninja && charutils::hasSpell(PChar, static_cast<uint16>(SpellID::Utsusemi_Ichi)) && charutils::getItemCount(PChar, kShihei) < 10)
    {
        const auto took = takeItem(bot, packets, PChar, kShihei, stackQty(kShihei), false, tick, 0);
        if (took == Take::Started)
        {
            return true;
        }
        if (took == Take::NoSource)
        {
            noteNoSource(bot, kShihei, whyNone(false), tick);
        }
    }
    for (const auto item : { kEchoDrops, kSilentOil, kPrismPowder })
    {
        if ((item != kEchoDrops || PChar->GetMaxMP() > 0) && charutils::getItemCount(PChar, item) < 3)
        {
            const auto took = takeItem(bot, packets, PChar, item, stackQty(item), false, tick, 0);
            if (took == Take::Started)
            {
                return true;
            }
            if (took == Take::NoSource)
            {
                noteNoSource(bot, item, whyNone(false), tick);
            }
        }
    }
    if (magic && considerScrolls(bot, packets, PChar, tick))
    {
        return true;
    }
    return false;
}

auto zoneLoopAvoids(const Bot& bot, const uint32 otherId, const xi::ZoneId camp, const timer::time_point now) -> bool
{
    if (bot.zoneAvoidUntil == timer::time_point{} || now >= bot.zoneAvoidUntil)
    {
        return false;
    }
    if (otherId != 0 && bot.zoneAvoidId != 0 && otherId == bot.zoneAvoidId)
    {
        return true;
    }
    return camp != xi::ZoneId{} && bot.zoneAvoidCamp != xi::ZoneId{} && camp == bot.zoneAvoidCamp;
}

// True when this yank would send a member somewhere the leader is not going, or back to a dropped camp.
auto yankHeld(const Bot& bot, CCharEntity* PChar, const xi::ZoneId camp, const timer::time_point tick) -> bool
{
    if (zoneLoopAvoids(bot, 0, camp, tick))
    {
        return true;
    }
    if (PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar)
    {
        return false;
    }
    auto* PLead = leaderOf(PChar);
    if (PLead != nullptr && PLead->loc.zone != nullptr && PLead->getZone() == camp)
    {
        return false;
    }
    if (PLead != nullptr)
    {
        if (const auto* leadBot = missionBot(PLead->id); leadBot != nullptr && leadBot->returnUntil != timer::time_point{})
        {
            return false;
        }
    }
    return true;
}

// Second loop within 30 minutes, and no real player in the party or alliance. Cohort flags are a backstop:
// noteZoneLoop does not set the flag for them.
void dropZoneLoop(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    bot.zoneLoopDrop = false;
    if (bot.keyBot || bot.jpBot || bot.windyBot || bot.haremBot || PChar == nullptr)
    {
        return;
    }

    uint32 toward = 0;
    if (PChar->PParty != nullptr)
    {
        if (auto* lead = PChar->PParty->GetLeader(); lead != nullptr && lead != PChar)
        {
            toward = lead->id;
        }
    }
    xi::ZoneId camp{};
    if (bot.returnCamp)
    {
        camp = bot.returnCamp->zone;
    }
    if (auto* rec = recruitFor(PChar))
    {
        if (toward == 0 && rec->leaderId != 0 && rec->leaderId != PChar->id)
        {
            toward = rec->leaderId;
        }
        if (camp == xi::ZoneId{})
        {
            camp = rec->zone;
        }
        if (rec->leaderId == PChar->id)
        {
            endRecruit(PChar->id, tick);
        }
    }
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        keepStoodClaim(PChar);
    }
    bot.zoneAvoidUntil = tick + std::chrono::minutes(30);
    holdZoneTravel(bot.charId, bot.zoneAvoidUntil);
    bot.zoneAvoidId    = toward;
    bot.zoneAvoidCamp  = camp;
    bot.returnCamp.reset();
    endReturnWindow(bot, PChar);
    bot.headingOut  = false;
    dropOuting(PChar->id);
    if (PChar->PParty != nullptr)
    {
        if (PChar->PParty->GetLeader() == PChar)
        {
            disbandParty(bot, packets);
        }
        else
        {
            leaveParty(bot, packets);
        }
    }
    ShowInfoFmt("bots: {} drops the zone loop for 30 minutes", bot.name);
}

// The mob a call for help just flagged. The battle message names the player, not the mob
// (0x01a_action.cpp Help: both ends of the message are the caller). The battle target is the one
// SetCallForHelpFlag marked. A nearby flagged mob covers a target that changed before this tick.
auto calledMob(CCharEntity* PCaller) -> CMobEntity*
{
    if (PCaller == nullptr || PCaller->loc.zone == nullptr)
    {
        return nullptr;
    }
    if (auto* PTarget = dynamic_cast<CMobEntity*>(PCaller->GetBattleTarget()); PTarget != nullptr && !PTarget->isDead() && PTarget->GetCallForHelpFlag())
    {
        return PTarget;
    }
    CMobEntity* found = nullptr;
    float       best  = 30.0f;
    snapshotHot(PCaller->loc.zone, [&](CMobEntity* PMob) {
        if (PMob == nullptr || PMob->isDead() || !PMob->GetCallForHelpFlag())
        {
            return;
        }
        const float away = distance(PMob->loc.p, PCaller->loc.p);
        if (away < best)
        {
            best  = away;
            found = PMob;
        }
    });
    return found;
}

struct HelpCall
{
    uint32            callerId{};
    uint32            mobId{};
    uint16            targid{};
    xi::ZoneId        zone{};
    std::string       callerName;
    std::string       mobName;
    timer::time_point seen{};
};

std::vector<HelpCall> gHelpCalls;

void noteHelpCall(const uint32 callerId, const timer::time_point tick)
{
    if (callerId == 0 || isPoolChar(callerId))
    {
        return;
    }
    std::erase_if(gHelpCalls, [&](const HelpCall& call) { return tick - call.seen > std::chrono::minutes(3); });
    HelpCall* slot = nullptr;
    for (auto& call : gHelpCalls)
    {
        if (call.callerId == callerId)
        {
            slot = &call;
            break;
        }
    }
    // The first bot in range finds the mob. The rest of this burst only refreshes the stamp.
    if (slot != nullptr && tick - slot->seen < std::chrono::seconds(5))
    {
        slot->seen = tick;
        return;
    }
    auto* PCaller = zoneutils::GetChar(callerId);
    if (PCaller == nullptr || PCaller->loc.zone == nullptr)
    {
        return;
    }
    auto* PMob = calledMob(PCaller);
    if (PMob == nullptr)
    {
        return;
    }
    HelpCall fresh;
    fresh.callerId   = callerId;
    fresh.mobId      = PMob->id;
    fresh.targid     = PMob->targid;
    fresh.zone       = PCaller->getZone();
    fresh.callerName = PCaller->getName();
    fresh.mobName    = prettyName(PMob->getName());
    fresh.seen       = tick;
    if (slot != nullptr)
    {
        *slot = std::move(fresh);
    }
    else
    {
        gHelpCalls.push_back(std::move(fresh));
    }
}

auto helpersOn(const uint32 mobId, const uint32 self) -> int
{
    if (gOnline == nullptr || mobId == 0)
    {
        return 0;
    }
    ensureBotIndex();
    const auto it = gHelpCount.find(mobId);
    if (it == gHelpCount.end())
    {
        return 0;
    }
    int count = it->second;
    if (const auto who = gBotById.find(self); who != gBotById.end() && who->second->helpMob == mobId && count > 0)
    {
        --count;
    }
    return count;
}

auto helpMobOf(CCharEntity* PChar, const Bot& bot) -> CMobEntity*
{
    if (PChar == nullptr || bot.helpTargid == 0)
    {
        return nullptr;
    }
    auto* PMob = dynamic_cast<CMobEntity*>(PChar->GetEntity(bot.helpTargid, TYPE_MOB));
    if (PMob == nullptr || PMob->id != bot.helpMob)
    {
        return nullptr;
    }
    return PMob;
}

void stopHelp(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (bot.helpMob == 0)
    {
        return;
    }
    if (PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        if (auto* PCur = PChar->GetBattleTarget(); PCur != nullptr && PCur->id == bot.helpMob)
        {
            disengage(bot, packets);
        }
    }
    if (bot.focusTarget == bot.helpMob)
    {
        bot.focusTarget = 0;
    }
    bot.helpLootUntil = tick + std::chrono::seconds(90);
    setHelpMob(bot, 0);
    bot.helpTargid    = 0;
}

// A real player's /callforhelp. Join when close, free, and not about to be destroyed. A few bots, then stop.
void considerHelp(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const std::set<uint32>& botIds, const bool companyBusy, const timer::time_point tick)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (bot.helpMob == 0 && bot.helpLootUntil != timer::time_point{} && tick >= bot.helpLootUntil)
    {
        bot.helpLootUntil = {};
        bot.helpCaller    = 0;
        forgetHelpKill(bot.charId);
    }
    if (bot.helpMob != 0)
    {
        auto*       PMob     = helpMobOf(PChar, bot);
        auto*       PCaller  = zoneutils::GetChar(bot.helpCaller);
        const bool  callerOk = PCaller != nullptr && !PCaller->isDead() && PCaller->loc.zone != nullptr && PCaller->getZone() == PChar->getZone();
        bool        left     = !callerOk;
        const bool  mobOk    = PMob != nullptr && !PMob->isDead() && PMob->GetCallForHelpFlag() && PMob->getZone() == PChar->getZone();
        if (callerOk && mobOk)
        {
            const bool onIt = PCaller->PAI != nullptr && PCaller->PAI->IsEngaged() && PCaller->GetBattleTarget() == PMob;
            if (!onIt && distance(PCaller->loc.p, PMob->loc.p) > 40.0f)
            {
                left = true;
            }
        }
        if (!mobOk || left || PChar->isDead() || charZoning(PChar))
        {
            stopHelp(bot, packets, PChar, tick);
        }
        else
        {
            bot.focusTarget = bot.helpMob;
        }
        return;
    }
    if (bot.playerFollowParty != 0 || bot.withPlayer || companyBusy || PChar->isInEvent() || PChar->PBattlefield != nullptr || PChar->isDead() ||
        PChar->status != xi::Status::Normal || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return;
    }
    if (PChar->PParty != nullptr && hasRealPlayer(PChar->PParty, botIds))
    {
        return;
    }
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        if (auto* PCur = PChar->GetBattleTarget(); PCur != nullptr && !PCur->isDead())
        {
            return;
        }
    }
    for (const auto& call : gHelpCalls)
    {
        if (call.callerId == PChar->id || call.zone != PChar->getZone() || tick - call.seen > std::chrono::seconds(30))
        {
            continue;
        }
        auto* PMob = dynamic_cast<CMobEntity*>(PChar->GetEntity(call.targid, TYPE_MOB));
        if (PMob == nullptr || PMob->id != call.mobId || PMob->isDead() || !PMob->GetCallForHelpFlag())
        {
            continue;
        }
        if (distance(PChar->loc.p, PMob->loc.p) > 20.0f)
        {
            continue;
        }
        // TooWeak through VeryTough still helps. IncrediblyTough is a bot that would be destroyed.
        const auto diff = static_cast<uint8>(charutils::CheckMob(static_cast<uint8>(PChar->GetMLevel()), PMob));
        if (diff >= static_cast<uint8>(EMobDifficulty::IncrediblyTough))
        {
            continue;
        }
        if (helpersOn(call.mobId, bot.charId) >= 3)
        {
            continue;
        }
        TripStops help;
        help.shop          = true;
        help.auction       = true;
        help.auctionAlways = true;
        help.activity      = true;
        stopTrips(bot, packets, PChar, tick, "call for help", help);
        endRoute(bot.charId);
        setHelpMob(bot, call.mobId);
        bot.helpTargid  = call.targid;
        bot.helpCaller  = call.callerId;
        bot.focusTarget = call.mobId;
        noteHelpKill(bot, PMob, PChar);
        const auto who = call.callerName.empty() ? std::string("a player") : call.callerName;
        ShowInfoFmt("bots: {} answers {}'s call for help on {}", bot.name, who, call.mobName.empty() ? prettyName(PMob->getName()) : call.mobName);
        return;
    }
}

// That kill's drops, while the caller is a real player. One pass a tick, including the minute after the mob dies.
// LOOT_PASS off leaves those slots to passLoot, which passes while a real player is in the pool.
// Other slots stay with passLoot, including LOOT_AFTER_PASS.
auto passHelpLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    const bool open = bot.helpMob != 0 || (bot.helpLootUntil != timer::time_point{} && tick < bot.helpLootUntil);
    // One loot answer a tick: the hunt-help pass may already have sent one.
    if (PChar != nullptr && answeredLoot(PChar->id))
    {
        return false;
    }
    if (!open || !settingOr<bool>("bots.LOOT_PASS", false) || bot.helpCaller == 0 || isPoolChar(bot.helpCaller) || PChar == nullptr ||
        PChar->PTreasurePool == nullptr || PChar->isInEvent())
    {
        return false;
    }
    std::string who = "a player";
    if (auto* PCaller = zoneutils::GetChar(bot.helpCaller); PCaller != nullptr && !PCaller->getName().empty())
    {
        who = PCaller->getName();
    }
    auto*       PPool = PChar->PTreasurePool;
    const auto& items = PPool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || PPool->hasLottedItem(PChar, slot) || PPool->hasPassedItem(PChar, slot) || !helpKillItem(bot, PChar, PPool, slot, id))
        {
            continue;
        }
        // A refused pass still ends the tick. passDrop returns false for that and lets its caller decide.
        recordPass(bot, packets, PChar, slot, id, who);
        return true;
    }
    return false;
}

// The party leader when that leader is a real player. Loaded on this process, or the accounts_parties
// row when they zoned onto another map (PopMember nulls GetLeader). The row is cached for a few
// seconds. The character pointer is resolved again every call and is never cached.
struct LeadRow
{
    uint32            id{};
    std::string       name;
    xi::ZoneId        zone{};
    position_t        pos{};
    bool              real{};
    timer::time_point at{};
};

struct RealLead
{
    CCharEntity* who{};
    uint32       id{};
    std::string  name;
    xi::ZoneId   zone{};
    position_t   pos{};
};

std::map<uint32, LeadRow> gLeadRows;

auto playerLeadOf(CCharEntity* PChar) -> std::optional<RealLead>
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar)
    {
        return std::nullopt;
    }
    if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()))
    {
        if (isPoolChar(PLead->id))
        {
            return std::nullopt;
        }
        RealLead lead;
        lead.who  = PLead;
        lead.id   = PLead->id;
        lead.name = PLead->getName();
        lead.zone = PLead->loc.zone != nullptr ? PLead->getZone() : xi::ZoneId{};
        lead.pos  = PLead->loc.p;
        if (lead.name.empty())
        {
            lead.name = "a player";
        }
        return lead;
    }
    if (PChar->PParty->GetLeader() != nullptr)
    {
        return std::nullopt;
    }
    const auto partyId = PChar->PParty->GetPartyID();
    if (partyId == 0)
    {
        return std::nullopt;
    }
    const auto now = timer::now();
    auto       it  = gLeadRows.find(partyId);
    if (it == gLeadRows.end() || now - it->second.at >= std::chrono::seconds(5))
    {
        LeadRow row;
        row.at          = now;
        const auto rset = ([&]
                           {
                               bots::BotDbTimer t;
                               return db::preparedStmt("SELECT chars.charid, chars.charname, chars.pos_zone, chars.pos_x, chars.pos_y, chars.pos_z, chars.pos_rot "
                                                       "FROM accounts_parties "
                                                       "JOIN chars ON chars.charid = accounts_parties.charid "
                                                       "WHERE accounts_parties.partyid = ? AND (accounts_parties.partyflag & ?) != 0 LIMIT 1",
                                                       partyId, PARTY_LEADER);
                           }());
        if (rset && rset->rowsCount() && rset->next())
        {
            row.id           = rset->get<uint32>("charid");
            row.name         = rset->get<std::string>("charname");
            row.zone         = static_cast<xi::ZoneId>(rset->get<uint16>("pos_zone"));
            row.pos.x        = rset->get<float>("pos_x");
            row.pos.y        = rset->get<float>("pos_y");
            row.pos.z        = rset->get<float>("pos_z");
            row.pos.rotation = rset->get<uint8>("pos_rot");
            row.real         = row.id != 0 && !isPoolChar(row.id);
        }
        it = gLeadRows.insert_or_assign(partyId, std::move(row)).first;
    }
    if (!it->second.real)
    {
        return std::nullopt;
    }
    RealLead lead;
    lead.id   = it->second.id;
    lead.name = it->second.name.empty() ? "a player" : it->second.name;
    lead.zone = it->second.zone;
    lead.pos  = it->second.pos;
    if (auto* PLive = zoneutils::GetChar(lead.id); PLive != nullptr && !isPoolChar(PLive->id))
    {
        lead.who = PLive;
        if (!PLive->getName().empty())
        {
            lead.name = PLive->getName();
        }
        if (PLive->loc.zone != nullptr)
        {
            lead.zone = PLive->getZone();
            lead.pos  = PLive->loc.p;
        }
    }
    return lead;
}

auto usableSpot(const position_t& pos) -> bool
{
    return positionOk(pos) && !(pos.x == 0.0f && pos.z == 0.0f);
}

// A real player's exp party. More than 7 levels under the highest member is the server's exp cut.
// A Sage, a helper, an order, or a mission is not an exp invite.
auto expGapBlocks(const Bot& bot, CCharEntity* PChar, CCharEntity* PFrom) -> bool
{
    if (PChar == nullptr || PFrom == nullptr || isPoolChar(PFrom->id) || playerHelpRole(bot))
    {
        return false;
    }
    // Exp uses the synced level of alliance members who are in this zone. Someone in Jeuno does not cut a camp here.
    int high = static_cast<int>(charutils::GetExpLevel(PFrom));
    auto consider = [&](CParty* party)
    {
        if (party == nullptr)
        {
            return;
        }
        for (auto* member : party->members)
        {
            if (member == nullptr || member->loc.zone == nullptr || member->getZone() != PFrom->getZone())
            {
                continue;
            }
            high = std::max(high, static_cast<int>(charutils::GetExpLevel(member)));
        }
    };
    consider(PFrom->PParty);
    if (PFrom->PParty != nullptr && PFrom->PParty->m_PAlliance != nullptr)
    {
        for (auto* party : PFrom->PParty->m_PAlliance->partyList)
        {
            consider(party);
        }
    }
    return high > static_cast<int>(charutils::GetExpLevel(PChar)) + 7;
}

// "joined a party with X (band, where)". think() and the cross-map follow each have their own name.
void noteJoined(Bot& bot, CCharEntity* PChar, const std::string& name)
{
    const auto [bandLo, bandHi] = partyBandRange(partyBandCenter(PChar));
    const auto band             = bandLo == bandHi ? fmt::format("{}", bandLo) : fmt::format("{}-{}", bandLo, bandHi);
    const auto where            = PChar->loc.zone != nullptr ? prettyName(PChar->loc.zone->getName()) : std::string("?");
    noteEvent(bot, fmt::format("joined a party with {} ({}, {})", name, band, where));
}

// Once per party: drop the trips that would keep owning movement, then log the walk.
void notePlayerFollow(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    // Already following this party, and the leader is still the real player in the member list.
    // playerLeadOf copies the name on every call. A leader who has zoned off still takes that path.
    if (bot.playerFollowParty != 0 && PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetPartyID() == bot.playerFollowParty)
    {
        if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader()); PLead != nullptr && !isPoolChar(PLead->id))
        {
            return;
        }
    }
    const auto lead = playerLeadOf(PChar);
    if (!lead)
    {
        if (bot.playerFollowParty != 0)
        {
            endRoute(bot.charId);
            bot.playerFollowParty = 0;
            bot.playerFollowDrop  = 0;
            bot.followStallAt     = {};
            bot.followFellBack    = false;
        }
        return;
    }
    const auto partyId = PChar->PParty->GetPartyID();
    if (partyId == 0)
    {
        return;
    }
    const bool greeted = bot.withPlayer;
    bot.withPlayer     = true;
    bot.playerGoneAt   = {};
    if (!greeted && bot.playerWithAt == timer::time_point{})
    {
        bot.playerWithAt = timer::now();
    }
    if (bot.playerFollowParty == partyId)
    {
        return;
    }
    dropMissionTrip(bot);
    dropHourglassErrand(bot);
    dropBagErrand(bot);
    // The party errand is only the first spell, and only while this mage can cast nothing
    // (Cure, Stone, or that job's first). A later scroll is bought in town (partyTown).
    if (playerHelpRole(bot) || !coreShopTrip(bot))
    {
        releaseShop(bot, "joined a party");
    }
    else if (bot.shop)
    {
        bot.shop->partyErrand = true;
    }
    bot.auction.reset();
    bazaarShut(bot, packets, PChar);
    clearPartyMeet(bot);
    // Before dropRecruit erases the stay. A member does not touch the party's claim while the leader is still walking.
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        keepStoodClaim(PChar);
    }
    dropRecruit(PChar->id);
    endHeadOut(bot, PChar);
    bot.returnCamp.reset();
    endReturnWindow(bot, PChar);
    bot.headingOut  = false;
    dropOuting(PChar->id);
    bot.order.reset();
    bot.queued.clear();
    bot.stay        = false;
    bot.followId    = 0;
    bot.assistId    = 0;
    bot.holdTarget  = 0;
    bot.focusTarget = 0;
    bot.egSit      = false;
    bot.egFarm     = false;
    bot.eventHold  = false;
    if (bot.sitting)
    {
        setSitting(bot, packets, false);
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        setResting(bot, packets, false);
    }
    if (bot.helpMob != 0)
    {
        bot.helpLootUntil = timer::now() + std::chrono::seconds(90);
        setHelpMob(bot, 0);
        bot.helpTargid    = 0;
    }
    endRoute(bot.charId);
    bot.playerFollowParty = partyId;
    bot.playerFollowDrop  = 0;
    bot.followStallAt     = {};
    bot.followFellBack    = false;
    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        if (auto* POld = PChar->GetBattleTarget(); POld != nullptr)
        {
            bot.playerFollowDrop = POld->id;
        }
    }
    if (!greeted)
    {
        noteJoined(bot, PChar, lead->name);
        greet(bot);
    }
    ShowInfoFmt("bots: {} joins {} and heads to them ({})", bot.name, lead->name, campZoneText(PChar, lead->zone));
}

// Once per bot per reason, for the life of the process. A later tick of the same block does not log again.
std::map<uint32, std::set<std::string>> followMisses;

void noteFollowMiss(const uint32 id, const char* reason, const std::string& line)
{
    if (reason == nullptr || !followMisses[id].emplace(reason).second)
    {
        return;
    }
    ShowInfoFmt("{}", line);
}

// A follow order whose subject is a real party member. Empty when the player already leads
// (that walk is walkToRealLeader) or stay cleared the order.
auto realFollowSubject(const Bot& bot, CCharEntity* PChar) -> CCharEntity*
{
    if (bot.stay || bot.followId == 0 || bot.playerFollowParty != 0 || PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    for (auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember->id != bot.followId)
        {
            continue;
        }
        auto* PWho = dynamic_cast<CCharEntity*>(PMember);
        if (PWho != nullptr && !isPoolChar(PWho->id))
        {
            return PWho;
        }
        return nullptr;
    }
    return nullptr;
}

auto leadFromMember(CCharEntity* PWho) -> RealLead
{
    RealLead lead;
    lead.who  = PWho;
    lead.id   = PWho->id;
    lead.name = PWho->getName();
    if (lead.name.empty())
    {
        lead.name = "a player";
    }
    if (PWho->loc.zone != nullptr)
    {
        lead.zone = PWho->getZone();
        lead.pos  = PWho->loc.p;
    }
    return lead;
}

// Same zone: the ordinary follow. Another zone: the zone-line walk when MOVE_PARTY can route
// (the 60 s stall lives in holdLeader). A zone line is walked. travel() runs only when that
// pair has no zone line. campYields false is a follow order: a camp spot does not override it.
void walkTowardReal(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const RealLead& lead, const bool campYields)
{
    // Stay, a named partner, the camp spot, and Dynamis markings are the same branches follow used.
    auto*       PPartyLead = leaderOf(PChar);
    auto*       PGuide     = partner(PChar, bot.followId, PPartyLead);
    const auto  company    = lookAlliance(PChar);
    const bool  keyGather  = keyAllianceGather(bot, PChar);
    if ((company.player || keyGather) && PGuide == nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && company.mainLeader != nullptr &&
        company.mainLeader != PChar)
    {
        PGuide = company.mainLeader;
    }
    const bool allianceLead = (company.player || keyGather) && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar;
    // A marked camp holds the party: the player leader runs out to pull and comes back. A follow order
    // ("follow me") is the one thing that skips the camp, and it ends on its own (see realFollowSubject).
    if (campYields && !allianceLead)
    {
        if (const auto camp = campSpot(PChar))
        {
            if (distance(PChar->loc.p, *camp) > kCampSpread)
            {
                stepNearCamp(PChar, *camp, tick);
            }
            return;
        }
    }
    if (bot.stay)
    {
        return;
    }
    // A follow order walks to its subject below, including across a zone line. This shortcut
    // is the player-leader path's named partner, and it does not cross with the 60 s stall.
    if (campYields && bot.followId != 0 && PGuide != nullptr)
    {
        followOrDynamis(bot, packets, PChar, PGuide, tick);
        return;
    }
    CCharEntity* toward = lead.who != nullptr && lead.who->loc.zone != nullptr ? lead.who : PGuide;
    if (toward != nullptr && toward->loc.zone != nullptr && dynamisOn() && dynamisZone(toward->getZone()) && toward->getZone() != PChar->getZone())
    {
        followOrDynamis(bot, packets, PChar, toward, tick);
        return;
    }
    const bool loadedHere = lead.who != nullptr && lead.who->loc.zone != nullptr && lead.who->getZone() == PChar->getZone();
    if (loadedHere)
    {
        clearLeaderReach(bot);
        bot.followStallAt  = {};
        bot.followFellBack = false;
        // isDead reads PAI. A player with no AI is not a corpse to walk to.
        const bool dead = lead.who->PAI != nullptr && lead.who->isDead();
        if (lead.who->PAI == nullptr || lead.who->inMogHouse() || lead.who->status != xi::Status::Normal || dead)
        {
            // Dead is the raise walk. Mog house and any other status wait. Neither is a finished follow.
            const char* why = "not ready";
            if (dead)
            {
                why = "dead";
            }
            else if (lead.who->inMogHouse())
            {
                why = "in a mog house";
            }
            noteFollowMiss(PChar->id, why, fmt::format("bots: {} follow waits: {} is {}", bot.name, lead.name, why));
            return;
        }
        if (routeActive(PChar->id))
        {
            endRoute(PChar->id);
        }
        followMisses.erase(PChar->id); // the follow is going again: a later wait logs once more
        follow(PChar, lead.who, tick, &packets);
        return;
    }
    const auto  dest = lead.who != nullptr && lead.who->loc.zone != nullptr ? lead.who->getZone() : lead.zone;
    const auto& at   = lead.who != nullptr && lead.who->loc.zone != nullptr ? lead.who->loc.p : lead.pos;
    const auto  stepToSpot = [&]()
    {
        if (!usableSpot(at))
        {
            return;
        }
        if (!followerKeepsPath(PChar, at, tick))
        {
            if (const auto step = moveToward(PChar, at, kFollowDistance, tick); step.queried)
            {
                noteFollowerPath(PChar->id, at, tick);
            }
        }
    };
    // Each site still reads the setting when it runs. 0 means the old 60 second wait.
    const auto fallbackWait = [&]()
    {
        return std::chrono::seconds(moveFallbackSeconds() > 0 ? moveFallbackSeconds() : 60);
    };
    if (static_cast<uint16>(dest) == 0)
    {
        // No zone to walk to. Keep the follow and retry; do not treat the return as arrival.
        noteFollowMiss(PChar->id, "zone", fmt::format("bots: {} follow has no zone for {}", bot.name, lead.name));
        return;
    }
    if (dest == PChar->getZone())
    {
        clearLeaderReach(bot);
        bot.followStallAt  = {};
        bot.followFellBack = false;
        if (lead.who != nullptr && lead.who->inMogHouse())
        {
            noteFollowMiss(PChar->id, "mog", fmt::format("bots: {} follow waits: {} is in a mog house", bot.name, lead.name));
            return;
        }
        if (routeActive(PChar->id))
        {
            endRoute(PChar->id);
        }
        stepToSpot();
        return;
    }
    // A zone loop's 30 minute hold must not keep a follower off a leader who changed zone.
    // The 60 second loop block inside travel() still applies.
    releaseZoneTravel(PChar->id);
    const bool partyWalk = movePartyOn() && partyWalkOk(PChar, PChar->getZone(), dest);
    const bool shipBlock = !shipDenied(PChar->getZone(), dest, PChar).empty();
    const bool fighting  = PChar->PAI != nullptr && PChar->PAI->IsEngaged();

    // One log per stall, then the existing instant hop. A later retry stays quiet.
    const auto followMiss = [&]()
    {
        if (bot.followFellBack)
        {
            return;
        }
        bot.followFellBack = true;
        ShowInfoFmt("bots: {} follow to {} did not start", bot.name, campZoneText(PChar, dest));
    };
    const auto followFallback = [&]()
    {
        if (shipBlock)
        {
            bot.followStallAt = {};
            return;
        }
        endRoute(PChar->id);
        bot.followStallAt = tick;
        if (!usableSpot(at))
        {
            followMiss();
            return;
        }
        const auto moved = travel(PChar, dest, at, "follow");
        if (bot.followFellBack)
        {
            return;
        }
        bot.followFellBack = true;
        if (moved == TravelResult::Moved)
        {
            const auto waited = static_cast<int>(fallbackWait().count());
            ShowInfoFmt("bots: {} walk fallback instant {} -> {} (follow, {}s)", bot.name, campZoneText(PChar, PChar->getZone()), campZoneText(PChar, dest), waited);
            return;
        }
        ShowInfoFmt("bots: {} follow to {} did not start", bot.name, campZoneText(PChar, dest));
    };

    // Past, Sky, Sea, Dynamis, and a pair with no zone line stay instant, even when MOVE_PARTY is on.
    // A real player's party is never dropped from here. A refused hop logs once.
    if (movePartyOn() && !partyWalk && !shipBlock)
    {
        dropPartyRoute(PChar->id);
        if (!usableSpot(at) || travel(PChar, dest, at, "follow") != TravelResult::Moved)
        {
            followMiss();
        }
        return;
    }
    // The hop hold is its own 60 s stall (leaderReachAt). While it holds, stand: the instant hop
    // below must not cross a zone line during a hop-cap deny.
    const bool held = partyWalk && holdLeader(bot, &packets, PChar, dest, tick);
    if (held)
    {
        return;
    }
    if (partyWalk || shipBlock || moveMissionsOn())
    {
        const auto step = routeToZone(PChar, dest, tick, partyWalk ? "pfollow" : "follow", &bot, &packets, usableSpot(at) ? at : position_t{});
        if (step == RouteMove::Arrived || step == RouteMove::Zoning)
        {
            bot.followStallAt  = {};
            bot.followFellBack = false;
            if (step == RouteMove::Arrived)
            {
                if (lead.who != nullptr && lead.who->PAI != nullptr && lead.who->loc.zone != nullptr && lead.who->getZone() == PChar->getZone() &&
                    lead.who->status == xi::Status::Normal && !lead.who->inMogHouse() && !lead.who->isDead())
                {
                    follow(PChar, lead.who, tick, &packets);
                }
                else
                {
                    stepToSpot();
                }
            }
            return;
        }
        if (step == RouteMove::Failed && !partyWalk)
        {
            if (shipBlock || !usableSpot(at) || travel(PChar, dest, at, "follow") != TravelResult::Moved)
            {
                if (!shipBlock)
                {
                    followMiss();
                }
            }
            return;
        }
        if (step == RouteMove::Failed && partyWalk && !routeHopHeld(PChar->id, PChar->getZone(), dest, tick))
        {
            // failRoute already logged. The first failure starts the stall clock; the hop waits out the
            // 60s walk fallback (MOVE_FALLBACK_SECONDS), then repeats no more often than that.
            const auto wait = fallbackWait();
            if (bot.followStallAt == timer::time_point{})
            {
                bot.followStallAt = tick;
                return;
            }
            if (tick - bot.followStallAt >= wait)
            {
                followFallback();
            }
            return;
        }
        if (routeStepping(PChar->id) || routeDeckWait(PChar->id))
        {
            bot.followStallAt  = {};
            bot.followFellBack = false;
            return;
        }
    }
    else
    {
        if (!usableSpot(at) || travel(PChar, dest, at, "follow") != TravelResult::Moved)
        {
            followMiss();
        }
        return;
    }
    if (fighting || routeStepping(PChar->id) || routeDeckWait(PChar->id))
    {
        // Walking, on a deck, or in a fight: not a stall. A fight restarts the clock so the walk
        // gets its full chance afterwards instead of hopping the moment the mob dies.
        bot.followStallAt = {};
        if (!fighting)
        {
            bot.followFellBack = false;
        }
        return;
    }
    if (bot.followStallAt == timer::time_point{})
    {
        bot.followStallAt = tick;
        return;
    }
    const auto wait = fallbackWait();
    if (tick - bot.followStallAt >= wait)
    {
        followFallback();
    }
}

void walkToRealLeader(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    const auto lead = playerLeadOf(PChar);
    if (!lead || PChar->loc.zone == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->status != xi::Status::Normal ||
        PChar->isInEvent())
    {
        return;
    }
    walkTowardReal(bot, packets, PChar, tick, *lead, true);
}

// A follow order to a real party member. Same walker as a player leader, including the 60 s stall.
// Stay, or clearing followId, stops it. A camp marker does not.
void walkToOrderedMember(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar->loc.zone == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->status != xi::Status::Normal || PChar->isInEvent())
    {
        return;
    }
    auto* PWho = realFollowSubject(bot, PChar);
    if (PWho == nullptr)
    {
        return;
    }
    walkTowardReal(bot, packets, PChar, tick, leadFromMember(PWho), false);
}

// True while this bot is still on the way to the town where its band forms. Arriving clears the trip.
// MOVE_* walks zone lines when that movement is on; otherwise this is the same instant zone change as a recruit yank.
auto onPartyMeet(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    // Invited on the way to the meet, by a bot leader standing there. Joining used to drop the walk, and with the
    // leader in another zone nothing else moved the member: it stood where it accepted until the leader kicked it.
    // The walk goes on until the member is in the leader's zone; follow takes over there.
    bool walkOn = false;
    if (PChar->PParty != nullptr && bot.partyMeet && !bot.withPlayer && !partyHasRealPlayer(PChar->PParty) && PChar->loc.zone != nullptr)
    {
        const auto* PLead = PChar->PParty->GetLeader();
        walkOn            = PLead != nullptr && PLead != PChar && PLead->objtype == TYPE_PC && isPoolChar(PLead->id) && PLead->loc.zone != nullptr &&
                 PLead->getZone() == bot.partyMeet->zone && PChar->getZone() != PLead->getZone();
    }
    if (PChar->PParty != nullptr && !walkOn)
    {
        meetGiveUps().erase(bot.charId);
        clearPartyMeet(bot);
        return false;
    }
    // A shop, fish, craft, auction, bazaar, or farm trip already owns the bot. Leave it,
    // and leave partyMeet set so the gather resumes when the trip ends.
    const bool busy = tripOwnsBot(bot);
    if (busy)
    {
        return false;
    }
    // A citizen or a mission is not walking to town. A stale partyMeet would skip the empty-zone idle forever.
    // Do not endRoute: the walker may be the mission, hourglass, or bag trip.
    if (bot.mission || bot.hourglass || bot.bag)
    {
        bot.partyMeet.reset();
        return false;
    }
    if (bot.citizen || bot.egFarm || bot.withPlayer || sageFull(bot))
    {
        clearPartyMeet(bot);
        return false;
    }
    if (!bot.partyMeet)
    {
        return false;
    }
    // The fill already cleared this, or a meet was set on the same tick. Drop the meet without
    // endRoute: that would cancel the walk presence just started.
    if (zonePresenceOn() && (bot.presenceZone != 0 || (PChar->PParty == nullptr && presencePinned(bot, tick) != 0)))
    {
        bot.partyMeet.reset();
        return false;
    }
    if (PChar->isDead() || PChar->status == xi::Status::Disappear || PChar->requestedZoneChange || PChar->isInEvent())
    {
        return true;
    }
    // Engaged, or a mob already hitting this bot. Return so the caller reaches the fight.
    // The event check above still holds the tick: a cutscene is not a fight.
    if (underAttack(PChar))
    {
        return false;
    }
    const auto spot = *bot.partyMeet;
    // Arrived in the town at the zone line. The stand is further in; routeToZone stops at the line.
    if (PChar->loc.zone != nullptr && PChar->getZone() == spot.zone)
    {
        meetGiveUps().erase(bot.charId);
        constexpr float kMeetNear = 5.0f;
        if (distance(PChar->loc.p, spot.pos) > kMeetNear)
        {
            if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
            {
                setResting(bot, packets, false);
            }
            walkTo(PChar, spot.pos, kMeetNear, tick, "party");
            return true;
        }
        clearPartyMeet(bot);
        return false;
    }
    // A town on another map process is that process's recruit. Zoning at it here repeats every tick.
    if (splitMode() && !zoneLocal(spot.zone))
    {
        clearPartyMeet(bot);
        return false;
    }
    if (bot.activity == Activity::Solo || bot.activity == Activity::Seeking)
    {
        stopActivity(bot, tick, "party");
    }
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        setResting(bot, packets, false);
    }
    // MOVE_PARTY walks when both ends are ordinary zones with a zone line between them.
    // A failed party route stands for the closed-trip hold. Three failures clear the meet.
    // Past, Sky, Sea, Dynamis, and a pair with no zone line stay on travel().
    // MOVE_MISSIONS alone still walks, and a failure travels, because that trip is not closed while MOVE_PARTY is off.
    // MEET_FIX never refuses a meet on its own clock. A search that never got a plan slot used to own
    // the tick until logout with no line at all. On: log why the walk has not started and when it does,
    // keep the three tries and the 60s closed hold, and travel() after the third failure or after
    // ten minutes with no hop list in hand, instead of parking the meet or leaving the bot standing.
    const bool shipBlock = PChar->loc.zone != nullptr && !shipDenied(PChar->getZone(), spot.zone, PChar).empty();
    const bool canWalk   = PChar->loc.zone != nullptr && (partyWalkOk(PChar, PChar->getZone(), spot.zone) || shipBlock);
    const bool fix       = meetFixOn();
    auto&      give      = meetGiveUps()[bot.charId];
    // A party route stands (Moving) when the search found no crossing for a missing pass. That stand
    // is a failed meet: give it up for the hop window, or the meet never ends.
    const auto holdMeet = [&](const timer::time_point until)
    {
        auto& row = meetGiveUps()[bot.charId];
        row.fails = 0;
        row.until = until;
        clearPartyMeet(bot);
    };
    const auto parkMeet = [&]()
    {
        holdMeet(tick + std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes())));
    };
    const auto shipGiveUp = [&]() -> bool
    {
        if (!shipBlock || !routeShipHeld(bot.charId))
        {
            return false;
        }
        if (fix)
        {
            const auto why = shipDenied(PChar->getZone(), spot.zone, PChar);
            ShowInfoFmt("bots: {} meet refused: {}", bot.name, why.empty() ? std::string_view("no pass") : why);
        }
        parkMeet();
        return true;
    };
    // MEET_FIX: the instant move the non-closed path already uses. failRoute keeps the fallback row,
    // so the route is ended first.
    const auto meetTravel = [&](const char* why)
    {
        ShowInfoFmt("bots: {} meet travels: {}", bot.name, why);
        give.fails = 0;
        // A travel() that does not land waits another ten minutes, not one think.
        meetClockStart(give.noHop, static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(tick.time_since_epoch()).count()));
        endRoute(bot.charId);
        travel(PChar, spot.zone, spot.pos, "party");
    };
    // After routeToZone. One "meet walk starts" per assignment (both settings). MEET_FIX also logs
    // "meet waiting: <reason>" when the reason changes and travels after ten minutes with no hop.
    // True when the meet travelled.
    const auto meetWatch = [&]() -> bool
    {
        // A ship-blocked stand is routeStepping too. That is not a walk that has started.
        const bool stepping = routeNamed(bot.charId, "party") && routeStepping(bot.charId) && !routeShipHeld(bot.charId);
        if (stepping && !give.startLogged)
        {
            give.startLogged = true;
            ShowInfoFmt("bots: {} meet walk starts toward {}", bot.name, campZoneText(PChar, spot.zone));
        }
        if (!fix)
        {
            return false;
        }
        // A voyage clears the hop list on purpose. It is progress, not a wait.
        const bool  deck = routeDeckWait(bot.charId);
        const char* why  = meetWaitWhy(stepping, deck, routeClosedHeld(bot.charId, tick), routeSearching(bot.charId), routeMeetServed(bot.charId));
        if (why == nullptr)
        {
            if (stepping)
            {
                give.waitWhy = nullptr; // a later wait on this assignment logs again
            }
        }
        else if (give.waitWhy == nullptr || std::string_view(why) != give.waitWhy)
        {
            give.waitWhy = why;
            ShowInfoFmt("bots: {} meet waiting: {}", bot.name, why);
        }
        // No pass for the ship: travel() would be the teleport onto the other continent that 225ec8d avoids.
        const auto nowSec  = static_cast<std::int64_t>(std::chrono::duration_cast<std::chrono::seconds>(tick.time_since_epoch()).count());
        // A search that got one slice and then keeps waiting ("route search") is still no route in hand: keep
        // counting, or the first slice would reset the three minutes (S415 R7 audit).
        const bool planWait = why != nullptr && (std::string_view(why) == "search queue" || std::string_view(why) == "route search");
        const bool queueAt  = meetQueueDue(give.noHop, nowSec, planWait);
        if (meetNoHopDue(give.noHop, nowSec, stepping || deck))
        {
            if (shipBlock)
            {
                // No pass for the ship: never teleport across the sea, but do not stand until logout either.
                ShowInfoFmt("bots: {} meet refused: no ship pass", bot.name);
                parkMeet();
                return false;
            }
            meetTravel("no hop in 10 minutes");
            return true;
        }
        // Three minutes with no plan slot. A ship-blocked pair waits for the ten-minute park above:
        // travel() there is the teleport across the sea.
        if (queueAt && !shipBlock)
        {
            meetTravel("search queue");
            return true;
        }
        return false;
    };
    if (movePartyOn() && canWalk)
    {
        const auto step = routeToZone(PChar, spot.zone, tick, "party", &bot, &packets, spot.pos);
        if (shipGiveUp())
        {
            return false;
        }
        if (step == RouteMove::Failed)
        {
            // 225ec8d's counting: a recorded hop deny holds the meet until it ends; any other
            // failure stands the 60s closed hold and walks again, three times.
            const auto until = routeHopUntil(bot.charId, PChar->getZone(), spot.zone);
            const bool deny  = until != timer::time_point{};
            if (!deny)
            {
                ++give.fails;
            }
            // A ship with no pass parks as in 225ec8d: travel() would cross the sea.
            switch (decideMeetFail(fix && !shipBlock, deny, static_cast<int>(give.fails)))
            {
                case MeetFail::HoldDeny:
                    // MEET_FIX: a walk over the hop cap never finishes, so the meet travels instead of
                    // being held and re-assigned forever (the MOVE_MISSIONS branch below does the same).
                    if (fix && !shipBlock)
                    {
                        meetTravel("over the hop cap");
                        return true;
                    }
                    holdMeet(until);
                    return false;
                case MeetFail::Park:
                    parkMeet();
                    return false;
                case MeetFail::Travel:
                    meetTravel("3 failed walks");
                    return true;
                case MeetFail::Retry:
                    break;
            }
        }
        (void)meetWatch();
        return true;
    }
    if (moveMissionsOn() && canWalk)
    {
        const auto step = routeToZone(PChar, spot.zone, tick, "party", &bot, &packets, spot.pos);
        if (shipGiveUp())
        {
            return false;
        }
        if (step == RouteMove::Failed)
        {
            // A hop-cap deny from another caller used to return here with the meet still set,
            // so the band waited out the window. Clear it, then travel: this trip is not closed.
            if (const auto until = routeHopUntil(PChar->id, PChar->getZone(), spot.zone); until != timer::time_point{} && tick < until)
            {
                holdMeet(until);
            }
            else
            {
                // failRoute keeps the fallback row. The next walk would take the rest hop at once.
                endRoute(bot.charId);
            }
            travel(PChar, spot.zone, spot.pos, "party");
            return true;
        }
        (void)meetWatch();
        return true;
    }
    if (shipBlock)
    {
        // No walk switch, and no pass. Do not teleport onto the other continent.
        // No ten-minute travel() here either: that would be the same teleport.
        (void)routeToZone(PChar, spot.zone, tick, "party", &bot, &packets, spot.pos);
        if (shipGiveUp())
        {
            return false;
        }
        const bool stepping = routeNamed(bot.charId, "party") && routeStepping(bot.charId) && !routeShipHeld(bot.charId);
        if (stepping && !give.startLogged)
        {
            give.startLogged = true;
            ShowInfoFmt("bots: {} meet walk starts toward {}", bot.name, campZoneText(PChar, spot.zone));
        }
        return true;
    }
    // S415 R34d (c): a party route still in hand (a hop-deny hold, an Over-cached pair) ends before the instant move.
    dropPartyRoute(bot.charId);
    travel(PChar, spot.zone, spot.pos, "party");
    return true;
}

// A recruiter has this name on the invite it is about to send. Zoning them home first
// is the other half of a recruit yank.
auto recruitNamed(const std::string& name) -> bool
{
    if (name.empty())
    {
        return false;
    }
    // A miss is remembered for a second. Every idle home walk used to scan recruits
    // and the online list on every think.
    static std::map<std::string, timer::time_point> missUntil;
    const auto                                      now = timer::now();
    if (const auto it = missUntil.find(name); it != missUntil.end())
    {
        if (now < it->second)
        {
            return false;
        }
        missUntil.erase(it);
    }
    ensureInviteNames();
    if (gInviteNames.contains(name))
    {
        return true;
    }
    if (missUntil.size() > 256)
    {
        std::erase_if(missUntil, [&](const auto& item) { return now >= item.second; });
    }
    missUntil[name] = now + std::chrono::seconds(1);
    return false;
}

// Party, recruit, or hunt. The idle home walk does not run for these: that walk
// against the recruit yank is the (home, recruit) zone loop.
// A leftover accounts_parties row is not a party. The row holds only for the
// short window after enterZone, while ReloadParty has not put PParty back.
auto cohortHomeHeld(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr)
    {
        return true;
    }
    if (haremLeading(bot.charId) || recruitNamed(bot.name))
    {
        return true;
    }
    if (!partyGapOpen(PChar->id))
    {
        return false;
    }
    return partyRowRecent(PChar->id);
}

// A real player's invite that this tick still cannot accept. Bot-to-bot invites are left as they are.
// Logged once, then declineInvite every tick until the pending invite clears, so the client's window goes.
struct InviteHold
{
    uint32            from{};
    timer::time_point since{};
    bool              told{};
};

std::map<uint32, InviteHold> inviteHolds;
std::map<uint32, uint32>     allianceDeclineTold;

void noteStaleInvite(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const char* why)
{
    if (PChar == nullptr || why == nullptr)
    {
        return;
    }
    const auto fromId = PChar->InvitePending.entity.UniqueNo;
    if (fromId == 0)
    {
        inviteHolds.erase(PChar->id);
        return;
    }
    if (isPoolChar(fromId))
    {
        return;
    }
    auto& hold = inviteHolds[PChar->id];
    if (hold.from != fromId || hold.since == timer::time_point{})
    {
        hold.from  = fromId;
        hold.since = tick;
        hold.told  = false;
    }
    if (tick - hold.since < std::chrono::seconds(30))
    {
        return;
    }
    // 0x074 is blockedBy(InEvent), and a character with no zone cannot answer. Leave InvitePending
    // alone and do not log: the decline goes out on the first tick the server will process it.
    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear || PChar->isInEvent())
    {
        return;
    }
    if (!hold.told)
    {
        hold.told = true;
        std::string who = "a player";
        if (auto* PFrom = zoneutils::GetChar(fromId); PFrom != nullptr && !PFrom->getName().empty())
        {
            who = PFrom->getName();
        }
        ShowInfoFmt("bots: {} declines {}'s invite: {}", bot.name, who, why);
    }
    declineInvite(bot, packets);
}

void forgetPartyHolds(const uint32 charId)
{
    inviteHolds.erase(charId);
    allianceDeclineTold.erase(charId);
    dropLeadHandoff(charId);
}

namespace
{

// centre from the recruit row, and the live party lo/hi. A bot with no party uses its own level for all three.
struct PartySpan
{
    int center;
    int lo;
    int hi;
};

auto partySpan(const CCharEntity* PChar) -> PartySpan
{
    const int level = static_cast<int>(PChar->GetMLevel());
    PartySpan span{ level, level, level };
    if (const auto* rec = recruitFor(PChar))
    {
        span.center = static_cast<int>(rec->center);
    }
    if (PChar->PParty != nullptr)
    {
        span.lo = 255;
        span.hi = 0;
        for (const auto* PMember : PChar->PParty->members)
        {
            span.lo = std::min(span.lo, static_cast<int>(PMember->GetMLevel()));
            span.hi = std::max(span.hi, static_cast<int>(PMember->GetMLevel()));
        }
    }
    return span;
}

// True when this tick has to stop: the rod was reeled in, or the bazaar is still closing.
// logPerson is think()'s lines. takeInvite does not name the player or count the interaction.
auto inviteCloseTrips(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool logPerson) -> bool
{
    if (interactionsOn())
    {
        auto*      PFrom  = logPerson ? zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo) : nullptr;
        const bool person = PFrom != nullptr && !isPoolChar(PFrom->id);
        if (PChar->isFishing())
        {
            releaseRod(bot, packets, PChar);
            if (person && throttle(bot, 0xE2001u, PFrom->id, std::chrono::minutes(1), tick))
            {
                ShowInfoFmt("bots: {} ends fishing with {}", bot.name, PFrom->getName());
                noteInteraction("invite");
            }
            return true;
        }
        if (PChar->hasBazaar() || PChar->isSettingBazaarPrices)
        {
            bazaarShut(bot, packets, PChar);
            if (person && throttle(bot, 0xE2003u, PFrom->id, std::chrono::minutes(1), tick))
            {
                ShowInfoFmt("bots: {} closes bazaar with {}", bot.name, PFrom->getName());
                noteInteraction("invite");
            }
            if (PChar->hasBazaar() || PChar->isSettingBazaarPrices)
            {
                return true;
            }
        }
    }
    else if (PChar->isSettingBazaarPrices)
    {
        bazaarCloseMenu(bot, packets, PChar);
        return true;
    }
    return false;
}

void inviteStopWork(Bot& bot, const timer::time_point tick)
{
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "party invite");
    }
    if (bot.crafting)
    {
        stopCrafting(bot, tick, "party invite");
    }
}

enum class InviteWeapon : uint8
{
    Accept,
    Hold,
    Declined,
};

// The weapon wait before acceptInvite. logWait is think()'s "waiting on a weapon" line.
// Hold means this tick does not accept. Declined already sent the decline.
auto inviteWeapon(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick, const bool alliance, const bool logWait) -> InviteWeapon
{
    if (playerItemsOn() && !mainWeaponReady(PChar) && !alliance)
    {
        auto*      PFrom  = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
        const bool real   = PFrom != nullptr && !isPoolChar(PFrom->id);
        const auto fromId = PChar->InvitePending.entity.UniqueNo;
        if (!real)
        {
            if (!holdForWeapon(bot, PChar, tick) && !mainWeaponReady(PChar))
            {
                bot.weaponJoinBy   = {};
                bot.weaponJoinFrom = 0;
                declineInvite(bot, packets);
                return InviteWeapon::Declined;
            }
            return InviteWeapon::Hold;
        }
        if (bot.weaponJoinBy == timer::time_point{} || bot.weaponJoinFrom != fromId)
        {
            bot.weaponJoinBy   = tick + std::chrono::minutes(2);
            bot.weaponJoinFrom = fromId;
            if (logWait)
            {
                ShowInfoFmt("bots: {} waiting on a weapon", bot.name);
            }
            holdForWeapon(bot, PChar, tick);
            return InviteWeapon::Hold;
        }
        if (tick < bot.weaponJoinBy)
        {
            holdForWeapon(bot, PChar, tick);
            return InviteWeapon::Hold;
        }
        bot.weaponJoinBy   = {};
        bot.weaponJoinFrom = 0;
        noteBareWeapon(bot, PChar, "party invite", tick);
        return InviteWeapon::Accept;
    }
    bot.weaponJoinBy   = {};
    bot.weaponJoinFrom = 0;
    return InviteWeapon::Accept;
}

auto conLabel(const EMobDifficulty diff) -> const char*
{
    switch (diff)
    {
        case EMobDifficulty::TooWeak:
            return "Too Weak";
        case EMobDifficulty::IncrediblyEasyPrey:
            return "Incredibly Easy Prey";
        case EMobDifficulty::EasyPrey:
            return "Easy Prey";
        case EMobDifficulty::DecentChallenge:
            return "Decent Challenge";
        case EMobDifficulty::EvenMatch:
            return "Even Match";
        case EMobDifficulty::Tough:
            return "Tough";
        case EMobDifficulty::VeryTough:
            return "Very Tough";
        case EMobDifficulty::IncrediblyTough:
            return "Incredibly Tough";
        default:
            return "Unknown";
    }
}

void clearSoloFight(Bot& bot)
{
    bot.soloMob = 0;
    bot.soloMobName.clear();
    bot.soloMobLv   = 0;
    bot.soloHp      = 0;
    bot.soloMp      = 0;
    bot.soloCasts   = 0;
    bot.soloAdd     = 0;
    bot.soloAt      = {};
}

// A kill drops the target. The mob is dead or already gone; a living one is a real disengage.
auto soloTargetDead(const uint32 id) -> bool
{
    if (id == 0)
    {
        return false;
    }
    auto* PMob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(id, TYPE_MOB));
    if (PMob == nullptr || PMob->PAI == nullptr)
    {
        return true;
    }
    return PMob->isDead() || !PMob->PAI->IsSpawned();
}

void noteSoloDisengage(Bot& bot)
{
    if (bot.soloMob == 0)
    {
        return;
    }
    ShowInfoFmt("bots: {} disengages {}", bot.name, bot.soloMobName);
    clearSoloFight(bot);
}

void noteSoloKill(Bot& bot)
{
    if (bot.soloMob == 0)
    {
        return;
    }
    ShowInfoFmt("bots: {} kills {}", bot.name, bot.soloMobName);
    clearSoloFight(bot);
}

} // namespace

// The mob that killed an unpartied bot, by name and zone, for half an hour.
// A party death is not recorded. When the last attacker resolves, only that mob
// is booked. The battle target, the logged solo mob, and hot mobs are the fallback
// when it does not (a poison tick clears the attacker before Die()). The hunt focus
// is the last guess, so a mob this bot was only walking toward is not stored with the killer.
void rememberKilledBy(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr || PChar->PParty != nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    const auto zone = static_cast<uint16>(PChar->getZone());
    bool       found = false;
    const auto note = [&](const std::string& name)
    {
        if (name.empty())
        {
            return;
        }
        if (soloDeathBook().remember(PChar->id, zone, name, tick))
        {
            found = true;
        }
    };
    const auto notePair = [&](const std::string& packet, const std::string& script)
    {
        note(packet);
        if (script != packet)
        {
            note(script);
        }
    };
    const auto noteMob = [&](const uint32 id)
    {
        if (id == 0)
        {
            return;
        }
        auto* PMob = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(id, TYPE_MOB));
        if (PMob == nullptr)
        {
            return;
        }
        notePair(PMob->packetName, PMob->getName());
    };
    // The killing blow. A null attacker (a poison tick) clears this before Die().
    auto*      PKiller = dynamic_cast<CMobEntity*>(PChar->lastAttackerId_.resolve());
    const bool killer  = PKiller != nullptr;
    if (noteDeathSource(DeathSource::Killer, killer, false))
    {
        notePair(PKiller->packetName, PKiller->getName());
        return;
    }
    // No killer resolved. The fight this bot was in, then anything still on it.
    if (noteDeathSource(DeathSource::Battle, killer, false))
    {
        if (auto* PFight = dynamic_cast<CMobEntity*>(PChar->GetBattleTarget()))
        {
            notePair(PFight->packetName, PFight->getName());
        }
    }
    if (noteDeathSource(DeathSource::Solo, killer, false))
    {
        if (bot.soloMob != 0)
        {
            note(bot.soloMobName);
            noteMob(bot.soloMob);
        }
    }
    if (noteDeathSource(DeathSource::Hot, killer, false))
    {
        snapshotHot(PChar->loc.zone, [&](CMobEntity* PMob)
                     {
                         if (PMob == nullptr || PMob->PAI == nullptr || PMob->GetBattleTarget() != PChar)
                         {
                             return;
                         }
                         notePair(PMob->packetName, PMob->getName());
                     });
    }
    // Nothing else named the killer. The hunt focus is the last guess.
    if (noteDeathSource(DeathSource::Focus, killer, found))
    {
        noteMob(bot.focusTarget);
    }
}

// S415 R1 (SAFE_SOLO_PICKS). An NM (nmTyped) on an unpartied bot: that spot goes in nmDangerBook so no solo pick
// lands near it for kNmDangerFor. Inside a battlefield the NM does not roam the zone, so nothing is booked.
// how: "aggro" or "pick" from the engage line, or "death". One line each: M1RV counts them.
void noteNmHit(Bot& bot, CCharEntity* PChar, CMobEntity* PMob, const timer::time_point tick, const char* how)
{
    if (!safeSoloPicksOn() || PChar == nullptr || PMob == nullptr || PChar->PParty != nullptr || PChar->loc.zone == nullptr || !nmTyped(PMob))
    {
        return;
    }
    const bool battlefield = PChar->PBattlefield != nullptr;
    const char* why        = battlefield ? "battlefield" : (bot.mission ? "mission" : how);
    ShowInfoFmt("bots: solo NM {}: {} by {} lv {} in {} at {:.1f},{:.1f} ({})", std::string_view(how) == "death" ? "death" : "hit", bot.name,
                prettyName(PMob->getName()), static_cast<int>(PMob->GetMLevel()), prettyName(PChar->loc.zone->getName()), PMob->loc.p.x, PMob->loc.p.z, why);
    if (!battlefield)
    {
        nmDangerBook().remember(static_cast<uint16>(PChar->getZone()), PMob->loc.p.x, PMob->loc.p.z, tick);
    }
}

void noteSoloDeath(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!soloLogOn() || PChar == nullptr || PChar->PParty != nullptr)
    {
        clearSoloFight(bot);
        return;
    }
    if (bot.soloMob == 0 && PChar->loc.zone != nullptr)
    {
        snapshotHot(PChar->loc.zone, [&](CMobEntity* PMob)
                     {
                         if (bot.soloMob != 0 || PMob == nullptr || PMob->PAI == nullptr || PMob->GetBattleTarget() != PChar)
                         {
                             return;
                         }
                         bot.soloMob     = PMob->id;
                         bot.soloMobName = prettyName(PMob->getName());
                         bot.soloMobLv   = PMob->GetMLevel();
                         bot.soloHp      = PChar->GetHPP();
                         bot.soloMp      = PChar->GetMPP();
                         bot.soloAt      = tick;
                     });
    }
    if (bot.soloMob == 0)
    {
        return;
    }
    const auto secs = bot.soloAt == timer::time_point{} ? 0 : std::chrono::duration_cast<std::chrono::seconds>(tick - bot.soloAt).count();
    ShowInfoFmt("bots: {} dies to {} lv {} after {} s, engaged at hp {}% mp {}%, casts {}", bot.name, bot.soloMobName, bot.soloMobLv, secs, bot.soloHp, bot.soloMp,
                bot.soloCasts);
    clearSoloFight(bot);
}

// dropToughPick's verdict for the engage line on the same tick: which exemption kept a
// Tough-or-worse pick. Keyed by bot and mob so a line for another bot or mob never reads it.
struct EngageNote
{
    uint32      bot{};
    uint32      mob{};
    const char* text{ "" };
};

auto engageNote() -> EngageNote&
{
    static thread_local EngageNote note;
    return note;
}

void noteSoloFight(Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick)
{
    if (!soloLogOn())
    {
        return;
    }
    if (PChar == nullptr || PChar->PParty != nullptr || PTarget == nullptr || PTarget->objtype != TYPE_MOB)
    {
        if (PChar != nullptr && PChar->PAI != nullptr && !PChar->isDead())
        {
            if (soloTargetDead(bot.soloMob))
            {
                noteSoloKill(bot);
            }
            else
            {
                noteSoloDisengage(bot);
            }
        }
        return;
    }
    if (bot.soloMob != PTarget->id)
    {
        // An add already on the bot is the next target. The mob that just died is a kill, not a retreat.
        if (soloTargetDead(bot.soloMob))
        {
            noteSoloKill(bot);
        }
        else
        {
            noteSoloDisengage(bot);
        }
        bot.soloMob     = PTarget->id;
        bot.soloMobName = prettyName(PTarget->getName());
        bot.soloMobLv   = PTarget->GetMLevel();
        bot.soloHp      = PChar->GetHPP();
        bot.soloMp      = PChar->GetMPP();
        bot.soloCasts   = 0;
        bot.soloAdd     = 0;
        bot.soloAt      = tick;
        const auto diff = charutils::CheckMob(PChar->GetMLevel(), PTarget);
        // The bot chose this mob (a hunt focus, or an order) before the mob turned. That is a pick
        // even once the mob's battle target is the bot. Aggro is a mob that was already on the bot
        // and that the bot had not chosen.
        const bool picked = bot.focusTarget == PTarget->id || bot.orderedFocus == PTarget->id;
        const auto* label = engageLabel(picked, PTarget->GetBattleTarget() == PChar);
        // S415 R1: an NM on an unpartied bot, picked or not, books its spot (and names how it started).
        noteNmHit(bot, PChar, dynamic_cast<CMobEntity*>(PTarget), tick, label);
        // SAFE_SOLO_PICKS: dropToughPick ran on this tick for this mob with the same facts and kept it.
        // A kept Tough-or-worse pick names the exemption that held it. Off, the note is empty.
        const auto& note = engageNote();
        if (note.bot == bot.charId && note.mob == PTarget->id && note.text != nullptr && note.text[0] != '\0')
        {
            ShowInfoFmt("bots: {} engages {} (lv {}, {}) {} hp {}% mp {}% (kept: {})", bot.name, bot.soloMobName, bot.soloMobLv, conLabel(diff), label,
                        bot.soloHp, bot.soloMp, note.text);
        }
        else
        {
            ShowInfoFmt("bots: {} engages {} (lv {}, {}) {} hp {}% mp {}%", bot.name, bot.soloMobName, bot.soloMobLv, conLabel(diff), label, bot.soloHp,
                        bot.soloMp);
        }
    }
    if (bot.soloAdd != 0 || PChar->loc.zone == nullptr)
    {
        return;
    }
    snapshotHot(PChar->loc.zone, [&](CMobEntity* PMob)
                 {
                     if (bot.soloAdd != 0 || PMob == nullptr || PMob->id == bot.soloMob || PMob->PAI == nullptr || PMob->GetBattleTarget() != PChar)
                     {
                         return;
                     }
                     bot.soloAdd = PMob->id;
                     ShowInfoFmt("bots: {} gets an add: {}", bot.name, prettyName(PMob->getName()));
                 });
}

// S415 R15: the party fight counter (bot_party_local.h PartyFights). noteSoloFight returns early for a partied bot,
// so this is the only count of party fights: the party is "fighting" while a member has a mob as its fight target,
// and a kill is that mob dead or gone when the member's target moves on (one count per mob, whoever saw it first).
// Pulls are counted in bot_pull.cpp. Logging only, no switch.
void notePartyFight(Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick)
{
    const uint32 partyId = PChar != nullptr && PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
    const uint32 mobId   = partyId != 0 && PTarget != nullptr && PTarget->objtype == TYPE_MOB ? PTarget->id : 0;
    auto&        tally   = partylocal::partyFights();
    if (bot.partyFightMob != 0 && bot.partyFightMob != mobId)
    {
        if (partyId != 0 && soloTargetDead(bot.partyFightMob))
        {
            (void)partylocal::noteKill(tally, partyId, bot.partyFightMob, partyLocalMs(tick));
        }
        bot.partyFightMob = 0;
    }
    if (mobId != 0)
    {
        bot.partyFightMob = mobId;
        partylocal::noteEngaged(tally, partyId);
    }
}

// One flee per mob. Fifteen seconds, or forty yalms, toward the camp or the nearest zone line.
// After that the mob is fought (cures, weapon skills, rest) and this mob is not fled again.
namespace
{
constexpr auto  kFleeFor   = std::chrono::seconds(15);
constexpr float kFleeYalms = 40.0f;

struct FleeTry
{
    uint32            mob{};
    uint16            zone{};
    timer::time_point started{};
    position_t        from{};
    bool              spent{};
    timer::time_point lastSeen{}; // last tick this mob was on the bot (a respawn reuses the id)
};

struct FleeMemo
{
    uint16                 zone{};
    std::array<FleeTry, 8> tries{};
    uint8                  n{};
};

auto fleeMemos() -> std::unordered_map<uint32, FleeMemo>&
{
    static std::unordered_map<uint32, FleeMemo> memos;
    return memos;
}
} // namespace

// A solo already on the hate list of a much higher aggressive mob. Standing there is how the Onyx Quadav
// kills lasted minutes. One attempt to get away, then fight. An ordered attack and a call for help stay.
auto fleeOvermatch(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CBattleEntity* PTarget, const timer::time_point tick) -> bool
{
    if (PChar == nullptr || PChar->PParty != nullptr || PChar->loc.zone == nullptr || bot.orderedFocus != 0 || bot.helpMob != 0 ||
        huntHelpActive(bot.charId))
    {
        return false;
    }
    // Only in the field: a battlefield, a mission or an hourglass fight is fought where it stands.
    {
        const auto type = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
        const bool field = (type & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) != 0;
        if (!field || PChar->PBattlefield != nullptr || bot.mission.has_value() || bot.hourglass.has_value())
        {
            return false;
        }
    }
    // The swing target can be a fair mob while a much higher one is already on the hate list.
    CMobEntity* worst = nullptr;
    int         gap   = 0;
    const int   level = static_cast<int>(PChar->GetMLevel());
    const auto consider = [&](CMobEntity* PMob)
    {
        if (PMob == nullptr || PMob->PAI == nullptr || PMob->isDead() || PMob->GetBattleTarget() != PChar)
        {
            return;
        }
        const int  live = static_cast<int>(PMob->GetMLevel()) - level;
        const auto diff = charutils::CheckMob(PChar->GetMLevel(), PMob);
        if (live < 3 && diff < EMobDifficulty::VeryTough)
        {
            return;
        }
        if (worst == nullptr || live > gap)
        {
            worst = PMob;
            gap   = live;
        }
    };
    if (PTarget != nullptr && PTarget->objtype == TYPE_MOB)
    {
        consider(static_cast<CMobEntity*>(PTarget));
    }
    snapshotHot(PChar->loc.zone, consider);
    if (worst == nullptr)
    {
        return false;
    }

    auto& memos = fleeMemos();
    if (memos.size() >= 4096 && !memos.contains(PChar->id))
    {
        memos.clear();
    }
    auto& memo = memos[PChar->id];
    const auto zone = static_cast<uint16>(PChar->getZone());
    if (memo.zone != zone)
    {
        memo      = {};
        memo.zone = zone;
    }
    FleeTry* attempt = nullptr;
    for (uint8 i = 0; i < memo.n; ++i)
    {
        if (memo.tries[i].mob == worst->id)
        {
            attempt = &memo.tries[i];
            break;
        }
    }
    // This mob already had its one attempt. Fight it. Mob ids come back on a respawn: only when this id has
    // been off the bot for two minutes (killed, despawned, or gone) is it a new spawn with its own attempt.
    if (attempt != nullptr && attempt->spent)
    {
        const bool fresh = attempt->lastSeen != timer::time_point{} && tick - attempt->lastSeen > std::chrono::minutes(2);
        if (!fresh)
        {
            attempt->lastSeen = tick;
            return false;
        }
        attempt->spent    = false;
        attempt->started  = tick;
        attempt->from     = PChar->loc.p;
    }
    if (attempt != nullptr)
    {
        attempt->lastSeen = tick;
    }
    if (attempt == nullptr)
    {
        uint8 slot = memo.n;
        if (memo.n >= memo.tries.size())
        {
            // A live attempt is never overwritten. An expired one is spent, then reused. Eight mobs
            // still inside their fifteen seconds: fight this one, and keep the eight records.
            int free = -1;
            for (uint8 i = 0; i < memo.n; ++i)
            {
                auto& row = memo.tries[i];
                if (!row.spent && tick >= row.started + kFleeFor)
                {
                    row.spent = true;
                }
                if (free < 0 && row.spent)
                {
                    free = static_cast<int>(i);
                }
            }
            if (free < 0)
            {
                return false;
            }
            slot = static_cast<uint8>(free);
        }
        else
        {
            ++memo.n;
        }
        attempt           = &memo.tries[slot];
        attempt->mob      = worst->id;
        attempt->zone     = zone;
        attempt->started  = tick;
        attempt->from     = PChar->loc.p;
        attempt->spent    = false;
    }
    const bool timed = tick >= attempt->started + kFleeFor;
    const bool far   = distance(PChar->loc.p, attempt->from) >= kFleeYalms;
    if (timed || far)
    {
        attempt->spent = true;
        ShowInfoFmt("bots: {} stops fleeing {} and fights", bot.name, prettyName(worst->getName()));
        return false;
    }

    if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
    {
        sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
    }
    // Kneeling: stand up first, or the bot takes hits in place.
    if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        setResting(bot, packets, false);
    }
    if (bot.focusTarget == worst->id || (PTarget != nullptr && bot.focusTarget == PTarget->id))
    {
        bot.focusTarget = 0;
    }
    // Camp when it is farther from the mob than the bot is. Otherwise the nearest zone line.
    // Neither: a step straight away, still inside the forty yalms.
    const float here = distance(PChar->loc.p, worst->loc.p);
    position_t  goal{};
    bool        aimed = false;
    const auto considerGoal = [&](const position_t& at)
    {
        if (distance(at, worst->loc.p) > here + 5.0f)
        {
            goal  = at;
            aimed = true;
        }
    };
    if (bot.campSpotId != 0)
    {
        if (const auto spot = campSpotById(bot.campSpotId); spot && spot->zone == zone)
        {
            considerGoal(spot->center);
        }
    }
    if (!aimed && bot.activitySpot && bot.activitySpot->zone == PChar->getZone())
    {
        considerGoal(bot.activitySpot->pos);
    }
    if (!aimed)
    {
        if (const auto line = nearestZoneLine(PChar))
        {
            considerGoal(*line);
        }
    }
    if (!aimed)
    {
        const float dx = PChar->loc.p.x - worst->loc.p.x;
        const float dz = PChar->loc.p.z - worst->loc.p.z;
        const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));
        goal = PChar->loc.p;
        goal.x += dx / len * 20.0f;
        goal.z += dz / len * 20.0f;
    }
    moveToward(PChar, goal, 1.0f, tick);
    if (throttle(bot, 0xF110u, worst->id, std::chrono::seconds(30), tick))
    {
        ShowInfoFmt("bots: {} flees {} (lv {}, gap {})", bot.name, prettyName(worst->getName()), worst->GetMLevel(), gap);
    }
    return true;
}

// SAFE_SOLO_PICKS: the last check before an unpartied bot's own focus becomes the fight (and the
// SOLO_LOG "engages" line). refuseToughPick holds the rule. The con is the engage line's own:
// CheckMob(bot level, mob). A refused mob is skipped by the hunt for kPreySkipFor, so the next
// look takes another instead of the same one every 8-25 s. Off: false before anything is read.
auto dropToughPick(Bot& bot, CCharEntity* PChar, CBattleEntity* PTarget, const bool helping, const timer::time_point tick) -> bool
{
    engageNote() = EngageNote{};
    if (!safeSoloPicksOn() || PChar == nullptr || PTarget == nullptr || PTarget->objtype != TYPE_MOB)
    {
        return false;
    }
    auto*          PMob = static_cast<CMobEntity*>(PTarget);
    const auto*    PHit = PMob->GetBattleTarget();
    ToughPickFacts facts;
    facts.safe     = true;
    facts.party    = PChar->PParty != nullptr;
    facts.ordered  = orderedThisMob(bot.orderedFocus, PMob->id);
    facts.focus    = bot.focusTarget == PMob->id;
    facts.onBot    = PHit != nullptr && (PHit == PChar || (PChar->PPet != nullptr && PHit == PChar->PPet));
    facts.helping  = helping;
    // A mission trip is a scripted fight only while its runner owns the fight (scriptedFight).
    ScriptFacts script;
    script.battlefield = PChar->PBattlefield != nullptr;
    script.hourglass   = bot.hourglass.has_value();
    script.trip        = bot.mission.has_value();
    script.tripFight   = script.trip && (bot.mission->act == MissionAct::Farm || bot.mission->act == MissionAct::Bcnm);
    script.tripRunner  = script.trip && (bot.mission->job || bot.mission->subjob || bot.mission->lb);
    // A Kind::Farm leg's ordinary drop mob is not the mission's own target (an NM, a slay, a battlefield).
    script.tripFarmLeg = script.tripFight && bot.mission->act == MissionAct::Farm && bot.mission->farmLeg;
    facts.scripted     = scriptedFight(script);
    // S415 R10: the exemption came from a nation-mission trip alone (missionFightRefused refuses its IT fights).
    facts.tripOwned    = facts.scripted && !script.battlefield && !script.hourglass && !script.tripRunner;
    facts.company  = bot.withPlayer || bot.playerFollowParty != 0;
    facts.farm     = activityFarmKeeps(bot.activity == Activity::Farm, script.tripFarmLeg);
    const auto diff = charutils::CheckMob(PChar->GetMLevel(), PMob);
    facts.con       = static_cast<uint8>(diff);
    if (!refuseToughPick(facts))
    {
        // The engage line, later this tick, names what kept a Tough-or-worse pick. Same label rule as the line.
        const bool picked = facts.focus || bot.orderedFocus == PMob->id;
        engageNote()      = EngageNote{ bot.charId, PMob->id, engageKeptNote(facts, engageLabel(picked, PHit == PChar)) };
        return false;
    }
    const auto name = prettyName(PMob->getName());
    ShowInfoFmt("bots: {} skips {} ({}, safe picks)", bot.name, name, conLabel(diff));
    rememberPreySkip(PChar->id, PMob->id, name, tick);
    bot.nextHunt = tick;
    return true;
}

void think(Bot& bot, PacketSystem& packets, const std::set<uint32>& botIds, const bool active, const timer::time_point tick)
{
    tickprof::Gap gap;
    [[maybe_unused]] const EventScope eventThink(bot, tick);
    flushInteractions(tick);
    lootPassCensus(tick);
    eventCensus(tick);
    // Hourly census lines. Up here, above every early return, so an idle server still prints them.
    notePathCensus(tick);
    noteGapCensus(tick);
    noteLoopCensus(tick);
    auto* PChar = bot.entity();
    // A path step last tick can leave a NaN or a huge y. Fix it before a homepoint or a zone-out saves chars.
    repairPosition(PChar, "stood");
    // Shop, hunt, and combat return before the town hooks. Drop a mood here so /away and a bazaar do not stay up.
    townDropIfBusy(bot, packets, PChar);
    syncCrowdHold(bot, PChar);
    // S415 R30 (5): the trip a Pull or recruit row was marked for (madeOnTrip / onTrip) is over.
    // R30 audit: not for a cohort party between steps (its next step resumes from the same pause).
    if (!bot.mission && !holdsCohortParty(bot, PChar))
    {
        clearTripMarks(bot.charId);
    }
    // Applies a finished decision and may queue the next ask. HTTP stays off this thread.
    pilotThink(bot, packets, tick);
    // Idle starts here, after the once-per-tick upkeep, so that work is not booked as idle.
    // A bot who keeps going still counts it in the gap, which starts at the top of think.
    const auto idleBegan   = tickprof::clock();
    const auto idleCovered = tickprof::coverNs();

    // Damage, talk, or the sit packet can drop Healing without setResting. Clear the sit marks or the next kneel logs nothing.
    if (PChar->StatusEffectContainer == nullptr || !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
    {
        bot.restNoted = false;
        bot.fightRest = false;
    }

    // Known blue spells, and a party camp that already teaches the next one. Not a zone walk.
    if (PChar->GetMJob() == xi::Job::BLU && blueLearnOn())
    {
        noteBlue(bot, PChar, tick);
    }

    // Chat, a join request, and a call for help. The rest is dropped without clearPacketList, which also resets the spawn lists.
    std::optional<std::pair<uint32, uint16>> joinRequest;
    tickprof::Span                           pktSpan(tickprof::Part::Packets);
    while (!PChar->isPacketListEmpty())
    {
        const auto packet = PChar->popPacket();
        if (packet->getType() == static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_CHAT_STD))
        {
            tickprof::Span chatLine(tickprof::Part::Chat);
            using Data             = GP_SERV_COMMAND_CHAT_STD::PacketData;
            constexpr auto payload = sizeof(GP_SERV_HEADER);
            const auto*    from    = reinterpret_cast<const char*>(&packet->ref<uint8>(payload + offsetof(Data, sName)));
            const auto*    text    = reinterpret_cast<const char*>(&packet->ref<uint8>(payload + offsetof(Data, Mes)));

            // Auto-translate phrases (0xFD ... 0xFD) become their English text in braces, "{ White Mage }", through
            // LSB's own table. Those braces are not Japanese. The client sends the rest as Shift-JIS and the
            // server forwards the bytes unchanged (0x0b5 raw, 0x017 memcpy).
            const auto kind     = packet->ref<uint8>(payload + offsetof(Data, Kind));
            const auto fromName = std::string(from, strnlen(from, sizeof(Data::sName)));
            const auto replaced = autotranslate::replaceBytes(std::string(text, strnlen(text, sizeof(Data::Mes))));
            // "lead" / "leader" in party chat. Handled before the Japanese gate, so those two words still reach a JP leader.
            if (keyAllianceTakeLead(bot, packets, kind, fromName, replaced))
            {
                continue;
            }
            std::string message;
            if (jpBotsOn() && bot.jpBot)
            {
                message = shiftJisToUtf8(replaced);
                if (auto* PFrom = zoneutils::GetCharByName(fromName); PFrom != nullptr && !isPoolChar(PFrom->id) && !containsJapanese(message))
                {
                    // Not Japanese: one "jp only", then ignore. No LLM, no invite, no trade, no follow.
                    if (noteJpOnly(PFrom->id))
                    {
                        replyJpOnly(bot, kind, fromName);
                    }
                    continue;
                }
            }
            else
            {
                for (const char c : replaced)
                {
                    if (std::isprint(static_cast<unsigned char>(c)))
                    {
                        message += c;
                    }
                }
            }

            bot.heard.push_back(Heard{ kind, fromName, std::move(message) });
            pilotOnChat(bot, bot.heard.back());
        }
        else if (packet->getType() == static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_MOTIONMES))
        {
            using Data             = GP_SERV_COMMAND_MOTIONMES::PacketData;
            constexpr auto payload = sizeof(GP_SERV_HEADER);
            const auto     caster  = packet->ref<uint32>(payload + offsetof(Data, CasUniqueNo));
            const auto     target  = packet->ref<uint32>(payload + offsetof(Data, TarUniqueNo));
            const auto     theirs  = static_cast<xi::Emote>(packet->ref<uint16>(payload + offsetof(Data, MesNum)));
            auto*          PCaster = caster != PChar->id && !isPoolChar(caster) ? zoneutils::GetChar(caster) : nullptr;

            if (PCaster != nullptr)
            {
                // The same emote is queued for every bot in range, and think() runs once per bot. Log the first copy this tick.
                const auto tarIndex = packet->ref<uint16>(payload + offsetof(Data, TarActIndex));
                const auto casIndex = packet->ref<uint16>(payload + offsetof(Data, CasActIndex));
                const auto mode     = static_cast<uint8>(packet->ref<uint8>(payload + offsetof(Data, Mode)));
                const auto param    = packet->ref<uint16>(payload + offsetof(Data, Param));
                const auto number   = static_cast<uint16>(theirs);
                struct Seen
                {
                    uint32 caster{};
                    uint32 target{};
                    uint16 tarIndex{};
                    uint16 casIndex{};
                    uint16 number{};
                    uint8  mode{};
                    uint16 param{};
                    bool   operator==(const Seen&) const = default;
                };
                static timer::time_point seenTick{};
                static std::vector<Seen> seen;
                if (seenTick != tick)
                {
                    seen.clear();
                    seenTick = tick;
                }
                const Seen key{ caster, target, tarIndex, casIndex, number, mode, param };
                if (!std::ranges::contains(seen, key))
                {
                    seen.push_back(key);
                    ShowDebugFmt("bots: emote from {}: target {} index {}, caster index {}, emote {}, mode {}, param {}", PCaster->getName(), target,
                                tarIndex, casIndex, number, mode, param);
                }
            }

            const bool atMe   = target == PChar->id;
            const bool nearby = (target == 0 || target == caster) && PCaster != nullptr && distance(PCaster->loc.p, PChar->loc.p) <= kEmoteNear &&
                                xirand::GetRandomNumber<uint32>(100) < kEmoteChance;
            // A targeted wave, bow, cheer, or dance within 10 yalms. Same emote back, after 1-3s. The 5 minute clock is at the send.
            const bool aimed = interactionsOn() && atMe && politeEmote(theirs);
            const bool close = PCaster != nullptr && distance(PCaster->loc.p, PChar->loc.p) <= 10.0f;
            if (aimed && close)
            {
                bot.emoteBack   = static_cast<uint8>(theirs);
                bot.emoteTo     = caster;
                bot.emoteAt     = tick + std::chrono::milliseconds(xirand::GetRandomNumber(1000, 3001));
                bot.emotePolite = true;
            }
            else if (!aimed && PCaster != nullptr && (atMe || nearby))
            {
                if (const auto reply = emoteReply(theirs))
                {
                    bot.emoteBack   = static_cast<uint8>(*reply);
                    bot.emoteTo     = caster;
                    bot.emoteAt     = tick + std::chrono::milliseconds(xirand::GetRandomNumber(800, 2500));
                    bot.emotePolite = false;
                }
            }
        }
        else if (packet->getType() == static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_PARTYREQ))
        {
            using Data             = GP_SERV_COMMAND_PARTYREQ::PacketData;
            constexpr auto payload = sizeof(GP_SERV_HEADER);
            if (packet->ref<uint8>(payload + offsetof(Data, Status)) == static_cast<uint8>(GP_SERV_COMMAND_PARTYREQ_STATUS::Requesting))
            {
                joinRequest = { packet->ref<uint32>(payload + offsetof(Data, UniqueNo)), packet->ref<uint16>(payload + offsetof(Data, ActIndex)) };
            }
        }
        else if (packet->getType() == static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_BATTLE_MESSAGE))
        {
            using Data             = GP_SERV_COMMAND_BATTLE_MESSAGE::PacketData;
            constexpr auto payload = sizeof(GP_SERV_HEADER);
            // MessageNum 19 is CallForHelp. Both ends of that message are the player, not the mob.
            const auto msg = packet->ref<uint16>(payload + offsetof(Data, MessageNum));
            if (msg == static_cast<uint16>(xi::MsgBasic::CallForHelp))
            {
                noteHelpCall(packet->ref<uint32>(payload + offsetof(Data, UniqueNoCas)), tick);
            }
            // Charm refusals are pushed before the roll, and read on the next think. The logic tick is
            // 400 ms, so two ticks still catch that packet. A melee, ranged, or weaponskill line later
            // in the two-second result window is not one of these. A miss is an action message.
            else if (bot.bstCharm != 0 && bot.bstRefuse == 0 && bot.bstCharmAt != timer::time_point{} &&
                     tick <= bot.bstCharmAt + std::chrono::milliseconds(800))
            {
                const auto cas  = packet->ref<uint32>(payload + offsetof(Data, UniqueNoCas));
                const auto tar  = packet->ref<uint32>(payload + offsetof(Data, UniqueNoTar));
                const auto data = packet->ref<uint32>(payload + offsetof(Data, Data));
                // Distance and claim name the mob. OnAbilityCheck puts the ability id in Data.
                // Recast and "unable" are self-targeted and carry no id; the short window is the check.
                if (cas == PChar->id)
                {
                    const bool onMob = tar == bot.bstCharm;
                    const bool charm = data == static_cast<uint32>(ABILITY_CHARM);
                    if (onMob && msg == static_cast<uint16>(xi::MsgBasic::TooFarAway))
                    {
                        bot.bstRefuse = 1;
                    }
                    else if (onMob && msg == static_cast<uint16>(xi::MsgBasic::UnableToSeeTarget))
                    {
                        bot.bstRefuse = 2;
                    }
                    else if (onMob && msg == static_cast<uint16>(xi::MsgBasic::AlreadyClaimed))
                    {
                        bot.bstRefuse = 3;
                    }
                    else if (charm && msg == static_cast<uint16>(xi::MsgBasic::AlreadyHasAPet))
                    {
                        bot.bstRefuse = 4;
                    }
                    else if (charm && msg == static_cast<uint16>(xi::MsgBasic::ThatSomeonesPet))
                    {
                        bot.bstRefuse = 5;
                    }
                    else if (tar == PChar->id && msg == static_cast<uint16>(xi::MsgBasic::WaitLonger))
                    {
                        bot.bstRefuse = 6;
                    }
                    else if (tar == PChar->id && (msg == static_cast<uint16>(xi::MsgBasic::UnableToUseJa) ||
                                                 msg == static_cast<uint16>(xi::MsgBasic::UnableToUseJa2)))
                    {
                        bot.bstRefuse = 7;
                    }
                }
            }
        }
    }
    pktSpan.finish();

    // S415 R26: a /prcmd join request that came in while this leader held its invites (zoning, or within 3 s of a
    // zone-in) is answered once the hold ends, one per tick, through the same handling as a fresh one (the room kick,
    // the harem mark). The row leaves heldJoins only when that handling runs (joinReplayed), so a tick that takes
    // another branch keeps it. Five minutes at most.
    bool joinReplayed = false;
    if (!bot.heldJoins.empty())
    {
        std::erase_if(bot.heldJoins,
                      [&](const auto& row)
                      {
                          if (tick - row.second < std::chrono::minutes(5))
                          {
                              return false;
                          }
                          const auto* PAsk = zoneutils::GetChar(row.first);
                          ShowInfoFmt("bots: {} drops a held join request from {} (5 min)", bot.name, PAsk != nullptr ? PAsk->getName() : std::to_string(row.first));
                          return true;
                      });
        if (!joinRequest && !bot.heldJoins.empty() && !invitesHeldByZoning(bot, PChar))
        {
            const auto  id   = bot.heldJoins.front().first;
            const auto* PAsk = zoneutils::GetChar(id);
            const bool  same = PAsk != nullptr && PAsk->loc.zone != nullptr && PChar->loc.zone != nullptr && PAsk->getZone() == PChar->getZone();
            joinRequest      = { id, same ? PAsk->targid : uint16{ 0 } };
            joinReplayed     = true;
        }
    }

    // A trade request is answered before a zone-out, so the player's window does not sit on a character that just left.
    if (PChar->loc.zone != nullptr)
    {
        declineTrade(bot, packets, PChar);
    }

    if (PChar->loc.zone == nullptr || PChar->status == xi::Status::Disappear)
    {
        // The trip lives on the bot, and the character is replaced on the next zone-in. Drop it here, before
        // anything is sent: the point is in the zone they just left.
        if (bot.gather)
        {
            stopGather(bot, packets, tick, "zoning");
        }
        noteStaleInvite(bot, packets, PChar, tick, "zoning");
        return;
    }

    // A mob's charm gives the character LSB's own controller and a plain pathfinder, and the charm's end deletes
    // that pathfinder (PathFind.reset(), since real players have none). Stand down while charmed, then give the
    // bot its own pathfinder back, or every move after the charm reads a null PathFind.
    if (PChar->isCharmed || PChar->PAI == nullptr)
    {
        // isDead reads PAI. 0 HP with no AI is still dead, and this return is above every onShopTrip,
        // so a wage trip would otherwise stay up and never log "died". A charm with HP left is not that.
        // An ordinary buy or sell stays, as before GIL1, and resumes after the raise.
        if (PChar->PAI == nullptr && PChar->health.hp <= 0 && bot.shop && bot.shop->wage)
        {
            noteShopStop(bot, "died");
        }
        noteStaleInvite(bot, packets, PChar, tick, "charmed");
        return;
    }
    if (PChar->PAI->PathFind == nullptr)
    {
        PChar->PAI->PathFind = makePathFind(PChar);
        ShowInfoFmt("bots: {} got its pathfinder back after a charm", bot.name);
    }
    watchPull(PChar);
    watchTooFew(bot, packets, PChar, tick); // S415 R27: a party under 3 at camp for 10 min breaks up
    watchPullClock(bot, PChar, tick);       // S415 R37 (PULL_CLOCK_V2): a non-table camp the clock says to leave
    watchIdleParty(bot, PChar, tick);       // S415 R27 item 4: logging only

    // Prices stay up while the bot is still in the zone. Leaving clears them, then the zone change that was waiting runs.
    if (const auto held = bazaarHeldZone(PChar))
    {
        if (PChar->isInEvent())
        {
            // A gather cutscene would otherwise sit here: this return is above the event handler.
            if (bot.gather && bot.gather->waiting && PChar->currentEvent != nullptr && PChar->currentEvent->eventId != kEntryEvent)
            {
                finishGather(bot, packets, PChar, tick);
            }
            noteStaleInvite(bot, packets, PChar, tick, "cutscene");
            return;
        }
        const auto place    = *held;
        const auto why      = bazaarHeldSource(PChar->id);
        const bool freeWalk = moveFreeOn() && moveFreeLabel(why) && !dynamisZone(place.zone);
        // The errand that asked to leave is already gone. Leave the prices up.
        if (freeWalk && !freeErrandGoing(bot, PChar, why, place.zone))
        {
            bazaarDropHold(PChar->id);
        }
        else if (bazaarClearForTravel(bot, packets, PChar))
        {
            bazaarDropHold(PChar->id);
            if (!freeWalk)
            {
                travel(PChar, place.zone, place.pos, why.c_str());
            }
            // The clear packets are out. The errand walks on its next tick.
            return;
        }
        else
        {
            return;
        }
    }

    if (PChar->isDead())
    {
        if (PChar->isInEvent() && PChar->currentEvent != nullptr)
        {
            const auto id = PChar->currentEvent->eventId;
            if (id == 32001 || id == 32002 || id == 32003 || id == 32004 || id == 32005)
            {
                missionFinish(bot, packets, PChar, tick);
            }
        }
        if (bot.gather)
        {
            // The body is still in the zone, so the cutscene can be ended. Homepoint is sent further down.
            stopGather(bot, packets, tick, "died");
        }
        if (bot.fishing)
        {
            stopFishing(bot, packets, tick, "died");
        }
        if (bot.crafting)
        {
            stopCrafting(bot, tick, "died");
        }
        if (bot.activity != Activity::None)
        {
            stopActivity(bot, tick, "died");
        }
        // This return is above every onShopTrip. A wage trip would sit through the raise and keep
        // blocking the party. An ordinary buy or sell stays, and resumes after the raise.
        if (bot.shop && bot.shop->wage)
        {
            noteShopStop(bot, "died");
        }
        if (bot.diedAt == timer::time_point{})
        {
            bot.diedAt = tick;
            if (!bot.deathNoted)
            {
                bot.deathNoted = true;
                // S415 R36 (PARTY_LOCAL_FIRST): the party's death memory (bot_party_deaths.h). The killing blow's mob,
                // else the mob this bot was fighting.
                if (PChar->PParty != nullptr)
                {
                    const CBattleEntity* PKiller = dynamic_cast<CMobEntity*>(PChar->lastAttackerId_.resolve());
                    if (PKiller == nullptr)
                    {
                        PKiller = dynamic_cast<CMobEntity*>(PChar->GetBattleTarget());
                    }
                    notePartyDeath(PChar, PKiller, tick);
                }
                // SAFE_SOLO_PICKS off does neither: the focus stays, and the book is not written.
                // Before noteSoloDeath clears the fight, so the name is still there when the log is off.
                const bool safe     = safeSoloPicksOn();
                const bool party    = PChar->PParty != nullptr;
                const bool charmAsk = bot.bstAskedUntil != timer::time_point{} && tick < bot.bstAskedUntil;
                if (rememberDeath(safe, party))
                {
                    rememberKilledBy(bot, PChar, tick);
                    // S415 R1: an NM killer marks its spot for every soloist. The killing blow first, then the logged fight.
                    auto* PNm = dynamic_cast<CMobEntity*>(PChar->lastAttackerId_.resolve());
                    if (PNm == nullptr && bot.soloMob != 0)
                    {
                        PNm = dynamic_cast<CMobEntity*>(zoneutils::GetEntity(bot.soloMob, TYPE_MOB));
                    }
                    noteNmHit(bot, PChar, PNm, tick, "death");
                }
                // Death leaves focusTarget set, and the next tick walks back onto that mob and logs a pick.
                // A party, an attack order, a charm ask, a call for help, a mission, or an hourglass keeps it.
                if (clearHuntFocus(safe, party, bot.orderedFocus != 0, bot.helpMob != 0, charmAsk, bot.mission.has_value(), bot.hourglass.has_value()))
                {
                    bot.focusTarget = 0;
                }
                noteSoloDeath(bot, PChar, tick);
                noteEvent(bot, fmt::format("died in {}", prettyName(PChar->loc.zone->getName())));
            }
        }

        // Before anyone homepoints. A party with a real player does not take a copy. Citizens have no camp to copy.
        if (!bot.citizen)
        {
            rememberCamp(bot, PChar, botIds);
        }

        // Take a raise when one is offered; wait longer for one when someone in the party, or close by, could cast it.
        if (PChar->m_hasRaise)
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::RaiseMenu, PChar);
        }
        else if (tick - bot.diedAt > (partyCanRaise(PChar) || raiserNearby(PChar) ? kRaiseWait : kHomepointDelay))
        {
            bot.diedAt = {};
            if (!bot.homeNoted)
            {
                bot.homeNoted = true;
                noteEvent(bot, "homepointed");
            }
            if (!bot.citizen)
            {
                startReturn(bot, PChar, botIds, tick);
            }
            // The raise wait above is unchanged. Once it homepoints, follow must not zone back into Sky, Sea, or Dynamis alone.
            if (eventZoneOn(PChar->getZone()))
            {
                bot.eventHold = true;
            }
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::HomepointMenu, PChar);
        }
        noteStaleInvite(bot, packets, PChar, tick, "dead");
        return;
    }
    if (bot.deathNoted && !bot.homeNoted)
    {
        noteEvent(bot, "got raised");
        if (bot.returnUntil == timer::time_point{})
        {
            bot.returnCamp.reset();
        }
    }
    bot.diedAt     = {};
    bot.deathNoted = false;
    bot.homeNoted  = false;

    // Bots always carry Signet: faster resting, no TP lost to it, and the crystals and conquest points it brings.
    if (!PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Signet))
    {
        PChar->StatusEffectContainer->AddStatusEffectSilent(xi::StatusEffect::Signet, static_cast<uint16>(xi::StatusEffect::Signet), 0, 0s, 0s);
    }

    // Before the event return, so a gather cutscene still counts. Dead and zoning bots have already left.
    // A fishing or cooking trip can continue when this bot is not free, so that census still sees it.
    if (freeBot(bot, PChar))
    {
        noteCensus(bot, tick);
    }
    else
    {
        noteBstCensus(bot, PChar, tick, false);
    }

    if (PChar->isInEvent())
    {
        noteStaleInvite(bot, packets, PChar, tick, "cutscene");
        if (PChar->currentEvent == nullptr)
        {
            return;
        }
        // Lucia's ticket stays open while the bot walks across the dock line. Finishing outside does not buy it.
        if (routeRideHold(PChar, tick))
        {
            return;
        }
        // A ferry ticket, a boarding cutscene, or a dungeon exit. Option 0 would not buy the ticket or take the exit.
        if (const auto ride = routeRideOption(PChar))
        {
            finishEvent(bot, packets, PChar, *ride);
            return;
        }
        // A chocobo rental is option 0. An outpost teleporter and a supply run are not, so this is before the mission finish.
        if (const auto service = routeServiceOption(PChar))
        {
            finishEvent(bot, packets, PChar, *service);
            return;
        }
        // These finish a trade or a trip before option 0. A real leader used to close the event first, so a gather yield was never counted.
        if (hourglassFinish(bot, packets, PChar, tick))
        {
            return;
        }
        if (missionFinish(bot, packets, PChar, tick))
        {
            return;
        }
        if (bagFinish(bot, packets, PChar, tick))
        {
            return;
        }
        // A gather trade opened this. End it the same way as any other cutscene, then count the yield.
        // A battlefield menu, and any event the bot did not just trade for, stays on the path below.
        if (bot.gather && bot.gather->waiting && PChar->currentEvent->eventId != kEntryEvent)
        {
            finishGather(bot, packets, PChar, tick);
            return;
        }
        // Regine's 603 completes Flyers on every option, and the packet does not close the cutscene.
        // 510's option 0 opens the shop page again. A shop trip answers that page; a leftover page is aborted.
        // Both numbers are Regine's in Port San d'Oria. The same ids in another zone are left on the path below.
        // The shop trip's NPC name is not used: it stays "Regine" while the bot is in a different cutscene.
        if (regineCutscene(PChar) && PChar->currentEvent->eventId == 603)
        {
            abortOpenEvent(PChar);
            return;
        }
        if (regineCutscene(PChar) && PChar->currentEvent->eventId == 510)
        {
            if (!bot.shop || !onShopTrip(bot, packets, PChar, tick))
            {
                abortOpenEvent(PChar);
            }
            return;
        }
        if (!answerEntry(bot, packets, PChar))
        {
            // Option 0. On the Trail Markings menu that enters (dynamis.lua entryNpcOnEventFinish).
            // Cutscene 100, the zone-in with no Dynamis status, ejects on that same option (zoneOnEventFinish).
            finishEvent(bot, packets, PChar);
        }
        return;
    }
    bot.entryAnswered = false;
    // A "make me leader" heard during the cutscene. 0x077 is dropped until the event is closed.
    deliverLeadHandoff(bot, packets, PChar);

    // The first prepare and the login job review have not both run. No activity, party, or fight yet.
    // A mob already targeting this bot is still fought. An arrival that is only engaged on someone
    // else's pull stands down, so the prepare can run once the tick is calm.
    if (!loginSettled(bot))
    {
        noteStaleInvite(bot, packets, PChar, tick, "logging in");
        CBattleEntity* attacker = nullptr;
        float          nearest  = kThreatRange;
        if (PChar->loc.zone != nullptr)
        {
            snapshotHot(PChar->loc.zone, [&](CMobEntity* PMob)
            {
                if (PMob == nullptr || PMob->isDead() || PMob->getZone() != PChar->getZone() || PMob->GetBattleTarget() != PChar)
                {
                    return;
                }
                const float away = distance(PChar->loc.p, PMob->loc.p);
                if (away < nearest)
                {
                    nearest  = away;
                    attacker = PMob;
                }
            });
        }
        if (attacker != nullptr)
        {
            bot.foughtAt = tick;
            fight(bot, packets, PChar, attacker, tick);
            act(bot, packets, attacker, false, tick);
            return;
        }
        if (PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        if (PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return;
    }

    // Idle bots return before onGatherTrip, so a trade that never opened an event, or a trip past its
    // five minutes, would otherwise sit on the bot until a player came back. Logout waits on a trade in flight.
    if (bot.gather)
    {
        const bool tradePending = bot.gather->waiting && tick - bot.gather->tradedAt < kGatherEvent;
        if (bot.gather->waiting && !tradePending)
        {
            stopGather(bot, packets, tick, "no event");
        }
        else if (!tradePending && tick >= bot.gather->until)
        {
            stopGather(bot, packets, tick, "5 minutes");
        }
    }

    // Bots may party among themselves, but one a real player has left breaks up.
    // A zoning player drops out of the party's member list for a moment, so only a real absence counts.
    // ALLIANCE: one walk. A real player in any party of the alliance counts, the same as one in this party.
    tickprof::Span leadSpan(tickprof::Part::Lead);
    // The hello waits until notePlayerFollow has set the walk, so a cross-zone join says "on my way".
    bool       oweGreet  = false;
    const auto company   = lookAlliance(PChar);
    const bool keyGather = keyAllianceGather(bot, PChar);
    if (PChar->PParty == nullptr)
    {
        bot.withPlayer   = false;
        bot.playerGoneAt = {};
        bot.playerWithAt = {};
        bot.playTold     = false;
    }
    else if (hasRealPlayer(PChar->PParty, botIds) || company.player)
    {
        if (!bot.withPlayer)
        {
            bot.playerWithAt = tick;
            std::string with;
            for (auto* PMember : PChar->PParty->members)
            {
                if (PMember->objtype == TYPE_PC && !botIds.contains(PMember->id))
                {
                    with = PMember->getName();
                    break;
                }
            }
            if (with.empty() && company.player)
            {
                with = company.name;
            }
            if (!with.empty())
            {
                noteJoined(bot, PChar, with);
            }
            oweGreet = true;
        }
        bot.withPlayer   = true;
        bot.playerGoneAt = {};
        if (company.player && PChar->PParty->m_PAlliance != nullptr)
        {
            auto& stay      = allianceStays[PChar->PParty->m_PAlliance->m_AllianceID];
            stay.player     = company.name;
            stay.told       = false;
            stay.leaderTold = false;
        }
    }
    else if (bot.withPlayer)
    {
        // Zoned off this process: not in the member list, still the leader in accounts_parties. Do not break up.
        if (playerLeadOf(PChar))
        {
            bot.playerGoneAt = {};
        }
        else if (bot.playerGoneAt == timer::time_point{})
        {
            bot.playerGoneAt = tick;
        }
        else if (tick - bot.playerGoneAt > kPlayerGoneGrace)
        {
            bot.withPlayer   = false;
            bot.playerGoneAt = {};
            bot.playerWithAt = {};
            bot.playTold     = false;
            // The alliance keeps its parties. A party that is not in one still breaks up, as before.
            const bool allied = allianceOn() && PChar->PParty != nullptr && PChar->PParty->m_PAlliance != nullptr;
            if (allied)
            {
                auto& stay = allianceStays[PChar->PParty->m_PAlliance->m_AllianceID];
                if (!stay.told && !stay.player.empty())
                {
                    stay.told = true;
                    ShowInfoFmt("bots: alliance {} continues without {}, {} bots", PChar->PParty->m_PAlliance->m_AllianceID, stay.player, company.bots);
                }
                auto*      PLeadNow = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
                const bool botLeads = PLeadNow != nullptr && isPoolChar(PLeadNow->id);
                if (!botLeads && !stay.leaderTold && !stay.player.empty())
                {
                    uint32 lowest = 0;
                    bool   found  = false;
                    for (const auto* PMember : PChar->PParty->members)
                    {
                        if (PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
                        {
                            continue;
                        }
                        if (!found || PMember->id < lowest)
                        {
                            lowest = PMember->id;
                            found  = true;
                        }
                    }
                    if (!found || PChar->id == lowest)
                    {
                        stay.leaderTold = true;
                        ShowInfoFmt("bots: {}'s party has no bot leader after {} left", bot.name, stay.player);
                    }
                }
            }
            else
            {
                // Time to leave a table camp, and the player is already gone: the party moves on, instead of breaking up.
                auto*       PLead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
                const auto* stay  = PLead != nullptr ? stayOf(PLead->id) : nullptr;
                if (!(campTableOn() && stay != nullptr && (stay->go || stay->outgrown || stay->offered)))
                {
                    leaveOrBreakUp(bot, packets, true);
                    return;
                }
            }
        }
    }

    // A free slot after the player has gone is filled by the same recruit loop as a party that is still forming.
    // atCamp keeps that party off the short-party disband. The alliance stays.
    if (allianceOn() && !bot.withPlayer && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->PParty->m_PAlliance != nullptr)
    {
        if (PChar->PParty->members.size() < 6 && recruitFor(PChar) == nullptr)
        {
            beginRecruit(PChar, tick);
        }
        if (auto* rec = recruitFor(PChar); rec != nullptr && rec->campAvg == 0 && !rec->atCamp)
        {
            rec->atCamp = true;
        }
    }

    // Once per party, from the zone they accepted in. The leader is not a join.
    if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar)
    {
        const auto partyId = PChar->PParty->GetPartyID();
        if (bot.notedParty != partyId)
        {
            bot.notedParty     = partyId;
            bot.leaderReachAt  = {};
            bot.leaderHopUntil = {};
            const auto leader  = partyLeaderName(PChar->PParty);
            const auto from    = bot.joinedFrom;
            const auto zone    = campZoneText(PChar, from != xi::ZoneId{} ? from : PChar->getZone());
            if (leader.empty())
            {
                ShowInfoFmt("bots: {} joins party {} (from zone {})", bot.name, partyId, zone);
            }
            else
            {
                ShowInfoFmt("bots: {} joins {}'s party (from zone {})", bot.name, leader, zone);
            }
            // Joined from another zone with no meet walk of its own (a farm, an errand, a fresh login). The party is
            // still gathering, so the member walks to the leader the same way a bot walks to the meet.
            auto*       PLead = PChar->PParty->GetLeader();
            const auto* rec   = recruitFor(PChar);
            if (!bot.partyMeet && !bot.withPlayer && !bot.citizen && !bot.egFarm && rec != nullptr && !rec->atCamp && bot.returnUntil == timer::time_point{} &&
                PLead != nullptr && PLead->objtype == TYPE_PC && isPoolChar(PLead->id) && PLead->loc.zone != nullptr && PChar->loc.zone != nullptr &&
                PLead->getZone() != PChar->getZone() && !partyHasRealPlayer(PChar->PParty))
            {
                setPartyMeet(bot, Place{ PLead->getZone(), PLead->loc.p });
            }
        }
    }
    else if (PChar->PParty == nullptr)
    {
        bot.notedParty = 0;
        bandLeft.erase(PChar->id);
    }

    // Out of the band: the party's bots span more than twice the spread. Real players are not measured and never removed.
    // The outlier leaves (the side farther from the other bots; the higher side on a tie, the one who leveled faster).
    // A party that levels together keeps a small span and picks a new camp instead of emptying.
    // bandLeft: the leave was already sent, so this does not log again every tick while the party still lists them.
    // Hunt help is on its way to a player's camp. The band leave would drop them before they arrive.
    if (!bandLeft.contains(PChar->id) && !huntHelpActive(bot.charId))
    {
        if (auto* rec = recruitFor(PChar); rec != nullptr && PChar->PParty != nullptr && PChar->PParty->members.size() > 1 && PChar->PAI != nullptr &&
                                           !PChar->PAI->IsEngaged() && PChar->GetBattleTarget() == nullptr)
        {
            int lo  = 255;
            int hi  = 0;
            int sum = 0;
            int n   = 0;
            for (const auto* PMember : PChar->PParty->members)
            {
                if (PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
                {
                    continue;
                }
                const int level = static_cast<int>(PMember->GetMLevel());
                lo              = std::min(lo, level);
                hi              = std::max(hi, level);
                sum += level;
                ++n;
            }
            if (n >= 2 && hi - lo > partySpread() * 2)
            {
                const int  avg      = sum / n;
                const bool kickHigh = hi - avg >= avg - lo;
                const int  extreme  = kickHigh ? hi : lo;
                uint32     kickId   = 0;
                bool       found    = false;
                for (const auto* PMember : PChar->PParty->members)
                {
                    if (PMember->objtype != TYPE_PC || !isPoolChar(PMember->id) || static_cast<int>(PMember->GetMLevel()) != extreme)
                    {
                        continue;
                    }
                    if (!found || PMember->id < kickId)
                    {
                        kickId = PMember->id;
                        found  = true;
                    }
                }
                if (found && PChar->id == kickId)
                {
                    // A real player is in this party or its alliance. The outlier stays.
                    if (bot.withPlayer || partyHasRealPlayer(PChar->PParty))
                    {
                        notePartyKeeps(PChar->PParty, "out of band");
                    }
                    else
                    {
                        bandLeft.insert(PChar->id);
                        const auto leader = partyLeaderName(PChar->PParty);
                        partySay(bot, "out of the level range");
                        if (leader.empty())
                        {
                            ShowInfoFmt("bots: {} leaves party {}: out of band", bot.name, PChar->PParty->GetPartyID());
                        }
                        else
                        {
                            ShowInfoFmt("bots: {} leaves {}'s party: out of band", bot.name, leader);
                        }
                        leaveParty(bot, packets);
                        return;
                    }
                }
            }
        }
    }

    // S415 R32 (PARTY_LOCAL_FIRST): a leader drops its shop trip as a member does on joining: when it begins recruiting
    // (the trip is older than its recruit row), leads a party at a camp or heading out, or the vendor is in another zone.
    if (bot.shop)
    {
        dropLeadShop(bot, PChar);
    }
    // A real player's party is not the solo grind. Drop a half-finished walk so leaving later starts clean.
    if (bot.withPlayer || PChar->PParty != nullptr)
    {
        dropPreyRoute(bot.charId);
        bot.preySpot.reset();
        bot.preyDrySince = {};
        if (bot.gather)
        {
            stopGather(bot, packets, tick, "joined a party");
        }
        if (bot.fishing)
        {
            // acceptInvite already ends a trip the bot is taking. This is a party that is already
            // on them. A solo beastmaster or a citizen does not drop the line for a bot party.
            const auto* PLead    = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
            const bool  poolLead = PLead != nullptr && isPoolChar(PLead->id);
            if (bot.withPlayer || !poolLead || (!bot.citizen && !bstSoloer(PChar)))
            {
                stopFishing(bot, packets, tick, "party invite");
            }
        }
        if (bot.crafting)
        {
            stopCrafting(bot, tick, "party invite");
        }
        if (bot.activity != Activity::None)
        {
            stopActivity(bot, tick, "joined a party");
        }
    }

    // A real party leader, including one on another map. Drop trips once, then walk to them later this tick.
    notePlayerFollow(bot, packets, PChar);
    if (oweGreet)
    {
        greet(bot);
    }
    leadSpan.finish();

    // Each bot releases its own trusts. Only the master can, and the server drops the trust a couple of seconds later.
    if (allianceOn() && PChar->PParty != nullptr && !PChar->PTrusts.empty())
    {
        if (auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
            PLead != nullptr && PLead->InvitePending.entity.UniqueNo != 0 && PLead->InvitePending.kind == PartyKind::Alliance)
        {
            releaseOwnTrusts(bot, packets, PChar, tick);
        }
    }

    // A deadline from an invite that is gone, or from a different player, must not accept the next one at once.
    if (PChar->InvitePending.entity.UniqueNo == 0 || (bot.weaponJoinFrom != 0 && bot.weaponJoinFrom != PChar->InvitePending.entity.UniqueNo))
    {
        bot.weaponJoinBy   = {};
        bot.weaponJoinFrom = 0;
    }
    if (PChar->InvitePending.entity.UniqueNo == 0)
    {
        inviteHolds.erase(PChar->id);
        joinHolds().erase(bot.charId); // S415 R13: the invite went away; the next one is a new hold
    }
    if (PChar->InvitePending.entity.UniqueNo == 0 || PChar->InvitePending.kind != PartyKind::Alliance)
    {
        allianceDeclineTold.erase(PChar->id);
    }
    // ALLIANCE off: decline here, before a town shop can return, so the invite does not sit.
    // A key bot keeps the later "isn't a key bot" decline. The party is not left.
    if (!allianceOn() && PChar->InvitePending.entity.UniqueNo != 0 && PChar->InvitePending.kind == PartyKind::Alliance &&
        !(keyBotsOn() && !endgameBot(bot)))
    {
        const auto fromId = PChar->InvitePending.entity.UniqueNo;
        if (allianceDeclineTold[PChar->id] != fromId)
        {
            allianceDeclineTold[PChar->id] = fromId;
            std::string who = "a player";
            if (auto* PFrom = zoneutils::GetChar(fromId); PFrom != nullptr && !PFrom->getName().empty())
            {
                who = PFrom->getName();
            }
            ShowInfoFmt("bots: {} declines {}'s alliance invite", bot.name, who);
        }
        declineInvite(bot, packets);
    }

    // A party idle in a town. SMALL_PURSE buys one early piece from a vendor already in that town, armed or not.
    // An empty main hand with PLAYER_ITEMS also buys a weapon here. An invite is answered before either walk starts.
    if (PChar->PParty != nullptr)
    {
        if (playerItemsOn() && !mainWeaponReady(PChar))
        {
            noteBareWeapon(bot, PChar, "in a party", tick);
        }
        const bool idle = [&]() -> bool
        {
            if (PChar->isDead() || PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->requestedZoneChange)
            {
                return false;
            }
            if (PChar->PAI == nullptr || PChar->PAI->IsEngaged() || !PChar->PAI->CanChangeState())
            {
                return false;
            }
            if (partyBusy(PChar))
            {
                return false;
            }
            const auto* PLead = PChar->PParty->GetLeader();
            if (PLead != nullptr && PLead != PChar)
            {
                if (PLead->loc.zone == nullptr || PLead->getZone() != PChar->getZone())
                {
                    return false;
                }
                // think returns before the usual leader-moved update, so measure it here.
                const float dx = PLead->loc.p.x - bot.leaderLast.x;
                const float dz = PLead->loc.p.z - bot.leaderLast.z;
                if (dx * dx + dz * dz >= 0.3f * 0.3f)
                {
                    bot.leaderMovedAt = tick;
                    bot.leaderLast    = PLead->loc.p;
                    return false;
                }
                if (tick - bot.leaderMovedAt < kSettleTime)
                {
                    return false;
                }
            }
            else if (PChar->PAI->PathFind != nullptr && PChar->PAI->PathFind->IsFollowingPath())
            {
                return false;
            }
            return true;
        }();
        if (bot.shop && bot.shop->partyTown && !idle)
        {
            noteShopStop(bot, "party is moving");
        }
        else if (idle && PChar->InvitePending.entity.UniqueNo == 0 && !joinRequest)
        {
            // A trip already walking keeps going. One that cannot finish in this party is dropped.
            // The next piece waits until the following tick, so a trip that just ended does not start another.
            if (bot.shop)
            {
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
            // The scroll just bought is read before the next one is walked to. A party that is moving does not reach this.
            else if (readScroll(bot, packets, PChar, tick))
            {
                return;
            }
            else if (smallPurseOn() && shopSmallPurse(bot, PChar, tick))
            {
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
            else if (playerItemsOn() && !mainWeaponReady(PChar) && shopWeaponInTown(bot, PChar, tick) &&
                     onShopTrip(bot, packets, PChar, tick))
            {
                return;
            }
        }
    }

    // A pilot hold blocks only the accept and the decline. Outgoing invites and join requests still run.
    const bool pilotHolds = pilotTakeInvite(bot, packets, tick);
    // A citizen never reaches the invite branches below, held by the pilot or not. Only the decline waits for it.
    if (bot.citizen)
    {
        if (!bot.invites.empty())
        {
            bot.invites.clear();
            noteInvitesChanged();
        }
        if (!pilotHolds && PChar->InvitePending.entity.UniqueNo != 0 && PChar->PParty == nullptr)
        {
            declineInvite(bot, packets);
        }
    }
    else if (!pilotHolds && keyBotsOn() && !endgameBot(bot) && PChar->InvitePending.entity.UniqueNo != 0 && PChar->InvitePending.kind == PartyKind::Alliance)
    {
        // Once per login. A later invite is still declined, without another line.
        if (!bot.keyDeclineNoted)
        {
            bot.keyDeclineNoted = true;
            ShowInfoFmt("bots: {} isn't a key bot", bot.name);
        }
        declineInvite(bot, packets);
    }
    else if (!pilotHolds && anyCohortOn() && PChar->InvitePending.entity.UniqueNo != 0 && PChar->InvitePending.kind == PartyKind::Party && PChar->PParty == nullptr &&
             [&]()
             {
                 auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
                 return PFrom != nullptr && isPoolChar(PFrom->id) && poolCohort(PFrom->id) != botCohort(bot);
             }())
    {
        // Keystone, JP, and the pool do not join each other. A real player still does.
        declineInvite(bot, packets);
    }
    else if (!pilotHolds && jpBotsOn() && bot.jpBot && PChar->InvitePending.entity.UniqueNo != 0 &&
             [&]()
             {
                 auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
                 if (PFrom == nullptr || isPoolChar(PFrom->id) || jpOk(PFrom->id))
                 {
                     return false;
                 }
                 if (noteJpOnly(PFrom->id))
                 {
                     replyJpOnly(bot, MESSAGE_TELL, PFrom->getName());
                 }
                 return true;
             }())
    {
        // A party or alliance invite from a real player who has not asked in Japanese.
        declineInvite(bot, packets);
    }
    else if (const bool allianceInvite = allianceOn() && PChar->InvitePending.entity.UniqueNo != 0 && PChar->InvitePending.kind == PartyKind::Alliance &&
                                         PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->PParty->m_PAlliance == nullptr;
             !pilotHolds && ((PChar->InvitePending.entity.UniqueNo != 0 && PChar->InvitePending.kind != PartyKind::Alliance && PChar->PParty == nullptr) || allianceInvite))
    {
        // A bot's alliance invite is accepted only from the same cohort, and only while KEY_ALLIANCE is on.
        // A real player's invite is unchanged. Trusts still have to clear before the accept below.
        bool cohortOk = true;
        // A different bot's invite waits. A same-cohort invite is taken: the errand waits once the
        // party has two of them, which is what lets Famiglia form. A pool bot on an errand still
        // declines a pool invite: both cohorts are 0, so the compare alone would accept it.
        // A real player's invite still lands. The id is enough. GetChar is null when the inviter
        // is on another map, and that used to look like a player and stop a fishing beastmaster
        // who never joins bot parties.
        const auto fromId = PChar->InvitePending.entity.UniqueNo;
        if (cohortErrand(bot) && isPoolChar(fromId) && (botCohort(bot) == 0 || poolCohort(fromId) != botCohort(bot)))
        {
            cohortOk = false;
            declineInvite(bot, packets);
        }
        // A solo beastmaster still takes a real player's invite. A pool bot's invite is declined.
        if (bstSoloer(PChar) && isPoolChar(fromId))
        {
            cohortOk = false;
            declineInvite(bot, packets);
        }
        // Accepting while this character is mid-zone inserts a party row that is already there.
        if (charZoning(PChar))
        {
            cohortOk = false;
        }
        // S415 R1 (ZONE_PRESENCE): a pinned fill keeps its zone. Every bot-leader invite path ends here, so this
        // also covers an invite sent before the send (the race) and any picker that does not ask presencePinned.
        if (cohortOk && !allianceInvite && presenceInviteRefused(bot, PChar, fromId, tick))
        {
            cohortOk = false;
            declineInvite(bot, packets);
        }
        if (allianceInvite)
        {
            const auto fromId = PChar->InvitePending.entity.UniqueNo;
            if (isPoolChar(fromId) && !keyAllianceAccepts(bot, fromId))
            {
                cohortOk = false;
                if (const auto* PFrom = zoneutils::GetChar(fromId); PFrom != nullptr)
                {
                    ShowInfoFmt("bots: {} declines {}'s alliance", bot.name, PFrom->getName());
                }
                else
                {
                    ShowInfoFmt("bots: {} declines an alliance invite", bot.name);
                }
                declineInvite(bot, packets);
            }
        }
        // Finish a cast, synth, ability, or weapon skill, then take the invite. Auto-attack can change state, so it accepts as before.
        // INTERACTIONS also waits out a synth when ACTIVITIES is off, and reels in or closes the bazaar before the accept.
        const bool casting = PChar->PAI != nullptr && !PChar->PAI->CanChangeState();
        // A synth cannot change state, so the block below does not run until it finishes. Say so once, while it is still going.
        if (interactionsOn() && casting && PChar->isCrafting())
        {
            if (auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo); PFrom != nullptr && !isPoolChar(PFrom->id) &&
                                                                                        throttle(bot, 0xE2002u, PFrom->id, std::chrono::minutes(1), tick))
            {
                ShowInfoFmt("bots: {} ends crafting with {}", bot.name, PFrom->getName());
                noteInteraction("invite");
            }
        }
        if (cohortOk && !(casting && (activitiesOn() || interactionsOn())))
        {
            // More than 7 levels under the party's highest member: the server cuts exp. Say so and decline
            // before a weapon buy or a trip stop. A Sage, a helper, an order, or a mission is not this gate.
            if (!allianceInvite)
            {
                if (auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo); expGapBlocks(bot, PChar, PFrom))
                {
                    if (throttle(bot, 0xE2102u, PFrom->id, std::chrono::minutes(2), tick))
                    {
                        tell(bot, PFrom->getName(), "I'm too low to get exp with you, sorry");
                        ShowInfoFmt("bots: {} declines {}'s invite: level gap", bot.name, PFrom->getName());
                    }
                    declineInvite(bot, packets);
                    return;
                }
            }
            // S415 R13: the join guard (a party row the accept would insert twice) holds or declines before the
            // bazaar closes, work stops or a weapon buy starts. S415 R14: Wait skips only the rest of the accept this
            // tick (no bazaar close, no stop, no weapon, no accept); the rest of think (help, fights, follow, idle)
            // still runs. Skip already declined.
            const auto joinStep = joinGuardStep(bot, packets);
            if (joinStep == JoinGuard::Skip)
            {
                return;
            }
            if (joinStep == JoinGuard::Accept)
            {
                // The price menu has to close or the bazaar icon stays hidden. The invite is accepted on the next tick.
                if (inviteCloseTrips(bot, packets, PChar, tick, true))
                {
                    return;
                }
                // The line stays in the water until acceptInvite. A decline below (no weapon, a loop,
                // a party row) used to end the trip and then turn the invite down. The log is in acceptInvite.
                inviteStopWork(bot, tick);
                if (allianceInvite && !allianceTrustsClear(bot, packets, PChar, tick))
                {
                    return;
                }
                if (auto* PFrom = zoneutils::GetChar(PChar->InvitePending.entity.UniqueNo);
                    PFrom != nullptr && zoneLoopAvoids(bot, PFrom->id, xi::ZoneId{}, tick))
                {
                    declineInvite(bot, packets);
                    return;
                }
                // PopMember already dropped the pointer. The row is still there until reload, and accepting
                // a party while it is there inserts a second one.
                if (PChar->PParty == nullptr && partyRow(PChar->id) && !releaseStaleParty(PChar))
                {
                    declineInvite(bot, packets);
                    return;
                }
                // No weapon: buy one before a party invite. An alliance invite is already a party, so the weapon gate does not hold it.
                // A real player's party invite waits two minutes, and a different inviter starts that wait over.
                // A bot's invite is declined when the buy does not start, so it does not sit forever.
                // A cast and a weapon wait do not leave think(); the rest of the tick still runs.
                if (inviteWeapon(bot, packets, PChar, tick, allianceInvite, true) == InviteWeapon::Accept)
                {
                    acceptInvite(bot, packets);
                }
            }
        }
    }
    else if (joinRequest && (PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar))
    {
        // S415 R26: a held request being answered now leaves the held list (held again below if the hold is back).
        if (joinReplayed && !bot.heldJoins.empty() && bot.heldJoins.front().first == joinRequest->first)
        {
            bot.heldJoins.erase(bot.heldJoins.begin());
        }
        // A player who asked in with /prcmd. Same band as every other invite. Unknown level: let it through.
        const auto span   = partySpan(PChar);
        const int  lo     = span.lo;
        const int  hi     = span.hi;
        const int  center = span.center;
        const auto* PAsk    = zoneutils::GetChar(joinRequest->first);
        const bool  inBand  = PAsk == nullptr || fitsBand(center, lo, hi, static_cast<int>(PAsk->GetMLevel()));
        const bool  botAsk  = PAsk != nullptr && isPoolChar(PAsk->id);
        const bool  realAsk = PAsk != nullptr && !isPoolChar(PAsk->id);
        const bool  haremAsk = haremNmOn() && bot.haremBot && realAsk && haremExpects(PAsk->id);
        // A real player always gets a spot in a key alliance. Keystone parties are 75 and the tester is 99,
        // outside PARTY_LEVEL_SPREAD. The kick and the log below are still AL's. The key off leaves the band as it was.
        const bool raidSpot = keyAllianceOn() && realAsk && PChar->PParty != nullptr && PChar->PParty->m_PAlliance != nullptr;
        if (botAsk && anyCohortOn() && poolCohort(PAsk->id) != botCohort(bot))
        {
            // A join request from the other cohort is ignored.
        }
        else if (jpBotsOn() && bot.jpBot && realAsk && !jpOk(PAsk->id))
        {
            if (noteJpOnly(PAsk->id))
            {
                replyJpOnly(bot, MESSAGE_TELL, PAsk->getName());
            }
        }
        else if (inBand || raidSpot || haremAsk)
        {
            const bool askZoning = PAsk != nullptr && charZoning(PAsk);
            const bool askTrip   = [&]()
            {
                const auto* who = missionBot(joinRequest->first);
                return who != nullptr && who->mission.has_value();
            }();
            if (invitesHeldByZoning(bot, PChar))
            {
                // S415 R26: the leader is zoning or just zoned in. Nothing is kicked or marked; the request is kept and
                // answered once the hold ends (above). A real player's join request is never dropped here.
                if (std::ranges::none_of(bot.heldJoins, [&](const auto& row) { return row.first == joinRequest->first; }))
                {
                    bot.heldJoins.emplace_back(joinRequest->first, tick);
                    ShowInfoFmt("bots: {} keeps {}'s join request: just zoned", bot.name,
                                PAsk != nullptr ? PAsk->getName() : std::to_string(joinRequest->first));
                }
            }
            else if (charZoning(PChar) || askZoning || askTrip || groupedWith(PChar, joinRequest->first))
            {
                // Already in this party or alliance, mid-zone, or walking a mission. The invite would duplicate the row.
            }
            else
            {
            // A full bot party in an alliance gives its slot to a real player, then invites them.
            const bool full = PChar->PParty != nullptr && (PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6);
            const bool free = PAsk == nullptr || PAsk->PParty == nullptr;
            if (full && free && (haremAsk || (allianceOn() && PChar->PParty->m_PAlliance != nullptr && !isPoolChar(joinRequest->first))))
            {
                if (auto* PDrop = spareBot(PChar))
                {
                    kickFromParty(bot, packets, PDrop);
                    if (PAsk != nullptr)
                    {
                        ShowInfoFmt("bots: {} makes room for {}: {} leaves (lowest level)", bot.name, PAsk->getName(), PDrop->getName());
                    }
                }
            }
            // S415 R26: marked only when the invite went out.
            if (invite(bot, packets, joinRequest->first, joinRequest->second) && haremAsk && PAsk != nullptr)
            {
                haremMarkYes(bot.charId, PAsk->id);
            }
            }
        }
    }
    else if (!bot.invites.empty() &&
             (PChar->PParty == nullptr ||
              (PChar->PParty->GetLeader() == PChar &&
               (!PChar->PParty->IsFull() || (jpBotsOn() && bot.jpBot && jpInviteQueued(bot.charId, bot.invites.front())) ||
                (haremNmOn() && bot.haremBot && haremAccepted(bot.charId, bot.invites.front()))))) &&
             // S415 R25: a leader zoning or just zoned in keeps its invites queued (no pop, no send) until it settles.
             !invitesHeldByZoning(bot, PChar))
    {
        const auto name     = bot.invites.front();
        const bool jpQueued = jpBotsOn() && bot.jpBot && jpInviteQueued(bot.charId, name);
        const bool full     = PChar->PParty != nullptr && (PChar->PParty->IsFull() || PChar->PParty->members.size() >= 6);
        // A full JP party does not invite on the kick tick. Another leader with room takes the
        // player; otherwise this leader drops a bot and waits until the party shows five members.
        bool hold = false;
        if (jpQueued && full)
        {
            hold = true;
            if (charZoning(PChar))
            {
                bot.invites.erase(bot.invites.begin());
                noteInvitesChanged();
                jpClearInvite(bot.charId, name);
                ShowInfoFmt("bots: jp no invite for {}: leader is zoning", name);
            }
            else if (jpRoomWaiting(bot.charId, name))
            {
                if (jpRoomWaitOver(bot.charId))
                {
                    bot.invites.erase(bot.invites.begin());
                    noteInvitesChanged();
                    jpClearInvite(bot.charId, name);
                    ShowInfoFmt("bots: jp no invite for {}: room did not open", name);
                }
            }
            else if (!jpRoomPending(bot.charId, name) && gOnline != nullptr && passJpInvite(*gOnline, bot, name))
            {
                // Queued on the leader with the most room. Their think sends the invite.
            }
            else if (auto* PDrop = spareBot(PChar))
            {
                kickFromParty(bot, packets, PDrop);
                jpHoldRoom(bot.charId, name);
                ShowInfoFmt("bots: {} makes room for {}: {} leaves (lowest level)", bot.name, name, PDrop->getName());
                ShowInfoFmt("bots: jp {} waits for a slot ({})", name, bot.name);
            }
            else
            {
                bot.invites.erase(bot.invites.begin());
                noteInvitesChanged();
                jpClearInvite(bot.charId, name);
                ShowInfoFmt("bots: jp no invite for {}: no bot to drop", name);
            }
        }
        else if (haremNmOn() && bot.haremBot && haremAccepted(bot.charId, name) && full)
        {
            // The kick packet lands later, so the party is still full on the next ticks.
            // Kick once, wait until five members show, and drop the name if nobody can be kicked.
            hold = true;
            if (charZoning(PChar))
            {
                bot.invites.erase(bot.invites.begin());
                noteInvitesChanged();
                haremClearRoom(bot.charId);
                ShowInfoFmt("bots: harem no invite for {}: leader is zoning", name);
            }
            else if (haremRoomWaiting(bot.charId, name))
            {
                if (haremRoomWaitOver(bot.charId))
                {
                    bot.invites.erase(bot.invites.begin());
                    noteInvitesChanged();
                    haremClearRoom(bot.charId);
                    ShowInfoFmt("bots: harem no invite for {}: room did not open", name);
                }
            }
            else if (auto* PDrop = spareBot(PChar))
            {
                kickFromParty(bot, packets, PDrop);
                haremHoldRoom(bot.charId, name);
                ShowInfoFmt("bots: {} makes room for {}: {} leaves (lowest level)", bot.name, name, PDrop->getName());
                ShowInfoFmt("bots: harem {} waits for a slot ({})", name, bot.name);
            }
            else
            {
                bot.invites.erase(bot.invites.begin());
                noteInvitesChanged();
                haremClearRoom(bot.charId);
                ShowInfoFmt("bots: harem no invite for {}: no bot to drop", name);
            }
        }
        if (!hold)
        {
            bot.invites.erase(bot.invites.begin());
            noteInvitesChanged();
            // A same-cohort errand does not drop the invite. Pool errands still do: both cohorts are 0,
            // so a cohort compare would let a pool mission, hourglass, or bag trip be invited.
            auto*       asked      = zoneutils::GetCharByName(name);
            const auto* askedBot   = asked != nullptr ? missionBot(asked->id) : nullptr;
            const bool  poolErrand = askedBot != nullptr && botCohort(*askedBot) == 0 &&
                                     (askedBot->mission || askedBot->hourglass || askedBot->bag);
            // S415 R1 (ZONE_PRESENCE): a pinned fill is only invited by a party in its own zone, with the fill standing there.
            const auto  pinned      = askedBot != nullptr ? presencePinned(*askedBot, tick) : uint16{ 0 };
            const bool  pinBlock    = pinned != 0 && asked != nullptr && asked->loc.zone != nullptr && PChar->loc.zone != nullptr &&
                                      bots::presence::stayRefuses(pinned, false, static_cast<uint16>(asked->getZone()), static_cast<uint16>(PChar->getZone()));
            const bool  errandBlock = poolErrand || pinBlock || (askedBot != nullptr && askedBot->mission && botCohort(*askedBot) != botCohort(bot));
            if (auto* PTarget = asked;
                PTarget != nullptr && PTarget != PChar && PTarget->PParty == nullptr && !charZoning(PChar) && !charZoning(PTarget) && !groupedWith(PChar, PTarget->id) &&
                !errandBlock)
            {
                const auto span   = partySpan(PChar);
                const int  lo     = span.lo;
                const int  hi     = span.hi;
                const int  center = span.center;
                // A real player who asked in Japanese skips the level band. Ddd is 99; JP bots are 75.
                if (jpQueued)
                {
                    if (jpOk(PTarget->id))
                    {
                        invite(bot, packets, PTarget->id, PTarget->getZone() == PChar->getZone() ? PTarget->targid : 0);
                        ShowInfoFmt("bots: jp invite {} by {}", PTarget->getName(), bot.name);
                    }
                    else
                    {
                        ShowInfoFmt("bots: jp no invite for {}: not jp-ok", name);
                    }
                    jpClearInvite(bot.charId, name);
                }
                else
                {
                    const bool huntYes = haremNmOn() && bot.haremBot && haremAccepted(bot.charId, name);
                    const bool jpReal  = jpBotsOn() && bot.jpBot && !isPoolChar(PTarget->id);
                    const bool room = PChar->PParty == nullptr || (!PChar->PParty->IsFull() && PChar->PParty->members.size() < 6);
                    if (huntYes && room)
                    {
                        invite(bot, packets, PTarget->id, PTarget->getZone() == PChar->getZone() ? PTarget->targid : 0);
                        haremClearRoom(bot.charId);
                        ShowInfoFmt("bots: harem invite {} by {}", PTarget->getName(), bot.name);
                    }
                    else if (huntYes)
                    {
                        haremClearRoom(bot.charId);
                        ShowInfoFmt("bots: harem no invite for {}: party is full", name);
                    }
                    else if ((!jpReal || jpOk(PTarget->id)) && fitsBand(center, lo, hi, static_cast<int>(PTarget->GetMLevel())))
                    {
                        invite(bot, packets, PTarget->id, PTarget->getZone() == PChar->getZone() ? PTarget->targid : 0);
                    }
                }
            }
            else if (jpQueued)
            {
                if (const auto* PTarget = zoneutils::GetCharByName(name);
                    PTarget != nullptr && (PTarget->PParty != nullptr || charZoning(PTarget) || groupedWith(PChar, PTarget->id) ||
                                           (missionBot(PTarget->id) != nullptr && missionBot(PTarget->id)->mission)))
                {
                    ShowInfoFmt("bots: jp no invite for {}: already in a party", name);
                }
                else
                {
                    ShowInfoFmt("bots: jp no invite for {}: not online", name);
                }
                jpClearInvite(bot.charId, name);
            }
        }
    }
    else if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar)
    {
        if (!bot.invites.empty())
        {
            bot.invites.clear();
            noteInvitesChanged();
        }
    }

    // With ACTIVITIES, only a bot that is looking for a party advertises. Otherwise, as before: no party and a real player in the zone.
    const bool wantSeek = !bstSoloer(PChar) && !bot.egFarm &&
                          (activitiesOn() ? (bot.activity == Activity::Seeking && PChar->PParty == nullptr && !bot.citizen)
                                          : (active && PChar->PParty == nullptr && !bot.citizen));
    if (!bot.seekingApplied || bot.seeking != wantSeek)
    {
        setSeeking(bot, packets, wantSeek);
        bot.seekingApplied = true;
    }

    abandonStuck(bot, packets, tick);

    considerHelp(bot, packets, PChar, botIds, company.player || keyGather, tick);
    huntHelpSteer(bot, packets, PChar, tick);
    // A help fight, a hunt-help camp, or a walk to a real leader, owns the tick. The loot window only passes that kill's drops.
    const bool ownMove = bot.playerFollowParty == 0 && bot.helpMob == 0 && !huntHelpActive(bot.charId);

    // Farm lot, yield, and the Jeuno sit. True means this tick does not fight, head out, or hunt.
    // Invites above have already gone out, so a party that is still filling keeps sending them.
    // Pass before the farm lot, so a real player's drop is not also lotted.
    // A real player in the pool is a pass even when LOOT_PASS is off. The switch still decides a lot
    // after every real player has passed. A help drop is passed as well as the ordinary pass.
    beginLootAnswers();
    // A help kill (HH): one pass while helping, even when LOOT_PASS is off. Never lots.
    passHuntLoot(bot, packets, PChar);
    passHelpLoot(bot, packets, PChar, tick);
    passLoot(bot, packets, PChar);
    if (ownMove && egAct(bot, packets, PChar, tick))
    {
        return;
    }
    if (ownMove && sageFull(bot) && PChar->PParty == nullptr && !bot.withPlayer && !underAttack(PChar) && PChar->PAI != nullptr &&
        !PChar->PAI->IsEngaged() && !PChar->isDead() && !PChar->isInEvent() && PChar->status == xi::Status::Normal && !charZoning(PChar))
    {
        sageHold(bot, packets, PChar, tick);
        return;
    }

    auto* PLeader = leaderOf(PChar);
    // Same zone as the leader: the unreachable clock is over. A fight, a camp walk, or a
    // same-zone follow used to leave it set, so the next one-tick miss left at once.
    if (PLeader != nullptr && PLeader->loc.zone != nullptr && PChar->loc.zone != nullptr && PLeader->getZone() == PChar->getZone())
    {
        clearLeaderReach(bot);
    }
    auto* PGuide  = partner(PChar, bot.followId, PLeader);
    // This party's leader follows the alliance's main-party leader. Everyone else still follows their own leader.
    if ((company.player || keyGather) && PGuide == nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && company.mainLeader != nullptr &&
        company.mainLeader != PChar)
    {
        PGuide = company.mainLeader;
    }
    if (bot.citizen && bot.helpMob == 0)
    {
        bot.focusTarget = 0;
    }
    // Arrived through the markings: the zone-in added the Dynamis status. Logged once per visit.
    if (dynamisOn() && PChar->loc.zone != nullptr && dynamisZone(PChar->getZone()) && PChar->StatusEffectContainer != nullptr &&
        PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Dynamis))
    {
        const auto id = static_cast<uint16>(PChar->getZone());
        if (bot.dynamisEntered != id && company.player)
        {
            const auto& who = !company.dynamisWith.empty() ? company.dynamisWith : company.name;
            if (!who.empty())
            {
                bot.dynamisEntered = id;
                ShowInfoFmt("bots: {} enters {} with {}", bot.name, campZoneText(PChar, PChar->getZone()), who);
                ++gDynaEnters;
            }
        }
    }
    else if (PChar->loc.zone == nullptr || !dynamisZone(PChar->getZone()))
    {
        bot.dynamisEntered = 0;
    }

    // The same stand the idle return below takes. Idle starts after the once-per-tick upkeep, not at the gap.
    const auto standIdle = [&]()
    {
        gap.claimIdle();
        tickprof::addIdleSince(idleBegan, idleCovered);
        // Empty zone: the town-life clock still moves. The walk itself waits for a real player.
        townAdvance(bot, packets, PChar, tick);
        if (bot.citizen)
        {
            citizenPause(bot);
        }
        // A line left in the water, or a synth left counting, would sit there until a player came back.
        if (bot.fishing)
        {
            stopFishing(bot, packets, tick, "idle");
        }
        if (bot.crafting)
        {
            stopCrafting(bot, tick, "idle");
        }
        if (bot.activity == Activity::Fish || bot.activity == Activity::Craft)
        {
            stopActivity(bot, tick, "idle");
        }
        if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
    };

    // Idle, and no mob within threat range has this bot as its battle target. The scan cannot change that decision.
    // A party, a recruit, or an endgame runner still continues, and still scans: a mob on a member is not this bot's hate list.
    // A citizen on a trip is not idle. standIdle here would freeze the walk until a player entered the zone.
    // A starter walk is the same. This stand runs before the later one, and Clear() would drop the path.
    tickprof::Span checks(tickprof::Part::Checks);
    const PartyRecruit* recIdle = nullptr;
    bool                idleNow = false;
    {
        tickprof::Span gate(tickprof::Part::ChkGate);
        recIdle                    = recruitFor(PChar);
        const bool holdGatherNow   = recIdle != nullptr && !recIdle->atCamp && bot.returnUntil == timer::time_point{};
        idleNow                    = !active && !keyGather && !holdGatherNow && !activityOwns(bot, PChar) && bot.returnUntil == timer::time_point{} && !bot.hourglass &&
                          !bot.mission && !bot.bag && bot.bagSeek == 0 && !citizenTripActive(bot.charId) && !bot.toStarter &&
                          !routeNamed(bot.charId, "starter") && (bot.presenceZone == 0 || !zonePresenceOn());
    }
    bool struck = false;
    {
        tickprof::Span struckSpan(tickprof::Part::ChkStruck);
        struck = underAttack(PChar);
    }
    if (idleNow && !struck && bot.focusTarget == 0 && !company.player && PChar->PParty == nullptr && recIdle == nullptr && !bot.egFarm && !bot.zoneLoopDrop && !huntHelpActive(bot.charId))
    {
        tickprof::Span standSpan(tickprof::Part::ChkStand);
        if (bot.shop && onShopTrip(bot, packets, PChar, tick))
        {
            return;
        }
        if (!(endgameBot(bot) && (missionsOn() || hourglassOn() || playerBagsOn() || playerJobsOn())))
        {
            standIdle();
            return;
        }
    }
    checks.finish();

    tickprof::Span combat(tickprof::Part::Combat);
    // A Harem hunt's focus would walk the leader onto the NM instead of the player's target.
    // Drop that id only. An attack order on a different mob stays.
    if (bot.haremBot && bot.withPlayer)
    {
        if (const auto focus = haremFocus(bot.charId); focus != 0 && bot.focusTarget == focus)
        {
            bot.focusTarget = 0;
        }
    }
    auto* PTarget = combatTarget(bot, PChar, partner(PChar, bot.assistId, PLeader));
    // Walking back to a starting area. A mob in this field is not the camp: taking it sets
    // focusTarget, and the module then treats that fight as the hunt and never advances the walk.
    // A mob that is already on this bot is still fought. struck was measured just above.
    const bool walkHome = bot.toStarter && PChar->loc.zone != nullptr && !inStartingArea(PChar->getZone()) && !struck;
    if (walkHome && (PTarget == nullptr || PTarget->GetBattleTarget() != PChar))
    {
        PTarget         = nullptr;
        bot.focusTarget = 0;
    }
    // Inside an allowed event zone the alliance walk picked the mob a real member is already fighting. Without one,
    // PTarget is only combatTarget's self-defence pick (a mob already attacking this party); nothing new is started.
    // A noted mob is kept while that zone's switch is on. Anywhere else it clears.
    const bool keepNoted = PChar->loc.zone != nullptr && (skyZone(PChar->getZone()) || (seaOn() && seaZone(PChar->getZone())) ||
                                                          (dynamisOn() && dynamisZone(PChar->getZone())));
    if (company.player && PChar->loc.zone != nullptr && eventZoneOn(PChar->getZone()))
    {
        if (company.eventMob != nullptr)
        {
            PTarget = company.eventMob;
        }
        if (PTarget != nullptr && bot.eventNotedMob != PTarget->id && !company.eventWith.empty())
        {
            bot.eventNotedMob = PTarget->id;
            ShowInfoFmt("bots: {} engages {} with {}", bot.name, prettyName(PTarget->getName()), company.eventWith);
            countEvent(PChar->getZone(), gSkyEngages, gSeaEngages, gDynaEngages);
        }
    }
    else if (!keepNoted)
    {
        bot.eventNotedMob = 0;
    }
    // Absolute Virtue and Jailer of Love are not a self-defence fight. The walk above is the only way onto them.
    // SEA only (reviewer change, laptop): with the key off, a bot's target is exactly as before.
    const bool virtueBack = seaOn() && virtueMob(PTarget) && (company.eventMob == nullptr || company.eventMob->id != PTarget->id);
    // Below 25% a time-extension or mega-boss kill would give the minutes, or the win key item, to this bot.
    // DYNAMIS only: with the key off the target is unchanged.
    const bool yieldTime = dynamisOn() && PChar->loc.zone != nullptr && dynamisZone(PChar->getZone()) && PTarget != nullptr && extensionMob(PTarget) &&
                           PTarget->GetHPP() < 25;
    if (virtueBack)
    {
        PTarget = nullptr;
    }
    combat.finish();

    if (bot.sitting && (PTarget != nullptr || PLeader != nullptr))
    {
        setSitting(bot, packets, false);
    }

    // Back in the camp zone, out of time, or a real player joined: drop the copy and behave as today.
    // A trip out of town waits until the leader is near the camp spot, or autoCamp would camp at the zone line.
    if (bot.returnUntil != timer::time_point{})
    {
        const float near   = refreshCampStand(bot, PChar);
        const bool  inZone = bot.returnCamp && PChar->getZone() == bot.returnCamp->zone;
        bool        arrived = inZone;
        if (bot.headingOut && inZone)
        {
            const bool atSpot = distance(PChar->loc.p, bot.returnCamp->pos) <= near;
            if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                arrived = atSpot;
            }
            else if (const auto* PLead = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr; PLead != nullptr && outings.find(PLead->id) != outings.end())
            {
                // The leader is still on the way. Stay with the return path so a quiet zone does not idle the member at the line.
                arrived = atSpot;
            }
            else
            {
                auto*      PFollow  = leaderOf(PChar);
                const bool withLead = PFollow != nullptr && PFollow->loc.zone != nullptr && PFollow->getZone() == PChar->getZone() &&
                                      distance(PChar->loc.p, PFollow->loc.p) <= kFollowDistance + 3.0f;
                arrived = atSpot || withLead;
            }
        }
        const bool capped  = tick >= bot.returnUntil;
        // S415 R29 (4): the first tick of a leader's head-out records where it started (zone, foot hops left), so a capped
        // walk that made progress is not counted as a failed camp walk below.
        const bool leadsOut = partyLocalFirstOn() && bot.headingOut && bot.returnCamp && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
                              PChar->loc.zone != nullptr && PChar->getZone() != bot.returnCamp->zone;
        if (leadsOut)
        {
            auto&      prog   = campProgress()[PChar->id];
            const auto camp   = static_cast<uint16>(bot.returnCamp->zone);
            const auto walkId = partyLocalMs(bot.returnUntil);
            if (prog.camp != camp || prog.walk != walkId)
            {
                campreach::progressStart(prog, camp, walkId, static_cast<uint16>(PChar->getZone()),
                                         recruitFootHops(bot.returnCamp->zone, PChar->getZone(), ngStandY(PChar)));
            }
        }
        // A wipe-return stops when a real player is in the party. A head-out they asked for, or a full party, keeps going.
        // An alliance with a real player does not keep walking to a camp: that leader is followed instead.
        // A Harem party with a real player drops a hunt head-out too. That leader follows the player,
        // the same way an alliance leader follows the player instead of walking to a camp.
        if (capped || arrived || (bot.withPlayer && !bot.headingOut) || company.player || keyGather || (bot.haremBot && bot.withPlayer && !bot.headingOut) || !bot.returnCamp)
        {
            // Arrival drops returnCamp before startHeadOut. Remember the leader, in this zone, so that tick
            // does not head out again. A follower reaching the spot records the leader, not themselves.
            if (arrived && bot.returnCamp && PChar->PParty != nullptr && PChar->getZone() == bot.returnCamp->zone &&
                partyHasRealPlayer(PChar->PParty))
            {
                auto* PLead = PChar->PParty->GetLeader();
                auto* PLeadChar = PLead != nullptr && PLead->objtype == TYPE_PC ? static_cast<CCharEntity*>(PLead) : PChar;
                if (PLeadChar != nullptr && recruitFor(PLeadChar) == nullptr)
                {
                    playerHeadedOut()[PLeadChar->id] = bot.returnCamp->zone;
                }
            }
            if (capped && !arrived && !bot.withPlayer && bot.returnCamp)
            {
                ShowInfoFmt("bots: {} stopped heading {} to {}", PChar->getName(), bot.headingOut ? "out" : "back", campZoneText(PChar, bot.returnCamp->zone));
            }
            // S415 R28 Part B: a leader's head-out that ran out its 10 min short of the camp zone counts as a failed camp
            // walk (twice: another camp); reaching the zone forgets the failures.
            std::optional<xi::ZoneId> walkFailZone;
            if (bot.returnCamp && bot.headingOut && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                if (PChar->getZone() == bot.returnCamp->zone)
                {
                    noteCampWalkArrived(PChar, bot.returnCamp->zone, tick);
                    campProgress().erase(PChar->id);
                }
                else if (capped && !arrived && !bot.withPlayer)
                {
                    // S415 R29 (4): only a capped walk that made no progress counts (fewer foot hops left than where this
                    // head-out started, or a zone not seen before when the hops can't be judged).
                    auto&      prog    = campProgress()[PChar->id];
                    const auto campNo  = static_cast<uint16>(bot.returnCamp->zone);
                    const int  hopsNow = recruitFootHops(bot.returnCamp->zone, PChar->getZone(), ngStandY(PChar));
                    const int  hopsWas = prog.fromHops;
                    if (partyLocalFirstOn() &&
                        campreach::progressMade(prog, campNo, partyLocalMs(bot.returnUntil), static_cast<uint16>(PChar->getZone()), hopsNow))
                    {
                        ShowInfoFmt("bots: {}'s party camp walk to {} ran out its head-out time with progress (hops {} -> {}, here {}): not counted",
                                    PChar->getName(), campZoneText(PChar, bot.returnCamp->zone), hopsWas, hopsNow, campZoneText(PChar, PChar->getZone()));
                    }
                    else
                    {
                        walkFailZone = bot.returnCamp->zone;
                    }
                }
            }
            if (movePartyOn() && (routeNamed(PChar->id, "camp") || routeNamed(PChar->id, "pfollow")))
            {
                endRoute(PChar->id);
            }
            // The spot may have filled while this party was on the road. Another spot of the same row
            // keeps the walk going; otherwise the party stands wherever it landed, as it used to.
            std::optional<Place> again;
            uint32               againSpot    = 0;
            bool                 confirmRetry = false;
            if (arrived && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                if (auto* stay = stayOf(PChar->id); stay == nullptr || !stay->active || (stay->spotId == 0 && stay->spotNext == 0))
                {
                    if (bot.returnCamp)
                    {
                        ShowInfoFmt("bots: {} camps at {} {:.0f},{:.0f}", bot.name, campZoneText(PChar, bot.returnCamp->zone), bot.returnCamp->pos.x,
                                    bot.returnCamp->pos.z);
                    }
                }
                if (auto* stay = stayOf(PChar->id); stay != nullptr && stay->active && (stay->spotId != 0 || stay->spotNext != 0))
                {
                    const auto   campKey = campKeyForParty(PChar->PParty->GetPartyID());
                    const uint32 want    = stay->spotNext != 0 ? stay->spotNext : stay->spotId;
                    if (!campSpotFree(want, PChar->id, true))
                    {
                        bool claimed = false;
                        if (const auto next = pickLivePartySpot(PChar, stay->index, stay->spotId))
                        {
                            if (claimNextSpot(PChar->id, next->id, campKey))
                            {
                                stay->spotNext = next->id;
                                again          = Place{ PChar->getZone(), next->center };
                                againSpot      = next->id;
                                claimed        = true;
                            }
                        }
                        if (!claimed && stay->spotId != 0 && campSpotFree(stay->spotId, PChar->id, true))
                        {
                            if (const auto held = campSpotById(stay->spotId))
                            {
                                if (claimCampSpot(PChar->id, stay->spotId, true, true, campKey))
                                {
                                    stay->spotNext = 0;
                                    again          = Place{ PChar->getZone(), held->center };
                                    againSpot      = stay->spotId;
                                    claimed        = true;
                                }
                            }
                            else
                            {
                                // The id does not resolve. Keep it so the dry clock can leave.
                                stay->spotNext = 0;
                                claimed        = true;
                            }
                        }
                        else if (!claimed)
                        {
                            // Nothing free, and this party is not holding a spot. The old wander takes over.
                            // A free stood spot whose claim was refused is not this branch: the stay stays,
                            // and keepStoodClaim below drops a next the party does not hold.
                            releaseCampSpot(PChar->id);
                            stay->spotId   = 0;
                            stay->spotNext = 0;
                        }
                    }
                    else if (!campSpotById(want))
                    {
                        // Removed, switched off, or CAMP_SPOTS off. campSpotFree is true because the
                        // claim was released. Claiming again would put that id back. The stay keeps
                        // spotId so the dry clock, or the next pick, can leave.
                        stay->spotNext = 0;
                    }
                    else if (claimCampSpot(PChar->id, want, true, false, campKey))
                    {
                        if (want != stay->spotId)
                        {
                            stay->spotId     = want;
                            stay->spotLogged = false;
                            stay->spotDry    = {};
                            stay->seen.clear();
                        }
                        stay->spotNext = 0;
                        // Taken when the party committed, pending for the walk. Arrival confirms it.
                        if (const auto spot = campSpotById(stay->spotId))
                        {
                            moveCamp(PChar, spot->center);
                            if (!stay->spotLogged)
                            {
                                ShowInfoFmt("bots: {} camps at {}", bot.name, campSpotReport(PChar, *spot));
                                stay->spotLogged = true;
                            }
                        }
                    }
                    else
                    {
                        // The confirm was refused. keepStoodClaim would return immediately on a first
                        // walk (spotNext == 0) and leave the pending hold forever, or re-claim the old
                        // spot while the party is standing on the next one. Inside the return cap this
                        // retries. The tick the cap expires retries once. The next capped refusal
                        // clears, so keepStoodClaim and endHeadOut run instead of leaving returnUntil set.
                        const auto owner = CampClaims::Owner::party(campKey);
                        if (arrivalRefuseClaim(campClaims(), owner, want, campKey, arrived, capped) == ArrivalRefuse::Retry)
                        {
                            confirmRetry = true;
                        }
                        else
                        {
                            stay->spotId   = 0;
                            stay->spotNext = 0;
                        }
                    }
                }
            }
            // Capped, a player joined, keyGather, or any other stop short of the next spot.
            // Arrival above already adopted spotNext. A walk that continues (again) keeps the pending claim.
            // A refused confirm that still holds its spot retries next tick and does not re-stand the old one.
            if (!again && !confirmRetry && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                keepStoodClaim(PChar);
            }
            if (confirmRetry)
            {
                // returnCamp and the outing stay, so the next tick tries the confirm again.
            }
            else
            {
                endHeadOut(bot, PChar);
                if (again)
                {
                    bot.returnCamp  = *again;
                    bot.returnUntil = tick + kReturnCap;
                    bot.headingOut  = true;
                    publishOuting(PChar, Outing{ *again, bot.returnUntil, againSpot });
                    if (auto* recNow = recruitFor(PChar))
                    {
                        recNow->spot   = again->pos;
                        recNow->atCamp = false;
                    }
                }
                else
                {
                    bot.returnCamp.reset();
                    endReturnWindow(bot, PChar);
                }
            }
            if (walkFailZone)
            {
                noteCampWalkFail(bot, PChar, *walkFailZone, false, "head-out walk ran out", tick); // S415 R28 Part B
            }
        }
    }

    const bool hourglassReal = company.player || (PChar->PParty != nullptr && hasRealPlayer(PChar->PParty, botIds));
    if (ownMove && onHourglass(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    // A walk already underway keeps the tick. Starting one waits until the mission runner has nothing to do.
    if (ownMove && bot.bag && onBags(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    // The list and the current goal, before the unlock and mission runners and before the activity roll.
    // GOALS false does not call it. Those runners then behave as they did.
    if (goalsOn())
    {
        prepareGoals(bot, PChar, tick);
    }
    // A turn-in trip already started. A mission can wait until that shop, synth, or hunt finishes.
    // The subjob quest uses the same runner. It goes first. Job GB's planner calls subjobQuestStep
    // for goal step 2; this is that hook, and it also runs while the switch is on without the planner.
    // A job unlock is next, and a job trip is not a nation mission.
    if (ownMove && subjobQuestStep(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    if (ownMove && moveServicesOn() && onChocoboLicence(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    if (ownMove && moveServicesOn() && onOutpostSupply(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    if (ownMove && (playerJobsOn() || jobUnlocksExOn()) && goalUnlockRuns(bot) && onJobUnlock(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }
    // Limit breaks use the same runner. The switch off leaves the walk unmade, and a trip
    // left from when it was on is dropped so a nation mission is not stuck behind it.
    // A steered bot only walks the break that is the current goal, and levels the other card job while it is blocked.
    if (ownMove && limitBreaksOn())
    {
        if (onLimitBreak(bot, packets, PChar, hourglassReal, tick))
        {
            return;
        }
    }
    else if (ownMove && bot.mission && bot.mission->lb)
    {
        dropMissionTrip(bot);
    }
    // The first spell owns this tick. A nation mission or the small-purse farm runs after the scroll
    // walk has started, or after the buy cannot start. Sevond and Mimimaka lost the walk to those.
    // A kneel finishes first. A weapon trip already set is left for the walker further down: dropping
    // it here rebuilt the same trip every tick, because rest() returns before that walker.
    bool holdMission = false;
    if (ownMove && PChar->PParty == nullptr && !bot.citizen && knowsNoSpells(PChar) && coreSpellMissing(bot, PChar, tick))
    {
        const bool kneeling = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
        const bool resting  = kneeling || wantsRest(PChar);
        if (!resting && !bot.shop && !bot.mission && !PChar->isInEvent())
        {
            shopSmallPurse(bot, PChar, tick);
        }
        if (bot.shop && coreShopTrip(bot))
        {
            holdMission = true;
            if (bot.shop->started || !resting)
            {
                clearMoveSwap(PChar->id);
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
        }
        else if (resting && !bot.shop)
        {
            holdMission = true;
        }
    }
    // A steered bot whose appetite gate is closed used to skip onMission entirely, so a nation
    // trip already in bot.mission was never dropped and pursueGoalJob would not change jobs.
    // An in-flight trip is cleared here. The gate still refuses to start a new one.
    if (!holdMission && ownMove && bot.bagSeek == 0 && !(bot.mission && (bot.mission->job || bot.mission->subjob || bot.mission->lb)))
    {
        if (!goalMissionRuns(bot))
        {
            if (bot.mission)
            {
                dropMissionTrip(bot);
            }
        }
        else if (onMission(bot, packets, PChar, hourglassReal, tick))
        {
            return;
        }
    }
    if (ownMove && !bot.bag && onBags(bot, packets, PChar, hourglassReal, tick))
    {
        return;
    }

    // travel() refuses every other instant zone move while this trip is set, including Follow.
    // The blocks below still skip the camp recruit and a head-out on the ticks the trip did not take.
    // A member whose leader is on a trip follows that leader instead of being yanked back to the camp.
    // A real player in the party leaves this as it was: the trip already returned above.
    bool leadMission = false;
    if (!hourglassReal && PLeader != nullptr && PLeader != PChar)
    {
        if (const auto* leadBot = missionBot(PLeader->id); leadBot != nullptr && leadBot->mission && leadBot->mission->act != MissionAct::Follow)
        {
            leadMission = true;
        }
    }
    const bool missionHolds = !hourglassReal && (bot.mission.has_value() || leadMission);
    // The subjob farm set this focus. The hunt, a camp head-out, and the pool party must not take it.
    const bool subjobFocus = bot.mission && bot.mission->subjob && bot.focusTarget != 0;

    if (bot.zoneLoopDrop)
    {
        // Following a real player must not leave the party. The loop block is the 60 seconds
        // zoneLoopBlocked already set. A leader in another zone is not held for 30 minutes.
        if (bot.playerFollowParty != 0)
        {
            bot.zoneLoopDrop = false;
            const auto lead = playerLeadOf(PChar);
            if (lead && static_cast<uint16>(lead->zone) != 0 && PChar->loc.zone != nullptr && lead->zone != PChar->getZone())
            {
                releaseZoneTravel(bot.charId);
            }
            if (bot.zoneAvoidUntil == timer::time_point{} || bot.zoneAvoidUntil > tick + std::chrono::seconds(60))
            {
                bot.zoneAvoidUntil = tick + std::chrono::seconds(60);
            }
        }
        else
        {
            dropZoneLoop(bot, packets, PChar, tick);
        }
    }

    tickprof::Span cohortSteer(tickprof::Part::Cohort);
    // The NM hunt is for an all-bot Harem party. A real player in the party (or the alliance, which
    // sets withPlayer) plays with that player: assist, camp if one is set, otherwise follow.
    bool haremHunt = haremNmOn() && bot.haremBot && PChar->PParty != nullptr && !bot.withPlayer;
    // The camp walks also skip the tick PParty is dropped. haremHunt is false then, and a
    // leftover headingOut would walk the old camp. A hunt, or a party row in the zone-in
    // window, is enough. A stale row outside that window is not.
    // A player in the party does not keep those walks. The leader follows instead.
    bool haremCamp = !bot.withPlayer && (haremHunt || (haremNmOn() && bot.haremBot && (haremLeading(bot.charId) || (partyGapOpen(bot.charId) && partyRowRecent(bot.charId)))));
    // A mob already on the party, or the mob a real member just engaged. Fought, not walked away from.
    const bool haremAttacked = partyFight(PChar, PTarget);
    if (ownMove && haremHunt && PChar->PParty->GetLeader() == PChar && haremSteer(bot, packets, PChar, tick, haremAttacked))
    {
        return;
    }
    // No hunt this tick, and the party is still up: form and camp on the same band as every other party.
    // Hunts are keyed by the leader. A follower's own id is never in that map, so testing it cleared
    // the guards and the member walked off to pull. The tick the party drops keeps haremCamp.
    if (PChar->PParty != nullptr)
    {
        const auto* PLead = PChar->PParty->GetLeader();
        if (PLead == nullptr || !haremLeading(PLead->id))
        {
            haremHunt = false;
            haremCamp = false;
        }
    }
    cohortSteer.finish();

    // A Harem party with a real player runs ordinary camps like a pool party (the NM hunt is off above).
    if (ownMove && !bot.citizen && !company.player && !keyGather && !missionHolds && !haremHunt)
    {
        joinOuting(bot, PChar, botIds, tick);
        // The camp was picked at an average the party has since left behind. Between fights, pick another.
        // A table camp uses its own hi and the targets still alive, in watchCampLevel.
        // An alliance with a real player does not pick a camp or head out; its leader follows instead.
        if (!campTableOn())
        {
            if (auto* rec = recruitFor(PChar); rec != nullptr && !rec->farm && rec->atCamp && rec->campAvg > 0 && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
                                               !partyBusy(PChar) && averageLevel(PChar) >= static_cast<int>(rec->campAvg) + 3)
            {
                rec->depart = true;
                noteDepartAsked(PChar->id);
            }
        }
        else
        {
            watchCampLevel(bot, PChar, botIds, tick);
        }
        startHeadOut(bot, packets, PChar, botIds, tick);
        if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
        {
            tellCampPlan(bot, PChar);
        }
    }

    // A dead real party member, same zone, before follow, camp, or a trip home. PF uses this same helper.
    if (!bot.citizen && raiseErrand(bot, packets, tick))
    {
        return;
    }

    // A band of 10 or higher that is standing in a starter zone, a nation's city, or anywhere else
    // that is not its gathering spot or camp, is pointed at that town. The yank below walks them.
    if (ownMove && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        holdPartyToBand(bot, PChar);
    }

    // Still in the wrong zone for the party being built, or for the camp it is recruiting at. Zone, then walk.
    // Never while walking out or back (returnUntil set): startHeadOut has already set rec->zone to the camp's,
    // and the walk is the point. Only a walk that hit its cap, or a recruit from elsewhere, is zoned.
    // A Harem party with a real player is not yanked to the NM recruit zone. That zone is the hunt's,
    // and zoning away skips the player's fight. partyFight is a mob the player engaged that has not swung yet.
    if (const auto* rec = recruitFor(PChar); ownMove && !missionHolds && !company.player && !keyGather && !(bot.haremBot && bot.withPlayer) && rec != nullptr && !bot.egSit && bot.returnUntil == timer::time_point{} && PChar->loc.zone != nullptr && PChar->getZone() != rec->zone && !PChar->isDead() && !PChar->isInEvent() &&
                                             !(bot.gather && bot.gather->waiting) && PChar->status == xi::Status::Normal)
    {
        const bool attacked = partyFight(PChar, PTarget);
        if (!attacked && (PChar->PAI == nullptr || !PChar->PAI->IsEngaged()))
        {
            if (PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
            {
                noteStand(bot, PChar, "zone");
                setResting(bot, packets, false);
            }
            // A camp on another map is that process's recruit. Zoning at it here would repeat every tick.
            // A member is not sent to a camp the leader is neither in nor walking to: that yank against
            // follow() is the pool zone loop. MOVE_PARTY walks to a line instead, including one the other process owns.
            // A failed walk used to be asked again every 60s, forever. Hold it for the hop cap, then one more try.
            auto& recruitRetry = recruitRetries();
            if (const auto hold = recruitRetry.find(PChar->id); hold != recruitRetry.end() && tick >= hold->second)
            {
                recruitRetry.erase(hold);
            }
            const bool recruitHeld = recruitRetry.contains(PChar->id);
            // S415 R34c: an over-the-cap pair travels at once, but only for a local camp (the other process's camp has no
            // travel() here: it keeps walking to the line).
            const bool recruitLocal = !(splitMode() && !zoneLocal(rec->zone));
            const bool recruitWalk  = (recruitLocal ? partyWalkOk(PChar, PChar->getZone(), rec->zone) : partyRoutes(PChar->getZone(), rec->zone)) ||
                                     !shipDenied(PChar->getZone(), rec->zone, PChar).empty();
            if ((movePartyOn() || !shipDenied(PChar->getZone(), rec->zone, PChar).empty()) && recruitWalk && !recruitHeld && !yankHeld(bot, PChar, rec->zone, tick) && !errandBusy(bot) &&
                !moveSwapHeld(PChar, rec->zone, "recruit"))
            {
                clearPartyMeet(bot);
                if (routeToZone(PChar, rec->zone, tick, "recruit", &bot, &packets, rec->spot) == RouteMove::Failed)
                {
                    recruitRetry[PChar->id] = tick + std::chrono::minutes(static_cast<std::chrono::minutes::rep>(moveHopMinutes()));
                    endRoute(PChar->id);
                    // S415 R28 Part B: the leader's walk to its party's camp zone failed (an over-the-cap plan avoids it).
                    if (rec->campAvg > 0 && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
                    {
                        const auto campZone = rec->zone;
                        noteCampWalkFail(bot, PChar, campZone, routeHopHeld(PChar->id, PChar->getZone(), campZone, tick), "recruit route", tick);
                    }
                }
                return;
            }
            if ((!movePartyOn() || !recruitWalk) && shipDenied(PChar->getZone(), rec->zone, PChar).empty() && !(splitMode() && !zoneLocal(rec->zone)) && !yankHeld(bot, PChar, rec->zone, tick) && !errandBusy(bot) &&
                !moveSwapHeld(PChar, rec->zone, "recruit"))
            {
                // The gather walk is over: this yank is the join. Don't also step a zone-line route.
                clearPartyMeet(bot);
                const auto pos = spotNear(rec->zone, rec->spot, 2.0f, 8.0f);
                if (!pos.later)
                {
                    travel(PChar, rec->zone, pos.point, "recruit");
                }
                return;
            }
        }
    }

    // In the camp zone the recruit walk is finished. Leaving it would fail the next yank to this same zone.
    if (const auto* arrived = recruitFor(PChar); arrived != nullptr && PChar->loc.zone != nullptr && PChar->getZone() == arrived->zone &&
                                                  routeNamed(PChar->id, "recruit"))
    {
        endRoute(PChar->id);
    }

    // The walk back ended short of the camp zone (the ten minute cap). travel() above lands them; this is the arrival.
    if (auto* rec = recruitFor(PChar); rec != nullptr && !rec->atCamp && rec->campAvg > 0 && bot.returnUntil == timer::time_point{} &&
                                       PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->loc.zone != nullptr &&
                                       PChar->getZone() == rec->zone)
    {
        rec->atCamp = true;
    }

    const auto* gathering = recruitFor(PChar);
    const bool holdGather = gathering != nullptr && !gathering->atCamp && bot.returnUntil == timer::time_point{};

    // A mob on this bot or its party, or a fight already going. The walked trips below skip this tick
    // so the fight further down can run. The recruit yank uses the same idea.
    const bool walkYield = partyFight(PChar, PTarget) || (PChar->PAI != nullptr && PChar->PAI->IsEngaged());
    // Set when a walk above the idle stand was skipped for that fight. The stand would otherwise
    // clear the path and return before the fight, which is what the walk used to do.
    bool walkFight = false;
    // Failed pfollows toward a leader this process cannot see. The closed-trip hold is not counted, so the
    // first failure is retried. A second failure leaves.
    static std::map<uint32, uint8> leaderAwayFails;

    // The leader zoned onto another map process. Follow cannot see them. Wait, then leave; never chase every tick.
    if (bot.playerFollowParty == 0 && splitMode() && PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar && PChar->loc.zone != nullptr &&
        bot.returnUntil == timer::time_point{} && !PChar->isDead() && !PChar->isInEvent())
    {
        auto*      PLead      = PChar->PParty->GetLeader();
        const bool leaderHere = PLead != nullptr && PLead->loc.zone != nullptr && zoneutils::GetZone(PLead->getZone()) != nullptr;
        // A camp handoff logs the member in before the leader's character is on this process. That wait is not "leader left".
        const bool campArrival = bot.arrivedAt != timer::time_point{} && tick - bot.arrivedAt < kLeaderAway && PChar->loc.zone != nullptr &&
                                 listedCamp(static_cast<uint16>(PChar->getZone()), static_cast<int>(PChar->GetMLevel()));
        if (!leaderHere)
        {
            // A real member waits, the same way the party waits for a player leader. It does not leave.
            if (bot.withPlayer || partyHasRealPlayer(PChar->PParty))
            {
                notePartyKeeps(PChar->PParty, "leader on another map");
                bot.leaderAwayAt = {};
                leaderAwayFails.erase(PChar->id);
                // Never leave, but still walk after the leader across the map boundary when the party walks:
                // standing here for good would split the party.
                if (movePartyOn() && PLead != nullptr && !walkYield)
                {
                    const auto dest = remoteLeaderZone(PLead->id, PChar->getZone(), tick);
                    if (static_cast<uint16>(dest) != 0 && dest != PChar->getZone() && partyRoutes(PChar->getZone(), dest))
                    {
                        routeToZone(PChar, dest, tick, "pfollow", &bot, &packets);
                    }
                }
            }
            // Fighting skips the walk, and the idle stand, only while the party walks. The switch
            // off still starts the away timer and leaves once the fight is over.
            else if (movePartyOn() && walkYield)
            {
                walkFight = true;
            }
            else if (campArrival)
            {
                // The arrival window does not restart the clock, and it does not chase the leader.
                // A leader who is really gone leaves at 60s, once this window has passed.
                if (bot.leaderAwayAt == timer::time_point{})
                {
                    bot.leaderAwayAt = tick;
                }
            }
            else
            {
                const auto leaveAway = [&]()
                {
                    ShowInfoFmt("bots: {} leaves the party: leader is on another map", PChar->getName());
                    leaveParty(bot, packets);
                    bot.leaderAwayAt = {};
                    leaderAwayFails.erase(PChar->id);
                    // failRoute's closed-trip hold would make the next party walk stand. The switch
                    // off never started that walk, and this leave is the old timer.
                    if (movePartyOn())
                    {
                        endRoute(PChar->id);
                    }
                };
                if (movePartyOn() && PLead != nullptr)
                {
                    const auto dest = remoteLeaderZone(PLead->id, PChar->getZone(), tick);
                    // No saved zone, this zone, or Sky, Sea, Dynamis: there is no walk. The away timer below still leaves.
                    if (static_cast<uint16>(dest) != 0 && dest != PChar->getZone() && partyRoutes(PChar->getZone(), dest))
                    {
                        // A line into a zone that process runs. The crossing hands the bot off. No travel to the camp.
                        const auto step    = routeToZone(PChar, dest, tick, "pfollow", &bot, &packets);
                        const bool zoning  = step == RouteMove::Zoning;
                        const bool walking = zoning || routeWalking(PChar->id);
                        // A search or a hop list is progress. Zoning is too. The 60s closed hold is the retry wait,
                        // so it does not count, and a search in hand does not lose to a timer that the hold filled up.
                        if (zoning)
                        {
                            leaderAwayFails.erase(PChar->id);
                        }
                        if (walking)
                        {
                            bot.leaderAwayAt = {};
                            return;
                        }
                        if (step == RouteMove::Failed)
                        {
                            auto& n = leaderAwayFails[PChar->id];
                            ++n;
                            if (n >= 2 && (PChar->PAI == nullptr || !PChar->PAI->IsEngaged()))
                            {
                                leaveAway();
                                return;
                            }
                        }
                        if (routeClosedHeld(PChar->id, tick))
                        {
                            bot.leaderAwayAt = tick;
                            return;
                        }
                        if (bot.leaderAwayAt != timer::time_point{} && tick - bot.leaderAwayAt >= kLeaderAway && (PChar->PAI == nullptr || !PChar->PAI->IsEngaged()))
                        {
                            leaveAway();
                            return;
                        }
                        if (bot.leaderAwayAt == timer::time_point{})
                        {
                            bot.leaderAwayAt = tick;
                        }
                        return;
                    }
                }
                if (bot.leaderAwayAt == timer::time_point{})
                {
                    bot.leaderAwayAt = tick;
                }
                else if (tick - bot.leaderAwayAt >= kLeaderAway && (PChar->PAI == nullptr || !PChar->PAI->IsEngaged()))
                {
                    leaveAway();
                }
            }
        }
        else
        {
            bot.leaderAwayAt = {};
            leaderAwayFails.erase(PChar->id);
        }
    }
    else
    {
        bot.leaderAwayAt = {};
        leaderAwayFails.erase(PChar->id);
    }

    // Still walking to the town where this level forms a party. An empty zone does not freeze that walk.
    // onPartyMeet returns without walking when a mob is already on the bot, so this tick can fight.
    if (onPartyMeet(bot, packets, PChar, tick))
    {
        return;
    }

    // Left a full party so a real player could join. The walk is theirs; the camp hunt is not.
    if (partySwapTick(bot, packets, PChar, tick))
    {
        return;
    }

    // A shop a cohort invite just started, in a zone with nobody watching. Standing idle below
    // used to return before the walk, so the buy never finished and the invite was declined.
    // Pool bots keep that idle stand. A mob already on this bot is fought, not walked past.
    const bool onMe = PTarget != nullptr && PTarget->GetBattleTarget() == PChar;
    if (ownMove && !active && !onMe && botCohort(bot) != 0 && bot.shop && onShopTrip(bot, packets, PChar, tick))
    {
        return;
    }

    // Idle cohort members in an empty zone walk to their home city. An occupied zone still reaches
    // the copy below, after a cast, a rest, a follow, and a fight. The idle stand used to return
    // before either walk, so a Harem bot outside Lower Jeuno never arrived.
    // Under SOLO_BELOW the starter-area trip owns them. Walking home from there loops.
    // A camp copy with no return clock does not skip this walk. That copy is not a trip.
    const auto soloBelowHome = soloBelowLevel();
    const bool skipHome      = bot.toStarter || (soloBelowHome > 0 && static_cast<uint32>(PChar->GetMLevel()) < soloBelowHome &&
                                                  PChar->loc.zone != nullptr && inStartingArea(PChar->getZone()));
    {
        tickprof::Span cohortHome(tickprof::Part::Cohort);
        if (ownMove && !active && bot.playerFollowParty == 0 && !onMe && !skipHome && PChar->PParty == nullptr && botCohort(bot) != 0 && !bot.citizen &&
            (!cohortErrand(bot) || cohortMeetFirst(bot, PChar)) && !bot.withPlayer && !bot.headingOut && bot.returnUntil == timer::time_point{} &&
            !bot.partyMeet && !bot.egFarm && !bot.egSit && recruitByLeader(bot.charId) == nullptr && PChar->status == xi::Status::Normal && !PChar->isDead() &&
            !PChar->isInEvent() && !charZoning(PChar) && PChar->PAI != nullptr && PChar->PAI->CanChangeState() && !PChar->PAI->IsEngaged() &&
            PChar->loc.zone != nullptr && !cohortGathered(botCohort(bot), PChar->getZone()))
        {
        // A party row, an invite, or a hunt still owns them. Standing idle below
        // keeps the tick; traveling home here is what recruit yanks back.
        if (!cohortHomeHeld(bot, PChar))
        {
            if (bot.activity != Activity::None)
            {
                stopActivity(bot, tick, "home city");
            }
            if (const auto place = cohortLoginPlace(botCohort(bot)))
            {
                travel(PChar, place->zone, place->pos, "home");
                return;
            }
        }
        }
    }

    // Unarmed in the meeting city, and nobody is around to watch. Buy the weapon before the idle
    // stand, or a party invite from another bot is declined and the cohort never fills.
    // A mob already on this bot is fought first. holdForWeapon is what starts the buy.
    if (ownMove && !active && !onMe && PChar->PParty == nullptr && botCohort(bot) != 0 && !bot.citizen && playerItemsOn() && !mainWeaponReady(PChar) &&
        PChar->loc.zone != nullptr && cohortGathered(botCohort(bot), PChar->getZone()) && holdForWeapon(bot, PChar, tick) && bot.shop &&
        onShopTrip(bot, packets, PChar, tick))
    {
        return;
    }

    tickprof::Span checksLate(tickprof::Part::Checks);
    {
        tickprof::Span late(tickprof::Part::ChkLate);
        // No real player around to see it: the bot stands idle, only fighting back if something attacks it.
        // A party still walking back to its camp, or still filling at its spot, is exempt until that is done.
        // A free bot with ACTIVITIES keeps its activity in an empty zone, the way SOLO_ACTIVE does for the starting areas.
        // A citizen trip is exempt too, or routeToZone never advances through an empty field.
        // A starter walk is exempt for the same reason. Inside the goal zone the route is already finished, so toStarter counts.
        // So is a live party walk (pfollow, recruit, camp, the meet) of a bot still in that party: standIdle's Clear() froze
        // a member mid-route in an empty field with no stuck, no-progress, or fallback line, because routeToZone never ran
        // to arm the clock. A leftover walk record (kicked, disbanded, already in the goal zone) still stands idle.
        // A ZONE_PRESENCE fill is exempt too: the zone it was sent to is empty, and standing here would leave the floor short.
        if (ownMove && !virtueBack && !active && !keyGather && !holdGather && !bot.partyMeet && !haremHunt && !activityOwns(bot, PChar) && bot.returnUntil == timer::time_point{} && !bot.hourglass && !bot.mission && !bot.bag &&
            bot.bagSeek == 0 && !citizenTripActive(bot.charId) && !bot.toStarter && !routeNamed(bot.charId, "starter") && !partyRouteOn(PChar, tick) &&
            (bot.presenceZone == 0 || !zonePresenceOn()) &&
            !walkFight && !partyFight(PChar, PTarget) && (PTarget == nullptr || PTarget->GetBattleTarget() != PChar))
        {
            if (bot.shop && onShopTrip(bot, packets, PChar, tick))
            {
                return;
            }
            standIdle();
            return;
        }
    }
    checksLate.finish();

    // The leader walks to the copied camp. A member pfollows that leader through every walkable zone on the way,
    // including ones between town and the camp. A member does not walk a camp route of their own.
    // A Harem party is on a hunt, or waiting in Jeuno to pick one. The old camp must not pull it back.
    // haremHunt is false on the tick PParty is dropped, so the guard is haremCamp.
    if (ownMove && !haremCamp && !missionHolds && bot.returnUntil != timer::time_point{} && bot.returnCamp && PChar->getZone() != bot.returnCamp->zone)
    {
        const bool remoteCamp = splitMode() && !zoneLocal(bot.returnCamp->zone);
        // A camp route stands (Moving, never Failed) once the search finds no crossing for a missing pass.
        // That stand ends the head-out the tick it starts, the way a failed walk does.
        const auto campShipGiveUp = [&]() -> bool
        {
            if (!routeShipHeld(PChar->id))
            {
                return false;
            }
            if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                keepStoodClaim(PChar);
            }
            const auto campZone = bot.returnCamp->zone;
            endHeadOut(bot, PChar);
            bot.nextHeadOut = tick + moveEvery();
            bot.returnCamp.reset();
            endReturnWindow(bot, PChar);
            endRoute(PChar->id);
            noteCampWalkFail(bot, PChar, campZone, false, "no crossing", tick); // S415 R28 Part B
            return true;
        };
        // Zone lines and a home point up to the gate, then one handoff into the camp zone. A failed walk still hands off.
        // MOVE_PARTY walks those lines without MOVE_MISSIONS. Both switches off still travel().
        const auto walkRemote = [&]()
        {
            if (!moveMissionsOn() && !movePartyOn())
            {
                travel(PChar, bot.returnCamp->zone, bot.returnCamp->pos, "camp");
                return;
            }
            // Past, Sky, Sea, Dynamis, and a pair with no zone line do not start a walk that can only fail.
            if (movePartyOn() && !partyRoutes(PChar->getZone(), bot.returnCamp->zone) &&
                shipDenied(PChar->getZone(), bot.returnCamp->zone, PChar).empty())
            {
                dropPartyRoute(PChar->id);
                const auto moved = travel(PChar, bot.returnCamp->zone, bot.returnCamp->pos, "camp");
                // The leader's own camp walk does not leave. A member counts only a real miss.
                if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar)
                {
                    countLeaderTravel(bot, &packets, PChar, moved, tick);
                }
                return;
            }
            const auto step = routeToZone(PChar, bot.returnCamp->zone, tick, "camp", &bot, &packets, bot.returnCamp->pos);
            if (campShipGiveUp())
            {
                return;
            }
            if (step == RouteMove::Failed)
            {
                endRoute(PChar->id);
                const auto moved = travel(PChar, bot.returnCamp->zone, bot.returnCamp->pos, "camp");
                if (moved == TravelResult::Moved)
                {
                    clearLeaderReach(bot);
                }
                else if (PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar)
                {
                    // The handoff did not land. The failed walk counts, and a hop-cap deny waits out its expiry.
                    countClosedWalk(bot, &packets, PChar, bot.returnCamp->zone, tick);
                }
            }
        };
        const auto clearCampPath = [&]()
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
        };
        if (movePartyOn() && partyRoutes(PChar->getZone(), bot.returnCamp->zone))
        {
            // Attacked, or already fighting: skip the walk so this tick reaches the fight below.
            if (!walkYield)
            {
                const bool member = PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar;
                if (member)
                {
                    auto*      PLead    = leaderOf(PChar);
                    const bool leadLive = PLead != nullptr && PLead->loc.zone != nullptr && !PLead->isDead() && partyWalkZone(PLead->getZone());
                    const bool sameZone = leadLive && PLead->getZone() == PChar->getZone();
                    bool       handoff  = false;
                    xi::ZoneId followTo = xi::ZoneId::Unknown;
                    position_t followAt{};
                    if (!sameZone && leadLive && zoneLocal(PLead->getZone()))
                    {
                        // follow() refuses this cross while the camp row is still the field. The leader is ahead
                        // in another walkable zone, so the member aims at that zone instead of standing.
                        followTo = PLead->getZone();
                        followAt = PLead->loc.p;
                    }
                    else if (!sameZone && splitMode())
                    {
                        // Handed off to the other process. A local saved zone is a follow. A zone this process
                        // does not run is the camp handoff, so the party lands in the camp rather than at the gate.
                        xi::ZoneId dest = xi::ZoneId::Unknown;
                        if (leadLive)
                        {
                            dest = PLead->getZone();
                        }
                        else if (auto* raw = PChar->PParty->GetLeader(); raw != nullptr)
                        {
                            dest = remoteLeaderZone(raw->id, PChar->getZone(), tick);
                        }
                        const bool destWalk = static_cast<uint16>(dest) != 0 && dest != PChar->getZone() && partyRoutes(PChar->getZone(), dest);
                        if (!destWalk && remoteCamp)
                        {
                            dest = bot.returnCamp->zone;
                        }
                        if (static_cast<uint16>(dest) != 0 && dest != PChar->getZone() && partyRoutes(PChar->getZone(), dest) && !zoneLocal(dest))
                        {
                            handoff = true;
                        }
                        else if (static_cast<uint16>(dest) != 0 && dest != PChar->getZone() && partyRoutes(PChar->getZone(), dest))
                        {
                            followTo = dest;
                            followAt = dest == bot.returnCamp->zone ? bot.returnCamp->pos : position_t{};
                        }
                    }
                    if (handoff)
                    {
                        walkRemote();
                        return;
                    }
                    // A camp list of their own would keep walking after the leader's walk failed.
                    // The remote handoff above is the one camp list a member still walks.
                    if (routeNamed(PChar->id, "camp"))
                    {
                        endRoute(PChar->id);
                    }
                    if (zoneLoopHolding(PChar))
                    {
                        clearCampPath();
                        return;
                    }
                    if (sameZone)
                    {
                        follow(PChar, PLead, tick, &packets);
                    }
                    else if (static_cast<uint16>(followTo) != 0)
                    {
                        if (!partyRoutes(PChar->getZone(), followTo))
                        {
                            if (!shipDenied(PChar->getZone(), followTo, PChar).empty())
                            {
                                const auto step = routeToZone(PChar, followTo, tick, "pfollow", &bot, &packets, followAt);
                                if (step == RouteMove::Failed)
                                {
                                    countClosedWalk(bot, &packets, PChar, followTo, tick);
                                }
                            }
                            else
                            {
                                dropPartyRoute(PChar->id);
                                auto moved = TravelResult::Failed;
                                if (usableSpot(followAt))
                                {
                                    moved = travel(PChar, followTo, followAt, "follow");
                                }
                                countLeaderTravel(bot, &packets, PChar, moved, tick);
                            }
                        }
                        else if (!holdLeader(bot, &packets, PChar, followTo, tick))
                        {
                            const auto step = routeToZone(PChar, followTo, tick, "pfollow", &bot, &packets, followAt);
                            if (step == RouteMove::Failed)
                            {
                                countClosedWalk(bot, &packets, PChar, followTo, tick);
                            }
                        }
                    }
                    else
                    {
                        clearCampPath();
                    }
                    return;
                }
                if (remoteCamp)
                {
                    walkRemote();
                }
                else
                {
                    const auto step = routeToZone(PChar, bot.returnCamp->zone, tick, "camp", &bot, &packets, bot.returnCamp->pos);
                    if (campShipGiveUp())
                    {
                        return;
                    }
                    if (step == RouteMove::Failed)
                    {
                        // endHeadOut copies the leader's outing onto a member and would replace this delay.
                        if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
                        {
                            keepStoodClaim(PChar);
                        }
                        const auto campZone = bot.returnCamp->zone;
                        const bool overCap  = routeHopHeld(PChar->id, PChar->getZone(), campZone, tick);
                        endHeadOut(bot, PChar);
                        bot.nextHeadOut = tick + moveEvery();
                        bot.returnCamp.reset();
                        endReturnWindow(bot, PChar);
                        endRoute(PChar->id);
                        noteCampWalkFail(bot, PChar, campZone, overCap, overCap ? "over the hop cap" : "route failed", tick); // S415 R28 Part B
                    }
                }
                return;
            }
        }
        else
        {
            if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
            {
                if (remoteCamp)
                {
                    walkRemote();
                }
                else if (!shipDenied(PChar->getZone(), bot.returnCamp->zone, PChar).empty())
                {
                    const auto step = routeToZone(PChar, bot.returnCamp->zone, tick, "camp", &bot, &packets, bot.returnCamp->pos);
                    if (campShipGiveUp())
                    {
                        return;
                    }
                    if (step == RouteMove::Failed)
                    {
                        keepStoodClaim(PChar);
                        const auto campZone = bot.returnCamp->zone;
                        const bool overCap  = routeHopHeld(PChar->id, PChar->getZone(), campZone, tick);
                        endHeadOut(bot, PChar);
                        bot.nextHeadOut = tick + moveEvery();
                        bot.returnCamp.reset();
                        endReturnWindow(bot, PChar);
                        endRoute(PChar->id);
                        noteCampWalkFail(bot, PChar, campZone, overCap, overCap ? "over the hop cap" : "route failed", tick); // S415 R28 Part B
                    }
                }
                else
                {
                    travel(PChar, bot.returnCamp->zone, bot.returnCamp->pos, "camp");
                }
            }
            else if (auto* PLead = leaderOf(PChar);
                     PLead != nullptr && PLead->loc.zone != nullptr && !PLead->isDead() &&
                     (PLead->getZone() == bot.returnCamp->zone || PLead->getZone() == PChar->getZone()))
            {
                follow(PChar, PLead, tick, &packets);
            }
            else if (remoteCamp)
            {
                walkRemote();
            }
            else
            {
                clearCampPath();
            }
            return;
        }
    }

    // In the camp's zone, but not at the spot yet. A wipe return stops at the zone line, above.
    // A subjob focus is the quest mob. Walking to camp here is what dropped that fight.
    // The fight skip is the walked trip. With the switch off this spot is still walked.
    const float campNear = bot.headingOut && bot.returnCamp ? refreshCampStand(bot, PChar) : kHeadOutNear;
    if (ownMove && !haremCamp && !subjobFocus && bot.headingOut && bot.returnUntil != timer::time_point{} && bot.returnCamp &&
        PChar->getZone() == bot.returnCamp->zone && distance(PChar->loc.p, bot.returnCamp->pos) > campNear &&
        !(movePartyOn() && walkYield))
    {
        if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
        {
            walkTo(PChar, bot.returnCamp->pos, campNear, tick, "camp");
        }
        else if (auto* PLead = leaderOf(PChar);
                 PLead != nullptr && PLead->loc.zone != nullptr && !PLead->isDead() &&
                 (PLead->getZone() == bot.returnCamp->zone || PLead->getZone() == PChar->getZone()))
        {
            follow(PChar, PLead, tick, &packets);
        }
        else if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
        {
            PChar->PAI->PathFind->Clear();
        }
        return;
    }

    // Moved: across the ground, from where it last stood. Height and small jitter in a client's position don't count.
    if (PGuide != nullptr)
    {
        const float dx = PGuide->loc.p.x - bot.leaderLast.x;
        const float dz = PGuide->loc.p.z - bot.leaderLast.z;
        if (dx * dx + dz * dz >= 0.3f * 0.3f)
        {
            bot.leaderMovedAt = tick;
            bot.leaderLast    = PGuide->loc.p;
        }
    }

    // Mid-cast (or ability, weapon skill, item): a player stands still and waits, or the cast is interrupted.
    if (!PChar->PAI->CanChangeState())
    {
        PChar->PAI->PathFind->Clear();
        return;
    }

    if (bot.emoteTo != 0 && tick >= bot.emoteAt)
    {
        const bool polite = bot.emotePolite;
        const float limit = polite ? 10.0f : 30.0f;
        if (auto* PTo = zoneutils::GetChar(bot.emoteTo); PTo != nullptr && PTo->getZone() == PChar->getZone() && distance(PTo->loc.p, PChar->loc.p) < limit)
        {
            // Once per player per 5 minutes. A reply that never went out does not start the clock.
            if (!polite || throttle(bot, 0xE3000u, PTo->id, std::chrono::minutes(5), tick))
            {
                PChar->PAI->PathFind->LookAt(PTo->loc.p);
                emote(bot, packets, static_cast<xi::Emote>(bot.emoteBack), PTo);
                if (polite && !isPoolChar(PTo->id))
                {
                    ShowInfoFmt("bots: {} returns emote with {}", bot.name, PTo->getName());
                    noteInteraction("emote");
                }
            }
        }
        bot.emoteTo     = 0;
        bot.emotePolite = false;
    }

    // Something attacking a bot left outside a battlefield still gets fought.
    if (!bot.citizen && followIn(bot, packets, PChar, PLeader, tick) && PTarget == nullptr)
    {
        return;
    }

    if (!bot.citizen && followOrder(bot, packets, tick))
    {
        PChar->PAI->PathFind->Clear();
        return;
    }

    // A real player's party sets playerFollowParty, which clears ownMove, and think then only follows.
    // The bot they named as puller still runs the pull loop. Everyone else keeps following.
    const bool orderedPull = PChar->PAI != nullptr && !PChar->isDead() && PChar->PParty != nullptr && pullerOf(PChar) == PChar->id;
    // company.player is an alliance with a real player. That used to skip the pull loop along with ownMove.
    // The named puller still pulls. A bot with no pull order keeps the old gate.
    if ((ownMove || orderedPull) && !subjobFocus && !bot.citizen && !(company.player && !orderedPull) && !keyGather && !haremHunt && !walkHome &&
        pull(bot, packets, PChar, PLeader, tick))
    {
        return;
    }

    // Filling the party: no hunting. Something that is actually on the party is still fought.
    // A subjob focus is not that fill. Clearing it let the hunt pick a different mob.
    if (bot.helpMob == 0 && holdGather && PTarget != nullptr && !(subjobFocus && PTarget->id == bot.focusTarget) &&
        (PTarget->GetBattleTarget() == nullptr || !inParty(PChar, PTarget->GetBattleTarget())))
    {
        bot.focusTarget = 0;
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
        }
        PTarget = nullptr;
    }

    // AV or Jailer of Love aggro: do not swing. Disengage and walk back to the follow target.
    if (virtueBack)
    {
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
        }
        if (!bot.stay && PGuide != nullptr)
        {
            follow(PChar, PGuide, tick, &packets);
        }
        return;
    }

    // Leave the killing blow on a time-extension or mega-boss mob to a real player.
    if (yieldTime)
    {
        if (bot.dynamisLeft != PTarget->id)
        {
            bot.dynamisLeft = PTarget->id;
            const auto& who = !company.eventWith.empty() ? company.eventWith : company.name;
            ShowInfoFmt("bots: {} leaves {} for {} (time extension)", bot.name, prettyName(PTarget->getName()), who);
            ++gDynaLeaves;
        }
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
        }
        if (!bot.stay && PGuide != nullptr)
        {
            follow(PChar, PGuide, tick, &packets);
        }
        return;
    }

    // The mob it was already fighting when it joined, dropped once so follow can start.
    // A later mob on the bot or the party, or an assist target, stays. A nearly dead mob is finished.
    if (bot.playerFollowDrop != 0)
    {
        if (PTarget != nullptr && PTarget->id == bot.playerFollowDrop)
        {
            const auto lead      = playerLeadOf(PChar);
            const bool leaders   = lead && lead->who != nullptr && lead->who->PAI != nullptr && lead->who->PAI->IsEngaged() && lead->who->GetBattleTarget() != nullptr &&
                                 lead->who->GetBattleTarget()->id == PTarget->id;
            const bool finishing = PTarget->GetHPP() < 25 && PChar->PAI != nullptr && PChar->PAI->IsEngaged() && PChar->GetBattleTarget() != nullptr &&
                                   PChar->GetBattleTarget()->id == PTarget->id;
            if (!leaders && !finishing)
            {
                if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
                {
                    disengage(bot, packets);
                }
                if (bot.focusTarget == PTarget->id)
                {
                    bot.focusTarget = 0;
                }
                PTarget = nullptr;
            }
        }
        bot.playerFollowDrop = 0;
    }

    // A spell-less mage hunts down to kRestHPP (huntFieldReady). Under it, a hunt focus already set would still
    // walk them into the next mob: drop it, and wantsRest decides (a healer beside them may cure instead).
    // A mob already on this bot stays, so does a party fight, and so does a player's Attack order.
    // The ordered mark lasts only while that order's mob is still the focus: a kill, a stop or a new focus ends
    // it, so a respawn with the same id is a plain hunt again.
    if (bot.orderedFocus != 0 && bot.orderedFocus != bot.focusTarget)
    {
        bot.orderedFocus = 0;
    }
    const bool orderedAttack = bot.orderedFocus != 0;
    // HP and MP only, and only in a field or a dungeon. huntFieldReady is also false in a battlefield,
    // and that used to drop the focus every tick. A party spell-less melee still drops under kRestHPP,
    // outside a party fight, the way it did before the solo bar.
    const auto zoneType = PChar->loc.zone != nullptr ? static_cast<uint16>(PChar->loc.zone->GetTypeMask()) : static_cast<uint16>(0);
    const bool field = (zoneType & (static_cast<uint16>(xi::ZoneType::Outdoors) | static_cast<uint16>(xi::ZoneType::Dungeon))) != 0;
    // A call for help or a hunt-help fight is the caller's mob, not this bot's hunt: never dropped here.
    const bool helping     = bot.helpMob != 0 || huntHelpActive(bot.charId);
    const bool dropForRest = (PChar->PParty == nullptr && field && !helping && !huntBarReady(PChar)) ||
                             (PChar->PParty != nullptr && spelllessMelee(PChar) && PChar->GetHPP() < kRestHPP);
    if (PTarget != nullptr && dropForRest && !orderedAttack && PChar->PAI != nullptr && !PChar->PAI->IsEngaged() &&
        PTarget->GetBattleTarget() != PChar && bot.focusTarget == PTarget->id && !partyFight(PChar, PTarget))
    {
        bot.focusTarget = 0;
        PTarget         = nullptr;
    }

    // A solo hunt that has stood on a mob it cannot reach. The focus drops here, before the fight,
    // so the hunt later in this tick can take a different one.
    if (PTarget != nullptr && dropStuckPrey(bot, PChar, PTarget, tick))
    {
        // Leave the fight too: an engage left on the skipped mob would pull the next walk back to it.
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged() && PChar->GetBattleTarget() == PTarget)
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
        }
        bot.focusTarget = 0;
        PTarget         = nullptr;
    }
    // SAFE_SOLO_PICKS: an unpartied, unordered focus at Tough or above is refused here, before the
    // engage line, whichever path set it. A focus a party chose and the party breaking left in place
    // reached this fight with no cap at all.
    if (PTarget != nullptr && dropToughPick(bot, PChar, PTarget, helping, tick))
    {
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged() && PChar->GetBattleTarget() == PTarget)
        {
            sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
        }
        bot.focusTarget = 0;
        PTarget         = nullptr;
    }
    // A rest, a yield, or a dropped focus is not time spent failing to path. The clock starts over
    // the next time this mob is the hunt.
    if (PTarget == nullptr)
    {
        forgetPreyApproach(PChar->id);
    }

    if (PTarget != nullptr)
    {
        if (bot.gather)
        {
            stopGather(bot, packets, tick, "attacked");
        }
        if (bot.fishing)
        {
            stopFishing(bot, packets, tick, "attacked");
            if (bot.activity == Activity::Fish)
            {
                stopActivity(bot, tick, "attacked");
            }
        }
        bot.foughtAt = tick;
        noteSoloFight(bot, PChar, PTarget, tick);
        notePartyFight(bot, PChar, PTarget, tick);

        if (fleeOvermatch(bot, packets, PChar, PTarget, tick))
        {
            return;
        }

        if (restInFight(bot, packets, PChar, PTarget))
        {
            return;
        }

        // restInFight did not keep the sit. Stand before camp-hold: that branch casts, and Healing refuses the spell.
        // A sit it already ended has cleared restNoted, so this line is only the one it left kneeling.
        if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            noteStand(bot, PChar, "fight");
            setResting(bot, packets, false);
        }

        // Camped: a monster still on its way in is waited for, not met. The tank opens on it from here.
        if (const auto camp = campSpot(PChar); bot.helpMob == 0 && camp && distance(PTarget->loc.p, *camp) > kCampHold && PTarget->GetBattleTarget() != nullptr &&
                                               PTarget->GetBattleTarget()->GetHPP() >= kHelpBelowHPP)
        {
            if (PChar->PAI->IsEngaged())
            {
                sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
            }

            // On the one it's after: back off across camp, still inside it. A melee monster follows all the way in;
            // an archer or caster stops at its range from here, which puts it inside camp too.
            if (PTarget->GetBattleTarget() == PChar)
            {
                const float dx  = camp->x - PTarget->loc.p.x;
                const float dz  = camp->z - PTarget->loc.p.z;
                const float len = std::max(0.01f, std::sqrt(dx * dx + dz * dz));

                position_t away = *camp;
                away.x += dx / len * (kCampHold - 1.0f);
                away.z += dz / len * (kCampHold - 1.0f);
                if (distance(PChar->loc.p, away) > 1.5f)
                {
                    moveToward(PChar, away, 1.0f, tick);
                    return;
                }
                PChar->PAI->PathFind->Clear();
                PChar->PAI->PathFind->LookAt(PTarget->loc.p);
                act(bot, packets, PTarget, false, tick);
                return;
            }

            if (distance(PChar->loc.p, *camp) > kCampSpread)
            {
                stepNearCamp(PChar, *camp, tick);
                return;
            }
            PChar->PAI->PathFind->Clear();
            PChar->PAI->PathFind->LookAt(PTarget->loc.p);
            act(bot, packets, PTarget, false, tick);
            return;
        }

        // Casters and archers hit by a link run to the tank too; melee keep swinging while the tank grabs it.
        // A spell-less mage is the melee case: running off and turning auto-attack off is how they died.
        if (pulledHate(PChar, PTarget) || (((isCaster(PChar->GetMJob()) && !knowsNoSpells(PChar)) || isRanged(PChar)) && chasedOffTank(PChar)))
        {
            // Hate came off the tank: stop adding to it and bring the monster back to them.
            if (PChar->PAI->IsEngaged())
            {
                sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
            }
            if (auto* PTank = mainTank(PChar); distance(PChar->loc.p, PTank->loc.p) > kToTankDistance)
            {
                moveToward(PChar, PTank->loc.p, kToTankDistance / 2, tick);
            }
            else if (!PChar->PAI->PathFind->IsFollowingPath())
            {
                PChar->PAI->PathFind->LookAt(PTarget->loc.p);
            }
        }
        // A low mage stands in and swings. Caster range with auto-attack off never brought the mob under 95%,
        // so the nuke never fired and the BLM died on the first pull.
        else if (PChar->PParty == nullptr && lowLevelMage(PChar))
        {
            fight(bot, packets, PChar, PTarget, tick);
        }
        // No party: a geomancer or a white mage stands in with the club, the way a solo player does. In a party
        // each keeps caster range. Gilion (WHM 5) cast Dia and healed but never swung.
        else if ((isCaster(PChar->GetMJob()) && !knowsNoSpells(PChar) && !((PChar->GetMJob() == xi::Job::GEO || PChar->GetMJob() == xi::Job::WHM) && PChar->PParty == nullptr)) ||
                 isRanged(PChar))
        {
            if (PChar->PAI->IsEngaged())
            {
                sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
            }
            if (tick >= bot.songWalkUntil)
            {
                keepRange(PChar, PTarget, isRanged(PChar) ? kArcherDistance : kCasterDistance, tick);
            }
        }
        else if (bstClaimTick(bot, packets, PChar, PTarget, tick))
        {
            return;
        }
        else
        {
            fight(bot, packets, PChar, PTarget, tick);
        }

        act(bot, packets, PTarget, false, tick);
        return;
    }

    noteSoloFight(bot, PChar, nullptr, tick);
    notePartyFight(bot, PChar, nullptr, tick);

    if (PChar->PAI->IsEngaged())
    {
        sendAction(bot, packets, GP_CLI_COMMAND_ACTION_ACTIONID::AttackOff, PChar);
    }

    // A real player standing on the bot in a city: step aside before the routine, the follow, or the errand.
    if (bot.playerFollowParty == 0 && pathGuard() && PTarget == nullptr && !PChar->PAI->IsEngaged())
    {
        if (const auto step = asideStep(PChar, tick))
        {
            moveToward(PChar, *step, 0.8f, tick);
            return;
        }
    }

    // Townsfolk: the city routine instead of hunt, wander, camp, and follow. A fight above still runs.
    // A real leader, or a call for help, still owns the rest of the tick.
    if (bot.citizen && bot.playerFollowParty == 0 && bot.helpMob == 0)
    {
        citizenAct(bot, packets, tick);
        return;
    }

    // Following a leader who is moving, or still catching up: no casting that would stop the bot.
    const bool travelling = PGuide != nullptr && !campSpot(PChar) && (tick - bot.leaderMovedAt < kSettleTime ||
                                                  distance(PChar->loc.p, PGuide->loc.p) > kFollowDistance + 3.0f || PGuide->getZone() != PChar->getZone());

    // Catching a real leader, or a real member a follow order named: no cast or rest that would
    // stand still while they are in another zone.
    auto*      POrdered       = realFollowSubject(bot, PChar);
    // No follow of either kind: the stall clock, the one-time miss flag, and the catch-up clock start fresh
    // for the next one (a stale clock would hop at once, or end a new order on its first tick).
    if (POrdered == nullptr && bot.playerFollowParty == 0)
    {
        bot.followStallAt  = {};
        bot.followFellBack = false;
        bot.followCaughtAt = {};
    }
    // A follow order is for getting somewhere: once the bot has caught up and the member has stood
    // still for 30 s, the order ends and the party goes back to camping and pulling as usual.
    if (POrdered != nullptr)
    {
        const bool caughtUp = POrdered->loc.zone != nullptr && POrdered->getZone() == PChar->getZone() &&
                              distance(PChar->loc.p, POrdered->loc.p) <= kFollowDistance + 3.0f && tick - bot.leaderMovedAt >= kSettleTime;
        if (!caughtUp)
        {
            bot.followCaughtAt = {};
        }
        else if (bot.followCaughtAt == timer::time_point{})
        {
            bot.followCaughtAt = tick;
        }
        else if (tick - bot.followCaughtAt >= std::chrono::seconds(30))
        {
            ShowInfoFmt("bots: {} caught up with {}; follow order done", bot.name, POrdered->getName());
            bot.followId       = 0;
            bot.followCaughtAt = {};
            POrdered           = nullptr;
        }
    }
    const bool catchingLeader = bot.playerFollowParty != 0 && (PGuide == nullptr || PGuide->loc.zone == nullptr || PGuide->getZone() != PChar->getZone() ||
                                                               distance(PChar->loc.p, PGuide->loc.p) > kFollowDistance + 3.0f);
    // Same zone: the bot still heals, buffs and rests while it trails the member. Only another zone
    // (or far out of sight) holds those, so the walk across a zone line isn't stopped by a cast.
    const bool catchingOrder  = POrdered != nullptr && (POrdered->loc.zone == nullptr || POrdered->getZone() != PChar->getZone() ||
                                                        distance(PChar->loc.p, POrdered->loc.p) > 40.0f);
    const bool catching       = catchingLeader || catchingOrder;
    // A kneel refuses cures. act() used to return true on that refusal, so rest() never stood them.
    // While Healing, rest() decides; the cast waits until the stand has landed.
    const bool healing = PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing);
    // A core scroll for the party is the walk. Resting at camp used to drop it for the whole sit.
    if (bot.playerFollowParty != 0 && !playerHelpRole(bot) && !bot.shop)
    {
        startCorePartyTrip(bot, PChar, tick);
    }
    const bool coreWalk = bot.shop && bot.shop->partyErrand && !playerHelpRole(bot);
    // A wage trip ends here when the between-pulls walk will not run again. wageBetween is false
    // for a real player's party, for withPlayer, and for a help role, so the walk below never
    // reaches onShopTrip. The trip would sit, hold the purge, and block every party-mate.
    // A head-out and the walk back are a pause. The trip resumes. A town buy and the first spell stay.
    if (bot.shop && bot.shop->wage)
    {
        const bool inParty   = PChar->PParty != nullptr;
        const bool partyTown = bot.shop->partyTown && PChar->loc.zone != nullptr && PChar->getZone() == bot.shop->zone;
        const bool coreLeave = coreShopTrip(bot) && !leadsFieldParty(PChar);
        WageEndFacts end;
        end.wage        = true;
        end.partyErrand = bot.shop->partyErrand;
        end.partyTown   = partyTown;
        end.coreLeave   = coreLeave;
        end.inParty     = inParty;
        end.realPlayer  = inParty && partyHasRealPlayer(PChar->PParty);
        end.withPlayer  = bot.withPlayer;
        end.helpRole    = playerHelpRole(bot);
        end.headingOut  = bot.headingOut;
        end.returning   = bot.returnUntil != timer::time_point{};
        end.dead        = PChar->PAI != nullptr && PChar->isDead();
        if (const char* why = wageEndReason(end))
        {
            noteShopStop(bot, why);
        }
    }
    // Start before rest. A kneel between pulls used to return and the vendor walk never began.
    // A walker already on its trip and outside the camp zone pauses for its own fight, not for a
    // pull back at camp. A member still trailing in the previous zone is not on the trip: the camp
    // fight still pauses, so the trip does not start mid-pull.
    // The fight scan stays behind the same early checks as before, so a solo never pays for it.
    const bool wageParty = gilWageOn() && settingOr<bool>("bots.SHOPPING", false) && PChar->PParty != nullptr && !partyHasRealPlayer(PChar->PParty) && !bot.withPlayer &&
                           bot.playerFollowParty == 0 && !playerHelpRole(bot) && !bot.headingOut && bot.returnUntil == timer::time_point{};
    bool wagePaused = false;
    if (wageParty)
    {
        bool outsideCamp = false;
        if (PChar->loc.zone != nullptr)
        {
            if (const auto* lead = PChar->PParty->GetLeader(); lead != nullptr && lead != PChar && lead->loc.zone != nullptr)
            {
                outsideCamp = lead->getZone() != PChar->getZone();
            }
        }
        const bool onWageTrip = bot.shop && bot.shop->wage;
        WagePauseFacts pause;
        pause.outsideCamp = outsideCamp;
        pause.onWageTrip  = onWageTrip;
        pause.selfEngaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
        pause.partyBusy   = partyBusy(PChar);
        // isDead reads PAI. No AI pauses the walk, the same as a death.
        pause.dead    = PChar->PAI == nullptr || PChar->isDead();
        pause.inEvent = PChar->isInEvent();
        // Outside camp, partyBusy only matters when this bot is not already walking. Skip the
        // fight scan in that case when the camp is already busy: the pause does not need it.
        if ((outsideCamp && onWageTrip) || !pause.partyBusy)
        {
            pause.ownZoneFight = partyFighting(PChar);
        }
        wagePaused = wageWalkPaused(pause);
    }
    const bool wageBetween = wageParty && !wagePaused;
    if (wageBetween && !bot.shop)
    {
        shopWageIfNeeded(bot, PChar, tick);
    }
    // Between pulls in a bot party only. A solo still heals and rests on a wage walk.
    // A fight clears wageBetween, so the trip pauses and act() and rest() still run.
    const bool wageWalk = wageBetween && bot.shop && bot.shop->wage;
    if ((coreWalk || wageWalk) && healing)
    {
        setResting(bot, packets, false);
    }
    if (!catching && !coreWalk && !wageWalk && bstUpkeep(bot, packets, PChar, tick))
    {
        return;
    }
    const bool busy = !catching && !healing && !coreWalk && !wageWalk && (act(bot, packets, nullptr, travelling, tick) || (PGuide != nullptr && conceal(bot, packets, PGuide, tick)));
    if (busy || (!catching && !coreWalk && !wageWalk && rest(bot, packets, PChar, PLeader, tick)))
    {
        if (bot.gather && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            stopGather(bot, packets, tick, "resting");
        }
        return;
    }
    if (healing && !coreWalk && !wageWalk)
    {
        // A kneel with the stand packet still in flight used to return here, so the follow never started.
        // Stand only when the real leader is out of reach: another zone, or far off with no camp to rest at.
        // A leader a few yalms away (out pulling) leaves the kneel alone, so the bot still rests at camp.
        // A follow order skips camp, so its member counts as gone once in another zone or far off.
        const bool leaderGone = catchingOrder ? true
                                              : (PGuide == nullptr || PGuide->loc.zone == nullptr || PGuide->getZone() != PChar->getZone() ||
                                                 (!campSpot(PChar) && distance(PChar->loc.p, PGuide->loc.p) > 40.0f));
        if (!catching || !leaderGone)
        {
            return;
        }
        setResting(bot, packets, false);
    }

    // Between pulls: the trip was started above, before rest. This is the walk. One call per tick.
    // The leader stays in the camp zone so the party is not pulled along. A real player's party is not left.
    if (wageBetween && bot.shop && bot.shop->wage)
    {
        if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Healing))
        {
            setResting(bot, packets, false);
        }
        if (onShopTrip(bot, packets, PChar, tick))
        {
            return;
        }
    }

    if (huntHelpActive(bot.charId))
    {
        return;
    }

    if (bot.playerFollowParty != 0)
    {
        // Following a real player ends the city mood, including a sit and the away flag.
        townRelease(bot, &packets, PChar);
        // A mage missing its core spell keeps the walk, says so once, and comes back when the scroll is bought.
        if (!playerHelpRole(bot))
        {
            if (!bot.shop)
            {
                startCorePartyTrip(bot, PChar, tick);
            }
            if (bot.shop && bot.shop->partyErrand)
            {
                sayCorePartyErrand(bot, PChar, tick);
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
        }
        walkToRealLeader(bot, packets, PChar, tick);
        return;
    }
    if (POrdered != nullptr)
    {
        walkToOrderedMember(bot, packets, PChar, tick);
        return;
    }

    // Attendance is per member, decided as the night's parties form: a member sitting the night out
    // leaves a bot-only cohort party at the meet (or at the run, if they logged in late) and is not
    // invited back until it is over. A bot-only alliance outside the zone does not keep them. Inside the
    // event zone they stay with the alliance.
    if (eventScheduleOn() && !company.player && eventSitsOut(bot) && holdsCohortParty(bot, PChar) &&
        PChar->loc.zone != nullptr && !eventZone(PChar->getZone()) && !PChar->isInEvent() && !charZoning(PChar))
    {
        ShowInfoFmt("bots: {} sits tonight's {} out", bot.name, eventKindWord(botCohort(bot)) != nullptr ? eventKindWord(botCohort(bot)) : "event");
        leaveParty(bot, packets);
        return;
    }

    // The half hour before a slot: the leader walks home and holds there. Members follow. A real player's party stays put.
    if (eventScheduleOn() && !company.player && eventGathering(botCohort(bot)) && !eventSitsOut(bot) && !bot.hourglass && !bot.mission && !bot.bag)
    {
        const auto cohort = botCohort(bot);
        const bool leads  = PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar;
        if (leads && PChar->status == xi::Status::Normal && PChar->PAI != nullptr && !PChar->isDead() && !PChar->PAI->IsEngaged() && !PChar->isInEvent() && !charZoning(PChar) &&
            PChar->loc.zone != nullptr && !eventZone(PChar->getZone()))
        {
            if (!cohortGathered(cohort, PChar->getZone()))
            {
                if (const auto place = cohortLoginPlace(cohort))
                {
                    travel(PChar, place->zone, place->pos, "home");
                    return;
                }
            }
            else if (PChar->PParty != nullptr)
            {
                // At the meet: no head-out to a camp until the slot starts.
                return;
            }
        }
    }

    // Harem NM hunt does not run with a real player in the party. A party this bot is leading
    // (formed, camped, or walking out) keeps that plan and falls through to the camp. With no
    // plan, the party follows the player. An alliance already follows its main leader further down.
    // A help call still owns the tick. A short drop off the member list is a zone: stand, and
    // drop the hunt path so it does not keep walking. A player who is here but dead or in a
    // cutscene is stayed with. The band camp is only when that player is not in this zone.
    // The plan belongs to the party. A member used to take the follow-the-player branch and leave the walk.
    const auto* PLeadEnt   = PChar->PParty != nullptr ? PChar->PParty->GetLeader() : nullptr;
    const bool  botLedPlan = PLeadEnt != nullptr && isPoolChar(PLeadEnt->id) &&
                            (hasPull(PChar) || bot.headingOut || bot.returnUntil != timer::time_point{} || recruitFor(PChar) != nullptr);
    if (bot.haremBot && bot.withPlayer && !company.player && bot.helpMob == 0 && PChar->PParty != nullptr && !botLedPlan)
    {
        const bool leader = PChar->PParty->GetLeader() == PChar;
        const auto standHere = [&]()
        {
            if (PChar->PAI != nullptr && PChar->PAI->PathFind != nullptr)
            {
                PChar->PAI->PathFind->Clear();
            }
        };
        // Told to stay: stand. The generic leader branch below would otherwise roam or start a trip.
        if (bot.stay)
        {
            standHere();
            return;
        }
        if (const auto camp = campSpot(PChar))
        {
            if (leader && distance(PChar->loc.p, *camp) > kCampSpread)
            {
                stepNearCamp(PChar, *camp, tick);
            }
            else if (leader)
            {
                standHere();
            }
            if (leader)
            {
                return;
            }
        }
        else if (auto* PPlayer = realMemberLoaded(PChar); PPlayer != nullptr)
        {
            if (leader && !bot.playTold)
            {
                bot.playTold = true;
                ShowInfoFmt("bots: {} follows {} (no hunt, no camp)", bot.name, PPlayer->getName());
            }
            follow(PChar, PPlayer, tick, &packets);
            return;
        }
        else if (leader && realMemberInZone(PChar) != nullptr)
        {
            if (!bot.playTold)
            {
                bot.playTold = true;
                ShowInfoFmt("bots: {} stays with the player (no hunt, no camp)", bot.name);
            }
            standHere();
            return;
        }
        else if (leader && bot.playerGoneAt != timer::time_point{} && tick - bot.playerGoneAt < kPlayerGoneGrace)
        {
            standHere();
            return;
        }
        else if (leader)
        {
            // The player is in the party but not loaded here (zoning, another map, a cutscene elsewhere).
            // Wait for them. Walking the party to town would be wrong the moment they zone back in.
            standHere();
            return;
        }
    }

    if (!company.player && !keyGather && holdGather && !(bot.haremBot && bot.withPlayer) && gathering != nullptr && PChar->getZone() == gathering->zone)
    {
        // The leader holds the spot they started at. Everyone else follows them there. Resting already returned above.
        if (PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar)
        {
            if (distance(PChar->loc.p, gathering->spot) > 8.0f)
            {
                walkTo(PChar, gathering->spot, 4.0f, tick, "camp");
            }
        }
        else if (!bot.stay && PGuide != nullptr)
        {
            follow(PChar, PGuide, tick, &packets);
        }
    }
    else if (PGuide != nullptr)
    {
        // A cohort party idling in its home city takes a town mood instead of stacking on the leader.
        // townFree also needs the bot leader in a mood in this zone. A leader heading out, on a route, or gone
        // drops the member's mood, and a real player's party or an event meet fail too. Those follow as before.
        if (townAct(bot, packets, PChar, tick))
        {
            return;
        }
        // The party leader in a real player's alliance follows that alliance leader, not the old camp.
        const bool allianceLead = (company.player || keyGather) && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar;
        if (!allianceLead)
        {
            if (const auto camp = campSpot(PChar))
            {
                if (distance(PChar->loc.p, *camp) > kCampSpread)
                {
                    stepNearCamp(PChar, *camp, tick);
                }
            }
            else if (!bot.stay)
            {
                followOrDynamis(bot, packets, PChar, PGuide, tick);
            }
        }
        else if (!bot.stay)
        {
            followOrDynamis(bot, packets, PChar, PGuide, tick);
        }
    }
    else if (keyGather && !company.player && dynamisOn() && hasPrismaticHourglass(bot) && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
             PChar->PParty->m_PAlliance != nullptr && PChar->PParty->m_PAlliance->getMainParty() == PChar->PParty &&
             (PChar->loc.zone == nullptr || !dynamisZone(PChar->getZone())) &&
             (!eventScheduleOn() || eventRunning(botCohort(bot), "dynamis")))
    {
        // No real player inside yet. The hourglass holder opens the markings; the others follow once that leader is in.
        approachDynamis(bot, packets, PChar, PChar, tick);
    }
    else if (keyGather && !company.player && eventScheduleOn() && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
             PChar->PParty->m_PAlliance != nullptr && PChar->PParty->m_PAlliance->getMainParty() == PChar->PParty)
    {
        keyEventEntrance(bot, PChar);
    }
    else if (!company.player && !keyGather && !haremHunt && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar &&
             (campSpot(PChar) || partyReady(PChar) || (partyHasRealPlayer(PChar->PParty) && poolReady(PChar))) && autoCamp(PChar, false))
    {
        // This bot leads. false keeps the camp: withPlayer used to mean "a player placed us" and autoCamp
        // then refused to name a puller. A player-led party never reaches here. poolReady lets the bots
        // name a puller while the real player is still walking to the spot.
        // A bot-led party at its camp: the leader stays there and the puller brings the fights in.
        if (const auto camp = campSpot(PChar); camp && distance(PChar->loc.p, *camp) > kCampSpread)
        {
            stepNearCamp(PChar, *camp, tick);
        }
    }
    else if (!company.player && !keyGather && (PChar->PParty == nullptr || (PChar->PParty->GetLeader() == PChar && partyReady(PChar))))
    {
        // Idle cohort members walk to their home city and wait there for a party. travel() is the same zone change any other bot uses.
        // skipHome: under SOLO_BELOW they were sent to a starting area, and walking home from there loops.
        if (PChar->PParty == nullptr && botCohort(bot) != 0 && !skipHome && !bot.citizen && (!cohortErrand(bot) || cohortMeetFirst(bot, PChar)) && !bot.withPlayer &&
            !bot.headingOut && bot.returnUntil == timer::time_point{} && !bot.egFarm && !bot.egSit && recruitByLeader(bot.charId) == nullptr &&
            PChar->status == xi::Status::Normal && !PChar->isDead() && !PChar->isInEvent() && !charZoning(PChar) &&
            (PChar->PAI == nullptr || !PChar->PAI->IsEngaged()))
        {
            tickprof::Span cohortLate(tickprof::Part::Cohort);
            // In the home city this used to stop the activity before the gathered check.
            // Leaving it set lets the bot walk the activity out and the home walk bring it back.
            if (bot.activity != Activity::None)
            {
                stopActivity(bot, tick, "home city");
            }
            // returnUntil is already unset above, so a camp copy is not a return in progress.
            // A party meet, a party row in the zone-in window, an invite, or a hunt is not free.
            // Returning keeps the tick out of the solo camp below. Traveling home is the loop.
            const bool inHome = cohortGathered(botCohort(bot), PChar->getZone());
            const bool held   = bot.partyMeet.has_value() || (!inHome && cohortHomeHeld(bot, PChar));
            if (!held && !inHome)
            {
                if (const auto place = cohortLoginPlace(botCohort(bot)))
                {
                    travel(PChar, place->zone, place->pos, "home");
                }
            }
            else if (inHome && !held)
            {
                // Idle in the home city: the same walk, sit, or bazaar as any other idle bot.
                townAct(bot, packets, PChar, tick);
            }
            return;
        }

        // A farm bot waits on its invites, or on the camp walk. It does not hunt or start a solo trip.
        if (bot.egFarm)
        {
            return;
        }

        // A body nearby, or one whose owner shouted for a raise: go over and raise it before anything else.
        if (auto* PCalled = raiseCallFor(bot); PCalled != nullptr && distance(PChar->loc.p, PCalled->loc.p) > kRaiseRange)
        {
            if (bot.activity != Activity::None)
            {
                stopActivity(bot, tick, "raise call");
            }
            moveToward(PChar, PCalled->loc.p, kRaiseRange - 3.0f, tick);
            return;
        }
        if (auto* PDead = deadToRaise(PChar); PDead != nullptr && distance(PChar->loc.p, PDead->loc.p) > kRaiseRange)
        {
            moveToward(PChar, PDead->loc.p, kRaiseRange - 3.0f, tick);
            return;
        }

        // A purse under the old reserve buys one early piece before a hunt. The switch off does not reach this.
        // SOLO_FOCUS still buys the weapon, and one core scroll at a time. Armour stays skipped.
        // Read the scroll already in the bag before the next core trip starts. A trip already walking is left alone.
        // A party reads from the idle-town block above. This leader branch must not stop a party that is ready to pull.
        if (PChar->PParty == nullptr && !bot.shop && !bot.citizen && readScroll(bot, packets, PChar, tick))
        {
            return;
        }
        const bool underFocus      = soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel()));
        const bool purseWeaponOnly = underFocus && mainWeaponReady(PChar) && !coreSpellMissing(bot, PChar, tick);
        if (smallPurseOn() && PChar->PParty == nullptr && !bot.citizen && !purseWeaponOnly && shopSmallPurse(bot, PChar, tick))
        {
            if (bot.shop && onShopTrip(bot, packets, PChar, tick))
            {
                return;
            }
        }

        // A free bot with nothing its job can swing buys a weapon before a solo, a farm, or a hunt. MNK and PUP are already ready.
        if (playerItemsOn() && PChar->PParty == nullptr && !bot.citizen &&
            (bot.activity == Activity::Solo || bot.activity == Activity::Farm) && !mainWeaponReady(PChar))
        {
            stopActivity(bot, tick, "no weapon");
        }
        if (playerItemsOn() && PChar->PParty == nullptr && !bot.citizen && (!mainWeaponReady(PChar) || bot.armGear))
        {
            if (holdForWeapon(bot, PChar, tick))
            {
                if (bot.shop && onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
                if (!mainWeaponReady(PChar) || bot.shop || bot.toStarter || bot.armGear)
                {
                    return;
                }
            }
        }

        tickprof::Span activity(tickprof::Part::Activity);
        // A free bot buys supplies or sells loot before it picks another activity. A party never reaches this.
        if (PChar->PParty == nullptr && !bot.citizen)
        {
            // A scroll already in the bag is read before another trip. The bot stands only while that item state runs.
            if (readScroll(bot, packets, PChar, tick))
            {
                return;
            }
            // Idle, and at most once per five minutes: one vendor, synth, gather, or hunt. Real players still come first
            // inside those trips. A miss here does not stop the hunt below. NATURAL_MAGIC adds a scroll to that list.
            if ((playerItemsOn() || naturalMagicOn()) && considerWants(bot, packets, PChar, tick))
            {
                if (bot.shop)
                {
                    if (onShopTrip(bot, packets, PChar, tick))
                    {
                        return;
                    }
                }
                else if (bot.activity != Activity::None && activityOwns(bot, PChar))
                {
                    runActivity(bot, packets, PChar, botIds, tick);
                    return;
                }
                else if (bot.fishing && onFishingTrip(bot, packets, PChar, botIds, tick))
                {
                    return;
                }
                else if (bot.crafting && onCraftingTrip(bot, packets, PChar, botIds, tick))
                {
                    return;
                }
                else if (bot.gather && onGatherTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
            if (bot.shop)
            {
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
            else if (!bot.fishing && !bot.crafting && !bot.gather && bot.activity != Activity::Bazaar && bot.activity != Activity::Auction &&
                     !(soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel()))) &&
                     bazaarPreferSell(bot, PChar, tick))
            {
                // A town-life sit shares bot.bazaar. Close it first; while it is still closing, the trip waits a tick.
                if (townBazaarYield(bot, packets, PChar))
                {
                    if (bot.activity != Activity::None)
                    {
                        stopActivity(bot, tick, "bazaar");
                    }
                    if (startBazaar(bot, PChar, tick))
                    {
                        onBazaarSit(bot, packets, PChar, tick);
                        return;
                    }
                }
            }
            else if (!bot.fishing && !bot.crafting && !bot.gather && bot.activity != Activity::Auction && shopSellIfNeeded(bot, PChar, tick))
            {
                if (onShopTrip(bot, packets, PChar, tick))
                {
                    return;
                }
            }
            // A scroll bought on this tick is read before a hunt starts walking.
            if (readScroll(bot, packets, PChar, tick))
            {
                return;
            }
        }

        // The starter walk already ran this tick. A solo, a hunt, or a wander would replace its path,
        // and the focus left behind would own every later tick. A mob already on this bot was fought above.
        if (walkHome && (PTarget == nullptr || PTarget->GetBattleTarget() != PChar))
        {
            if (bot.activity != Activity::None)
            {
                stopActivity(bot, tick, "starter walk");
            }
            bot.focusTarget = 0;
            bot.preySpot.reset();
            return;
        }

        // ACTIVITIES off still hunts the blue spell. A party is not pulled along.
        if (pursueBlue(bot, packets, PChar, tick))
        {
            return;
        }

        // ACTIVITIES: a free bot keeps one activity. The hunt, in-view gather, and seek below are today's path.
        // The goal's job is put on before the roll, and only when GOALS is steering. The roll itself is unchanged.
        if (activityOwns(bot, PChar))
        {
            pursueGoalJob(bot);
            runActivity(bot, packets, PChar, botIds, tick);
            return;
        }

        // GATHERING false: the flag is read and both branches are skipped, and hunt, seek, and wander are unchanged.
        const bool gatheringOn = settingOr<bool>("bots.GATHERING", false);
        // A player's "stay" on a bot that is not piloted must not freeze the solo hunt. That bot
        // still fishes, seeks, and wanders once it is alone. Only a pilot's stay holds it here.
        const bool holdStay = pilotHoldsStay(bot);
        if (bot.fishing && onFishingTrip(bot, packets, PChar, botIds, tick))
        {
            return;
        }
        if (bot.crafting && onCraftingTrip(bot, packets, PChar, botIds, tick))
        {
            return;
        }
        if (gatheringOn && bot.gather && onGatherTrip(bot, packets, PChar, tick))
        {
            return;
        }

        if (subjobFocus)
        {
            return;
        }
        // S415 R27 (PARTY_LOCAL_FIRST): a partied leader outside its party's camp zone (its recruit walk held, or
        // failed) used to hunt here with its party following, far from the camp. No solo fight, prey seek or wander
        // there; a mob on the bot or the party is still fought above.
        if (huntHeldAwayFromCamp(bot, PChar, company.player, tick))
        {
            return;
        }
        if (settingOr<bool>("bots.HUNT", false))
        {
            const bool looked = tick >= bot.nextHunt;
            if (auto* PPrey = huntTarget(bot, PChar, tick))
            {
                bot.focusTarget  = PPrey->id;
                bot.preyDrySince = {};
                return;
            }
            // Nothing to hunt (this is where seekPrey runs). One roll per hunt look, and only if a point is close.
            // Fishing and crafting are the same look, and only for a bot with no party. A party leader stays at camp.
            if (looked && PChar->PParty == nullptr && !bot.fishing && !bot.crafting && !holdStay &&
                !(soloFocusOn() && underSoloBand(static_cast<uint32>(PChar->GetMLevel()))))
            {
                if (gatheringOn && !bot.gather && startGather(bot, PChar, tick) && onGatherTrip(bot, packets, PChar, tick))
                {
                    return;
                }
                // One owner. The picker starts these while ACTIVITIES is on; this roll is Z2's, and only while it is off.
                if (!activitiesOn())
                {
                    if (!bot.gather && startFishing(bot, PChar, tick) && onFishingTrip(bot, packets, PChar, botIds, tick))
                    {
                        return;
                    }
                    if (bot.shop)
                    {
                        return;
                    }
                    if (!bot.gather && !bot.fishing && startCrafting(bot, PChar, tick) && onCraftingTrip(bot, packets, PChar, botIds, tick))
                    {
                        return;
                    }
                    if (bot.shop)
                    {
                        return;
                    }
                }
            }
            // Nothing within 30 yalms: after a minute, walk to another camp. A player's party never gets here.
            // A piloted bot's stay is "fight, but do not walk off". Any other bot is unchanged.
            if (!holdStay && seekPrey(bot, packets, PChar, tick))
            {
                return;
            }
        }
        if (!holdStay)
        {
            wander(bot, packets, PChar, tick);
        }
    }
    else if (!company.player && !keyGather && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        // A cohort leader whose members are out on town moods (so partyReady is false) keeps its own mood instead
        // of a frozen stand. Members only take a mood while this one is live. Outside a cohort city this does nothing.
        townAct(bot, packets, PChar, tick);
    }
}

void pauseForHunt(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    TripStops hunt;
    hunt.shop     = true;
    hunt.auction  = true;
    hunt.activity = true;
    hunt.orders   = true;
    stopTrips(bot, packets, PChar, tick, "hunt help", hunt);
}

// The row runSolo hunts. 0xFFFF is the starter roam, which walks to a spot and does not pull.
auto campIndexFor(const xi::ZoneId zone, const int level) -> uint16
{
    // Only a visible row that covers the level. Another band's row (or a hidden 76+ row) would pull mobs
    // far above or below the bot; the starter roam is the safe answer.
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        const auto& row = camps::kCamps[index];
        if (static_cast<xi::ZoneId>(row.zone) != zone || !campRowSeen(row))
        {
            continue;
        }
        if (level >= static_cast<int>(row.lo) && level <= static_cast<int>(row.hi))
        {
            return index;
        }
    }
    return 0xFFFF;
}

// The pilot's camp and travel. The walk is the head-out the party already uses.
// A solo hunt, with ACTIVITIES on, is the camp activity runSolo already pulls.
// Travel does not start that activity. A real player's party is refused by the caller.
void pilotAim(Bot& bot, CCharEntity* PChar, const Place& place, const timer::time_point tick, const bool hunt)
{
    bot.stay     = false;
    bot.followId = 0;
    // A new camp or walk replaces the activity the previous lease left running.
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "pilot");
    }
    if (PChar->PParty != nullptr)
    {
        bot.returnCamp     = place;
        bot.returnUntil    = tick + kReturnCap;
        bot.headingOut     = true;
        clearPartyArrivalGrace(PChar);
        outings[PChar->id] = Outing{ place, bot.returnUntil, 0 };
        noteOutingZones();
        // PARTY_GATHER (S4142R): a pilot's party walk is a head-out to a camp. Off: not reached.
        if (partyGatherOn() && PChar->PParty->GetLeader() == PChar)
        {
            noteCampHeading(PChar->id, tick, gatherPartySize(PChar));
        }
        return;
    }
    if (PChar->getZone() == place.zone)
    {
        bot.returnCamp.reset();
        endReturnWindow(bot, PChar);
        bot.headingOut  = false;
        // ACTIVITIES off: think's own hunt pulls. A Solo activity would sit unused and block that.
        if (hunt && activitiesOn())
        {
            bot.activityCamp = campIndexFor(place.zone, static_cast<int>(PChar->GetMLevel()));
            bot.activitySpot = place;
            beginActivity(bot, PChar, Activity::Solo, "pilot", tick + kActivityFor);
        }
        return;
    }
    bot.returnCamp  = place;
    bot.returnUntil = tick + kReturnCap;
    bot.headingOut  = true;
    clearPartyArrivalGrace(PChar);
}

// In the camp zone the head-out flag would stop the solo activity from running.
void pilotDropHead(Bot& bot, CCharEntity* PChar)
{
    if (PChar != nullptr && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
    {
        keepStoodClaim(PChar);
    }
    if (PChar != nullptr && bot.headingOut)
    {
        endHeadOut(bot, PChar);
    }
    bot.returnCamp.reset();
    endReturnWindow(bot, PChar);
}

// A hunt or travel lease owns the walk and the solo activity until the lease ends.
// A re-aim would otherwise start a fresh 30 minute activity that outlives the lease.
void pilotStretch(Bot& bot, CCharEntity* PChar, const timer::time_point until)
{
    if (PChar == nullptr || until == timer::time_point{})
    {
        return;
    }
    if (bot.returnUntil != timer::time_point{})
    {
        bot.returnUntil = until;
        if (const auto it = outings.find(PChar->id); it != outings.end())
        {
            it->second.until = until;
        }
    }
    if (bot.activity != Activity::None)
    {
        bot.activityUntil = until;
    }
}

auto pilotMoveBlock(const Bot& bot, const CCharEntity* PChar) -> const char*
{
    if (PChar == nullptr || PChar->loc.zone == nullptr || charZoning(PChar))
    {
        return "can't move";
    }
    if (PChar->PAI == nullptr)
    {
        return "can't move";
    }
    if (PChar->isDead())
    {
        return "dead";
    }
    if (bot.citizen)
    {
        return "stays in town";
    }
    if (bot.withPlayer)
    {
        return "in a real player's party";
    }
    if (PChar->PParty != nullptr)
    {
        if (realInParty(PChar->PParty))
        {
            return "a real player is in the party";
        }
        if (PChar->PParty->GetLeader() != PChar)
        {
            return "not the party leader";
        }
        if (PChar->PParty->m_PAlliance != nullptr)
        {
            for (const auto* party : PChar->PParty->m_PAlliance->partyList)
            {
                if (realInParty(party))
                {
                    return "a real player is in the party";
                }
            }
        }
    }
    return nullptr;
}

auto pilotCamp(Bot& bot, CCharEntity* PChar, const timer::time_point tick, const uint8 asked) -> const char*
{
    if (const char* why = pilotMoveBlock(bot, PChar))
    {
        return why;
    }
    const int mine = PChar->PParty != nullptr ? averageLevel(PChar) : static_cast<int>(PChar->GetMLevel());
    if (asked != 0 && std::abs(static_cast<int>(asked) - mine) > partySpread())
    {
        return "level range";
    }
    const auto level = static_cast<uint8>(std::clamp(asked != 0 ? static_cast<int>(asked) : mine, 1, std::max(1, static_cast<int>(levelCap()))));
    const auto camp  = pickPartyCamp(PChar, level);
    if (!camp)
    {
        return "no camp";
    }
    if (zoneLoopAvoids(bot, 0, camp->zone, tick))
    {
        return "that camp is on hold";
    }
    pilotAim(bot, PChar, *camp, tick, true);
    return nullptr;
}

auto pilotTravel(Bot& bot, CCharEntity* PChar, const Place& place, const timer::time_point tick) -> const char*
{
    if (const char* why = pilotMoveBlock(bot, PChar))
    {
        return why;
    }
    if (zoneLoopAvoids(bot, 0, place.zone, tick))
    {
        return "that zone is on hold";
    }
    pilotAim(bot, PChar, place, tick, false);
    return nullptr;
}

auto pilotGather(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> const char*
{
    if (const char* why = pilotMoveBlock(bot, PChar))
    {
        return why;
    }
    if (PChar->PParty != nullptr)
    {
        return "in a party";
    }
    // ACTIVITIES runs gather as an activity. Off, the hunt-look trip is the one think already walks.
    if (activitiesOn())
    {
        if (!startGathering(bot, PChar, tick))
        {
            return "no gathering point";
        }
        return nullptr;
    }
    if (!settingOr<bool>("bots.GATHERING", false))
    {
        return "gathering is off";
    }
    if (!startGather(bot, PChar, tick, true))
    {
        return "no gathering point";
    }
    return nullptr;
}

void pilotArmFish(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!activitiesOn() || PChar == nullptr || !bot.fishing)
    {
        return;
    }
    bot.tripReason.clear();
    bot.activitySpot = Place{ bot.fishing->zone, bot.fishing->spot };
    beginActivity(bot, PChar, Activity::Fish, "fishing", tick + kActivityFor);
}

void pilotArmCraft(Bot& bot, CCharEntity* PChar, const timer::time_point tick)
{
    if (!activitiesOn() || PChar == nullptr || !bot.crafting)
    {
        return;
    }
    bot.tripReason.clear();
    bot.activitySpot = Place{ bot.crafting->zone, bot.crafting->placed ? bot.crafting->spot : bot.crafting->anchor };
    beginActivity(bot, PChar, Activity::Craft, "crafting", tick + kActivityFor);
}

void pilotRelease(Bot& bot, PacketSystem& packets, const timer::time_point tick)
{
    auto* PChar = bot.entity();
    TripStops pilot;
    pilot.activity        = true;
    pilot.gatherNeedsChar = true;
    stopTrips(bot, packets, PChar, tick, "pilot", pilot);
    if (PChar != nullptr && (bot.headingOut || bot.returnUntil != timer::time_point{}))
    {
        if (PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar)
        {
            keepStoodClaim(PChar);
        }
        endHeadOut(bot, PChar);
        bot.returnCamp.reset();
        endReturnWindow(bot, PChar);
    }
}

auto pilotInviteBlock(const Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> const char*
{
    if (PChar == nullptr || PChar->InvitePending.entity.UniqueNo == 0)
    {
        return "no invite";
    }
    if (charZoning(PChar))
    {
        return "zoning";
    }
    const auto fromId   = PChar->InvitePending.entity.UniqueNo;
    const bool alliance = PChar->InvitePending.kind == PartyKind::Alliance;
    if (keyBotsOn() && !endgameBot(bot) && alliance)
    {
        return "not a key bot";
    }
    if (anyCohortOn() && !alliance && PChar->PParty == nullptr && isPoolChar(fromId) && poolCohort(fromId) != botCohort(bot))
    {
        return "different cohort";
    }
    if (jpBotsOn() && bot.jpBot)
    {
        if (const auto* PFrom = zoneutils::GetChar(fromId); PFrom != nullptr && !isPoolChar(PFrom->id) && !jpOk(PFrom->id))
        {
            return "has not asked in Japanese";
        }
    }
    if (cohortErrand(bot) && isPoolChar(fromId) && (botCohort(bot) == 0 || poolCohort(fromId) != botCohort(bot)))
    {
        return "on an errand";
    }
    if (bstSoloer(PChar) && isPoolChar(fromId))
    {
        return "solo beastmaster";
    }
    if (alliance && isPoolChar(fromId) && !keyAllianceAccepts(bot, fromId))
    {
        return "alliance rules";
    }
    if (const auto* PFrom = zoneutils::GetChar(fromId); PFrom != nullptr && zoneLoopAvoids(bot, PFrom->id, xi::ZoneId{}, tick))
    {
        return "that invite is on hold";
    }
    // Accepting while a party row is still open inserts a second one. Same check think uses.
    if (!alliance && PChar->PParty == nullptr && partyRow(PChar->id) && !releaseStaleParty(PChar))
    {
        return "party row still open";
    }
    return nullptr;
}

// The steps think runs before acceptInvite: wait out a cast, close a bazaar, stop a trip,
// release trusts, and buy a weapon. False means this tick is waiting and the claim stays.
// A party accept while already in a party, or an alliance accept while already allied, does not send.
auto takeInvite(Bot& bot, PacketSystem& packets, const timer::time_point tick) -> bool
{
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->InvitePending.entity.UniqueNo == 0)
    {
        return true;
    }
    const bool alliance = PChar->InvitePending.kind == PartyKind::Alliance;
    if (!alliance && PChar->PParty != nullptr)
    {
        return true;
    }
    if (alliance && (PChar->PParty == nullptr || PChar->PParty->m_PAlliance != nullptr))
    {
        return true;
    }

    const bool casting = PChar->PAI != nullptr && !PChar->PAI->CanChangeState();
    if (casting && (activitiesOn() || interactionsOn()))
    {
        return false;
    }
    // S415 R13: the join guard first, so a held or declined invite has not stopped work or started a weapon buy.
    // Wait keeps the claim; Skip already declined (the invite is gone). S415 R14: Wait (false) only makes pilotTakeInvite
    // hold think's invite branches this tick; think goes on with help, fights, follow and idle as before.
    if (const auto guard = joinGuardStep(bot, packets); guard != JoinGuard::Accept)
    {
        return guard == JoinGuard::Skip;
    }
    if (inviteCloseTrips(bot, packets, PChar, tick, false))
    {
        return false;
    }
    inviteStopWork(bot, tick);
    if (alliance && !allianceTrustsClear(bot, packets, PChar, tick))
    {
        // Declined inside, or the trusts are still releasing. A gone invite is finished.
        return PChar->InvitePending.entity.UniqueNo == 0;
    }
    // No weapon: the same wait the chain uses. An alliance invite is already a party, so it is not held.
    switch (inviteWeapon(bot, packets, PChar, tick, alliance, false))
    {
        case InviteWeapon::Hold:
            return false;
        case InviteWeapon::Declined:
            return true;
        case InviteWeapon::Accept:
            acceptInvite(bot, packets);
            return true;
    }
    return true;
}

namespace
{

struct PresenceTally
{
    std::array<int, bots::presence::kFloors.size()> huntSolo{};
    std::array<int, bots::presence::kFloors.size()> huntParty{};
    std::array<int, bots::presence::kFloors.size()> inboundSolo{};
    std::array<int, bots::presence::kFloors.size()> inboundParty{};
    std::vector<bots::presence::ZoneHave>          planning;
    int                                            staysHeld{};    // S415 R4: fills arrived and inside their stay
    int                                            staysCounted{}; // ...of those, counted in a floor's have
    int                                            staysIdle{};    // ...counted only by the R4 pinned-idle rule
};

using PresenceHolds = bots::presence::ZoneHolds<timer::time_point>;

// Refused or failed sends, per bot and zone. presenceFact turns them into BotFact::held.
auto presenceHolds() -> PresenceHolds&
{
    static PresenceHolds holds;
    return holds;
}

// Logins placed in a short zone whose arm failed. The tally counts them as inbound there.
auto presenceLanded() -> PresenceHolds&
{
    static PresenceHolds landed;
    return landed;
}

// Uncached footReach searches left until the next check. presenceMaintain refills it.
auto presenceCold() -> int&
{
    static int left = 0;
    return left;
}

// Both switches. ACTIVITIES runs and ends the Solo a send starts; without it the bot would never walk.
auto presenceActive() -> bool
{
    return bots::presence::switchOn(zonePresenceOn(), activitiesOn());
}

auto presenceLabel(const uint16 zone) -> std::string
{
    const char* name = bots::presence::zoneName(zone);
    if (std::string_view(name) == "zone")
    {
        return fmt::format("zone {}", zone);
    }
    return name;
}

// Hunting counts, plus bots already sent who have not arrived. A zone with no row is not a floor.
auto presenceTally(const std::vector<Bot>& online, const timer::time_point now) -> PresenceTally
{
    PresenceTally tally;
    std::vector<uint32> parties;
    std::vector<uint32> leaders;
    for (const auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr || bot.leaving || bot.citizen || botCohort(bot) != 0)
        {
            continue;
        }
        const auto here = static_cast<uint16>(PChar->getZone());
        if (bot.presenceZone != 0 && here != bot.presenceZone)
        {
            const int dest = bots::presence::floorIndex(bot.presenceZone);
            if (dest >= 0)
            {
                if (bot.presenceParty)
                {
                    ++tally.inboundParty[static_cast<std::size_t>(dest)];
                }
                else
                {
                    ++tally.inboundSolo[static_cast<std::size_t>(dest)];
                }
            }
            // Not hunting where they are standing. The walk is the fill.
            continue;
        }
        const int idx = bots::presence::floorIndex(here);
        if (idx < 0)
        {
            continue;
        }
        // S415 R4: a fill that arrived and is inside its stay (presencePinned) is one the floor has. The note below
        // counts them (staysHeld) and how many the branches counted in have (staysCounted), for the check line.
        const bool holding = bot.presenceHoldUntil != timer::time_point{} && presencePinned(bot, now) == here;
        struct StayNote
        {
            PresenceTally&    t;
            const std::size_t i;
            const bool        on;
            const int         before;
            ~StayNote()
            {
                if (on)
                {
                    ++t.staysHeld;
                    t.staysCounted += (t.huntSolo[i] + t.huntParty[i] > before) ? 1 : 0;
                }
            }
        } stayNote{ tally, static_cast<std::size_t>(idx), holding, tally.huntSolo[static_cast<std::size_t>(idx)] + tally.huntParty[static_cast<std::size_t>(idx)] };
        const bool engaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
        const bool trip    = bot.shop || bot.fishing || bot.crafting || bot.auction || bot.bazaar || bot.gather || bot.mission || bot.hourglass || bot.bag ||
                          bot.activity == Activity::Farm || bot.activity == Activity::Gather || bot.activity == Activity::Fish ||
                          bot.activity == Activity::Craft || bot.activity == Activity::Bazaar || bot.activity == Activity::Auction;
        const bool walkingOut = (bot.headingOut && bot.returnCamp && static_cast<uint16>(bot.returnCamp->zone) != here) ||
                                (bot.partyMeet && static_cast<uint16>(bot.partyMeet->zone) != here);
        const bool leads = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && !partyHasRealPlayer(PChar->PParty);
        const bool recruiting = recruitByLeader(bot.charId) != nullptr && (PChar->PParty == nullptr || PChar->PParty->GetLeader() == PChar);
        if (!walkingOut && (leads || recruiting || bot.presenceParty))
        {
            const auto key = leads ? PChar->PParty->GetPartyID() : bot.charId;
            auto&      seen = leads ? parties : leaders;
            if (std::find(seen.begin(), seen.end(), key) == seen.end())
            {
                seen.push_back(key);
                ++tally.huntParty[static_cast<std::size_t>(idx)];
            }
            // S415 R1: the leader of a party standing here is also a body in the zone (see members below).
            if (PChar->PParty != nullptr && !trip)
            {
                ++tally.huntSolo[static_cast<std::size_t>(idx)];
            }
            continue;
        }
        // S415 R1: a bot member of a party camping here counts toward the solo floor. Before, only a leader
        // counted (as one party), so a plateau with a party levelling in it still read 0 and stayed "short".
        // The leader has to be here too: a member still walking in, or left behind, is not the party camping here.
        if (PChar->PParty != nullptr && !trip && !walkingOut)
        {
            const auto* PLead = PChar->PParty->GetLeader();
            if (PLead != nullptr && PLead->loc.zone != nullptr && static_cast<uint16>(PLead->getZone()) == here)
            {
                ++tally.huntSolo[static_cast<std::size_t>(idx)];
            }
            continue;
        }
        const bool aimedHere = !bot.activitySpot || static_cast<uint16>(bot.activitySpot->zone) == here;
        const bool soloHere  = PChar->PParty == nullptr && !trip && !walkingOut &&
                              ((bot.activity == Activity::Solo && aimedHere) || (engaged && bot.activity == Activity::None));
        if (soloHere)
        {
            ++tally.huntSolo[static_cast<std::size_t>(idx)];
        }
        else if (holding && PChar->PParty == nullptr && !trip && !walkingOut && !PChar->isDead() && bot.activity == Activity::None)
        {
            // S415 R4: arrived and pinned, but its solo stopped (presenceZone cleared: a dry camp, a rest, a stop
            // between activities) and it is not swinging. It still stands in the zone for the stay: the floor has it.
            ++tally.huntSolo[static_cast<std::size_t>(idx)];
            ++tally.staysIdle;
        }
        else if (bot.presenceZone == 0 && PChar->PParty == nullptr && presenceLanded().has(bot.charId, here, now))
        {
            // Placed here at login, the arm failed. Counted so the next login does not pick this zone again.
            ++tally.inboundSolo[static_cast<std::size_t>(idx)];
        }
    }
    // The plan counts hunters and bots already walking there. The log subtracts the inbound.
    // A zone on another map keeps its row (presenceBump indexes by floor) but is not planned.
    tally.planning.reserve(bots::presence::kFloors.size());
    for (std::size_t i = 0; i < bots::presence::kFloors.size(); ++i)
    {
        const auto zone = static_cast<xi::ZoneId>(bots::presence::kFloors[i].zone);
        bots::presence::ZoneHave row;
        row.zone         = bots::presence::kFloors[i].zone;
        row.solo         = tally.huntSolo[i] + tally.inboundSolo[i];
        row.parties      = tally.huntParty[i] + tally.inboundParty[i];
        row.claimRefused = partiesCamping(zone, 0) > 0;
        row.remote       = splitMode() && !bots::zoneLocal(zone);
        tally.planning.push_back(row);
    }
    return tally;
}

auto presenceCrowd(const uint32 charId) -> bool
{
    for (const auto& item : crowdHolds())
    {
        if (item.second.by == charId)
        {
            return true;
        }
    }
    return false;
}

auto presenceFact(const Bot& bot, CCharEntity* PChar, const std::set<xi::ZoneId>& occupied, const timer::time_point now, const bool onInviteList = false)
    -> bots::presence::BotFact
{
    bots::presence::BotFact fact;
    fact.id     = bot.charId;
    fact.level  = static_cast<uint8>(std::min(255, static_cast<int>(PChar->GetMLevel())));
    fact.nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    fact.zone   = static_cast<uint16>(PChar->getZone());
    fact.online = true;
    const auto mask = static_cast<uint16>(PChar->loc.zone->GetTypeMask());
    fact.inCity     = PChar->inMogHouse() || (mask & static_cast<uint16>(xi::ZoneType::City)) != 0;
    fact.partied    = PChar->PParty != nullptr;
    fact.realParty  = fact.partied && partyHasRealPlayer(PChar->PParty);
    fact.withPlayer = bot.withPlayer;
    fact.mission    = bot.mission.has_value();
    fact.errand     = bot.hourglass.has_value() || bot.bag.has_value();
    fact.shop       = bot.shop.has_value();
    fact.crowdHeld  = presenceCrowd(bot.charId);
    fact.onMeet     = bot.partyMeet.has_value();
    fact.leaving    = bot.leaving;
    fact.citizen    = bot.citizen;
    fact.cohort     = botCohort(bot) != 0;
    fact.held       = presenceHolds().mask(bot.charId, now);
    fact.coolingLeader = leaderCooling(bot.charId, now);
    // S415 R1: a leader already picked this bot (on its invite list), or the invite is out and unanswered.
    fact.invited = onInviteList || PChar->InvitePending.entity.UniqueNo != 0;
    const bool engaged = PChar->PAI != nullptr && PChar->PAI->IsEngaged();
    const bool dead    = PChar->PAI != nullptr && PChar->isDead();
    const bool trip    = fact.shop || bot.fishing || bot.crafting || bot.auction || bot.bazaar || bot.gather || fact.mission || fact.errand ||
                      bot.headingOut || bot.returnUntil != timer::time_point{} || bot.order.has_value() || bot.playerFollowParty != 0 ||
                      dead || PChar->status != xi::Status::Normal || PChar->requestedZoneChange || PChar->isInEvent() ||
                      bstSoloer(PChar) || sageFull(bot) || recruitByLeader(bot.charId) != nullptr;
    bots::presence::PostIn post;
    post.busy = trip || engaged || bot.activity == Activity::Farm || bot.activity == Activity::Gather || bot.activity == Activity::Fish ||
                bot.activity == Activity::Craft || bot.activity == Activity::Bazaar || bot.activity == Activity::Auction || bot.activity == Activity::Solo;
    // The same walks idleNow and the idle stand treat as busy.
    post.starterWalk = bot.toStarter || routeNamed(bot.charId, "starter");
    post.bagSeek     = bot.bagSeek != 0;
    post.egFarm      = bot.egFarm;
    post.seeking     = bot.activity == Activity::Seeking;
    post.justLogged  = bot.loginPrepare;
    post.inCity      = fact.inCity;
    post.occupied    = occupied.contains(PChar->getZone());
    fact.post        = bots::presence::postFor(post);
    return fact;
}

auto presencePlanIn(const PresenceTally& tally) -> bots::presence::PlanIn
{
    bots::presence::PlanIn in;
    in.enabled       = presenceActive();
    in.botParties    = settingOr<bool>("bots.BOT_PARTIES", false);
    in.hopMinutes    = static_cast<int>(moveHopMinutes());
    in.have          = tally.planning.data();
    in.haveN         = tally.planning.size();
    return in;
}

// A place to stand in `zone`. No claim: login has no character yet, and a refusal is presenceTry's.
auto presencePoint(const uint16 zone, const int level) -> std::optional<Place>
{
    const auto dest = static_cast<xi::ZoneId>(zone);
    if (zoneutils::GetZone(dest) == nullptr)
    {
        return std::nullopt;
    }
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        const auto& row = camps::kCamps[index];
        if (row.zone != zone || camps::levelcapRow(row) || level < static_cast<int>(row.lo) || level > static_cast<int>(row.hi))
        {
            continue;
        }
        const auto built = campSpotsForRow(index);
        if (!built.empty())
        {
            const auto near = spotNear(dest, built.front().center, 5.0f, 25.0f, true);
            return Place{ dest, near.point };
        }
        break;
    }
    for (const auto& camp : findCamps(static_cast<uint8>(std::min(255, std::max(0, level)))))
    {
        if (static_cast<uint16>(camp.zone) != zone)
        {
            continue;
        }
        const auto near = spotNear(dest, camp.pos, 5.0f, 25.0f, true);
        return Place{ dest, near.point };
    }
    return std::nullopt;
}

enum class PresenceArm : uint8
{
    Sent,
    Refused, // held for kHoldMinutes on that bot and zone
    Full,    // nobody can go there now: every built spot taken, a party camping, zone not running here. Zone closed for the check, no hold
    Cold,    // the on-foot search from here is not cached and this check's budget is spent. Not held
};

auto presenceTry(Bot& bot, CCharEntity* PChar, const uint16 zone, const bool party, const timer::time_point now) -> PresenceArm
{
    if (!presenceActive() || PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr || zone == 0 || PChar->isDead())
    {
        return PresenceArm::Refused;
    }
    // Never stolen: a party meet (whatever MEET_FIX says), a bot logging out, a citizen or a cohort bot.
    if (bot.partyMeet || bot.leaving || bot.citizen || botCohort(bot) != 0)
    {
        return PresenceArm::Refused;
    }
    const auto dest = static_cast<xi::ZoneId>(zone);
    if (splitMode() && !bots::zoneLocal(dest))
    {
        return PresenceArm::Full;
    }
    if (PChar->getZone() != dest)
    {
        // Closed trip and the hop cap. The road table already dropped the long ones; this is the live price.
        // A closed trip is refused before any search. An uncached footReach is a full search plus zone loads:
        // a few per check, the rest wait for the next one.
        const auto from = PChar->getZone();
        const auto gate = bots::presence::routeGate(footReachCached(from), routeHopHeld(PChar->id, from, dest, now), presenceCold(),
                                                    [&] { return onFootWithinCap(from, dest); });
        if (gate == bots::presence::RouteGate::Cold)
        {
            return PresenceArm::Cold;
        }
        if (gate == bots::presence::RouteGate::Refused)
        {
            return PresenceArm::Refused;
        }
    }
    if (!party && partiesCamping(dest, PChar->id) > 0)
    {
        return PresenceArm::Full;
    }
    if (!party && soloBlockedByParty(bot.charId))
    {
        return PresenceArm::Refused;
    }
    const int level = static_cast<int>(PChar->GetMLevel());
    uint16    campIndex = 0xFFFF;
    uint32    spotId    = 0;
    for (uint16 index = 0; index < camps::kCamps.size(); ++index)
    {
        const auto& row = camps::kCamps[index];
        if (row.zone != zone || camps::levelcapRow(row) || level < static_cast<int>(row.lo) || level > static_cast<int>(row.hi))
        {
            continue;
        }
        campIndex = index;
        if (!party)
        {
            const auto built = campSpotsForRow(index);
            bool       any   = false;
            for (const auto& builtSpot : built)
            {
                any = true;
                if (campSpotFree(builtSpot.id, bot.charId, false))
                {
                    spotId = builtSpot.id;
                    break;
                }
            }
            // Every built spot refused. A loose stand would ignore that refusal.
            if (any && spotId == 0)
            {
                return PresenceArm::Full;
            }
        }
        break;
    }
    // Every refusal above, then the claim, and only then the bot's current activity (armSequence).
    struct Ops
    {
        Bot&                       bot;
        CCharEntity*               PChar;
        uint16                     zone;
        bool                       party;
        uint16                     campIndex;
        uint32                     spotId;
        int                        level;
        timer::time_point          now;
        std::optional<Place>       spot{};
        std::optional<camps::Spot> built{};
        bool                       holding{};

        auto allowed() -> bool
        {
            spot = presencePoint(zone, level);
            return spot.has_value();
        }
        auto claim() -> bool
        {
            if (spotId == 0)
            {
                return true;
            }
            built = campSpotById(spotId);
            if (!built || !takeSoloSpot(bot, *built))
            {
                return false;
            }
            holding = true;
            return true;
        }
        void dropCurrent()
        {
            if (bot.activity == Activity::None)
            {
                return;
            }
            // stopActivity drops the solo claim. Nothing else runs between the two, so the spot just held is taken back.
            stopActivity(bot, now, "presence");
            if (built)
            {
                holding = takeSoloSpot(bot, *built);
            }
        }
        auto begin() -> bool
        {
            auto stood = *spot;
            if (built)
            {
                if (!holding)
                {
                    return false;
                }
                stood = Place{ static_cast<xi::ZoneId>(zone), built->center };
            }
            bot.presenceZone      = zone;
            bot.presenceParty     = party;
            bot.presenceHoldZone  = zone;
            bot.presenceHoldUntil = {};
            bot.activityCamp      = campIndex;
            bot.activitySpot  = stood;
            beginActivity(bot, PChar, Activity::Solo, "presence", now + kActivityFor);
            return true;
        }
    };
    Ops ops{ bot, PChar, zone, party, campIndex, spotId, level, now, std::nullopt, std::nullopt, false };
    if (bots::presence::armSequence(ops))
    {
        return PresenceArm::Sent;
    }
    // A failed claim or begin is this bot's. allowed() found no place to stand: presencePoint is by level (camp row,
    // else findCamps(level)), so that is this bot's too unless the zone is not running here (noPlaceResult).
    if (ops.spot)
    {
        return PresenceArm::Refused;
    }
    const bool loaded = zoneutils::GetZone(dest) != nullptr;
    return bots::presence::noPlaceResult(loaded) == bots::presence::ArmResult::Zone ? PresenceArm::Full : PresenceArm::Refused;
}

} // namespace

void presenceRefused(const uint32 charId, const uint16 zone, const timer::time_point now)
{
    if (charId == 0 || zone == 0)
    {
        return;
    }
    presenceHolds().add(charId, zone, now + std::chrono::minutes(bots::presence::kHoldMinutes));
}

auto presencePinned(const Bot& bot, const timer::time_point now) -> uint16
{
    if (!zonePresenceOn() || bot.presenceHoldZone == 0)
    {
        return 0;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return 0;
    }
    bots::presence::StayIn in;
    in.holdZone  = bot.presenceHoldZone;
    in.sentZone  = bot.presenceZone;
    in.here      = static_cast<uint16>(PChar->getZone());
    in.arrived   = bot.presenceHoldUntil != timer::time_point{};
    in.expired   = in.arrived && now >= bot.presenceHoldUntil;
    in.level     = static_cast<uint8>(std::min(255, static_cast<int>(PChar->GetMLevel())));
    in.realParty = bot.withPlayer || (PChar->PParty != nullptr && partyHasRealPlayer(PChar->PParty));
    return bots::presence::stayZone(in);
}

auto presenceInviteRefused(Bot& bot, CCharEntity* PChar, const uint32 fromId, const timer::time_point tick) -> bool
{
    const auto pin = presencePinned(bot, tick);
    if (pin == 0 || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // GetChar is null for an inviter on another map: that party is not forming in this zone.
    const auto* PFrom    = zoneutils::GetChar(fromId);
    const bool  fromReal = !isPoolChar(fromId);
    const auto  from     = PFrom != nullptr && PFrom->loc.zone != nullptr ? static_cast<uint16>(PFrom->getZone()) : uint16{ 0 };
    if (!bots::presence::stayRefuses(pin, fromReal, static_cast<uint16>(PChar->getZone()), from))
    {
        return false;
    }
    if (throttle(bot, 0xE2201u, fromId, std::chrono::minutes(2), tick))
    {
        ShowInfoFmt("bots: presence: {} declines {}'s invite (holds {})", bot.name, PFrom != nullptr ? PFrom->getName() : std::string("a bot"), presenceLabel(pin));
    }
    return true;
}

auto presencePlace(const uint16 zone, const uint8 level, const uint32 charId, const bool party) -> std::optional<Place>
{
    if (!presenceActive() || zone == 0)
    {
        return std::nullopt;
    }
    // Login has no character yet. The same refusal presenceTry applies, so a full camp is not where they appear.
    if (!party)
    {
        const auto dest = static_cast<xi::ZoneId>(zone);
        if (partiesCamping(dest, 0) > 0 || (charId != 0 && soloBlockedByParty(charId)))
        {
            return std::nullopt;
        }
        const int lv = static_cast<int>(level);
        for (uint16 index = 0; index < camps::kCamps.size(); ++index)
        {
            const auto& row = camps::kCamps[index];
            if (row.zone != zone || camps::levelcapRow(row) || lv < static_cast<int>(row.lo) || lv > static_cast<int>(row.hi))
            {
                continue;
            }
            const auto built = campSpotsForRow(index);
            bool       any   = false;
            bool       open  = false;
            for (const auto& builtSpot : built)
            {
                any = true;
                if (campSpotFree(builtSpot.id, charId, false))
                {
                    open = true;
                    break;
                }
            }
            if (any && !open)
            {
                return std::nullopt;
            }
            break;
        }
    }
    return presencePoint(zone, static_cast<int>(level));
}

auto presenceArmLogin(Bot& bot, CCharEntity* PChar, const uint16 zone, const bool party, const timer::time_point now) -> bool
{
    if (!presenceActive() || zone == 0)
    {
        return false;
    }
    if (presenceTry(bot, PChar, zone, party, now) == PresenceArm::Sent)
    {
        return true;
    }
    // Placed here already (catchUp moved the level out of the band, or the claim was refused). The tally counts
    // the bot as inbound for a while so the next login does not pick this zone again, and it is not re-sent here.
    presenceRefused(bot.charId, zone, now);
    presenceLanded().add(bot.charId, zone, now + std::chrono::minutes(bots::presence::kLandedMinutes));
    return false;
}

auto presenceLogin(const uint8 level, const uint8 nation, const uint32 charId, const std::vector<Bot>& online) -> PresenceLogin
{
    PresenceLogin out;
    if (!presenceActive())
    {
        return out;
    }
    const auto now   = timer::now();
    const auto tally = presenceTally(online, now);
    auto       in    = presencePlanIn(tally);
    const auto floors = settingOr<std::string>("bots.ZONE_PRESENCE_FLOORS", std::string{});
    in.floorOverride  = floors;
    const auto picked = bots::presence::loginPick(level, nation, in, leaderCooling(charId, now), presenceHolds().mask(charId, now));
    if (picked.zone == 0)
    {
        return out;
    }
    out.zone  = picked.zone;
    out.party = picked.party;
    return out;
}

void presenceWarm()
{
    if (!presenceActive())
    {
        return;
    }
    for (const auto& road : bots::presence::kRoads)
    {
        warmFootReachFrom(static_cast<xi::ZoneId>(road.a));
        warmFootReachFrom(static_cast<xi::ZoneId>(road.b));
    }
}

namespace
{

struct PresenceSnap
{
    bool                          ready{ false };
    PresenceTally                 tally;
    std::string                   floors;
};

auto presenceSnap() -> PresenceSnap&
{
    static PresenceSnap snap;
    return snap;
}

// row.have counts hunters, inbound, and earlier picks in this plan. The line names who is there.
auto presenceShown(const PresenceTally& tally, const bots::presence::Assign& row) -> int
{
    const int idx = bots::presence::floorIndex(row.zone);
    if (idx < 0)
    {
        return row.have;
    }
    const auto at = static_cast<std::size_t>(idx);
    const int inbound = row.party ? tally.inboundParty[at] : tally.inboundSolo[at];
    return std::max(0, row.have - inbound);
}

void presenceBump(PresenceTally& tally, const uint16 zone, const bool party)
{
    const int idx = bots::presence::floorIndex(zone);
    if (idx < 0 || static_cast<std::size_t>(idx) >= tally.planning.size())
    {
        return;
    }
    if (party)
    {
        ++tally.planning[static_cast<std::size_t>(idx)].parties;
    }
    else
    {
        ++tally.planning[static_cast<std::size_t>(idx)].solo;
    }
}

// One planned row: arm it, log a send, hold a refusal. A zone-wide refusal holds no bot: planSends closes the
// zone for the rest of the check and the snapshot closes it for city seeks until the next check.
auto presenceSend(Bot& bot, CCharEntity* PChar, const bots::presence::Assign& row, const timer::time_point now) -> bots::presence::ArmResult
{
    const auto result = presenceTry(bot, PChar, row.zone, row.party, now);
    if (result == PresenceArm::Refused)
    {
        presenceRefused(bot.charId, row.zone, now);
        return bots::presence::ArmResult::Bot;
    }
    if (result == PresenceArm::Full)
    {
        auto&     snap = presenceSnap();
        const int idx  = bots::presence::floorIndex(row.zone);
        if (idx >= 0 && static_cast<std::size_t>(idx) < snap.tally.planning.size())
        {
            bots::presence::closeZone(snap.tally.planning[static_cast<std::size_t>(idx)], row.party);
        }
        return bots::presence::ArmResult::Zone;
    }
    if (result != PresenceArm::Sent)
    {
        return bots::presence::ArmResult::Bot;
    }
    auto&     snap = presenceSnap();
    const int have = presenceShown(snap.tally, row);
    presenceBump(snap.tally, row.zone, row.party);
    ShowInfoFmt("bots: presence: {} {}/{}, sends {} (lv {}, from {})", presenceLabel(row.zone), have, row.floor, bot.name, static_cast<int>(row.level),
                presenceLabel(row.from));
    return bots::presence::ArmResult::Sent;
}

// The check's leftover cold budget warms the next road-table zones, so later live route checks hit the cache.
void presenceWarmSome()
{
    static std::size_t next = 0;
    const std::size_t  ends = bots::presence::kRoads.size() * 2;
    for (std::size_t seen = 0; seen < ends && presenceCold() > 0; ++seen)
    {
        const auto& road = bots::presence::kRoads[(next / 2) % bots::presence::kRoads.size()];
        const auto  zone = static_cast<xi::ZoneId>(next % 2 == 0 ? road.a : road.b);
        next             = (next + 1) % ends;
        if (footReachCached(zone))
        {
            continue;
        }
        --presenceCold();
        warmFootReachFrom(zone);
    }
}

} // namespace

auto presenceSeek(Bot& bot, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!presenceActive() || PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // The same bots presenceMaintain and presenceTally leave out.
    if (bot.leaving || bot.citizen || botCohort(bot) != 0 || bot.presenceZone != 0)
    {
        return false;
    }
    auto& snap = presenceSnap();
    // The check fills the snap. A seek before that stays in the city, the same as the switch being off.
    if (!snap.ready)
    {
        return false;
    }
    // Only StandIdle reads the occupied set, and a city bot is eligible either way. occupiedZones would
    // rebuild the real-player list from inside think.
    const std::set<xi::ZoneId> occupied;
    // think() has the online list set, so the invite-name index is current. Without it, only InvitePending counts.
    bool listed = false;
    if (gOnline != nullptr)
    {
        ensureInviteNames();
        listed = gInviteNames.contains(bot.name);
    }
    const auto fact = presenceFact(bot, PChar, occupied, tick, listed);
    auto       in   = presencePlanIn(snap.tally);
    in.cap              = 1;
    in.floorOverride    = snap.floors;
    in.bots             = &fact;
    in.botN             = 1;
    const auto sent = bots::presence::planSends(in, [&](const bots::presence::Assign& row) { return presenceSend(bot, PChar, row, tick); });
    return !sent.empty();
}

void presenceMaintain(std::vector<Bot>& online, const timer::time_point now)
{
    if (!presenceActive())
    {
        return;
    }
    presenceCold() = bots::presence::kColdPerCheck;
    presenceHolds().prune(now);
    presenceLanded().prune(now);
    auto& snap = presenceSnap();
    snap.floors = settingOr<std::string>("bots.ZONE_PRESENCE_FLOORS", std::string{});
    snap.tally  = presenceTally(online, now);
    snap.ready  = true;
    const auto occupied = occupiedZones();
    // Names on any bot leader's invite list: picked, the invite not sent yet. Built here, not from gInviteNames:
    // this check runs outside think, where that index would be rebuilt from an empty online list.
    std::unordered_set<std::string> listed;
    for (const auto& bot : online)
    {
        for (const auto& name : bot.invites)
        {
            listed.insert(name);
        }
    }
    std::vector<bots::presence::BotFact> facts;
    facts.reserve(online.size());
    for (const auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr || bot.leaving || bot.citizen || botCohort(bot) != 0 || bot.presenceZone != 0)
        {
            continue;
        }
        facts.push_back(presenceFact(bot, PChar, occupied, now, listed.contains(bot.name)));
    }
    // The plan reads a copy of the counts: presenceSend bumps the snapshot, planSends its own copy.
    const auto planning = snap.tally.planning;
    auto       in       = presencePlanIn(snap.tally);
    in.have          = planning.data();
    in.haveN         = planning.size();
    in.floorOverride = snap.floors;
    in.bots          = facts.data();
    in.botN          = facts.size();
    const auto sent = bots::presence::planSends(in,
                              [&](const bots::presence::Assign& row)
                              {
                                  for (auto& bot : online)
                                  {
                                      if (bot.charId != row.id)
                                      {
                                          continue;
                                      }
                                      auto* PChar = bot.entity();
                                      if (PChar == nullptr)
                                      {
                                          return bots::presence::ArmResult::Bot;
                                      }
                                      return presenceSend(bot, PChar, row, now);
                                  }
                                  return bots::presence::ArmResult::Bot;
                              });
    presenceWarmSome();
    // S415 R1: one line per check, so floors can be counted without the send lines. have/floor of each short
    // zone is the tally before this check's sends (solo; "+p" adds the party count where a party floor applies).
    const auto floorRows = bots::presence::floorTable(snap.floors);
    const bool parties   = settingOr<bool>("bots.BOT_PARTIES", false);
    const auto sum       = bots::presence::summarize(floorRows, planning, parties);
    std::string shortList;
    for (const auto& row : planning)
    {
        if (row.remote)
        {
            continue;
        }
        for (const auto& floor : floorRows)
        {
            if (floor.zone != row.zone)
            {
                continue;
            }
            const bool partyFloor = parties && floor.party > 0;
            if (row.solo < static_cast<int>(floor.solo) || (partyFloor && row.parties < static_cast<int>(floor.party)))
            {
                shortList += fmt::format("{}{} {}/{}", shortList.empty() ? "" : ", ", row.zone, row.solo, static_cast<int>(floor.solo));
                if (partyFloor)
                {
                    shortList += fmt::format("+p{}/{}", row.parties, static_cast<int>(floor.party));
                }
            }
            break;
        }
    }
    ShowInfoFmt("bots: presence: check {} zones, short {}, sent {}{}{}", sum.zones, sum.shortZones, sent.size(), shortList.empty() ? "" : ": ",
                shortList);
    // S415 R4: arrived fills inside their stay vs the ones the tally counted (idle: counted by the pinned-idle rule).
    // held > counted means fills that hold a zone the floor does not see (a trip, walking out, a party elsewhere).
    if (snap.tally.staysHeld > 0)
    {
        ShowInfoFmt("bots: presence: stays held {}, counted {} (idle {})", snap.tally.staysHeld, snap.tally.staysCounted, snap.tally.staysIdle);
    }
}

} // namespace bots
