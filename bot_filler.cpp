//
// FILLER_BOTS. A few ordinary pool rows, WHM at the server level cap, kept online in Lower Jeuno
// beside MAX_ONLINE. A party with only a low healer, or one about to disband short, can take one.
// The filler is invited, warped with the unblock path, and Level Synced to the party. It leaves
// when a non-filler healer is not low, when the party ends, after 2 hours, or when a real player
// invites it. FILLER_BOTS false: nothing is flagged and nobody is called.
//

#include "bots.h"

#include "bot_filler.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/utils.h"

#include "map/entities/char_entity.h"
#include "map/enums/msg_std.h"
#include "map/packets/c2s/0x077_group_change2.h"
#include "map/party.h"
#include "map/status_effect_container.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace bots
{

namespace
{

std::set<uint32>                                              gChars;
std::unordered_map<uint32, uint32>                            gByParty; // party id -> filler. A leader is not a key.
std::set<uint32>                                              gReady;
std::unordered_map<uint32, timer::time_point>                 gSetupNext;
std::unordered_map<uint32, timer::time_point>                 gHomeNext;
struct Tried
{
    timer::time_point at{};
    uint32            partyId{};
    uint32            fillerId{};
    bool              sent{};
};
std::unordered_map<uint32, Tried>                             gInviteTry; // leader id, dropped when the window ends or the party id changes
std::unordered_map<uint32, timer::time_point>                 gInviteNext;
std::set<uint32>                                              gRefused;
std::set<uint32>                                              gMissed;     // kept so a party-id change still moves an old entry. New give-ups use gQuietUntil
std::unordered_map<uint32, timer::time_point>                 gQuietUntil; // party id or leader id: no new call until this
std::set<uint32>                                              gHome;       // walking back to Lower Jeuno

constexpr auto kFillFor    = std::chrono::hours(2);
constexpr auto kArriveFor  = std::chrono::minutes(10);
constexpr auto kGoneFor    = std::chrono::seconds(30);
constexpr auto kInviteFor  = std::chrono::minutes(2);
constexpr auto kRetry      = std::chrono::seconds(30);
constexpr auto kRecallFor  = std::chrono::minutes(filler::kRecallQuietMin);
constexpr auto kSyncSettle = std::chrono::seconds(60); // two sync tries, then the post gives up instead of warping
constexpr auto kLeaderLook = std::chrono::seconds(5);  // GetChar walks every zone. A posted filler does that on this cadence, not every tick

struct Post
{
    uint32            partyId{};
    uint32            leaderId{};
    std::string       leaderName;
    int               avg{};
    timer::time_point asked{};
    timer::time_point announced{};
    timer::time_point partyGone{};
    timer::time_point nextWarp{};
    timer::time_point nextSync{};
    timer::time_point zoneSince{}; // first tick in the leader's zone this visit; Level Sync has to land before this expires
    uint8             warps{};     // successful warps for this post. Two that do not join end it.
    bool              syncedByUs{};
    bool              resyncDue{}; // the server dropped a sync we set; the first retry is not held for the 30s backoff
    timer::time_point leaderLook{}; // last GetChar of a leader who is not in the online list
    const char*       syncDetail{}; // why the last sync try did not land. A literal. Empty until one fails
    uint8             mpLevel{};    // FILLER_HEAL_FIX: synced level at the last look; 0 until the first sync lands
    timer::time_point mpLook{};     // FILLER_HEAL_FIX: last MP-at-camp sample
};

std::unordered_map<uint32, Post> gPost;

int                                     gRequests = 0;
int                                     gRefusedN = 0;
int                                     gArrivals = 0;
int                                     gWarps    = 0;
int                                     gJoins    = 0;
std::array<int, filler::kGiveUpReasons> gGiveUpN{};
std::int64_t                            gArriveSec = 0;
timer::time_point                       gHour{};
filler::HealNums                        gHeal{}; // FILLER_HEAL_FIX hour counts

auto zoneName(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone))
    {
        return prettyName(PZone->getName());
    }
    return std::to_string(static_cast<uint16>(zone));
}

auto reserveSpot() -> std::optional<position_t>
{
    const auto zone = xi::ZoneId::LowerJeuno;
    if (!zoneLocal(zone) || zoneutils::GetZone(zone) == nullptr)
    {
        return std::nullopt;
    }
    return homeSpot(zone);
}

void sendLevelSync(Bot& leader, PacketSystem& packets, const std::string& name, const bool enable)
{
    auto  packet = makePacket<GP_CLI_COMMAND_GROUP_CHANGE2>();
    auto* change = packet->as<GP_CLI_COMMAND_GROUP_CHANGE2>();
    std::memset(change->sName, 0, sizeof(change->sName));
    // AssignPartyRole looks the name up in this party and returns before DisableLevelSync when it is empty.
    // Disable still calls SetSyncTarget(""). The name only has to be a member, so the leader's own name is enough.
    std::string lookup = name;
    if (!enable)
    {
        if (auto* PChar = leader.entity(); PChar != nullptr)
        {
            lookup = PChar->getName();
        }
    }
    if (!lookup.empty())
    {
        const auto bytes = std::min(lookup.size(), sizeof(change->sName) - 1);
        std::memcpy(change->sName, lookup.data(), bytes);
    }
    change->Kind       = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_CHANGE2_KIND::Party);
    change->ChangeKind = static_cast<uint8_t>(enable ? GP_CLI_COMMAND_GROUP_CHANGE2_CHANGEKIND::SetLevelSync
                                                     : GP_CLI_COMMAND_GROUP_CHANGE2_CHANGEKIND::DisableLevelSync);
    send(leader, packets, *packet);
}

void applySync(Bot* leaderBot, CCharEntity* PLeader, PacketSystem& packets, const std::string& name, const bool enable)
{
    if (PLeader == nullptr || PLeader->PParty == nullptr || PLeader->PParty->GetLeader() != PLeader)
    {
        return;
    }
    // Version 1 never turns Level Sync on for a real leader or a party with a real player.
    // Turning it off still runs: this call may have set it before that player joined.
    if (enable && (!isPoolChar(PLeader->id) || partyHasRealPlayer(PLeader->PParty)))
    {
        return;
    }
    if (leaderBot != nullptr && leaderBot->entity() == PLeader)
    {
        sendLevelSync(*leaderBot, packets, name, enable);
        return;
    }
    const auto message = enable ? MsgStd::LevelSyncSet : MsgStd::LevelSyncRemoveLeftParty;
    PLeader->PParty->SetSyncTarget(enable ? name : std::string(), message);
}

auto partyAvg(const CCharEntity* PLeader) -> int
{
    if (PLeader == nullptr)
    {
        return 0;
    }
    if (PLeader->PParty == nullptr)
    {
        return static_cast<int>(PLeader->GetMLevel());
    }
    int sum = 0;
    int n   = 0;
    for (const auto* member : PLeader->PParty->members)
    {
        if (member == nullptr || isFillerChar(member->id))
        {
            continue;
        }
        sum += static_cast<int>(member->GetMLevel());
        ++n;
    }
    if (n == 0)
    {
        return static_cast<int>(PLeader->GetMLevel());
    }
    return sum / n;
}

auto highestHere(const CCharEntity* PLeader) -> int
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr)
    {
        return 0;
    }
    const auto zone = PLeader->getZone();
    int        best = 0;
    const auto take = [&](const CBattleEntity* member)
    {
        const auto* who = dynamic_cast<const CCharEntity*>(member);
        if (who == nullptr || who->loc.zone == nullptr || who->getZone() != zone || isFillerChar(who->id))
        {
            return;
        }
        best = std::max(best, static_cast<int>(who->GetMLevel()));
    };
    if (PLeader->PParty == nullptr)
    {
        take(PLeader);
        return best;
    }
    for (const auto* member : PLeader->PParty->members)
    {
        take(member);
    }
    return best;
}

auto realWaiting(const Bot& leader) -> bool
{
    for (const auto& name : leader.invites)
    {
        const auto* who = zoneutils::GetCharByName(name);
        if (who != nullptr && !isPoolChar(who->id))
        {
            return true;
        }
    }
    return false;
}

auto healersOf(const CCharEntity* PLeader) -> std::vector<filler::HealerSeen>
{
    std::vector<filler::HealerSeen> seen;
    const auto                      push = [&](const CBattleEntity* member)
    {
        if (member == nullptr)
        {
            return;
        }
        filler::HealerSeen row;
        row.filler = isFillerChar(member->id);
        row.job    = static_cast<std::uint8_t>(member->GetMJob());
        row.level  = static_cast<int>(member->GetMLevel());
        seen.push_back(row);
    };
    if (PLeader == nullptr)
    {
        return seen;
    }
    if (PLeader->PParty == nullptr)
    {
        push(PLeader);
        return seen;
    }
    for (const auto* member : PLeader->PParty->members)
    {
        push(member);
    }
    return seen;
}

auto syncTarget(CCharEntity* PLeader) -> CCharEntity*
{
    if (PLeader == nullptr || PLeader->PParty == nullptr || PLeader->loc.zone == nullptr)
    {
        return nullptr;
    }
    const auto   zone = PLeader->getZone();
    CCharEntity* best = nullptr;
    int          level = 0;
    for (auto* member : PLeader->PParty->members)
    {
        auto* who = dynamic_cast<CCharEntity*>(member);
        if (who == nullptr || who->loc.zone == nullptr || who->getZone() != zone || isFillerChar(who->id))
        {
            continue;
        }
        const int at = static_cast<int>(who->GetMLevel());
        if (at < filler::kSyncMinLevel || at <= level)
        {
            continue;
        }
        best  = who;
        level = at;
    }
    return best;
}

// The party is already synced to someone in this zone when they still qualify. Otherwise the highest
// non-filler here at level 10 or above. SetSyncTarget refuses a designee in another zone.
auto pickDesignee(CCharEntity* PLeader) -> CCharEntity*
{
    if (PLeader == nullptr || PLeader->PParty == nullptr || PLeader->loc.zone == nullptr)
    {
        return nullptr;
    }
    auto* target = dynamic_cast<CCharEntity*>(PLeader->PParty->GetSyncTarget());
    if (target != nullptr && target->loc.zone != nullptr && target->getZone() == PLeader->getZone() && !isFillerChar(target->id) &&
        static_cast<int>(target->GetMLevel()) >= filler::kSyncMinLevel)
    {
        return target;
    }
    return syncTarget(PLeader);
}

auto memberBlock(CCharEntity* who, bool& wearOff) -> filler::SyncBlock
{
    if (who == nullptr || who->StatusEffectContainer == nullptr)
    {
        return filler::SyncBlock::None;
    }
    if (who->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Battlefield))
    {
        return filler::SyncBlock::Battlefield;
    }
    if (who->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::Confrontation))
    {
        return filler::SyncBlock::Confrontation;
    }
    if (who->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelRestriction))
    {
        return filler::SyncBlock::LevelRestriction;
    }
    if (who->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::SjRestriction))
    {
        return filler::SyncBlock::SjRestriction;
    }
    auto* sync = who->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::LevelSync);
    if (sync == nullptr)
    {
        return filler::SyncBlock::None;
    }
    if (sync->GetDuration() > std::chrono::seconds::zero())
    {
        wearOff = true;
    }
    return filler::SyncBlock::LevelSync;
}

auto partyBlock(CParty* party, bool& wearOff) -> filler::SyncBlock
{
    auto block = filler::SyncBlock::None;
    wearOff    = false;
    if (party == nullptr)
    {
        return block;
    }
    for (auto* member : party->members)
    {
        bool       wearing = false;
        const auto one     = memberBlock(dynamic_cast<CCharEntity*>(member), wearing);
        if (wearing)
        {
            wearOff = true;
        }
        if (one == filler::SyncBlock::None || one == filler::SyncBlock::LevelSync)
        {
            if (block == filler::SyncBlock::None)
            {
                block = one;
            }
            continue;
        }
        return one;
    }
    return block;
}

// What AddMember does for someone who walks into an already-synced party. Tearing the sync down
// calls onEffectLose, and that starts a 30s wear-off when the member is still the sync target.
void includeInSync(CCharEntity* PChar, const CCharEntity* target)
{
    if (PChar == nullptr || target == nullptr || PChar->PAI == nullptr || PChar->StatusEffectContainer == nullptr || PChar->loc.zone == nullptr || target->loc.zone == nullptr)
    {
        return;
    }
    if (PChar->status == xi::Status::Disappear || PChar->getZone() != target->getZone())
    {
        return;
    }
    if (PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync))
    {
        return;
    }
    PChar->StatusEffectContainer->DelStatusEffectsByFlag(xi::StatusEffectFlag::Dispelable | xi::StatusEffectFlag::OnZone);
    PChar->health.tp = 0;
    PChar->updatemask |= UPDATE_HP;
    PChar->StatusEffectContainer->AddStatusEffectSilent(xi::StatusEffect::LevelSync, static_cast<uint16>(xi::StatusEffect::LevelSync), target->GetMLevel(),
                                                        std::chrono::seconds::zero(), std::chrono::seconds::zero());
}

// Zero-duration Level Sync is what SetSyncTarget refuses. A wear-off (duration still running) is left alone.
void clearZeroSync(CParty* party)
{
    if (party == nullptr)
    {
        return;
    }
    for (auto* member : party->members)
    {
        auto* who = dynamic_cast<CCharEntity*>(member);
        if (who == nullptr || who->PAI == nullptr || who->StatusEffectContainer == nullptr)
        {
            continue;
        }
        auto* sync = who->StatusEffectContainer->GetStatusEffect(xi::StatusEffect::LevelSync);
        if (sync != nullptr && sync->GetDuration() == std::chrono::seconds::zero())
        {
            who->StatusEffectContainer->DelStatusEffectSilent(xi::StatusEffect::LevelSync);
        }
    }
}

void sendPartyLead(Bot& leader, PacketSystem& packets, const std::string& name)
{
    auto  packet = makePacket<GP_CLI_COMMAND_GROUP_CHANGE2>();
    auto* change = packet->as<GP_CLI_COMMAND_GROUP_CHANGE2>();
    std::memset(change->sName, 0, sizeof(change->sName));
    if (!name.empty())
    {
        const auto bytes = std::min(name.size(), sizeof(change->sName) - 1);
        std::memcpy(change->sName, name.data(), bytes);
    }
    change->Kind       = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_CHANGE2_KIND::Party);
    change->ChangeKind = static_cast<uint8_t>(GP_CLI_COMMAND_GROUP_CHANGE2_CHANGEKIND::SetPartyLeader);
    send(leader, packets, *packet);
}

// False when this filler is the only one left and the caller should leave. A member who is still
// zoning is not Normal yet; breaking the party on that tick is not a hand-off.
auto handFillerLead(Bot& bot, PacketSystem& packets, CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || PChar->PParty->GetLeader() != PChar)
    {
        return true;
    }
    CCharEntity* pick = nullptr;
    int          rank = 0;
    for (auto* member : PChar->PParty->members)
    {
        auto* who = dynamic_cast<CCharEntity*>(member);
        if (who == nullptr || who == PChar || isFillerChar(who->id) || who->status != xi::Status::Normal)
        {
            continue;
        }
        int score = 1;
        if (isPoolChar(who->id))
        {
            score = 2;
        }
        if (who->loc.zone != nullptr && PChar->loc.zone != nullptr && who->getZone() == PChar->getZone())
        {
            score += 2;
        }
        if (score > rank)
        {
            rank = score;
            pick = who;
        }
    }
    if (pick == nullptr)
    {
        for (auto* member : PChar->PParty->members)
        {
            auto* who = dynamic_cast<CCharEntity*>(member);
            if (who != nullptr && who != PChar && !isFillerChar(who->id))
            {
                return true;
            }
        }
        return false;
    }
    ShowInfoFmt("bots: {} hands the lead to {}", bot.name, pick->getName());
    sendPartyLead(bot, packets, pick->getName());
    return PChar->PParty != nullptr && PChar->PParty->GetLeader() != PChar;
}

void dropPost(const uint32 fillerId, const Post& post)
{
    const auto partyId  = post.partyId;
    const auto leaderId = post.leaderId;
    if (partyId != 0)
    {
        const auto it = gByParty.find(partyId);
        if (it != gByParty.end() && it->second == fillerId)
        {
            gByParty.erase(it);
        }
    }
    gPost.erase(fillerId);
    gInviteTry.erase(leaderId);
    gInviteNext.erase(leaderId);
}

// SetLeader replaces the party id with the new leader's character id. The call, a miss, and the quiet follow that id.
void rekeyCall(Post& post, const uint32 partyId, const uint32 fillerId)
{
    if (post.partyId == 0 || partyId == 0 || post.partyId == partyId)
    {
        return;
    }
    const auto from = post.partyId;
    const auto it   = gByParty.find(from);
    if (it != gByParty.end() && it->second == fillerId)
    {
        gByParty.erase(it);
    }
    gByParty[partyId] = fillerId;
    if (gMissed.erase(from) > 0)
    {
        gMissed.insert(partyId);
    }
    const auto quiet = gQuietUntil.find(from);
    if (quiet != gQuietUntil.end())
    {
        const auto until = quiet->second;
        gQuietUntil.erase(quiet);
        gQuietUntil[partyId] = until;
    }
    post.partyId = partyId;
}

// The filler joined some other party. The one this call synced, if it is still there, is cleared. The current party is not.
void clearLeftParty(const Post& post, const CParty* current)
{
    if (!post.syncedByUs || post.partyId == 0)
    {
        return;
    }
    auto* PStored = zoneutils::GetChar(post.leaderId);
    if (PStored == nullptr || PStored->PParty == nullptr || PStored->PParty == current || PStored->PParty->GetPartyID() != post.partyId)
    {
        return;
    }
    if (PStored->PParty->GetSyncTarget() == nullptr)
    {
        return;
    }
    auto* PLeader = dynamic_cast<CCharEntity*>(PStored->PParty->GetLeader());
    if (PLeader == nullptr || !isPoolChar(PLeader->id) || partyHasRealPlayer(PLeader->PParty))
    {
        return;
    }
    PLeader->PParty->SetSyncTarget("", MsgStd::LevelSyncRemoveLeftParty);
}

void noteQuietKey(const uint32 key, const timer::time_point now)
{
    if (key == 0)
    {
        return;
    }
    gQuietUntil[key] = now + kRecallFor;
}

// One miss and two misses are the same 30 minutes. The leader id is stored as well as the party id:
// a pair that dissolves has no party id on the next ask, and the party id was this leader's character id.
void noteQuiet(const Post& post, const timer::time_point now)
{
    noteQuietKey(post.partyId, now);
    noteQuietKey(post.leaderId, now);
}

auto zoneClosed(const CCharEntity* PLeader) -> bool
{
    if (PLeader == nullptr || PLeader->loc.zone == nullptr || PLeader->inMogHouse() || PLeader->PBattlefield != nullptr)
    {
        return true;
    }
    const auto dest  = PLeader->getZone();
    auto*      PZone = zoneutils::GetZone(dest);
    if (PZone == nullptr)
    {
        return true;
    }
    const auto type = static_cast<uint16>(PZone->GetTypeMask());
    if ((type & static_cast<uint16>(xi::ZoneType::Instanced)) != 0)
    {
        return true;
    }
    // Sky and Sea are not exported. The same three zones each as skyZone and seaZone in bot_ai.cpp.
    if (dynamisZone(dest) || afterEra(static_cast<uint16>(dest)) || dest == xi::ZoneId::HallOfTheGods || dest == xi::ZoneId::RuaunGardens ||
        dest == xi::ZoneId::TheShrineOfRuavitau || dest == xi::ZoneId::Altaieu || dest == xi::ZoneId::GrandPalaceOfHuxzoi ||
        dest == xi::ZoneId::TheGardenOfRuhmet)
    {
        return true;
    }
    if (splitMode() && !zoneLocal(dest))
    {
        return true;
    }
    return false;
}

auto warpBlocked(Bot& bot, CCharEntity* PChar, const CCharEntity* PLeader, const xi::ZoneId dest) -> bool
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar))
    {
        return true;
    }
    if (PLeader != nullptr && zoneClosed(PLeader))
    {
        return true;
    }
    if (zoneutils::GetZone(dest) == nullptr)
    {
        return true;
    }
    if (splitMode() && !zoneLocal(dest))
    {
        return true;
    }
    return false;
}

void markHome(Bot& bot, CCharEntity* PChar)
{
    if (unblockGrantsOn() || PChar == nullptr || PChar->PAI == nullptr || PChar->isDead())
    {
        return;
    }
    if (PChar->loc.zone != nullptr && PChar->getZone() == xi::ZoneId::LowerJeuno)
    {
        gHome.erase(bot.charId);
        return;
    }
    gHome.insert(bot.charId);
    auto spot = reserveSpot();
    if (!spot)
    {
        return;
    }
    spot->x += static_cast<float>(bot.charId % 4) * 1.5f;
    setPartyMeet(bot, Place{ xi::ZoneId::LowerJeuno, *spot });
}

auto warpTo(Bot& bot, CCharEntity* PChar, const xi::ZoneId zone, const position_t& pos, const char* why) -> bool
{
    if (travel(PChar, zone, pos, "filler") != TravelResult::Moved)
    {
        return false;
    }
    ShowInfoFmt("bots: {} warped to {} (unblock: {})", bot.name, zoneName(zone), why);
    // The reserve warp home is not a post warp. The hour counts the ones that were trying to join.
    if (why != nullptr && std::strcmp(why, "filler") == 0)
    {
        ++gWarps;
    }
    return true;
}

auto leaderBot(std::vector<Bot>& online, const uint32 leaderId) -> Bot*
{
    for (auto& bot : online)
    {
        if (bot.charId == leaderId)
        {
            return &bot;
        }
    }
    return nullptr;
}

auto partyOf(const CCharEntity* PChar, const Post& post) -> CParty*
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    if (post.partyId != 0 && PChar->PParty->GetPartyID() != post.partyId)
    {
        return nullptr;
    }
    return PChar->PParty;
}

void clearSync(std::vector<Bot>& online, PacketSystem& packets, CCharEntity* PFiller, const Post& post)
{
    if (!post.syncedByUs)
    {
        return;
    }
    CParty* party = partyOf(PFiller, post);
    if (party == nullptr)
    {
        auto* PStored = zoneutils::GetChar(post.leaderId);
        if (PStored != nullptr && PStored->PParty != nullptr && (post.partyId == 0 || PStored->PParty->GetPartyID() == post.partyId))
        {
            party = PStored->PParty;
        }
    }
    if (party == nullptr || party->GetSyncTarget() == nullptr)
    {
        return;
    }
    if (post.partyId != 0 && party->GetPartyID() != post.partyId)
    {
        return;
    }
    auto* PLeader = dynamic_cast<CCharEntity*>(party->GetLeader());
    if (PLeader == nullptr)
    {
        return;
    }
    applySync(leaderBot(online, PLeader->id), PLeader, packets, "", false);
}

void finish(Bot& bot, std::vector<Bot>& online, PacketSystem& packets, const Post& post, const filler::Leave why, const bool announced, const timer::time_point now)
{
    if (why != filler::Leave::Stay)
    {
        if (announced)
        {
            ShowInfoFmt("bots: {} leaves {}'s party ({})", bot.name, post.leaderName, filler::leaveText(why));
        }
        else
        {
            ShowInfoFmt("bots: {} drops {}'s call ({})", bot.name, post.leaderName, filler::leaveText(why));
        }
    }
    if (why == filler::Leave::TwoHours)
    {
        noteQuiet(post, now);
    }
    auto* PChar = bot.entity();
    clearSync(online, packets, PChar, post);
    if (PChar != nullptr && PChar->PParty != nullptr && partyOf(PChar, post) != nullptr)
    {
        leaveParty(bot, packets);
    }
    dropPost(bot.charId, post);
    markHome(bot, bot.entity());
}

void noteGiveUp(const filler::GiveUp why)
{
    const auto idx = static_cast<std::size_t>(why);
    if (idx == 0 || idx >= gGiveUpN.size())
    {
        return;
    }
    ++gGiveUpN[idx];
}

// A posted filler does not head out, pick a camp, or walk a recruit line. The meet walk (grants off) stays.
// FILLER_HEAL_FIX, while Level Sync is on the filler. A rise in the synced level keeps the old MP number
// (CParty::RefreshSync does not even refresh the max), so the pool is recomputed and filled like a level-up.
// Once a minute at camp, the MP% goes into the hour line.
void healSynced(Bot& bot, CCharEntity* PChar, Post& post, const timer::time_point now)
{
    if (PChar->isDead())
    {
        return;
    }
    const auto level = PChar->GetMLevel();
    if (level != post.mpLevel)
    {
        PChar->UpdateHealth();
        const auto before = PChar->health.mp;
        if (filler::mpTopUp(post.mpLevel, level, before, PChar->GetMaxMP()))
        {
            PChar->health.mp = PChar->GetMaxMP();
            PChar->updatemask |= UPDATE_HP;
            ++gHeal.topUps;
            ShowInfoFmt("bots: filler {} MP filled at sync level {} ({} -> {}, was level {})", bot.name, static_cast<unsigned>(level), before, PChar->health.mp,
                        static_cast<unsigned>(post.mpLevel));
        }
        post.mpLevel = level;
    }
    if (now - post.mpLook < std::chrono::minutes(1))
    {
        return;
    }
    const auto camp = campSpot(PChar);
    if (!camp || distance(PChar->loc.p, *camp) > 20.0f)
    {
        return;
    }
    post.mpLook = now;
    gHeal.mpSum += PChar->GetMPP();
    ++gHeal.mpSamples;
}

void quietFillerTravel(Bot& bot, CCharEntity* PChar)
{
    bot.headingOut = false;
    bot.returnCamp.reset();
    bot.returnUntil = {};
    if (PChar == nullptr)
    {
        return;
    }
    const bool waiting = fillerOnCall(bot.charId) && !fillerAnnounced(bot.charId);
    const bool recruit = routeNamed(bot.charId, "recruit") || routeNamed(bot.charId, "camp");
    const bool follow  = waiting && (routeNamed(bot.charId, "pfollow") || routeNamed(bot.charId, "follow"));
    if (recruit || follow)
    {
        endRoute(bot.charId);
    }
    // In a party with grants on, the warp is the trip. A meet set on the join tick would walk a zone line beside it.
    if (PChar->PParty != nullptr && unblockGrantsOn())
    {
        clearPartyMeet(bot);
    }
}

void abandon(Bot& bot, std::vector<Bot>& online, PacketSystem& packets, const Post& post, const filler::GiveUp why, const timer::time_point now, const char* detail)
{
    if (why == filler::GiveUp::LevelSync && detail != nullptr && detail[0] != '\0')
    {
        ShowInfoFmt("bots: {} gives up {}'s party (level sync failed: {})", bot.name, post.leaderName, detail);
    }
    else
    {
        ShowInfoFmt("bots: {} gives up {}'s party ({})", bot.name, post.leaderName, filler::giveUpText(why));
    }
    noteGiveUp(why);
    // Every give-up is 30 minutes, including one warp and an invite that never landed. A forever miss
    // outlived the two-warp quiet, and a dissolved pair forgot the party id it was stored under.
    noteQuiet(post, now);
    finish(bot, online, packets, post, filler::Leave::Stay, false, now);
}

} // namespace

void flagFillers(std::vector<PoolEntry>& pool)
{
    if (!fillerBotsOn())
    {
        return;
    }
    {
        bots::BotDbTimer t;
        db::preparedStmt("ALTER TABLE bot_pool ADD COLUMN IF NOT EXISTS filler tinyint(1) unsigned NOT NULL DEFAULT 0");
    }

    struct Saved
    {
        uint8 job{};
        uint8 sub{};
        bool  subAllowed{};
        bool  flagged{};
    };
    std::map<uint32, Saved> saved;
    if (const auto rset = ([&]
                           {
                               bots::BotDbTimer t;
                               return db::preparedStmt("SELECT charid, job, card_job, card_subjob, filler FROM bot_pool WHERE enabled = 1 AND key_bot = 0");
                           }()))
    {
        while (rset->next())
        {
            Saved      row;
            const auto card = rset->get<uint8>("card_job");
            row.job         = card != 0 ? card : rset->get<uint8>("job");
            row.subAllowed  = !rset->isNull("card_subjob");
            row.sub         = row.subAllowed ? rset->get<uint8>("card_subjob") : 0;
            row.flagged     = rset->get<uint8>("filler") != 0;
            saved.emplace(rset->get<uint32>("charid"), row);
        }
    }

    const auto            citizens = citizenIds(pool);
    std::vector<filler::Card> cards;
    for (const auto& entry : pool)
    {
        const auto was = saved.find(entry.charId);
        filler::Card   card;
        card.id         = entry.charId;
        card.name       = entry.name;
        card.main       = was == saved.end() ? entry.job : was->second.job;
        card.sub        = was == saved.end() ? 0 : was->second.sub;
        card.subAllowed = was != saved.end() && was->second.subAllowed;
        card.sage       = entry.sage;
        card.crafter    = entry.crafter != 0;
        card.key        = entry.keyBot;
        card.cohort     = entry.cohort;
        card.flagged    = was != saved.end() && was->second.flagged;
        if (citizens.contains(entry.charId))
        {
            card.cohort = 1;
        }
        cards.push_back(std::move(card));
    }

    const auto flagged = filler::flagCards(cards, static_cast<std::size_t>(fillerBotsOnline()));
    if (!flagged.release.empty())
    {
        bots::BotDbTimer t;
        db::transaction([&]() {
            db::executeBulk("UPDATE bot_pool SET filler = 0 WHERE charid = ?", flagged.release, [](const uint32 id) { return std::make_tuple(id); });
        });
        for (const auto id : flagged.release)
        {
            // 0 deletes the row. A later flag runs setup again instead of trusting a stale WHM.
            charutils::SetCharVar(id, "filler-ready", 0);
            gReady.erase(id);
        }
        ShowInfoFmt("bots: {} filler rows released", flagged.release.size());
    }
    bool stampedOk = flagged.stamp.empty();
    if (!flagged.stamp.empty())
    {
        stampedOk = [&]
        {
            bots::BotDbTimer t;
            return db::transaction([&]() {
                db::executeBulk("UPDATE bot_pool SET filler = 1 WHERE charid = ? AND key_bot = 0", flagged.stamp,
                                [](const uint32 id) { return std::make_tuple(id); });
            });
        }();
        if (!stampedOk)
        {
            ShowErrorFmt("bots: could not flag fillers");
        }
    }

    std::set<uint32> released(flagged.release.begin(), flagged.release.end());
    std::set<uint32> stamped(stampedOk ? flagged.stamp.begin() : flagged.stamp.end(), flagged.stamp.end());
    gChars.clear();
    std::size_t count = 0;
    for (auto& entry : pool)
    {
        const auto was = saved.find(entry.charId);
        const bool had = was != saved.end() && was->second.flagged && !released.contains(entry.charId);
        entry.filler    = had || stamped.contains(entry.charId);
        if (!entry.filler)
        {
            continue;
        }
        gChars.insert(entry.charId);
        ++count;
        if (stamped.contains(entry.charId))
        {
            ShowInfoFmt("bots: filler {} (card job {})", entry.name, static_cast<int>(was == saved.end() ? entry.job : was->second.job));
        }
    }
    const auto want = static_cast<std::size_t>(fillerBotsOnline());
    if (count < want)
    {
        ShowWarningFmt("bots: {} fillers flagged, FILLER_BOTS_ONLINE wants {} (no more WHM cards in the pool)", count, want);
    }
}

auto isFillerChar(const uint32 charId) -> bool
{
    return gChars.contains(charId);
}

auto fillerBot(const Bot& bot) -> bool
{
    return fillerBotsOn() && isFillerChar(bot.charId);
}

auto fillerServing(const uint32 leaderId) -> bool
{
    for (const auto& [id, post] : gPost)
    {
        (void)id;
        if (post.leaderId == leaderId)
        {
            return true;
        }
    }
    return false;
}

auto fillerUnsynced(const CBattleEntity* member) -> bool
{
    if (member == nullptr || !fillerBotsOn() || !isFillerChar(member->id))
    {
        return false;
    }
    const auto* PChar = dynamic_cast<const CCharEntity*>(member);
    if (PChar == nullptr || PChar->StatusEffectContainer == nullptr)
    {
        return true;
    }
    return !PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
}

auto memberBandLevel(const CBattleEntity* member) -> std::optional<int>
{
    if (member == nullptr || fillerUnsynced(member))
    {
        return std::nullopt;
    }
    return static_cast<int>(member->GetMLevel());
}

auto fillerHeadingHome(const uint32 charId) -> bool
{
    return gHome.contains(charId);
}

auto fillerSyncedCall(const Bot& bot) -> bool
{
    const auto it = gPost.find(bot.charId);
    if (it == gPost.end() || !it->second.syncedByUs)
    {
        return false;
    }
    const auto* PChar = bot.entity();
    return PChar != nullptr && PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
}

auto fillerAnnounced(const uint32 fillerId) -> bool
{
    const auto it = gPost.find(fillerId);
    return it != gPost.end() && it->second.announced != timer::time_point{};
}

auto fillerLoginPlace(const std::vector<Bot>& online) -> std::optional<Place>
{
    auto spot = reserveSpot();
    if (!spot)
    {
        return std::nullopt;
    }
    int here = 0;
    for (const auto& bot : online)
    {
        const auto* PChar = bot.entity();
        if (!fillerBot(bot) || PChar == nullptr)
        {
            continue;
        }
        const auto zone = PChar->loc.zone != nullptr ? PChar->getZone() : PChar->loc.destination;
        if (zone == xi::ZoneId::LowerJeuno)
        {
            ++here;
        }
    }
    spot->x += static_cast<float>(here) * 1.5f;
    return Place{ xi::ZoneId::LowerJeuno, *spot };
}

auto fillerInviteFrom(const uint32 fillerId, const uint32 fromId) -> bool
{
    const auto it = gPost.find(fillerId);
    return it != gPost.end() && it->second.leaderId == fromId;
}

auto fillerOnCall(const uint32 fillerId) -> bool
{
    return gPost.contains(fillerId);
}

void fillerForget(const uint32 charId)
{
    const auto it = gPost.find(charId);
    if (it == gPost.end())
    {
        gHome.erase(charId);
        return;
    }
    const auto post = it->second;
    if (post.syncedByUs && post.partyId != 0)
    {
        auto* PStored = zoneutils::GetChar(post.leaderId);
        if (PStored != nullptr && PStored->PParty != nullptr && PStored->PParty->GetPartyID() == post.partyId && PStored->PParty->GetSyncTarget() != nullptr)
        {
            auto* PLeader = dynamic_cast<CCharEntity*>(PStored->PParty->GetLeader());
            if (PLeader != nullptr && isPoolChar(PLeader->id) && !partyHasRealPlayer(PLeader->PParty))
            {
                PLeader->PParty->SetSyncTarget("", MsgStd::LevelSyncRemoveLeftParty);
            }
        }
    }
    dropPost(charId, post);
    gHome.erase(charId);
}

void fillerSupply(Bot& bot, sol::state& lua, const timer::time_point tick)
{
    if (!fillerBot(bot))
    {
        return;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return;
    }
    if (gReady.contains(bot.charId))
    {
        return;
    }
    if (const auto wait = gSetupNext.find(bot.charId); wait != gSetupNext.end() && tick < wait->second)
    {
        return;
    }
    if (charutils::GetCharVar(PChar, "filler-ready") != 0)
    {
        const auto cap = levelCap();
        if (PChar->GetMJob() == xi::Job::WHM && PChar->GetMLevel() >= cap)
        {
            gReady.insert(bot.charId);
            return;
        }
        charutils::SetCharVar(PChar, "filler-ready", 0);
    }

    const auto cap      = levelCap();
    const bool raiseJob = PChar->GetMJob() != xi::Job::WHM;
    const bool clearSub = PChar->GetSJob() == xi::Job::WHM;
    const bool raiseCap = PChar->jobs.genkai < cap;
    const bool raiseLvl = PChar->GetMLevel() < cap || raiseJob;
    if (raiseJob || clearSub || raiseCap || raiseLvl)
    {
        std::string script = fmt::format("local p = GetPlayerByID({})\nif p == nil then return end\n", PChar->id);
        if (clearSub)
        {
            script += "p:changesJob(0)\n";
        }
        if (raiseJob)
        {
            script += "p:changeJob(3)\n";
        }
        if (raiseCap)
        {
            script += fmt::format("p:setLevelCap({})\n", static_cast<unsigned>(cap));
        }
        if (raiseLvl)
        {
            script += fmt::format("p:setLevel({})\n", static_cast<unsigned>(cap));
        }
        gSetupNext[bot.charId] = tick + kRetry;
        const auto result = lua.safe_script(script, sol::script_pass_on_error);
        if (!result.valid())
        {
            const sol::error err = result;
            ShowErrorFmt("bots: filler setup for {} failed: {}", bot.name, err.what());
            return;
        }
        if (raiseJob && PChar->GetMJob() == xi::Job::WHM)
        {
            ShowInfoFmt("bots: {} granted WHM (unblock: filler setup)", bot.name);
        }
        if (raiseLvl && PChar->GetMLevel() >= cap)
        {
            ShowInfoFmt("bots: {} granted level {} (unblock: filler setup)", bot.name, static_cast<unsigned>(PChar->GetMLevel()));
        }
    }
    if (PChar->GetMJob() != xi::Job::WHM || PChar->GetMLevel() < cap)
    {
        return;
    }
    teachSpells(PChar);
    askRegear(bot, "filler", 1);
    charutils::SetCharVar(PChar, "filler-ready", 1);
    gReady.insert(bot.charId);
    ShowInfoFmt("bots: filler {} ready (WHM {})", bot.name, static_cast<unsigned>(PChar->GetMLevel()));
}

auto fillerConsider(Bot& leader, PacketSystem& packets, const timer::time_point now, const bool lowHealer, const bool disbandingShort) -> bool
{
    if (!fillerBotsOn() || !zoneLocal(xi::ZoneId::LowerJeuno))
    {
        return false;
    }
    auto* PChar = leader.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr || PChar->PAI == nullptr || PChar->isDead())
    {
        return false;
    }
    const uint32 partyId = PChar->PParty != nullptr ? PChar->PParty->GetPartyID() : 0;
    if (const auto tried = gInviteTry.find(leader.charId); tried != gInviteTry.end())
    {
        const bool timedOut   = now - tried->second.at >= kInviteFor;
        const bool otherParty = tried->second.partyId != partyId;
        if (timedOut || otherParty)
        {
            if (timedOut && !otherParty && tried->second.fillerId != 0)
            {
                const auto why = tried->second.sent ? filler::GiveUp::InviteRefused : filler::GiveUp::InviteNeverSent;
                std::string who = std::to_string(tried->second.fillerId);
                if (const auto* PWho = zoneutils::GetChar(tried->second.fillerId); PWho != nullptr)
                {
                    who = PWho->getName();
                }
                ShowInfoFmt("bots: {} gives up {}'s party ({})", who, leader.name, filler::giveUpText(why));
                noteGiveUp(why);
                // Same 30 minutes as a warp that missed. Returning keeps this call from inviting again.
                noteQuietKey(partyId, now);
                noteQuietKey(leader.charId, now);
                gInviteTry.erase(tried);
                gInviteNext.erase(leader.charId);
                return false;
            }
            gInviteTry.erase(tried);
            gInviteNext.erase(leader.charId);
        }
    }

    Post* open = nullptr;
    if (partyId != 0)
    {
        const auto it = gByParty.find(partyId);
        if (it != gByParty.end())
        {
            const auto post = gPost.find(it->second);
            if (post != gPost.end())
            {
                open = &post->second;
            }
        }
    }
    if (open == nullptr)
    {
        for (auto& [id, post] : gPost)
        {
            (void)id;
            if (post.partyId == 0 && post.leaderId == leader.charId)
            {
                open = &post;
                break;
            }
        }
    }
    if (open != nullptr)
    {
        const bool coming = open->announced == timer::time_point{};
        if (disbandingShort)
        {
            return filler::shortDisbandHeld(coming);
        }
        return filler::blocksOtherRecruit(coming);
    }

    if (botCohort(leader) != 0)
    {
        return false;
    }
    if (PChar->PParty != nullptr)
    {
        auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
        if (PLead == nullptr || !isPoolChar(PLead->id) || partyHasRealPlayer(PChar->PParty))
        {
            return false;
        }
    }
    bool realOut = realWaiting(leader);
    if (!realOut)
    {
        for (const auto& held : leader.heldJoins)
        {
            if (!isPoolChar(held.first))
            {
                realOut = true;
                break;
            }
        }
    }
    if (!realOut)
    {
        for (const auto id : realPlayerIds(PChar->getZone()))
        {
            const auto* who = zoneutils::GetChar(id);
            if (who != nullptr && who->InvitePending.entity.UniqueNo == leader.charId)
            {
                realOut = true;
                break;
            }
        }
    }
    if (realOut || zoneClosed(PChar))
    {
        return false;
    }

    const auto need = filler::fillerNeed(lowHealer, disbandingShort);
    if (need == filler::Need::None)
    {
        return false;
    }
    // A dissolved pair has party id 0, and the quiet was stored on the leader. Check both.
    const auto quietBlocks = [&](const uint32 key) -> bool
    {
        if (key == 0)
        {
            return false;
        }
        const auto quiet = gQuietUntil.find(key);
        if (quiet == gQuietUntil.end())
        {
            return false;
        }
        if (now < quiet->second)
        {
            return true;
        }
        gQuietUntil.erase(quiet);
        return false;
    };
    if (quietBlocks(partyId) || quietBlocks(leader.charId))
    {
        return false;
    }

    const int  members = PChar->PParty != nullptr ? static_cast<int>(PChar->PParty->members.size()) : 1;
    const bool seat    = filler::seatForFiller(members, partySwapHolds(leader.charId, now), false);
    const bool syncOk  = settings::get<bool>("map.LEVEL_SYNC_ENABLE") && filler::syncLevelOk(highestHere(PChar));
    const bool needs   = !filler::gainedRealHealer(healersOf(PChar));
    filler::RequestFacts facts;
    facts.need        = need;
    facts.seatOk      = seat;
    facts.syncOk      = syncOk;
    facts.needsHealer = needs;
    if (!filler::mayRequestParty(facts))
    {
        gInviteTry.erase(leader.charId);
        gInviteNext.erase(leader.charId);
        return false;
    }

    const auto cap = levelCap();
    std::vector<filler::Choice> choices;
    for (const auto id : gChars)
    {
        auto* who = zoneutils::GetChar(id);
        if (who == nullptr || who->loc.zone == nullptr)
        {
            continue;
        }
        const bool alive = who->PAI != nullptr && !who->isDead();
        filler::Choice choice;
        choice.id   = id;
        choice.name = who->getName();
        choice.free = gReady.contains(id) && !kazhamRideBusy(id) && who->PParty == nullptr && !gPost.contains(id) && alive && !charZoning(who) &&
                      who->status == xi::Status::Normal && !who->isInEvent() && who->GetMJob() == xi::Job::WHM && who->GetMLevel() >= cap;
        const auto pending = who->InvitePending.entity.UniqueNo;
        choice.realInvite = pending != 0 && !isPoolChar(pending);
        choice.inZone     = who->getZone() == PChar->getZone();
        choices.push_back(std::move(choice));
    }
    const auto picked = filler::pickFiller(choices);
    if (!picked)
    {
        gInviteTry.erase(leader.charId);
        gInviteNext.erase(leader.charId);
        if (gRefused.insert(leader.charId).second)
        {
            ++gRefusedN;
        }
        return false;
    }
    auto* PFiller = zoneutils::GetChar(*picked);
    if (PFiller == nullptr)
    {
        return false;
    }
    if (const auto wait = gInviteNext.find(leader.charId); wait != gInviteNext.end() && now < wait->second)
    {
        const auto started = gInviteTry.find(leader.charId);
        return started != gInviteTry.end() && now - started->second.at < kInviteFor;
    }
    const auto targ = PFiller->getZone() == PChar->getZone() ? PFiller->targid : static_cast<uint16>(0);
    const auto sent = inviteChar(leader, packets, *picked, targ);
    PFiller         = zoneutils::GetChar(*picked);
    // solicit returns true once the packet is sent. A refusal (Level Sync still on the filler) never sets InvitePending.
    const bool pending = sent && PFiller != nullptr && PFiller->InvitePending.entity.UniqueNo == leader.charId;
    if (!pending)
    {
        auto& tried = gInviteTry[leader.charId];
        if (tried.at == timer::time_point{})
        {
            tried.at      = now;
            tried.partyId = partyId;
        }
        tried.fillerId = *picked;
        if (sent)
        {
            tried.sent = true;
        }
        gInviteNext[leader.charId] = now + kRetry;
        return now - tried.at < kInviteFor;
    }

    Post post;
    post.partyId    = partyId;
    post.leaderId   = leader.charId;
    post.leaderName = leader.name;
    post.avg        = partyAvg(PChar);
    post.asked      = now;
    gPost.emplace(*picked, post);
    gHome.erase(*picked);
    if (partyId != 0)
    {
        gByParty.emplace(partyId, *picked);
    }
    gInviteTry.erase(leader.charId);
    gInviteNext.erase(leader.charId);
    gRefused.erase(leader.charId);
    ++gRequests;
    recruitInvited(leader.charId, now);
    return true;
}

void fillerHold(Bot& bot, PacketSystem& /*packets*/, CCharEntity* PChar, const timer::time_point tick)
{
    if (PChar == nullptr)
    {
        return;
    }
    if (bot.activity != Activity::None)
    {
        stopActivity(bot, tick, "filler");
    }
    if (bot.partyMeet && !fillerOnCall(bot.charId) && !fillerHeadingHome(bot.charId))
    {
        clearPartyMeet(bot);
    }
    bot.headingOut = false;
    bot.returnCamp.reset();
    bot.returnUntil = {};
    if (routeActive(bot.charId))
    {
        endRoute(bot.charId);
    }
    bots::stand(PChar);
}

void fillerRelease(std::vector<Bot>& online, Bot& bot, PacketSystem& packets, const timer::time_point now)
{
    const auto it = gPost.find(bot.charId);
    if (it == gPost.end())
    {
        return;
    }
    const bool announced = it->second.announced != timer::time_point{};
    finish(bot, online, packets, it->second, filler::Leave::LeftMap, announced, now);
}

void fillerMaintain(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    if (!fillerBotsOn())
    {
        return;
    }
    for (auto& bot : online)
    {
        if (!fillerBot(bot))
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr)
        {
            continue;
        }
        // Idle, on the way, or heading home: no head-out, camp, or recruit walk. Think still follows once they are healing.
        quietFillerTravel(bot, PChar);
        const auto it = gPost.find(bot.charId);
        if (it == gPost.end())
        {
            if (PChar->loc.zone == nullptr || charZoning(PChar))
            {
                continue;
            }
            if (PChar->PParty != nullptr)
            {
                auto* PLead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
                if (PLead != nullptr && isPoolChar(PLead->id) && !partyHasRealPlayer(PChar->PParty))
                {
                    ShowInfoFmt("bots: {} leaves {}'s party (lost the call)", bot.name, PLead->getName());
                    leaveParty(bot, packets);
                }
                continue;
            }
            if (PChar->InvitePending.entity.UniqueNo != 0)
            {
                continue;
            }
            if (PChar->PAI == nullptr || PChar->isDead())
            {
                continue;
            }
            if (PChar->getZone() == xi::ZoneId::LowerJeuno)
            {
                gHome.erase(bot.charId);
                continue;
            }
            if (!unblockGrantsOn())
            {
                markHome(bot, PChar);
                continue;
            }
            const auto wait = gHomeNext.find(bot.charId);
            if (wait != gHomeNext.end() && now < wait->second)
            {
                continue;
            }
            if (warpBlocked(bot, PChar, nullptr, xi::ZoneId::LowerJeuno))
            {
                continue;
            }
            gHomeNext[bot.charId] = now + kRetry;
            auto spot = reserveSpot();
            if (!spot)
            {
                continue;
            }
            spot->x += static_cast<float>(bot.charId % 4) * 1.5f;
            warpTo(bot, PChar, xi::ZoneId::LowerJeuno, *spot, "filler reserve");
            continue;
        }

        auto& post = it->second;
        const auto pending = PChar->InvitePending.entity.UniqueNo;
        const bool realInvite = pending != 0 && !isPoolChar(pending);
        if (realInvite)
        {
            if (fillerSyncedCall(bot))
            {
                declineInvite(bot, packets);
                continue;
            }
            const bool announced = post.announced != timer::time_point{};
            finish(bot, online, packets, post, filler::Leave::RealInvite, announced, now);
            continue;
        }

        const bool announced = post.announced != timer::time_point{};
        // The zone-in party gap is Status::Normal with PParty still null. That is not "out of the party".
        const bool zoning = charZoning(PChar) || partyGapOpen(PChar->id);
        if (PChar->PParty != nullptr && !zoning && PChar->PParty->GetLeader() == PChar)
        {
            if (!handFillerLead(bot, packets, PChar))
            {
                finish(bot, online, packets, post, filler::Leave::TookLead, announced, now);
                continue;
            }
        }
        if (PChar->PParty != nullptr)
        {
            const auto partyId  = PChar->PParty->GetPartyID();
            auto*      PLead    = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
            const bool realLead = PLead != nullptr && !isPoolChar(PLead->id);
            const bool realMember = partyHasRealPlayer(PChar->PParty);
            if (post.partyId == 0)
            {
                post.partyId = partyId;
                if (partyId != 0)
                {
                    gByParty[partyId] = bot.charId;
                }
            }
            else if (post.partyId != partyId)
            {
                // Same party after a lead pass: the id is the new leader's character id. A different party is cleared below.
                clearLeftParty(post, PChar->PParty);
                rekeyCall(post, partyId, bot.charId);
            }
            if (!realLead && !realMember && PLead != nullptr && PLead->id != post.leaderId)
            {
                post.leaderId   = PLead->id;
                post.leaderName = PLead->getName();
            }
            if (realLead || realMember)
            {
                finish(bot, online, packets, post, filler::Leave::RealParty, announced, now);
                continue;
            }
            if (splitMode() && PLead != nullptr && PLead->loc.zone != nullptr && !zoneLocal(PLead->getZone()))
            {
                finish(bot, online, packets, post, filler::Leave::LeftMap, announced, now);
                continue;
            }
        }
        if (splitMode() && PChar->requestedZoneChange && static_cast<uint16>(PChar->loc.destination) != 0 && !zoneLocal(PChar->loc.destination))
        {
            finish(bot, online, packets, post, filler::Leave::LeftMap, announced, now);
            continue;
        }
        if (PChar->PParty == nullptr)
        {
            if (zoning)
            {
                continue;
            }
            // Already healing, and the party dropped. The 30s wait is the old "party ended" line.
            if (announced)
            {
                if (post.partyGone == timer::time_point{})
                {
                    post.partyGone = now;
                    continue;
                }
                if (now - post.partyGone >= kGoneFor)
                {
                    finish(bot, online, packets, post, filler::Leave::PartyEnded, true, now);
                }
                continue;
            }
        }
        else
        {
            post.partyGone = {};
            if (filler::gainedRealHealer(healersOf(PChar)))
            {
                finish(bot, online, packets, post, filler::Leave::RealHealer, announced, now);
                continue;
            }
            if (announced && now - post.announced >= kFillFor)
            {
                finish(bot, online, packets, post, filler::Leave::TwoHours, true, now);
                continue;
            }
        }

        CCharEntity* PLeader = nullptr;
        if (PChar->PParty != nullptr)
        {
            PLeader = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
        }
        else if (auto* known = leaderBot(online, post.leaderId); known != nullptr)
        {
            PLeader = known->entity();
        }
        else if (post.leaderLook == timer::time_point{} || now - post.leaderLook >= kLeaderLook)
        {
            post.leaderLook = now;
            PLeader         = zoneutils::GetChar(post.leaderId);
        }
        const bool leaderZone = PLeader != nullptr && PLeader->loc.zone != nullptr && PChar->loc.zone != nullptr;
        const bool sameZone   = leaderZone && PChar->getZone() == PLeader->getZone();
        if (sameZone && !zoning)
        {
            if (post.zoneSince == timer::time_point{})
            {
                post.zoneSince = now;
            }
        }
        else
        {
            post.zoneSince = {};
        }

        filler::TravelFacts facts;
        facts.inParty  = PChar->PParty != nullptr;
        facts.sameZone = sameZone;
        facts.zoning   = zoning;
        facts.healing  = announced;
        facts.syncOn   = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
        facts.warps    = post.warps;
        // Zoning, or the zone-in gap: PParty is null and that is not a disband. A null leader is the same hold.
        const bool leaderZoning = PLeader != nullptr && (charZoning(PLeader) || partyGapOpen(PLeader->id));
        facts.leaderClosed      = PLeader != nullptr && PLeader->loc.zone != nullptr && !leaderZoning && zoneClosed(PLeader);
        facts.leaderUnknown     = PLeader == nullptr || leaderZoning;
        facts.settleDone   = post.zoneSince != timer::time_point{} && now - post.zoneSince >= kSyncSettle;
        facts.stalled      = !announced && post.asked != timer::time_point{} && now - post.asked >= kArriveFor;
        facts.acceptMissed = post.warps == 0 && pending == 0 && post.asked != timer::time_point{} && now - post.asked >= kRetry;
        if (!facts.inParty && !zoning)
        {
            if (PLeader == nullptr)
            {
                // Off the zone list for a zone load, or logged out. One tick is not a disband.
                if (post.partyGone == timer::time_point{})
                {
                    post.partyGone = now;
                }
                else if (now - post.partyGone >= kGoneFor)
                {
                    facts.partyGone = true;
                }
            }
            else
            {
                post.partyGone = {};
                if (!leaderZoning && post.partyId != 0 && (PLeader->PParty == nullptr || PLeader->PParty->GetPartyID() != post.partyId))
                {
                    facts.partyGone = true;
                }
                else if (PLeader->PParty != nullptr && static_cast<int>(PLeader->PParty->members.size()) >= filler::kPartySeats)
                {
                    facts.partyFull = true;
                }
            }
        }
        const bool origin = PLeader != nullptr && PLeader->loc.p.x == 0.0f && PLeader->loc.p.z == 0.0f;
        facts.canWarp     = unblockGrantsOn() && leaderZone && !leaderZoning && !origin && now >= post.nextWarp &&
                        !warpBlocked(bot, PChar, PLeader, PLeader->getZone());

        const auto choice = filler::travelOf(facts);
        if (choice.step == filler::Travel::GiveUp)
        {
            const char* detail = nullptr;
            if (choice.why == filler::GiveUp::LevelSync)
            {
                detail = post.syncDetail;
                if (detail == nullptr || detail[0] == '\0')
                {
                    detail = "did not land";
                }
            }
            abandon(bot, online, packets, post, choice.why, now, detail);
            continue;
        }
        if (choice.step == filler::Travel::Warp)
        {
            post.nextWarp = now + kRetry;
            auto at       = PLeader->loc.p;
            at.x += 2.0f;
            if (warpTo(bot, PChar, PLeader->getZone(), at, "filler"))
            {
                ++post.warps;
            }
            continue;
        }
        if (!facts.inParty || PLeader == nullptr || !leaderZone)
        {
            continue;
        }
        if (!sameZone)
        {
            // Grants off: walk. Grants on and cooling down: stand. A healing filler follows in think, and is not warped again.
            if (!announced && !unblockGrantsOn() && !zoning && (PChar->PAI == nullptr || !PChar->isDead()))
            {
                if (!bot.partyMeet.has_value() || bot.partyMeet->zone != PLeader->getZone())
                {
                    setPartyMeet(bot, Place{ PLeader->getZone(), PLeader->loc.p });
                }
            }
            continue;
        }

        // A closed zone is a hold. Syncing into a battlefield or a Mog House is what the server refuses.
        if (!facts.leaderClosed && PLeader->PParty != nullptr)
        {
            filler::SyncFacts seen;
            seen.enabled          = settings::get<bool>("map.LEVEL_SYNC_ENABLE");
            seen.leaderPresent    = PLeader->PParty->GetLeader() == PLeader;
            seen.fillerInZone     = true;
            seen.fillerZoning     = zoning;
            seen.fillerDisappear  = PChar->status == xi::Status::Disappear;
            seen.fillerHasEffect  = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
            seen.partySynced      = PLeader->PParty->GetSyncTarget() != nullptr;
            bool wearOff          = false;
            seen.block            = partyBlock(PLeader->PParty, wearOff);
            seen.wearOff          = wearOff;
            auto* designee        = pickDesignee(PLeader);
            if (designee != nullptr)
            {
                seen.designeeLevel = static_cast<int>(designee->GetMLevel());
                if (designee->loc.zone == nullptr || designee->getZone() != PLeader->getZone())
                {
                    seen.designeeOtherArea = true;
                }
            }
            else if (seen.partySynced)
            {
                auto* target = dynamic_cast<CCharEntity*>(PLeader->PParty->GetSyncTarget());
                if (target != nullptr && (target->loc.zone == nullptr || target->getZone() != PLeader->getZone()))
                {
                    seen.designeeOtherArea = true;
                }
            }
            // Zone-out drops a sync we set. The first retry is not held for the 30s backoff.
            if (post.syncedByUs && !seen.partySynced && !seen.fillerHasEffect && !post.resyncDue)
            {
                post.nextSync  = now;
                post.resyncDue = true;
            }
            const auto decided = filler::syncOf(seen);
            if (decided.step == filler::SyncStep::GiveUp)
            {
                post.syncDetail = filler::syncFailText(decided.why, decided.block);
                // Already healing: a later block (a battlefield, a cap zone) is a retry, not a drop.
                if (!announced)
                {
                    abandon(bot, online, packets, post, filler::GiveUp::LevelSync, now, post.syncDetail);
                    continue;
                }
            }
            if (decided.step == filler::SyncStep::Hold && seen.wearOff)
            {
                post.syncDetail = "wearing off";
            }
            if ((decided.step == filler::SyncStep::Apply || decided.step == filler::SyncStep::Resync) && designee != nullptr && now >= post.nextSync)
            {
                const bool sameTarget = seen.partySynced && PLeader->PParty->GetSyncTarget() == designee;
                if (sameTarget)
                {
                    includeInSync(PChar, designee);
                }
                else if (isPoolChar(PLeader->id) && !partyHasRealPlayer(PLeader->PParty))
                {
                    // Drop the target before deleting effects. onEffectLose on the designee would
                    // start a wear-off, and SetSyncTarget will not turn sync back on during that.
                    if (seen.partySynced)
                    {
                        PLeader->PParty->DisableSync();
                    }
                    clearZeroSync(PLeader->PParty);
                    applySync(leaderBot(online, PLeader->id), PLeader, packets, designee->getName(), true);
                }
                const bool landed = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
                if (PLeader->PParty != nullptr && PLeader->PParty->GetSyncTarget() != nullptr)
                {
                    post.syncedByUs = true;
                    post.resyncDue  = false;
                }
                if (!landed)
                {
                    post.syncDetail = "the server refused";
                    post.nextSync   = now + kRetry;
                }
            }
        }
        const bool synced = PChar->StatusEffectContainer != nullptr && PChar->StatusEffectContainer->HasStatusEffect(xi::StatusEffect::LevelSync);
        if (synced && fillerHealFixOn())
        {
            healSynced(bot, PChar, post, now);
        }
        if (!announced && synced)
        {
            post.announced = now;
            gArriveSec += std::chrono::duration_cast<std::chrono::seconds>(now - post.asked).count();
            ++gArrivals;
            ++gJoins;
            ShowInfoFmt("bots: {} fills {} for {}'s party (avg {})", bot.name, filler::roleName(filler::Need::LowHealer), post.leaderName, post.avg);
        }
    }
}

void fillerNoteCureSkip(const uint32 charId, const bool reserveHeld)
{
    const auto who = isFillerChar(charId) ? 0 : 1;
    if (reserveHeld)
    {
        ++gHeal.reserve[who];
    }
    else
    {
        ++gHeal.noMp[who];
    }
}

void fillerHour(const timer::time_point now, const std::vector<Bot>& online)
{
    if (!fillerBotsOn())
    {
        return;
    }
    if (gHour == timer::time_point{})
    {
        gHour = now;
        return;
    }
    if (now - gHour < std::chrono::hours(1))
    {
        return;
    }
    std::vector<filler::Snap> snaps;
    int                       on = 0;
    for (const auto& bot : online)
    {
        if (!fillerBot(bot))
        {
            continue;
        }
        ++on;
        filler::Snap snap;
        const auto*  who = bot.entity();
        snap.inParty = who != nullptr && who->PParty != nullptr;
        const auto posted = gPost.find(bot.charId);
        snap.onPost       = posted != gPost.end();
        snap.announced    = posted != gPost.end() && posted->second.announced != timer::time_point{};
        snaps.push_back(snap);
    }
    const auto tally = filler::tallySnaps(snaps);
    int        gave  = 0;
    for (const auto count : gGiveUpN)
    {
        gave += count;
    }
    filler::CensusNums nums;
    nums.online     = on;
    nums.busy       = tally.busy;
    nums.posted     = tally.posted;
    nums.requests   = gRequests;
    nums.refused    = gRefusedN;
    nums.warps      = gWarps;
    nums.joins      = gJoins;
    nums.gaveUp     = gave;
    nums.top        = filler::giveUpText(filler::topGiveUp(gGiveUpN));
    nums.haveArrive = gArrivals > 0;
    nums.arriveMin  = filler::avgArriveMin(gArriveSec, gArrivals);
    ShowInfoFmt("bots: {}", filler::censusLine(nums));
    gRequests  = 0;
    gRefusedN  = 0;
    gArrivals  = 0;
    gArriveSec = 0;
    gWarps     = 0;
    gJoins     = 0;
    if (fillerHealFixOn())
    {
        ShowInfoFmt("bots: {}", filler::healLine(gHeal));
    }
    gHeal = filler::HealNums{};
    gGiveUpN.fill(0);
    gRefused.clear();
    gHour = now;
}

} // namespace bots
