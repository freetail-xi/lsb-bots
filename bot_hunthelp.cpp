//
// A real player asks for help with a notorious monster. Hunt members in the zone
// (and, for a shout or yell, in a neighbouring zone) party up, walk to the
// placeholders, and fight the pop with them. HUNT_HELP false does none of this.
//

#include "bots.h"

#include "bot_harem_data.h"
#include "bot_hunt_scan.h"
#include "bot_order_help.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/enums/chat_message_type.h"
#include "map/packets/c2s/0x042_trophy_absence.h"
#include "map/utils/itemutils.h"
#include "map/party.h"
#include "map/spawn_slot.h"
#include "map/treasure_pool.h"
#include "map/utils/zoneutils.h"

#include <limits>
#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <ranges>
#include <string>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

constexpr auto kHelpFor = std::chrono::minutes(90);
constexpr auto kSageFor = std::chrono::hours(2); // SG: a Sage leaves after 2 hours
constexpr float kTogether = 40.0f;
constexpr float kEngage  = 25.0f;

struct Target
{
    std::string name;
    uint16      zone{};
    uint32      nmId{};
    uint8       minLevel{};
    uint8       maxLevel{};
    uint8       bandLo{};
    uint8       bandHi{};
    bool        lottery{};
};

struct Help
{
    uint32            playerId{};
    std::string       playerName;
    std::string       nmName;
    uint16            zone{};
    uint32            nmId{};
    uint8             minLevel{};
    uint8             maxLevel{};
    uint8             bandLo{};
    uint8             bandHi{};
    bool              lottery{};
    bool              lead{};
    bool              spoken{};
    bool              paused{};
    bool              joined{};
    bool              fullSaid{};
    bool              popSaid{}; // the NM-is-up callout for this pop; cleared once it is gone
    bool              bye{};
    bool              sage{};   // SG: a Sage's row. It runs while SAGE_BOTS is on, whatever HUNT_HELP says
    bool              follow{}; // SG: walk with the player and fight their target (quest, mission, escort), no camp
    timer::time_point askedAt{};
    timer::time_point routeAfter{};
    uint32            brought[2]{};
    timer::time_point broughtAt[2]{}; // HUNTHELP_FIX: when that slot was filled. A re-invite waits 30s.
    timer::time_point leftAt{};
    timer::time_point until{};
    // HUNTHELP_FIX. Unused while the switch is off.
    std::string       asked;
    std::string       where;
    uint8             replyKind{};
    bool              inviteNow{};
    bool              inviteSent{};
    bool              inviteWhySaid{};
    timer::time_point offeredAt{};
    timer::time_point goneAt{};
    timer::time_point lookAt{};
    timer::time_point sessionLook{};
    timer::time_point statusAt{};
    timer::time_point cannotLog{};
    timer::time_point backAt{}; // seen again after a zone gap; the party list reloads a few seconds later
    bool              inviteLive{}; // InvitePending was ours, so a later clear is a decline
    std::string       heldWhy;      // last "hunt help held" reason, so the log happens once
    bool              heldTold{};   // the player heard that reason; a miss is retried when they are back
    bool              phCamp{};     // HUNTHELP_FIX: at the placeholder camp, the NM is not up
    bool              nmLive{};     // HUNTHELP_FIX: at the camp, and the NM itself is up
};

struct RecentHelp
{
    uint32            playerId{};
    std::string       player;
    std::string       nm;
    std::string       asked;
    std::string       where;
    std::string       why;
    timer::time_point until{};
};

struct Pending
{
    uint32      playerId{};
    std::string playerName;
    uint8                kind{};
    uint16               zone{};
    std::string          line;
    std::vector<uint32>  heard;
};

std::unordered_map<uint32, Help>             gHelp;
std::unordered_map<uint32, RecentHelp>       gRecent;
std::unordered_map<uint32, Pending>          gPending;
std::unordered_map<std::string, timer::time_point> gSorry;
std::unordered_map<std::string, timer::time_point> gAskedModel;

// HH rows run under HUNT_HELP. A Sage's row runs under SAGE_BOTS.
auto helpOn(const Help& help) -> bool
{
    return help.sage ? sageBotsOn() : huntHelpOn();
}

auto fold(std::string_view text) -> std::string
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

auto hasWord(const std::string& line, const std::string_view word) -> bool
{
    std::size_t at = 0;
    while ((at = line.find(word, at)) != std::string::npos)
    {
        const bool left  = at == 0 || line[at - 1] == ' ';
        const auto end   = at + word.size();
        const bool right = end == line.size() || line[end] == ' ';
        if (left && right)
        {
            return true;
        }
        at = end;
    }
    return false;
}

auto containsPhrase(const std::string& line, const std::string_view phrase) -> bool
{
    return line.find(phrase) != std::string::npos;
}

auto helpIntent(const std::string& line) -> bool
{
    // Switch off keeps the old classic list, including a refusal that happens to contain one.
    if (!huntHelpFixOn())
    {
        return huntClassicAsk(line);
    }
    // "ty for helping me kill JeJ" is not a classic phrase, but "kill" would still be intent.
    // "wasn't able to help me kill JeJ" contains "help me kill". Thanks and a real refusal are not asks.
    // "can't someone help" stays an ask.
    if (huntLineDeclined(line))
    {
        return false;
    }
    if (huntClassicAsk(line))
    {
        return true;
    }
    static constexpr std::array<std::string_view, 4> hunt = {
        "help me hunt", "help hunt", "help me camp", "help camp",
    };
    if (std::ranges::any_of(hunt, [&](const std::string_view key) { return containsPhrase(line, key); }))
    {
        return true;
    }
    // "anyone up for helping me hunt", "able to help", "can someone help", "lf help", and the gerund.
    if (huntExtraAsk(line))
    {
        return true;
    }
    // The loose words: slay, kill, defeat, beat, take down, lfm, lfg, looking for. They are intent here and
    // need an NM at every gate, and both read one list, so none of them can open a follow row by itself
    // ("we need to defeat the timer").
    return huntNeedsNm(line);
}

// "help me find the guild" is not a camp. A kill or a farm in the same line still is.
auto notAHunt(const std::string& line) -> bool
{
    if (containsPhrase(line, "help me find") || containsPhrase(line, "help find"))
    {
        return true;
    }
    if (containsPhrase(line, "guild") && !containsPhrase(line, "kill") && !containsPhrase(line, "farm"))
    {
        return true;
    }
    return false;
}

auto saysThanks(const std::string& line) -> bool
{
    if (line == "ty" || line == "done" || line == "bye" || line == "goodbye" || line == "stop" || line == "thanks")
    {
        return true;
    }
    static constexpr std::array<std::string_view, 8> phrases = {
        "thank you", "thankyou", "all done", "thats it", "that's it", "were good", "we're good", "goodbye",
    };
    // "ok thanks", "thanks guys", "ty all", "thx": a thanks word anywhere ends the help. "done"/"bye"
    // stay whole-line only, so "done yet?" or "bye the way" don't.
    if (hasWord(line, "thanks") || hasWord(line, "thx") || hasWord(line, "ty") || hasWord(line, "tyvm") || hasWord(line, "thanx"))
    {
        return true;
    }
    return std::ranges::any_of(phrases, [&](const std::string_view phrase) { return hasWord(line, phrase); });
}

auto wantsHere(const std::string& line) -> bool
{
    // "this nm" / "this one" count; "help with this quest" or "this mission" is not an NM hunt.
    if (hasWord(line, "nm") || containsPhrase(line, "the nm") || hasWord(line, "notorious"))
    {
        return true;
    }
    return containsPhrase(line, "this one") || containsPhrase(line, "kill this") || containsPhrase(line, "farm this");
}

auto isSayKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_SAY || kind == MESSAGE_NS_SAY;
}

auto isShoutKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_SHOUT || kind == MESSAGE_NS_SHOUT || kind == MESSAGE_YELL;
}

auto isTellKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_TELL;
}

auto isPartyKind(const uint8 kind) -> bool
{
    return kind == MESSAGE_PARTY || kind == MESSAGE_NS_PARTY;
}

auto eventPlace(const xi::ZoneId zone) -> bool
{
    return zone == xi::ZoneId::HallOfTheGods || zone == xi::ZoneId::RuaunGardens || zone == xi::ZoneId::TheShrineOfRuavitau ||
           zone == xi::ZoneId::Altaieu || zone == xi::ZoneId::GrandPalaceOfHuxzoi || zone == xi::ZoneId::TheGardenOfRuhmet ||
           dynamisZone(zone);
}

// Job ES owns the clock. Until that schedule says a duty is due, "now" is standing in one.
auto cohortEventNow(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    return eventPlace(PChar->getZone()) || PChar->isInEvent() || PChar->PBattlefield != nullptr;
}

auto huntMember(const Bot& bot, const CCharEntity* PChar) -> bool
{
    if (bot.citizen || bot.leaving)
    {
        return false;
    }
    if (haremOn() && bot.haremBot)
    {
        return true;
    }
    // Keystone, Yamato, Famiglia. A duty that is happening now keeps them.
    return endgameBot(bot) && !cohortEventNow(PChar);
}

auto spotReal(const position_t& pos) -> bool
{
    return pos.x != 0.0f || pos.z != 0.0f;
}

auto spotOf(const CMobEntity* mob) -> position_t
{
    if (mob == nullptr)
    {
        return {};
    }
    if (spotReal(mob->m_SpawnPoint))
    {
        return mob->m_SpawnPoint;
    }
    if (spotReal(mob->loc.p))
    {
        return mob->loc.p;
    }
    return {};
}

struct NmRow
{
    std::string     name;
    std::string     zoneName;
    const harem::Nm* nm{};
};

auto nmRows() -> const std::vector<NmRow>&
{
    static std::vector<NmRow> rows;
    if (rows.empty())
    {
        rows.reserve(harem::kNms.size());
        for (const auto& nm : harem::kNms)
        {
            rows.push_back(NmRow{ fold(nm.name), fold(nm.zoneName), &nm });
        }
    }
    return rows;
}

auto longestName(const std::string& line) -> const harem::Nm*
{
    const harem::Nm* best = nullptr;
    std::size_t      len  = 0;
    for (const auto& row : nmRows())
    {
        if (row.name.size() < 3 || row.name.size() <= len)
        {
            continue;
        }
        if (hasWord(line, row.name))
        {
            best = row.nm;
            len  = row.name.size();
        }
    }
    return best;
}

auto namedZone(const std::string& line) -> uint16
{
    uint16      zone = 0;
    std::size_t len  = 0;
    for (const auto& row : nmRows())
    {
        if (row.zoneName.size() < 4 || row.zoneName.size() <= len)
        {
            continue;
        }
        if (hasWord(line, row.zoneName))
        {
            zone = row.nm->zone;
            len  = row.zoneName.size();
        }
    }
    return zone;
}

auto liveMob(const CMobEntity* mob) -> bool
{
    return mob != nullptr && mob->PAI != nullptr && !mob->isDead() && mob->PAI->IsSpawned();
}

auto applyLive(Target& target) -> void
{
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(target.zone));
    if (zone == nullptr)
    {
        return;
    }
    const auto folded = fold(target.name);
    snapshotMobs(zone, [&](CMobEntity* mob)
    {
        if (mob == nullptr)
        {
            return;
        }
        const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
        const auto script = fold(mob->getName());
        if (shown != folded && script != folded)
        {
            return;
        }
        target.nmId     = mob->id;
        target.minLevel = mob->m_minLevel;
        target.maxLevel = mob->m_maxLevel;
        if (const auto* slot = mob->GetSpawnSlot())
        {
            for (const auto& entry : slot->GetEntries())
            {
                if (entry.spawnChance > 0)
                {
                    target.lottery = true;
                }
            }
        }
    });
}

auto fromTable(const harem::Nm& nm) -> Target
{
    Target target;
    target.name     = nm.name;
    target.zone     = nm.zone;
    target.minLevel = nm.lo;
    target.maxLevel = nm.hi;
    target.bandLo   = nm.lo;
    target.bandHi   = nm.hi;
    target.lottery  = nm.kind == 0;
    applyLive(target);
    if (target.minLevel == 0)
    {
        target.minLevel = nm.lo;
    }
    return target;
}

auto nearestInZone(const CCharEntity* player, const uint16 zone) -> const harem::Nm*
{
    const harem::Nm* only    = nullptr;
    const harem::Nm* nearest = nullptr;
    float            dist    = 0.0f;
    int              count   = 0;
    const bool       here    = player != nullptr && player->loc.zone != nullptr && static_cast<uint16>(player->getZone()) == zone;
    auto*            field   = here ? zoneutils::GetZone(static_cast<xi::ZoneId>(zone)) : nullptr;
    for (const auto& row : nmRows())
    {
        if (row.nm->zone != zone)
        {
            continue;
        }
        ++count;
        only = row.nm;
        if (field == nullptr)
        {
            continue;
        }
        snapshotMobs(field, [&](CMobEntity* mob)
        {
            if (!liveMob(mob))
            {
                return;
            }
            const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
            if (shown != row.name && fold(mob->getName()) != row.name)
            {
                return;
            }
            const float away = distance(player->loc.p, mob->loc.p);
            if (nearest == nullptr || away < dist)
            {
                nearest = row.nm;
                dist    = away;
            }
        });
    }
    if (count == 1)
    {
        return only;
    }
    return nearest != nullptr ? nearest : only;
}

struct Parsed
{
    std::optional<Target> target;
    std::string           ask;
};

auto ownerZone(const CCharEntity* player) -> uint16
{
    if (player == nullptr || player->loc.zone == nullptr)
    {
        return 0;
    }
    return static_cast<uint16>(player->getZone());
}

auto nmViews() -> const std::vector<HuntNmView>&
{
    static const auto views = []
    {
        std::vector<HuntNmView> out;
        out.reserve(harem::kNms.size());
        for (const auto& nm : harem::kNms)
        {
            out.push_back(HuntNmView{ nm.name, nm.zone });
        }
        return out;
    }();
    return views;
}

// HUNTHELP_FIX. The caller's switch check decides whether this result is used.
auto matchSpoken(const std::string& line, const CCharEntity* player) -> Parsed
{
    const auto hit = huntNmMatch(line, ownerZone(player), nmViews());
    if (hit.kind == HuntNmKind::Ask)
    {
        return Parsed{ std::nullopt, hit.ask };
    }
    if (hit.kind == HuntNmKind::One && hit.index >= 0 && static_cast<std::size_t>(hit.index) < harem::kNms.size())
    {
        return Parsed{ fromTable(harem::kNms[static_cast<std::size_t>(hit.index)]), {} };
    }
    return {};
}

auto parseTarget(const std::string& line, const CCharEntity* player) -> Parsed
{
    if (!helpIntent(line) || notAHunt(line))
    {
        return {};
    }
    if (huntHelpFixOn())
    {
        const auto spoken = matchSpoken(line, player);
        if (spoken.target.has_value() || !spoken.ask.empty())
        {
            return spoken;
        }
    }
    else if (const auto* named = longestName(line))
    {
        return Parsed{ fromTable(*named), {} };
    }
    const auto here = player != nullptr && player->loc.zone != nullptr ? static_cast<uint16>(player->getZone()) : uint16{ 0 };
    const auto said = namedZone(line);
    const auto zone = said != 0 ? said : here;
    if (wantsHere(line) && zone != 0)
    {
        if (player != nullptr && player->loc.zone != nullptr && static_cast<uint16>(player->getZone()) == zone)
        {
            if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob))
            {
                const auto shown = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
                for (const auto& row : nmRows())
                {
                    if (row.name == shown || fold(mob->getName()) == row.name)
                    {
                        return Parsed{ fromTable(*row.nm), {} };
                    }
                }
                if ((mob->m_Type & xi::MobType::Notorious) != xi::MobType::Normal)
                {
                    Target target;
                    target.name     = mob->packetName.empty() ? prettyName(mob->getName()) : prettyName(mob->packetName);
                    target.zone     = zone;
                    target.nmId     = mob->id;
                    target.minLevel = mob->m_minLevel;
                    target.maxLevel = mob->m_maxLevel;
                    target.bandLo   = mob->m_minLevel;
                    target.bandHi   = mob->m_maxLevel;
                    if (const auto* slot = mob->GetSpawnSlot())
                    {
                        for (const auto& entry : slot->GetEntries())
                        {
                            if (entry.spawnChance > 0)
                            {
                                target.lottery = true;
                            }
                        }
                    }
                    return Parsed{ std::move(target), {} };
                }
            }
        }
        if (const auto* nm = nearestInZone(player, zone))
        {
            return Parsed{ fromTable(*nm), {} };
        }
    }
    return {};
}

auto usefulLevel(const int level, const Target& target) -> bool
{
    if (level >= static_cast<int>(target.minLevel) && target.minLevel > 0)
    {
        return true;
    }
    return target.lottery && target.bandLo > 0 && level >= static_cast<int>(target.bandLo) && level <= static_cast<int>(target.bandHi);
}

auto touches(const xi::ZoneId from, const xi::ZoneId to) -> bool
{
    if (from == to || from == xi::ZoneId::Unknown || to == xi::ZoneId::Unknown)
    {
        return false;
    }
    const auto key = (static_cast<uint32>(from) << 16) | static_cast<uint32>(to);
    static std::unordered_map<uint32, bool> cache;
    if (const auto it = cache.find(key); it != cache.end())
    {
        return it->second;
    }
    bool yes = false;
    if (const auto reach = zoneReach(from, to); reach && reach->hops == 1)
    {
        yes = true;
    }
    cache.emplace(key, yes);
    return yes;
}

auto realInParty(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : PChar->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
        {
            return true;
        }
    }
    return false;
}

auto partyWith(const CCharEntity* PChar, const uint32 id) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr || id == 0)
    {
        return false;
    }
    return std::ranges::any_of(PChar->PParty->members, [&](const CBattleEntity* member) { return member != nullptr && member->id == id; });
}

auto freeHelper(const Bot& bot, const CCharEntity* PChar, const Target& target, const xi::ZoneId playerZone, const bool wide, const bool told) -> bool
{
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->PBattlefield != nullptr)
    {
        return false;
    }
    // KAZHAM_RIDE: a bot on that trip does not steer. It would say "inviting you" and never come.
    if (eventPlace(PChar->getZone()) || bot.mission || bot.hourglass || kazhamRideBusy(bot.charId))
    {
        return false;
    }
    if (realInParty(PChar))
    {
        return false;
    }
    if (PChar->PAI->IsEngaged())
    {
        if (const auto* current = PChar->GetBattleTarget(); current != nullptr && !current->isDead())
        {
            return false;
        }
    }
    if (!usefulLevel(static_cast<int>(PChar->GetMLevel()), target))
    {
        return false;
    }
    if (told)
    {
        return true;
    }
    if (PChar->getZone() == playerZone || PChar->getZone() == static_cast<xi::ZoneId>(target.zone))
    {
        return true;
    }
    return wide && (touches(playerZone, PChar->getZone()) || touches(static_cast<xi::ZoneId>(target.zone), PChar->getZone()));
}

auto helpingPlayer(const uint32 playerId) -> int
{
    int n = 0;
    for (const auto& [id, help] : gHelp)
    {
        (void)id;
        if (help.playerId == playerId)
        {
            ++n;
        }
    }
    return n;
}

auto speak(const Bot& bot, const CCharEntity* player, const uint8 kind, const std::string& text) -> void
{
    if (player == nullptr || text.empty())
    {
        return;
    }
    if (isSayKind(kind) && bot.entity() != nullptr && player->loc.zone != nullptr && bot.entity()->getZone() == player->getZone())
    {
        sayCanned(bot, text);
        return;
    }
    tell(bot, player->getName(), text);
}

// The lead follow helper for this player, or any follow helper, or 0.
auto huntFollowFor(const uint32 playerId) -> uint32
{
    if (!huntHelpFixOn() || playerId == 0)
    {
        return 0;
    }
    uint32 any = 0;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId != playerId || !help.follow || !helpOn(help))
        {
            continue;
        }
        if (help.lead)
        {
            return id;
        }
        if (any == 0)
        {
            any = id;
        }
    }
    return any;
}

auto rememberHelp(const uint32 botId, const Help& help, const char* why) -> void
{
    if (!huntHelpFixOn())
    {
        return;
    }
    RecentHelp recent;
    recent.playerId = help.playerId;
    recent.player   = help.playerName;
    recent.nm       = help.nmName;
    if (help.follow || help.nmName.empty() || help.nmName == "that")
    {
        recent.nm = "whatever they were doing";
    }
    recent.asked = help.asked;
    if (recent.asked.empty())
    {
        recent.asked = recent.nm;
    }
    recent.where = help.where;
    if (recent.where.empty())
    {
        recent.where = "the linkshell";
    }
    recent.why          = why;
    recent.until        = timer::now() + std::chrono::minutes(30);
    gRecent[botId]      = std::move(recent);
    const auto now      = timer::now();
    std::erase_if(gRecent, [&](const auto& row) { return now >= row.second.until; });
}

auto endHelp(Bot& bot, PacketSystem* packets, CCharEntity* PChar, const char* why) -> void
{
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    const auto help = it->second;
    rememberHelp(bot.charId, help, why);
    gHelp.erase(it);
    ShowInfoFmt("bots: {} stops helping {} ({})", bot.name, help.playerName, why);
    endOwnedWalk(bot.charId, arbiter::PlanKind::HuntHelp);
    // The switch may already be off. A follow camp this bot leads or pulls still has to go.
    endFollowCamp(PChar != nullptr ? PChar->id : bot.charId);
    if (PChar != nullptr && packets != nullptr && PChar->PParty != nullptr && partyWith(PChar, help.playerId))
    {
        leaveParty(bot, *packets);
    }
    if (const auto at = std::ranges::find(bot.invites, help.playerName); at != bot.invites.end())
    {
        bot.invites.erase(at);
        noteInvitesChanged();
    }
    bot.focusTarget = 0;
}

auto sorryOnce(std::vector<Bot>& online, const CCharEntity* player, const uint8 kind, const std::string& text, const std::vector<uint32>& heard) -> void
{
    if (player == nullptr)
    {
        return;
    }
    const auto key = fmt::format("{}:{}", player->id, fold(text));
    const auto now = timer::now();
    if (const auto it = gSorry.find(key); it != gSorry.end() && now < it->second)
    {
        return;
    }
    if (gSorry.size() > 64)
    {
        std::erase_if(gSorry, [&](const auto& row) { return now >= row.second; });
    }
    Bot* pick = nullptr;
    for (auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (!huntMember(bot, PChar) || PChar == nullptr || PChar->PAI == nullptr || PChar->isDead())
        {
            continue;
        }
        if (PChar->loc.zone != nullptr && PChar->getZone() == player->getZone())
        {
            pick = &bot;
            break;
        }
        if (pick == nullptr && std::ranges::find(heard, bot.charId) != heard.end())
        {
            pick = &bot;
        }
    }
    if (pick == nullptr)
    {
        return;
    }
    gSorry[key] = now + std::chrono::minutes(30);
    speak(*pick, player, kind, "sorry, no one around");
    ShowInfoFmt("bots: {} tells {} no one can help", pick->name, player->getName());
}

auto startHelp(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const Target& target, const std::vector<uint32>& told) -> void
{
    if (player == nullptr || isPoolChar(player->id))
    {
        return;
    }
    if (helpingPlayer(player->id) > 0)
    {
        for (auto& [id, help] : gHelp)
        {
            if (help.playerId != player->id)
            {
                continue;
            }
            // Same name, already on the NM path: nothing to change. A follow row of that name still switches.
            if (help.nmName == target.name && !(huntHelpFixOn() && help.follow))
            {
                continue;
            }
            const bool wasFollow = help.follow;
            help.nmName   = target.name;
            help.zone     = target.zone;
            help.nmId     = target.nmId;
            help.minLevel = target.minLevel;
            help.maxLevel = target.maxLevel;
            help.bandLo   = target.bandLo;
            help.bandHi   = target.bandHi;
            help.lottery  = target.lottery;
            help.follow   = false;
            // The old camp is not this NM. The next steer sets the flags once the helper is there.
            if (huntHelpFixOn())
            {
                help.phCamp = false;
                help.nmLive = false;
            }
            // A retarget keeps the original deadline. It does not start the clock over.
            if (wasFollow && huntHelpFixOn())
            {
                const auto who = std::ranges::find(online, id, &Bot::charId);
                if (who != online.end())
                {
                    ShowInfoFmt("bots: {} now camps {} for {}", who->name, help.nmName, help.playerName);
                    if (auto* PHelper = who->entity(); PHelper != nullptr && PHelper->PParty != nullptr)
                    {
                        if (auto* leader = PHelper->PParty->GetLeader(); leader != nullptr && followCampLeashed(leader))
                        {
                            breakCamp(leader);
                        }
                    }
                }
            }
        }
        return;
    }

    const bool wide = isShoutKind(kind);
    struct Cand
    {
        Bot* bot{};
        int  rank{ 9 };
        int  side{ 1 };
        int  gap{ 99 };
    };
    std::vector<Cand> cands;
    for (auto& bot : online)
    {
        if (gHelp.contains(bot.charId))
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr || !huntMember(bot, PChar))
        {
            continue;
        }
        const bool wasTold = std::ranges::find(told, bot.charId) != told.end();
        const bool near    = PChar->loc.zone != nullptr && (PChar->getZone() == player->getZone() || PChar->getZone() == static_cast<xi::ZoneId>(target.zone));
        // A say is only the bots who heard it. A shout also takes a neighbour. A tell also takes the zone.
        if (!wasTold && !wide && !(isTellKind(kind) && near))
        {
            continue;
        }
        if (!freeHelper(bot, PChar, target, player->getZone(), wide, wasTold && isTellKind(kind)))
        {
            continue;
        }
        Cand cand;
        cand.bot  = &bot;
        cand.side = bot.haremBot ? 0 : 1;
        cand.gap  = std::abs(static_cast<int>(PChar->GetMLevel()) - static_cast<int>(target.minLevel));
        if (PChar->getZone() == player->getZone() || PChar->getZone() == static_cast<xi::ZoneId>(target.zone))
        {
            cand.rank = 0;
        }
        else if (wasTold)
        {
            cand.rank = 1;
        }
        else
        {
            cand.rank = 2;
        }
        cands.push_back(cand);
    }
    std::ranges::sort(cands, [](const Cand& a, const Cand& b)
    {
        if (a.rank != b.rank)
        {
            return a.rank < b.rank;
        }
        if (a.side != b.side)
        {
            return a.side < b.side;
        }
        return a.gap < b.gap;
    });
    if (cands.empty())
    {
        return;
    }
    // One city group per help: a pool bot declines a party invite from another group's bot, and a helper
    // left outside the party would stand at the camp and never fight.
    {
        const auto group = botCohort(*cands.front().bot);
        std::erase_if(cands, [&](const Cand& cand) { return botCohort(*cand.bot) != group; });
    }
    if (cands.size() > 3)
    {
        cands.resize(3);
    }

    const bool refused = invitesRefused(player->id);
    const bool inParty = player->PParty != nullptr;
    bool       held    = false;
    if (cands.front().bot != nullptr && cands.front().bot->entity() != nullptr)
    {
        held = invitesHeld(*cands.front().bot);
    }
    const bool willInvite = !refused && !inParty && !held;
    // HUNTHELP_FIX off: the old two lines exactly.
    const bool oldInvite  = !inParty && !refused;
    const auto line       = huntHelpFixOn() ? huntOfferLine(target.name, willInvite, inParty, refused, false)
                                            : (oldInvite ? fmt::format("I can help with {}, inviting you", target.name)
                                                         : fmt::format("I can help with {}, on my way", target.name));
    bool       first  = true;
    for (const auto& cand : cands)
    {
        Help help;
        help.playerId   = player->id;
        help.playerName = player->getName();
        help.nmName     = target.name;
        help.zone       = target.zone;
        help.nmId       = target.nmId;
        help.minLevel   = target.minLevel;
        help.maxLevel   = target.maxLevel;
        help.bandLo     = target.bandLo;
        help.bandHi     = target.bandHi;
        help.lottery    = target.lottery;
        help.lead       = first;
        help.until      = timer::now() + kHelpFor;
        if (first)
        {
            speak(*cand.bot, player, kind, line);
            help.spoken = true;
            first       = false;
        }
        ShowInfoFmt("bots: {} helps {} with {}", cand.bot->name, help.playerName, help.nmName);
        gHelp.emplace(cand.bot->charId, std::move(help));
    }
}

// True when a model question was queued. A repeat inside the quiet window, or a full queue, is false.
auto tryModel(const Bot& bot, CCharEntity* player, const uint8 kind, const std::string& text, const std::string& folded, const std::vector<uint32>& heard) -> bool
{
    if (player == nullptr || !helpIntent(folded) || notAHunt(folded))
    {
        return false;
    }
    const auto key = fmt::format("{}:{}", player->id, folded);
    const auto now = timer::now();
    if (const auto it = gAskedModel.find(key); it != gAskedModel.end() && now < it->second)
    {
        return false;
    }
    if (gAskedModel.size() > 64)
    {
        std::erase_if(gAskedModel, [&](const auto& row) { return now >= row.second; });
    }
    const auto stamp = askHuntParse(bot, text);
    if (stamp == 0)
    {
        return false;
    }
    gAskedModel[key] = now + std::chrono::minutes(10);
    Pending pending;
    pending.playerId   = player->id;
    pending.playerName = player->getName();
    pending.kind       = kind;
    pending.zone       = player->loc.zone != nullptr ? static_cast<uint16>(player->getZone()) : 0;
    pending.line       = text;
    pending.heard      = heard;
    gPending.emplace(stamp, std::move(pending));
    return true;
}

auto withCaller(const CCharEntity* who, const CCharEntity* caller) -> bool
{
    if (who == nullptr || caller == nullptr)
    {
        return false;
    }
    if (who->id == caller->id)
    {
        return true;
    }
    return caller->PParty != nullptr && who->PParty == caller->PParty;
}

auto otherCamper(const CCharEntity* self, const CMobEntity* mob, const CCharEntity* caller) -> bool
{
    if (self == nullptr || mob == nullptr || self->loc.zone == nullptr)
    {
        return false;
    }
    auto* zone = zoneutils::GetZone(self->getZone());
    if (zone == nullptr)
    {
        return false;
    }
    const float leeway = std::max(15.0f, static_cast<float>(settingOr<uint32>("bots.PLAYER_LEEWAY", 40)));
    for (const auto id : realPlayerIds(self->getZone()))
    {
        auto* other = zone->GetCharByID(id);
        if (other == nullptr || other->inMogHouse() || withCaller(other, caller) || other == self)
        {
            continue;
        }
        const bool claimed = mob->m_OwnerID.isSet() && mob->m_OwnerID.UniqueNo == other->id;
        const bool fighting = other->PAI != nullptr &&
                              ((other->PAI->IsEngaged() && other->GetBattleTarget() == mob) ||
                               (mob->PAI != nullptr && mob->PAI->IsEngaged() && mob->GetBattleTarget() == other));
        if (claimed || fighting)
        {
            return true;
        }
        if (distance(mob->loc.p, other->loc.p) < leeway)
        {
            return true;
        }
    }
    return false;
}

struct Camp
{
    position_t pos{};
    uint32     fight{};
    bool       have{};
    bool       blocked{};
    bool       nm{};       // camp.fight is the NM itself
    bool       nmHere{};   // a live NM, including one another player is already on
    float      fightAway{}; // camp.fight's distance from the player
};

// Two helpers on one NM camp: the lead stays by the player and takes what spawns within this of them; the
// other takes the placeholders further out (owner idea, 2026-11-29).
constexpr float kGuardNear = 15.0f;

auto survey(const Help& help, const CCharEntity* self, const CCharEntity* caller, const float minAway = 0.0f) -> Camp
{
    Camp camp;
    uint32     farFight = 0;
    float      farDist  = std::numeric_limits<float>::max();
    position_t farPos{};
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(help.zone));
    if (zone == nullptr)
    {
        return camp;
    }
    const auto folded = fold(help.nmName);
    std::vector<std::string> names;
    names.push_back(folded);
    for (const auto& row : nmRows())
    {
        if (row.name != folded || row.nm->placeholders == nullptr)
        {
            continue;
        }
        std::string holder;
        const auto push = [&]()
        {
            const auto token = fold(holder);
            if (!token.empty())
            {
                names.push_back(token);
            }
            holder.clear();
        };
        for (const char c : std::string(row.nm->placeholders))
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
        break;
    }

    const auto named = [&](const CMobEntity* mob) -> bool
    {
        const auto shown  = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
        const auto script = fold(mob->getName());
        return std::ranges::find(names, shown) != names.end() || std::ranges::find(names, script) != names.end();
    };

    // A placeholder near the player, not the first in the zone list: helpers camp where the player is.
    float      fightDist = std::numeric_limits<float>::max();
    bool       fightNm   = false;
    snapshotMobs(zone, [&](CMobEntity* mob)
    {
        if (mob == nullptr || !named(mob))
        {
            return;
        }
        const auto at = spotOf(mob);
        if (!camp.have && spotReal(at))
        {
            camp.pos  = at;
            camp.have = true;
        }
        if (!liveMob(mob))
        {
            return;
        }
        const bool isNm = fold(mob->packetName.empty() ? mob->getName() : mob->packetName) == folded || fold(mob->getName()) == folded;
        if (isNm)
        {
            camp.nmHere = true;
        }
        if (isNm && spotReal(mob->loc.p))
        {
            camp.pos  = mob->loc.p;
            camp.have = true;
        }
        const bool blocked = otherCamper(self, mob, caller);
        if (blocked)
        {
            if (camp.fight == 0)
            {
                camp.blocked = true;
            }
            return;
        }
        const float away = caller != nullptr && caller->loc.zone != nullptr ? distance(caller->loc.p, mob->loc.p) : 0.0f;
        if (!isNm && minAway > 0.0f && away >= minAway && away < farDist && spotReal(mob->loc.p))
        {
            farFight = mob->id;
            farDist  = away;
            farPos   = mob->loc.p;
        }
        // The NM always wins; among placeholders, the one nearest the player.
        if (isNm || (!fightNm && (camp.fight == 0 || away < fightDist)))
        {
            camp.fight     = mob->id;
            camp.blocked   = false;
            camp.nm        = camp.nm || isNm;
            camp.fightAway = away;
            fightDist      = away;
            fightNm        = fightNm || isNm;
            if (spotReal(mob->loc.p))
            {
                camp.pos  = mob->loc.p;
                camp.have = true;
            }
        }
    });
    // The far helper: the nearest placeholder past the guard's ring, when there is one. The NM still wins.
    if (minAway > 0.0f && !camp.nm && farFight != 0)
    {
        camp.fight     = farFight;
        camp.fightAway = farDist;
        camp.pos       = farPos;
        camp.have      = true;
        camp.blocked   = false;
    }
    return camp;
}

// SG: a quest, a mission, or an escort. Walk with the player and fight what they fight; no camp, no NPC trade.
auto followHelp(Bot& bot, PacketSystem& packets, CCharEntity* PChar, CCharEntity* player, Help& help, const bool together, const timer::time_point tick) -> void
{
    if (player->loc.zone == nullptr || PChar->loc.zone == nullptr || charZoning(player))
    {
        return;
    }
    const bool here = player->getZone() == PChar->getZone();
    if (together && here && player->PAI != nullptr && player->PAI->IsEngaged())
    {
        if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
        {
            bot.focusTarget = mob->id;
            return;
        }
    }
    if (!here)
    {
        if (help.routeAfter != timer::time_point{} && timer::now() < help.routeAfter)
        {
            return;
        }
        if (routeToZone(PChar, player->getZone(), tick, "hunt help", &bot, &packets, player->loc.p) == RouteMove::Failed)
        {
            help.routeAfter = timer::now() + std::chrono::seconds(60);
        }
        return;
    }
    if (routeNamed(PChar->id, "hunt help"))
    {
        endRoute(PChar->id);
    }
    bot.focusTarget = 0;
    if (distance(PChar->loc.p, player->loc.p) > 8.0f)
    {
        walkTo(PChar, player->loc.p, 5.0f, timer::now(), "hunt help", &bot, &packets);
    }
}

// SG: HH's free test without the zone and level parts. A Sage answers the shell from anywhere.
auto sageFree(const Bot& bot, const CCharEntity* PChar, const CCharEntity* asker) -> bool
{
    if (bot.leaving || PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || charZoning(PChar) || PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (PChar->status != xi::Status::Normal || PChar->isInEvent() || PChar->PBattlefield != nullptr)
    {
        return false;
    }
    if (eventPlace(PChar->getZone()) || bot.mission || bot.hourglass)
    {
        return false;
    }
    // A sage already in this player's party can take a new hunt from them. Any other real party still refuses.
    const bool askerHere = asker != nullptr && partyWith(PChar, asker->id);
    if (realInParty(PChar) && !askerHere)
    {
        return false;
    }
    if (PChar->PAI->IsEngaged())
    {
        if (const auto* current = PChar->GetBattleTarget(); current != nullptr && !current->isDead())
        {
            return false;
        }
    }
    // The steer never runs for these. An offer from one of them would say "inviting you" and then sit.
    if (!huntSteerFree(fillerBot(bot), subhelpBot(bot), subhelpTaken(bot.charId), subhelpWindowOpen(bot.charId)))
    {
        return false;
    }
    return true;
}

auto huntWherePhrase(const uint8 kind) -> std::string
{
    if (kind == MESSAGE_LINKSHELL || kind == MESSAGE_NS_LINKSHELL || kind == MESSAGE_LINKSHELL2 || kind == MESSAGE_NS_LINKSHELL2)
    {
        return "the linkshell";
    }
    if (kind == MESSAGE_TELL)
    {
        return "a tell";
    }
    if (kind == MESSAGE_PARTY || kind == MESSAGE_NS_PARTY)
    {
        return "party chat";
    }
    return "say";
}

auto zoneLabel(const CCharEntity* who) -> std::string
{
    if (who == nullptr || who->loc.zone == nullptr)
    {
        return "somewhere";
    }
    return prettyName(who->loc.zone->getName());
}

auto nmZoneLabel(const uint16 zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(static_cast<xi::ZoneId>(zone)))
    {
        return prettyName(PZone->getName());
    }
    return "somewhere";
}

// Logout deletes the row. A zone change updates it and leaves it in place (map_session_container::destroySession,
// shuttingDown == 1, versus map_networking's zone UPDATE). A failed query is not a logout.
auto sessionLive(const uint32 charId) -> bool
{
    const auto rset = db::preparedStmt("SELECT 1 FROM accounts_sessions WHERE charid = ? LIMIT 1", charId);
    if (!rset)
    {
        return true;
    }
    return rset->rowsCount() != 0;
}

auto leadIdFor(const uint32 playerId) -> uint32
{
    uint32 any = 0;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId != playerId || !helpOn(help))
        {
            continue;
        }
        if (help.lead)
        {
            return id;
        }
        if (any == 0)
        {
            any = id;
        }
    }
    return any;
}

// A helper who is actually at the camp. The lead, when the lead is there; otherwise a co-helper who is.
// Zero when the flags are stale or the helper is still walking in.
auto campSpeakerFor(const uint32 playerId) -> uint32
{
    uint32 other = 0;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId != playerId || !helpOn(help) || help.follow)
        {
            continue;
        }
        if (!help.phCamp && !help.nmLive)
        {
            continue;
        }
        if (help.lead)
        {
            return id;
        }
        if (other == 0)
        {
            other = id;
        }
    }
    return other;
}

// The player's live row(s) against a target that is already parsed: switch (after the level check), say the
// state, or stay quiet. folded is the player's own line, for the word they typed ("JEJ").
auto retargetTo(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const Parsed& parsed, const std::string& folded) -> SageOffer
{
    SageOffer offer;
    if (player == nullptr)
    {
        return offer;
    }
    if (!parsed.ask.empty())
    {
        offer.ask = parsed.ask;
        return offer;
    }
    if (!parsed.target.has_value())
    {
        offer.already = true;
        return offer;
    }
    const auto nm          = parsed.target->name;
    bool       followThat  = false;
    bool       same        = true;
    bool       any         = false;
    uint32     leadId      = 0;
    bool       inviteSent  = false;
    uint16     nmZone      = 0;
    bool       follow      = false;
    auto       statusAt    = timer::time_point{};
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId != player->id || !helpOn(help))
        {
            continue;
        }
        any = true;
        if (help.nmName != nm)
        {
            same = false;
        }
        if (help.follow && (help.nmName == "that" || help.nmName.empty()))
        {
            followThat = true;
        }
        if (help.lead || leadId == 0)
        {
            leadId     = id;
            inviteSent = help.inviteSent;
            nmZone     = help.zone;
            follow     = help.follow;
            statusAt   = help.statusAt;
        }
    }
    if (!any)
    {
        return offer;
    }
    Bot*       lead   = nullptr;
    const auto who    = std::ranges::find(online, leadId, &Bot::charId);
    if (who != online.end())
    {
        lead = &*who;
    }
    auto travel = HuntTravel::OnMyWay;
    if (inviteSent && player->PParty == nullptr)
    {
        travel = HuntTravel::InviteSent;
    }
    if (!follow && lead != nullptr && lead->entity() != nullptr && lead->entity()->loc.zone != nullptr && player->loc.zone != nullptr &&
        lead->entity()->getZone() != player->getZone() && lead->entity()->getZone() == static_cast<xi::ZoneId>(nmZone))
    {
        travel = HuntTravel::WaitingZone;
    }
    const auto answer = huntRetargetAnswer(followThat, same && !followThat, true, nm, travel);
    offer.lead        = lead;
    offer.what        = nm;
    if (answer.kind == HuntRetargetKind::Silence)
    {
        offer.already = true;
        return offer;
    }
    if (answer.kind == HuntRetargetKind::Switch)
    {
        int best = static_cast<int>(player->GetMLevel());
        for (const auto& [id, help] : gHelp)
        {
            if (help.playerId != player->id || !helpOn(help))
            {
                continue;
            }
            const auto who = std::ranges::find(online, id, &Bot::charId);
            if (who == online.end() || who->entity() == nullptr)
            {
                continue;
            }
            const int level = static_cast<int>(who->entity()->GetMLevel());
            if (level > best)
            {
                best = level;
            }
        }
        if (!huntRetargetFits(best, static_cast<int>(parsed.target->minLevel)) && !usefulLevel(best, *parsed.target))
        {
            offer.status = true;
            offer.say    = std::string(huntTooStrongLine());
            return offer;
        }
        const auto asked = huntAskedWord(folded);
        startHelp(online, player, kind, *parsed.target, {});
        for (auto& [id, help] : gHelp)
        {
            (void)id;
            if (help.playerId != player->id)
            {
                continue;
            }
            if (!asked.empty())
            {
                help.asked = asked;
            }
            else if (help.asked.empty() || help.asked == "that")
            {
                help.asked = nm;
            }
            help.statusAt = {};
            if (help.where.empty())
            {
                help.where = huntWherePhrase(kind);
            }
        }
        if (lead != nullptr)
        {
            ShowInfoFmt("bots: sage {} retargets {} to {}", lead->name, player->getName(), nm);
        }
        offer.retarget = true;
        offer.say      = answer.line;
        return offer;
    }
    if (statusAt != timer::time_point{} && timer::now() < statusAt + std::chrono::minutes(2))
    {
        offer.already = true;
        return offer;
    }
    if (const auto row = gHelp.find(leadId); row != gHelp.end())
    {
        row->second.statusAt = timer::now();
    }
    offer.status = true;
    offer.say    = answer.line;
    return offer;
}

auto retargetPlayer(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const std::string& folded) -> SageOffer
{
    if (player == nullptr)
    {
        return {};
    }
    return retargetTo(online, player, kind, parseTarget(std::string("help with ") + folded, player), folded);
}

auto huntZoneNames() -> std::span<const std::string_view>
{
    static const auto names = []() -> std::vector<std::string_view>
    {
        std::vector<std::string_view> out;
        out.reserve(harem::kNms.size());
        for (const auto& nm : harem::kNms)
        {
            if (nm.zoneName != nullptr)
            {
                out.emplace_back(nm.zoneName);
            }
        }
        return out;
    }();
    return names;
}

auto placeholderName(const std::string& nmName) -> std::string
{
    if (nmName.empty() || nmName == "that")
    {
        return {};
    }
    const auto folded = fold(nmName);
    for (const auto& row : nmRows())
    {
        if (row.name != folded || row.nm == nullptr || row.nm->placeholders == nullptr)
        {
            continue;
        }
        return std::string(row.nm->placeholders);
    }
    return {};
}

// The battle target is one of this NM's placeholders, not the NM. Survey can point camp.fight
// at the NM while a helper is still on a placeholder somewhere else on the camp.
auto placeholderFight(const std::string& nmName, const CBattleEntity* target) -> bool
{
    const auto* mob = dynamic_cast<const CMobEntity*>(target);
    if (mob == nullptr || nmName.empty())
    {
        return false;
    }
    const auto shown  = fold(mob->packetName.empty() ? mob->getName() : mob->packetName);
    const auto script = fold(mob->getName());
    const auto nm     = fold(nmName);
    if ((shown.empty() && script.empty()) || shown == nm || (!script.empty() && script == nm))
    {
        return false;
    }
    const auto holders = placeholderName(nmName);
    std::string token;
    const auto matches = [&]() -> bool
    {
        const auto name = fold(token);
        token.clear();
        return !name.empty() && (name == shown || name == script);
    };
    for (const char c : holders)
    {
        if (c == ',')
        {
            if (matches())
            {
                return true;
            }
            continue;
        }
        token.push_back(c);
    }
    return matches();
}

struct CampFacts
{
    bool        onPh{};
    bool        nmUp{};
    std::string placeholder;
    std::string nm;
};

auto campFacts(const uint32 playerId) -> CampFacts
{
    CampFacts facts;
    for (const auto& row : gHelp)
    {
        const auto& help = row.second;
        if (help.playerId != playerId || !helpOn(help) || help.follow)
        {
            continue;
        }
        if (facts.nm.empty() && !help.nmName.empty() && help.nmName != "that")
        {
            facts.nm = help.nmName;
        }
        if (facts.placeholder.empty())
        {
            facts.placeholder = placeholderName(help.nmName);
        }
        if (help.phCamp)
        {
            facts.onPh = true;
        }
        if (help.nmLive)
        {
            facts.nmUp = true;
        }
    }
    return facts;
}

// Empty unless this player is being helped, the helper is on the camp (or the NM is up), and the line asks.
auto campAnswerLine(const uint32 playerId, const std::string& folded) -> std::string
{
    if (!huntHelpFixOn())
    {
        return {};
    }
    const auto asked = huntCampQuestion(folded);
    if (asked == HuntCampQ::None)
    {
        return {};
    }
    const auto camp = campFacts(playerId);
    if (!camp.onPh && !camp.nmUp)
    {
        return {};
    }
    return huntCampAnswer(asked, camp.placeholder, camp.nm, camp.nmUp);
}

} // namespace

auto huntDescribedPlace(const std::string& line) -> bool
{
    return huntDescribedAsk(line, huntZoneNames());
}

auto huntFold(const std::string_view text) -> std::string
{
    return fold(text);
}

auto huntAsk(const std::string& folded) -> bool
{
    return helpIntent(folded) && !notAHunt(folded);
}

auto huntThanks(const std::string& folded) -> bool
{
    return saysThanks(folded);
}

auto sageOffer(std::vector<Bot>& online, CCharEntity* player, const std::string& folded, const std::vector<uint32>& sages, const bool follow,
               const std::string& what, const uint8 channel) -> SageOffer
{
    SageOffer offer;
    if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr)
    {
        return offer;
    }
    if (helpingPlayer(player->id) > 0)
    {
        if (!huntHelpFixOn())
        {
            offer.already = true;
            return offer;
        }
        return retargetPlayer(online, player, channel, folded);
    }
    // "JEJ? ??" on its own is a follow-up, not a new request, unless they are answering "which NM?".
    if (huntHelpFixOn() && !huntBareAlias(folded).empty() && !helpIntent(folded) && !huntWhichNmOpen(player->id))
    {
        return offer;
    }

    // An NM goes through HH's parser: its name table, "this nm", the speaker's target. Anything else walks with them.
    Target target;
    bool   nm = false;
    if (!follow)
    {
        const auto parsed = parseTarget(std::string("help with ") + folded, player);
        if (!parsed.ask.empty())
        {
            offer.ask = parsed.ask;
            return offer;
        }
        if (parsed.target.has_value())
        {
            target = *parsed.target;
            nm     = true;
        }
    }
    if (!nm)
    {
        // lfm / lfg / looking for / kill / beat with no NM do not become a follow row.
        if (huntHelpFixOn() && !follow && !huntLooseFollow(huntNeedsNm(folded), false))
        {
            return offer;
        }
        if (huntHelpFixOn() && !follow && !huntBareFollow(folded, player).empty())
        {
            return offer;
        }
        target      = Target{};
        target.name = what;
        target.zone = static_cast<uint16>(player->getZone());
    }
    offer.what = target.name;

    // An NM needs only the NM's level (owner, Dec 1): a Sage helps with any fight its level can carry.
    // A quest, mission or escort still needs the player's level.
    const int need = nm ? static_cast<int>(target.minLevel) : static_cast<int>(player->GetMLevel());
    struct Cand
    {
        Bot* bot{};
        int  rank{};
        int  level{};
    };
    std::vector<Cand> cands;
    Bot*              low = nullptr;
    for (auto& bot : online)
    {
        if (std::ranges::find(sages, bot.charId) == sages.end() || !sageBot(bot) || gHelp.contains(bot.charId))
        {
            continue;
        }
        auto* PChar = bot.entity();
        if (!sageFree(bot, PChar, player))
        {
            continue;
        }
        const int level = static_cast<int>(PChar->GetMLevel());
        if (level < need)
        {
            if (low == nullptr)
            {
                low = &bot;
            }
            continue;
        }
        Cand cand;
        cand.bot   = &bot;
        cand.level = level;
        cand.rank  = PChar->getZone() == player->getZone() ? 0 : PChar->getZone() == static_cast<xi::ZoneId>(target.zone) ? 1 : 2;
        cands.push_back(cand);
    }
    if (cands.empty())
    {
        offer.lead   = low;
        offer.tooLow = low != nullptr;
        return offer;
    }
    std::ranges::sort(cands, [](const Cand& a, const Cand& b)
    {
        if (a.rank != b.rank)
        {
            return a.rank < b.rank;
        }
        return a.level > b.level;
    });
    // At most two Sages on one player's request.
    if (cands.size() > 2)
    {
        cands.resize(2);
    }

    offer.invite = player->PParty == nullptr && !invitesRefused(player->id);
    bool first   = true;
    for (const auto& cand : cands)
    {
        Help help;
        help.playerId   = player->id;
        help.playerName = player->getName();
        help.nmName     = target.name;
        help.zone       = target.zone;
        help.nmId       = target.nmId;
        help.minLevel   = target.minLevel;
        help.maxLevel   = target.maxLevel;
        help.bandLo     = target.bandLo;
        help.bandHi     = target.bandHi;
        help.lottery    = target.lottery;
        help.lead       = first;
        help.spoken     = first; // the caller says the first line on the channel that asked
        help.sage       = true;
        help.follow     = !nm;
        help.until      = timer::now() + kSageFor;
        if (huntHelpFixOn())
        {
            auto asked = huntAskedWord(folded);
            if (asked.empty() && target.name != "that")
            {
                asked = target.name;
            }
            help.asked     = std::move(asked);
            help.where     = huntWherePhrase(channel);
            help.replyKind = channel;
            help.inviteNow = true;
            help.offeredAt = timer::now();
        }
        if (first)
        {
            offer.lead = cand.bot;
            first      = false;
        }
        ShowInfoFmt("bots: sage {} helps {} with {}", cand.bot->name, help.playerName, help.nmName);
        gHelp.emplace(cand.bot->charId, std::move(help));
    }
    offer.taken = true;
    return offer;
}

auto thankHelpers(std::vector<Bot>& online, CCharEntity* player, const uint8 kind) -> bool
{
    if (player == nullptr)
    {
        return false;
    }
    std::vector<uint32> ids;
    for (const auto& [id, help] : gHelp)
    {
        if (help.playerId == player->id)
        {
            ids.push_back(id);
        }
    }
    for (const auto id : ids)
    {
        const auto bot = std::ranges::find(online, id, &Bot::charId);
        if (bot == online.end())
        {
            if (const auto row = gHelp.find(id); row != gHelp.end())
            {
                rememberHelp(id, row->second, "thanks");
            }
            endFollowCamp(id);
            ShowInfoFmt("bots: helper {} stops helping {} (thanks)", id, player->getName());
            gHelp.erase(id);
            continue;
        }
        auto* PChar = bot->entity();
        if (PChar != nullptr && PChar->PParty != nullptr && partyWith(PChar, player->id))
        {
            Help leftover = gHelp[id];
            leftover.until  = timer::now();
            leftover.joined = true;
            leftover.bye    = true;
            leftover.lead   = false;
            gHelp[id]       = std::move(leftover);
            endFollowCamp(id);
        }
        else
        {
            if (gHelp[id].spoken)
            {
                speak(*bot, player, kind, "goodbye");
            }
            ShowInfoFmt("bots: {} stops helping {} (thanks)", bot->name, player->getName());
            if (const auto row = gHelp.find(id); row != gHelp.end())
            {
                rememberHelp(id, row->second, "thanks");
            }
            endFollowCamp(id);
            gHelp.erase(id);
        }
    }
    return !ids.empty();
}

void forgetOfflineHelpers(const std::vector<Bot>& online)
{
    std::vector<uint32> gone;
    for (const auto& [id, help] : gHelp)
    {
        (void)help;
        if (std::ranges::find(online, id, &Bot::charId) == online.end())
        {
            gone.push_back(id);
        }
    }
    for (const auto id : gone)
    {
        if (const auto row = gHelp.find(id); row != gHelp.end())
        {
            rememberHelp(id, row->second, "helper offline");
            ShowInfoFmt("bots: {} stops helping {} (helper offline)", id, row->second.playerName);
        }
        endFollowCamp(id);
        gHelp.erase(id);
    }
}

void askWhichNm(std::vector<Bot>& online, CCharEntity* player, const uint8 kind, const std::vector<uint32>& heard, const std::string& ask)
{
    if (player == nullptr || ask.empty())
    {
        return;
    }
    huntNoteWhichNm(player->id);
    Bot* who = nullptr;
    for (const auto id : heard)
    {
        const auto it = std::ranges::find(online, id, &Bot::charId);
        if (it != online.end())
        {
            who = &*it;
            break;
        }
    }
    if (who == nullptr)
    {
        const auto it = std::ranges::find(online, huntFollowFor(player->id), &Bot::charId);
        if (it != online.end())
        {
            who = &*it;
        }
    }
    if (who == nullptr)
    {
        return;
    }
    if (partyWith(who->entity(), player->id))
    {
        partySay(*who, ask);
    }
    else
    {
        speak(*who, player, kind, ask);
    }
    ShowInfoFmt("bots: {} asks {} which nm ({})", who->name, player->getName(), ask);
}

// Party lines from the helped player, and from a player standing with a sage who has no row yet.
// An NM match is taken (switch, status, or a new row). "what's the plan?" is taken while the row is live.
// A "which NM?" ask is not taken. "pull" is not taken.
void noteFollowNm(std::vector<Bot>& online, const std::set<std::string>& botNames)
{
    std::vector<uint32> watch;
    for (const auto& [id, help] : gHelp)
    {
        if (helpOn(help))
        {
            watch.push_back(id);
        }
    }
    for (auto& bot : online)
    {
        if (!sageBot(bot) || gHelp.contains(bot.charId))
        {
            continue;
        }
        const auto* PChar = bot.entity();
        if (PChar != nullptr && PChar->PParty != nullptr)
        {
            watch.push_back(bot.charId);
        }
    }
    const auto now = timer::now();
    for (const auto& [id, recent] : gRecent)
    {
        if (now < recent.until && std::ranges::find(watch, id) == watch.end())
        {
            watch.push_back(id);
        }
    }
    if (watch.empty())
    {
        return;
    }
    struct Row
    {
        uint8       kind{};
        uint32      hearer{};
        std::string from;
        std::string text;
    };
    std::vector<Row>         rows;
    std::vector<std::string> seen;
    for (const auto id : watch)
    {
        const auto bot = std::ranges::find(online, id, &Bot::charId);
        if (bot == online.end())
        {
            continue;
        }
        for (const auto& heard : bot->heard)
        {
            if (!isPartyKind(heard.kind) || heard.from.empty())
            {
                continue;
            }
            const auto key = heard.from + "|" + heard.text;
            if (std::ranges::find(seen, key) != seen.end())
            {
                continue;
            }
            seen.push_back(key);
            rows.push_back(Row{ heard.kind, id, heard.from, heard.text });
        }
    }
    auto sayFrom = [&](const uint32 id, CCharEntity* player, const uint8 kind, const std::string& text) -> bool
    {
        if (player == nullptr || text.empty())
        {
            return false;
        }
        const auto bot = std::ranges::find(online, id, &Bot::charId);
        if (bot == online.end())
        {
            return false;
        }
        if (partyWith(bot->entity(), player->id))
        {
            partySay(*bot, text);
        }
        else
        {
            speak(*bot, player, kind, text);
        }
        return true;
    };
    std::vector<std::string> taken;
    for (const auto& row : rows)
    {
        if (botNames.contains(row.from))
        {
            continue;
        }
        auto* player = zoneutils::GetCharByName(row.from);
        if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr)
        {
            continue;
        }
        const auto folded = fold(row.text);
        if (huntThanks(folded))
        {
            continue;
        }
        const bool helped = helpingPlayer(player->id) > 0;
        uint32     lead   = 0;
        if (helped)
        {
            lead = leadIdFor(player->id);
        }
        const auto   key    = row.from + "|" + row.text;
        if (const auto line = campAnswerLine(player->id, row.text); !line.empty())
        {
            const auto speaker = campSpeakerFor(player->id);
            auto       who     = online.end();
            if (speaker != 0)
            {
                who = std::ranges::find(online, speaker, &Bot::charId);
            }
            if (who != online.end() && sayFrom(speaker, player, row.kind, line))
            {
                ShowInfoFmt("bots: {} answers {} about the camp ({})", who->name, player->getName(), line);
                taken.push_back(key);
            }
            continue;
        }
        if (huntWhyAsk(row.text))
        {
            std::string line;
            uint32      who = 0;
            if (helped)
            {
                who = lead;
                if (const auto it = gHelp.find(who); it != gHelp.end())
                {
                    std::string asked = it->second.asked;
                    if (asked.empty())
                    {
                        asked = it->second.nmName;
                    }
                    if (asked == "that")
                    {
                        asked.clear();
                    }
                    line = huntWhyInvite(asked, it->second.where);
                }
            }
            else
            {
                for (const auto& [id, recent] : gRecent)
                {
                    if (recent.playerId == player->id && now < recent.until)
                    {
                        who  = id;
                        line = huntWhyInvite(recent.asked, recent.where);
                        break;
                    }
                }
            }
            if (!line.empty())
            {
                sayFrom(who, player, row.kind, line);
                taken.push_back(key);
            }
            continue;
        }
        if (const auto invite = huntInviteAnswer(online, player, row.text); !invite.line.empty())
        {
            uint32 speaker = row.hearer;
            if (invite.lead != 0)
            {
                speaker = invite.lead;
            }
            sayFrom(speaker, player, row.kind, invite.line);
            taken.push_back(key);
            continue;
        }
        const auto party = huntPartyLine(row.text, ownerZone(player), nmViews(), helped);
        if (party.kind == HuntPartyKind::Ask)
        {
            uint32 speaker = 0;
            if (helped)
            {
                speaker = lead;
            }
            if (speaker == 0)
            {
                if (const auto hearer = std::ranges::find(online, row.hearer, &Bot::charId);
                    hearer != online.end() && sageBot(*hearer) && partyWith(hearer->entity(), player->id))
                {
                    speaker = row.hearer;
                }
            }
            if (speaker != 0)
            {
                askWhichNm(online, player, row.kind, std::vector<uint32>{ speaker }, party.ask);
            }
            continue;
        }
        if (party.kind == HuntPartyKind::Status && helped)
        {
            if (const auto it = gHelp.find(lead); it != gHelp.end())
            {
                const auto& help = it->second;
                std::string_view nm;
                if (!help.follow)
                {
                    nm = help.nmName;
                }
                bool beside = false;
                if (const auto who = std::ranges::find(online, lead, &Bot::charId); who != online.end() && who->entity() != nullptr &&
                                                                                     who->entity()->loc.zone != nullptr && player->loc.zone != nullptr &&
                                                                                     who->entity()->getZone() == player->getZone())
                {
                    beside = distance(who->entity()->loc.p, player->loc.p) <= 8.0f;
                }
                const auto line = huntPlanLine(zoneLabel(player), nm, nmZoneLabel(help.zone), help.follow, beside);
                sayFrom(lead, player, row.kind, line);
                // "are you coming here?" still follows. The status is said, and the line stays for that order.
                if (!huntComingFollow(row.text))
                {
                    taken.push_back(key);
                }
            }
            continue;
        }
        // A bare full name ("Serket") is an answer only while "which NM?" is open. A bare alias still switches a live row.
        const auto bareName   = huntBareFollowName(row.text, ownerZone(player), nmViews());
        const bool whichOpen  = huntWhichNmOpen(player->id);
        const bool bareAlias  = !bareName.empty() && !huntBareAlias(row.text).empty();
        const bool bareFollow = party.kind == HuntPartyKind::Pass && !bareName.empty() && huntBareTakes(helped, whichOpen, bareAlias);
        if ((party.kind == HuntPartyKind::Nm && helped) || (bareFollow && helped))
        {
            const auto offer = retargetPlayer(online, player, row.kind, folded);
            if (!offer.ask.empty())
            {
                std::vector<uint32> heard;
                if (lead != 0)
                {
                    heard.push_back(lead);
                }
                askWhichNm(online, player, row.kind, heard, offer.ask);
                continue;
            }
            if (offer.lead != nullptr && !offer.say.empty())
            {
                sayFrom(offer.lead->charId, player, row.kind, offer.say);
                taken.push_back(key);
            }
            else if (offer.already)
            {
                taken.push_back(key);
            }
            if (bareFollow)
            {
                huntClearWhichNm(player->id);
            }
            continue;
        }
        if ((party.kind != HuntPartyKind::Nm && !bareFollow) || helped)
        {
            continue;
        }
        uint32 sageId = 0;
        if (const auto hearer = std::ranges::find(online, row.hearer, &Bot::charId);
            hearer != online.end() && sageBot(*hearer) && partyWith(hearer->entity(), player->id))
        {
            sageId = row.hearer;
        }
        if (sageId == 0)
        {
            for (const auto id : watch)
            {
                const auto bot = std::ranges::find(online, id, &Bot::charId);
                if (bot == online.end() || !sageBot(*bot) || !partyWith(bot->entity(), player->id))
                {
                    continue;
                }
                sageId = id;
                break;
            }
        }
        if (sageId == 0)
        {
            continue;
        }
        const std::vector<uint32> only{ sageId };
        const auto                offer = sageOffer(online, player, folded, only, false, party.name, row.kind);
        if (!offer.ask.empty())
        {
            askWhichNm(online, player, row.kind, { sageId }, offer.ask);
            continue;
        }
        if (offer.tooLow && offer.lead != nullptr)
        {
            const auto* PSage = offer.lead->entity();
            const auto  level = PSage != nullptr ? static_cast<int>(PSage->GetMLevel()) : 0;
            sayFrom(offer.lead->charId, player, row.kind, huntTooLowLine(level));
            taken.push_back(key);
            continue;
        }
        if (offer.taken && offer.lead != nullptr)
        {
            const bool withHelper = partyWith(offer.lead->entity(), player->id);
            const bool willInvite = offer.invite && offer.lead->entity() != nullptr && !invitesHeld(*offer.lead);
            const bool inParty    = huntAskerInOtherParty(player->PParty != nullptr, withHelper);
            const bool refused    = invitesRefused(player->id);
            sayFrom(offer.lead->charId, player, row.kind, huntOfferLine(offer.what, willInvite, inParty, refused, withHelper));
            huntClearWhichNm(player->id);
            taken.push_back(key);
        }
    }
    if (taken.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        std::erase_if(bot.heard, [&](const Heard& heard)
        {
            return std::ranges::find(taken, heard.from + "|" + heard.text) != taken.end();
        });
    }
}

void noteHuntChat(std::vector<Bot>& online, const std::set<std::string>& botNames)
{
    // Offline rows go before the camp reply, so a logged-out helper's stale flag cannot eat the line.
    if (huntHelpFixOn())
    {
        forgetOfflineHelpers(online);
        noteFollowNm(online, botNames);
    }
    if (!huntHelpOn())
    {
        gPending.clear();
        return;
    }
    if (!huntHelpFixOn())
    {
        forgetOfflineHelpers(online);
    }

    for (const auto& [stamp, text] : takeHuntParses())
    {
        const auto pending = gPending.find(stamp);
        if (pending == gPending.end())
        {
            continue;
        }
        const auto saved = pending->second;
        gPending.erase(pending);
        const auto folded = fold(text);
        if (folded.empty() || folded == "none")
        {
            continue;
        }
        auto* player = zoneutils::GetChar(saved.playerId);
        if (player == nullptr || isPoolChar(player->id))
        {
            continue;
        }
        const auto parsed = parseTarget(fold(std::string("help farm ") + text), player);
        if (!parsed.ask.empty())
        {
            askWhichNm(online, player, saved.kind, saved.heard, parsed.ask);
        }
        else if (parsed.target.has_value())
        {
            // The player already has a row (it was live, or it opened while the model was thinking): the name is
            // a retarget, with the level check and one answer. Switch off: startHelp rewrites the row, as before.
            if (huntChatRetargets(huntHelpFixOn() && helpingPlayer(player->id) > 0, true))
            {
                const auto offer = retargetTo(online, player, saved.kind, parsed, fold(saved.line));
                if (offer.lead != nullptr && !offer.say.empty())
                {
                    if (isPartyKind(saved.kind) && partyWith(offer.lead->entity(), player->id))
                    {
                        partySay(*offer.lead, offer.say);
                    }
                    else
                    {
                        speak(*offer.lead, player, saved.kind, offer.say);
                    }
                }
                continue;
            }
            startHelp(online, player, saved.kind, *parsed.target, saved.heard);
        }
    }

    struct Line
    {
        uint8                kind{};
        std::string          from;
        std::string          text;
        std::vector<uint32>  heard;
    };
    std::unordered_map<std::string, Line> lines;
    for (auto& bot : online)
    {
        for (const auto& heard : bot.heard)
        {
            if (heard.from.empty() || heard.from == bot.name)
            {
                continue;
            }
            const bool channel = isSayKind(heard.kind) || isShoutKind(heard.kind) || isTellKind(heard.kind) || isPartyKind(heard.kind);
            if (!channel)
            {
                continue;
            }
            const auto key = fmt::format("{}|{}|{}", heard.kind, heard.from, heard.text);
            auto&      row = lines[key];
            if (row.text.empty())
            {
                row.kind = heard.kind;
                row.from = heard.from;
                row.text = heard.text;
            }
            row.heard.push_back(bot.charId);
        }
    }

    std::vector<std::string> taken;
    for (const auto& [key, row] : lines)
    {
        if (botNames.contains(row.from))
        {
            continue;
        }
        auto* player = zoneutils::GetCharByName(row.from);
        if (player == nullptr || isPoolChar(player->id) || player->loc.zone == nullptr)
        {
            continue;
        }
        const auto folded = fold(row.text);
        if (helpingPlayer(player->id) > 0 && saysThanks(folded))
        {
            thankHelpers(online, player, row.kind);
            taken.push_back(key);
            continue;
        }
        if (const auto line = campAnswerLine(player->id, row.text); !line.empty())
        {
            const auto speakerId = campSpeakerFor(player->id);
            auto       speaker   = online.end();
            if (speakerId != 0)
            {
                speaker = std::ranges::find(online, speakerId, &Bot::charId);
            }
            if (speaker != online.end())
            {
                ShowInfoFmt("bots: {} answers {} about the camp ({})", speaker->name, player->getName(), line);
                if (isPartyKind(row.kind) && partyWith(speaker->entity(), player->id))
                {
                    partySay(*speaker, line);
                }
                else
                {
                    speak(*speaker, player, row.kind, line);
                }
                taken.push_back(key);
            }
            continue;
        }
        if (huntHelpFixOn())
        {
            const auto invite = huntInviteAnswer(online, player, folded);
            if (!invite.line.empty())
            {
                if (const auto speaker = std::ranges::find(online, invite.lead, &Bot::charId); speaker != online.end())
                {
                    speak(*speaker, player, row.kind, invite.line);
                }
                taken.push_back(key);
                continue;
            }
        }
        // Party "help me" stays an attack for planOrder. A hunt or quest request is handled here
        // first (handleChat calls noteHuntChat before planOrder). Taken lines are pulled off heard.
        // HUNTHELP_FIX: "help me hunt" is such a request, and a bare name that answers an open "which NM?"
        // passes too ("Eastern Shadow" is not a help phrase). Switch off: whichOpen is false, the old gate.
        const bool  party     = isPartyKind(row.kind);
        const bool  request   = party && orderHelpRequest(folded, huntHelpFixOn());
        const bool  whichOpen = huntHelpFixOn() && huntWhichNmOpen(player->id);
        std::string bare;
        if (whichOpen)
        {
            bare = huntBareFollowName(folded, ownerZone(player), nmViews());
        }
        if (!huntPartyGate(party, request, whichOpen, !bare.empty()))
        {
            continue;
        }
        if (!bare.empty())
        {
            if (huntChatRetargets(helpingPlayer(player->id) > 0, true))
            {
                const auto offer = retargetPlayer(online, player, row.kind, folded);
                if (offer.lead != nullptr && !offer.say.empty())
                {
                    speak(*offer.lead, player, row.kind, offer.say);
                }
                huntClearWhichNm(player->id);
                taken.push_back(key);
                continue;
            }
            const auto named = parseTarget(std::string("help with ") + folded, player);
            if (named.target.has_value())
            {
                startHelp(online, player, row.kind, *named.target, row.heard);
                huntClearWhichNm(player->id);
                if (helpingPlayer(player->id) == 0)
                {
                    sorryOnce(online, player, row.kind, row.text, row.heard);
                }
                taken.push_back(key);
                continue;
            }
        }
        const auto parsed = parseTarget(folded, player);
        if (!parsed.ask.empty())
        {
            askWhichNm(online, player, row.kind, row.heard, parsed.ask);
            taken.push_back(key);
            continue;
        }
        if (parsed.target.has_value())
        {
            if (huntChatRetargets(huntHelpFixOn() && helpingPlayer(player->id) > 0, true))
            {
                const auto offer = retargetPlayer(online, player, row.kind, folded);
                if (offer.lead != nullptr && !offer.say.empty())
                {
                    speak(*offer.lead, player, row.kind, offer.say);
                }
                taken.push_back(key);
                continue;
            }
            startHelp(online, player, row.kind, *parsed.target, row.heard);
            if (helpingPlayer(player->id) == 0)
            {
                sorryOnce(online, player, row.kind, row.text, row.heard);
            }
            taken.push_back(key);
            continue;
        }
        // A request with no parsed target may still be a hunt the model can name. Party chat is
        // also parsed by planOrder, so the line is taken after the model ask and is not answered twice.
        // An attack plea ("help me kill it") is not a request and does not open that ask.
        // lfm / lfg / looking for / kill / beat / slay / defeat / take down with no target do not open that ask.
        // HUNTHELP_FIX: "this nm here", or a place ("ronfaure"), is a target, so the model still hears it.
        // "we need to defeat the timer" has neither and stays blocked. Switch off: described is false and is not read.
        // Only party lines pass through orderHelpRequest: say, shout and tell help asks go to the model as before.
        const bool described = huntHelpFixOn() && huntDescribedAsk(folded, huntZoneNames());
        const bool looseOk   = !huntHelpFixOn() || huntLooseFollow(huntNeedsNm(folded), described);
        const bool namedCue  = huntLineNamesNm(folded, player) || huntWantsHere(folded) || described || (huntHelpFixOn() && huntFollowCue(folded));
        const bool extraOk   = huntExtraRowOk(huntHelpFixOn() && huntExtraAsk(folded), huntClassicAsk(folded), namedCue);
        if ((!party || request) && helpIntent(folded) && !notAHunt(folded) && !row.heard.empty() && looseOk && extraOk)
        {
            if (const auto bot = std::ranges::find(online, row.heard.front(), &Bot::charId); bot != online.end())
            {
                // Party chat is parsed again by planOrder. Take the line only once the model
                // was actually asked, so a full queue does not swallow it with no reply.
                if (tryModel(*bot, player, row.kind, row.text, folded, row.heard) && isPartyKind(row.kind))
                {
                    taken.push_back(key);
                }
            }
        }
    }

    if (taken.empty())
    {
        return;
    }
    for (auto& bot : online)
    {
        std::erase_if(bot.heard, [&](const Heard& heard)
        {
            const auto key = fmt::format("{}|{}|{}", heard.kind, heard.from, heard.text);
            return std::ranges::find(taken, key) != taken.end();
        });
    }
}

auto huntHelpActive(const uint32 charId) -> bool
{
    const auto it = gHelp.find(charId);
    return it != gHelp.end() && helpOn(it->second);
}

auto huntHelpFollows(const uint32 charId) -> bool
{
    const auto it = gHelp.find(charId);
    return it != gHelp.end() && helpOn(it->second) && it->second.follow;
}

auto huntHelpRow(const uint32 charId) -> std::optional<HuntHelpRow>
{
    const auto it = gHelp.find(charId);
    if (it == gHelp.end() || !helpOn(it->second))
    {
        return std::nullopt;
    }
    HuntHelpRow row;
    row.player = it->second.playerName;
    row.what   = it->second.nmName;
    return row;
}

auto sageHelping(const uint32 charId) -> bool
{
    const auto it = gHelp.find(charId);
    return it != gHelp.end() && it->second.sage;
}

auto huntHelpFacts(const uint32 charId) -> std::optional<HuntHelpFacts>
{
    if (!huntHelpFixOn())
    {
        return std::nullopt;
    }
    const auto now = timer::now();
    std::erase_if(gRecent, [&](const auto& row) { return now >= row.second.until; });
    if (const auto it = gHelp.find(charId); it != gHelp.end() && helpOn(it->second))
    {
        const auto& help = it->second;
        HuntHelpFacts facts;
        facts.player = help.playerName;
        if (!help.follow && !help.nmName.empty() && help.nmName != "that")
        {
            facts.nm = help.nmName;
        }
        facts.asked = help.asked;
        if (facts.asked.empty())
        {
            facts.asked = facts.nm;
        }
        facts.where = help.where;
        if (facts.where.empty())
        {
            facts.where = "the linkshell";
        }
        facts.zone     = help.zone;
        facts.zoneName = nmZoneLabel(help.zone);
        facts.follow   = help.follow || help.nmName == "that" || help.nmName.empty();
        facts.waiting  = help.goneAt != timer::time_point{};
        return facts;
    }
    if (const auto it = gRecent.find(charId); it != gRecent.end())
    {
        const auto& recent = it->second;
        HuntHelpFacts facts;
        facts.player  = recent.player;
        facts.nm      = recent.nm;
        facts.asked   = recent.asked;
        facts.where   = recent.where;
        facts.why     = recent.why;
        facts.recent  = true;
        return facts;
    }
    return std::nullopt;
}

auto huntInviteKind(const uint32 botId, const uint32 fromId) -> HuntInviteKind
{
    HuntInviteKind kind;
    const auto     it = gHelp.find(botId);
    if (it == gHelp.end() || !helpOn(it->second))
    {
        return kind;
    }
    if (fromId == it->second.playerId)
    {
        kind.helped = true;
        return kind;
    }
    for (const auto& [id, help] : gHelp)
    {
        if (id == fromId && help.playerId == it->second.playerId && helpOn(help))
        {
            kind.coHelper = true;
            return kind;
        }
    }
    if (isPoolChar(fromId))
    {
        kind.otherBot = true;
    }
    return kind;
}

void huntHelpHeld(Bot& bot, CCharEntity* PChar, const char* reason)
{
    (void)PChar;
    if (reason == nullptr || reason[0] == '\0')
    {
        return;
    }
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end() || !helpOn(it->second))
    {
        return;
    }
    auto& help = it->second;
    if (help.heldWhy != reason)
    {
        help.heldWhy  = reason;
        help.heldTold = false;
        ShowInfoFmt("bots: {} hunt help held: {}", bot.name, reason);
    }
    if (help.heldTold)
    {
        return;
    }
    auto* player = zoneutils::GetChar(help.playerId);
    if (player == nullptr || isPoolChar(player->id))
    {
        return;
    }
    auto kind = static_cast<uint8>(MESSAGE_TELL);
    if (help.replyKind != 0)
    {
        kind = help.replyKind;
    }
    speak(bot, player, kind, fmt::format("hunt help held: {}", reason));
    help.heldTold = true;
}

namespace
{
auto whichNmUntil() -> std::unordered_map<uint32, timer::time_point>&
{
    static std::unordered_map<uint32, timer::time_point> until;
    return until;
}

} // namespace

void huntNoteWhichNm(const uint32 playerId)
{
    if (!huntHelpFixOn() || playerId == 0)
    {
        return;
    }
    auto& until = whichNmUntil();
    until[playerId] = timer::now() + std::chrono::seconds(kHuntWhichSec);
    if (until.size() > 64)
    {
        const auto now = timer::now();
        std::erase_if(until, [&](const auto& row) { return now >= row.second; });
    }
}

auto huntWhichNmOpen(const uint32 playerId) -> bool
{
    if (!huntHelpFixOn() || playerId == 0)
    {
        return false;
    }
    auto&      until = whichNmUntil();
    const auto it    = until.find(playerId);
    if (it == until.end())
    {
        return false;
    }
    if (timer::now() >= it->second)
    {
        until.erase(it);
        return false;
    }
    return true;
}

void huntClearWhichNm(const uint32 playerId)
{
    whichNmUntil().erase(playerId);
}

auto huntBareFollow(const std::string& line, const CCharEntity* player) -> std::string
{
    return huntBareFollowName(line, ownerZone(player), nmViews());
}

auto huntLineNamesNm(const std::string& line, const CCharEntity* player) -> bool
{
    const auto hit = huntNmMatch(line, ownerZone(player), nmViews());
    return hit.kind == HuntNmKind::One || hit.kind == HuntNmKind::Ask;
}

auto huntPartyWith(const CCharEntity* helper, const uint32 playerId) -> bool
{
    return partyWith(helper, playerId);
}

auto huntInviteAnswer(std::vector<Bot>& online, CCharEntity* player, const std::string& line) -> HuntInviteReply
{
    HuntInviteReply out;
    if (!huntHelpFixOn() || player == nullptr || !huntInviteAsk(line))
    {
        return out;
    }
    const auto lead = leadIdFor(player->id);
    if (lead == 0)
    {
        return out;
    }
    const auto it = gHelp.find(lead);
    if (it == gHelp.end())
    {
        return out;
    }
    out.lead = lead;
    bool withLead = false;
    bool held     = false;
    if (const auto who = std::ranges::find(online, lead, &Bot::charId); who != online.end())
    {
        withLead = partyWith(who->entity(), player->id);
        held     = invitesHeld(*who);
    }
    const bool inOther = huntAskerInOtherParty(player->PParty != nullptr, withLead);
    const auto reply   = huntInviteReply(true, inOther, withLead, invitesRefused(player->id), held);
    out.line           = std::string(reply);
    if (reply == "inviting you")
    {
        it->second.inviteNow = true;
        it->second.askedAt   = {};
    }
    return out;
}

void huntHelpSteer(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick)
{
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    if (!helpOn(it->second))
    {
        endHelp(bot, &packets, PChar, "switch off");
        return;
    }
    auto& help = it->second;
    // Cleared on every early return. Set again only once this helper is at the camp.
    if (huntHelpFixOn())
    {
        help.phCamp = false;
        help.nmLive = false;
    }
    if (PChar == nullptr || PChar->PAI == nullptr)
    {
        huntHelpHeld(bot, PChar, "no character");
        return;
    }
    const auto now = timer::now();
    // GetChar walks every zone. While the player is already missing, look again every 2s.
    const bool holdLook = huntHelpFixOn() && help.goneAt != timer::time_point{} && help.lookAt != timer::time_point{} && now < help.lookAt + std::chrono::seconds(2);
    CCharEntity* player = nullptr;
    if (!holdLook)
    {
        player = zoneutils::GetChar(help.playerId);
        if (huntHelpFixOn())
        {
            help.lookAt = now;
        }
    }
    if (player != nullptr && isPoolChar(player->id))
    {
        endHelp(bot, &packets, PChar, "player left");
        return;
    }
    if (player == nullptr)
    {
        if (!huntHelpFixOn())
        {
            endHelp(bot, &packets, PChar, "player left");
            return;
        }
        if (help.goneAt == timer::time_point{})
        {
            help.goneAt = now;
            ShowInfoFmt("bots: {} waits: {} is zoning or away", bot.name, help.playerName);
        }
        bool sessionGone = false;
        if (help.sessionLook == timer::time_point{} || now >= help.sessionLook + std::chrono::seconds(30))
        {
            help.sessionLook = now;
            sessionGone      = !sessionLive(help.playerId);
        }
        const auto goneSec  = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(now - help.goneAt).count());
        const auto graceSec = static_cast<int>(huntZoneGraceMin()) * 60;
        const auto step     = huntGraceStep(goneSec, graceSec, sessionGone, false, false, help.joined);
        if (step == HuntGrace::Logout)
        {
            endHelp(bot, &packets, PChar, "logout");
            return;
        }
        if (step == HuntGrace::PlayerGone)
        {
            endHelp(bot, &packets, PChar, "player gone");
            return;
        }
        if (now >= help.until)
        {
            endHelp(bot, &packets, PChar, help.bye ? "thanks" : "time");
            return;
        }
        if (PChar->isDead() || charZoning(PChar) || PChar->status == xi::Status::Disappear)
        {
            const char* why = "zoning";
            if (PChar->health.hp <= 0)
            {
                why = "dead";
            }
            huntHelpHeld(bot, PChar, why);
            return;
        }
        if (!help.paused)
        {
            endRoute(PChar->id);
            help.paused = true;
        }
        pauseForHunt(bot, packets, PChar, now);
        // An NM row keeps walking. The player may be zoning toward it. A follow row holds.
        if (!help.follow && PChar->loc.zone != nullptr && PChar->getZone() != static_cast<xi::ZoneId>(help.zone))
        {
            if (help.routeAfter == timer::time_point{} || now >= help.routeAfter)
            {
                if (routeToZone(PChar, static_cast<xi::ZoneId>(help.zone), tick, "hunt help", &bot, &packets, {}) == RouteMove::Failed)
                {
                    help.routeAfter = now + std::chrono::seconds(60);
                }
            }
        }
        return;
    }
    if (huntHelpFixOn() && huntMarkBackAt(false, help.goneAt != timer::time_point{}))
    {
        ShowInfoFmt("bots: {} sees {} again", bot.name, help.playerName);
        help.goneAt      = {};
        help.sessionLook = {};
        help.backAt      = now;
    }
    if (huntHelpFixOn() && player != nullptr && huntMarkBackAt(charZoning(player) || player->status == xi::Status::Disappear, false))
    {
        help.backAt = now;
    }
    // isDead() is also true while status is Disappear, which is a zone change. HP is the death.
    // Switch off leaves the row, as before this check existed.
    if (huntHelpFixOn() && (player->PAI == nullptr || player->health.hp <= 0))
    {
        endHelp(bot, &packets, PChar, "player died");
        return;
    }
    if (timer::now() >= help.until)
    {
        if (help.spoken)
        {
            speak(bot, player, MESSAGE_TELL, "goodbye");
        }
        endHelp(bot, &packets, PChar, help.bye ? "thanks" : "time");
        return;
    }
    if (PChar->isDead() || charZoning(PChar) || PChar->status == xi::Status::Disappear)
    {
        const char* why = "zoning";
        if (PChar->health.hp <= 0)
        {
            why = "dead";
        }
        huntHelpHeld(bot, PChar, why);
        return;
    }

    const bool together = partyWith(PChar, player->id);
    // HUNTHELP_FIX: joined, and the party list is reloading after a zone change. Set below, false with the switch off.
    bool       regroup  = false;
    // A co-helper can be in the lead's party before this steer has seen the player there. joined is
    // still false, so the leave below would drop them, and the lead would not invite again.
    // Stamp the reload grace too: an empty backAt on this first tick looks like a real leave.
    bool withLead = false;
    if (huntHelpFixOn() && !help.lead && !together)
    {
        const auto leadId = leadIdFor(help.playerId);
        if (leadId != 0 && leadId != bot.charId)
        {
            const auto leadRow = gHelp.find(leadId);
            if (leadRow != gHelp.end() && leadRow->second.lead && leadRow->second.playerId == help.playerId)
            {
                withLead = partyWith(PChar, leadId);
            }
        }
    }
    if (huntCohelperJoined(huntHelpFixOn(), help.lead, together, withLead))
    {
        help.joined = true;
        if (help.backAt == timer::time_point{})
        {
            help.backAt = now;
        }
    }
    if (together)
    {
        help.joined = true;
        const bool playerZoning = charZoning(player) || player->status == xi::Status::Disappear;
        if (!huntHelpFixOn() || !playerZoning)
        {
            help.backAt = {};
        }
    }
    else if (help.joined)
    {
        const bool playerZoning = charZoning(player) || player->status == xi::Status::Disappear;
        const bool helperGap    = huntHelpFixOn() && partyGapOpen(PChar->id);
        if (huntHelpFixOn() && (huntMarkBackAt(playerZoning, false) || helperGap))
        {
            help.backAt = now;
        }
        int sinceSeen = -1;
        if (help.backAt != timer::time_point{})
        {
            sinceSeen = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(now - help.backAt).count());
        }
        const bool leave = !huntHelpFixOn() || huntLeftParty(true, false, playerZoning, sinceSeen, helperGap);
        if (leave)
        {
            if (help.spoken)
            {
                speak(bot, player, MESSAGE_TELL, "goodbye");
            }
            endHelp(bot, &packets, PChar, "left the party");
            return;
        }
        // Still inside the grace. Everything below that leaves a party, invites, or ends for "another player"
        // reads the same half-loaded list, so it waits too. The walk further down still runs.
        regroup = huntRegroupWait(huntHelpFixOn(), help.joined, together, leave);
    }
    if (huntHelpFixOn() && help.inviteSent && !together && !regroup)
    {
        const bool pending = player->InvitePending.entity.UniqueNo == PChar->id;
        if (pending)
        {
            help.inviteLive = true;
        }
        else if (help.inviteLive)
        {
            help.inviteSent = false;
            help.inviteLive = false;
            ShowInfoFmt("bots: {} invite to {} was declined", bot.name, help.playerName);
        }
    }
    help.heldWhy.clear();
    help.heldTold = false;

    if (!help.paused)
    {
        endRoute(PChar->id);
        help.paused = true;
    }
    pauseForHunt(bot, packets, PChar, timer::now());

    if (!together && !regroup && realInParty(PChar))
    {
        endHelp(bot, &packets, PChar, "with another player");
        return;
    }

    auto tellHeld = [&]()
    {
        if (!huntHelpFixOn() || help.inviteSent || help.offeredAt == timer::time_point{} || now < help.offeredAt + std::chrono::seconds(60))
        {
            return;
        }
        const bool fullNow = player->PParty != nullptr && (player->PParty->IsFull() || player->PParty->members.size() >= 6);
        const bool inParty = player->PParty != nullptr;
        const auto why     = huntInviteWhy(huntInviteHold(invitesHeld(bot), fullNow, invitesRefused(player->id), inParty));
        if (why.empty())
        {
            return;
        }
        if (!help.inviteWhySaid && help.lead)
        {
            const auto kind = help.replyKind != 0 ? help.replyKind : static_cast<uint8>(MESSAGE_TELL);
            speak(bot, player, kind, std::string(why));
            help.inviteWhySaid = true;
        }
        if (help.cannotLog == timer::time_point{} || now >= help.cannotLog + std::chrono::seconds(60))
        {
            ShowInfoFmt("bots: {} cannot invite {} yet: {}", bot.name, help.playerName, why);
            help.cannotLog = now;
        }
    };
    // regroup: the player zoned and the list is not back. No leaveParty and no second invite: with two helpers
    // that broke the party up, and the help then ended as "left the party".
    if (!together && !regroup)
    {
        const bool full = player->PParty != nullptr && (player->PParty->IsFull() || player->PParty->members.size() >= 6);
        if (full && !huntHelpFixOn())
        {
            if (help.lead && !help.fullSaid)
            {
                speak(bot, player, MESSAGE_TELL, "your party is full");
                help.fullSaid = true;
            }
            endHelp(bot, &packets, PChar, "party full");
            return;
        }
        if (full)
        {
            tellHeld();
            const bool due = help.offeredAt == timer::time_point{} || now >= help.offeredAt + std::chrono::seconds(60);
            if (due)
            {
                endHelp(bot, &packets, PChar, "party full");
            }
            return;
        }
        // S415 R26: a lead zoning or just zoned in sends no invite (invitesHeld); it neither leaves its party nor marks
        // the ask until it can (the follow below still runs).
        const bool held = help.lead && invitesHeld(bot);
        const bool fast = huntHelpFixOn() && help.inviteNow;
        // Leave a bot-only party first, so the player is not pulled into it and the rest of the crew is not walked off.
        // The first tick after the offer does not wait 5s, and invites on that same tick once the leave has landed.
        if (!held && PChar->PParty != nullptr)
        {
            const bool due = help.leftAt == timer::time_point{} || now > help.leftAt + std::chrono::seconds(5);
            if ((help.leftAt == timer::time_point{} || due) && (fast || due))
            {
                help.leftAt = now;
                leaveParty(bot, packets);
            }
            if (PChar->PParty != nullptr || !fast)
            {
                tellHeld();
                return;
            }
        }
        if (!held && PChar->PParty == nullptr && player->PParty == nullptr && !invitesRefused(player->id) && help.lead && !charZoning(PChar) && !charZoning(player) &&
            (fast || help.askedAt == timer::time_point{} || now > help.askedAt + std::chrono::seconds(15)))
        {
            // The ordinary invite list refuses a gap wider than PARTY_LEVEL_SPREAD. A level 75 helping
            // on a level 29 NM is the point of this, so the packet goes out here.
            // S415 R26: the zoning hold is checked above (held); another refusal is retried after 15 s as before.
            if (inviteChar(bot, packets, player->id, player->getZone() == PChar->getZone() ? player->targid : 0))
            {
                help.inviteSent = true;
            }
            help.inviteNow = false;
            help.askedAt   = now;
        }
        tellHeld();
    }
    else if (together && help.lead && PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && !PChar->PParty->IsFull() && PChar->PParty->members.size() < 6 &&
             !invitesHeld(bot)) // S415 R26
    {
        // Out of the party, invite no longer pending, slot at least 30s old: clear it, then the loop below
        // can invite again. Not while that helper is zoning: the member list lies for a moment.
        // Switch off: this block does not run, and brought[] is left as it was.
        if (huntHelpFixOn())
        {
            const auto releaseBrought = [&](uint32& slot, timer::time_point& filled)
            {
                if (slot == 0 || partyGapOpen(slot) || partyGapOpen(PChar->id))
                {
                    return;
                }
                auto*      who     = zoneutils::GetChar(slot);
                const bool pending = who != nullptr && who->InvitePending.entity.UniqueNo == PChar->id;
                if (who != nullptr && charZoning(who))
                {
                    return;
                }
                int sinceFill = -1;
                if (filled != timer::time_point{})
                {
                    sinceFill = static_cast<int>(std::chrono::duration_cast<std::chrono::seconds>(now - filled).count());
                }
                if (!huntBroughtRelease(partyWith(PChar, slot), pending, sinceFill))
                {
                    return;
                }
                slot   = 0;
                filled = {};
            };
            releaseBrought(help.brought[0], help.broughtAt[0]);
            releaseBrought(help.brought[1], help.broughtAt[1]);
        }
        for (const auto& [id, other] : gHelp)
        {
            // Two slots. A third invite used to overwrite brought[1], and that helper was asked again.
            if (huntBringFull(help.brought[0], help.brought[1]))
            {
                break;
            }
            if (id == bot.charId || other.playerId != help.playerId || partyWith(PChar, id))
            {
                continue;
            }
            if (help.brought[0] == id || help.brought[1] == id)
            {
                continue;
            }
            auto* who = zoneutils::GetChar(id);
            if (who == nullptr || charZoning(who) || charZoning(PChar))
            {
                continue;
            }
            // S415 R26: marked as brought only when the invite went out (the zoning hold retries it on a later tick).
            // A miss is this helper. Later helpers are still asked (a break here left them out).
            if (huntBringStep(inviteChar(bot, packets, who->id, who->getZone() == PChar->getZone() ? who->targid : 0)) != HuntBringStep::Take)
            {
                continue;
            }
            if (help.brought[0] == 0)
            {
                help.brought[0] = id;
                if (huntHelpFixOn())
                {
                    help.broughtAt[0] = now;
                }
            }
            else if (help.brought[1] == 0)
            {
                help.brought[1] = id;
                if (huntHelpFixOn())
                {
                    help.broughtAt[1] = now;
                }
            }
        }
    }

    if (help.follow)
    {
        const bool here = player->loc.zone != nullptr && PChar->loc.zone != nullptr && player->getZone() == PChar->getZone();
        const bool camped = huntHelpFixOn() && here && PChar->PParty != nullptr && pullerOf(PChar) == PChar->id && PChar->PParty->GetLeader() != nullptr &&
                            followCampLeashed(PChar->PParty->GetLeader());
        if (camped)
        {
            // pull() owns the walk. Gluing the puller to the player's feet cancelled every pull.
            shiftFollowCamp(PChar->PParty->GetLeader(), player->loc.p);
            if (player->PAI != nullptr && player->PAI->IsEngaged())
            {
                if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
                {
                    bot.focusTarget = mob->id;
                }
            }
            else
            {
                bot.focusTarget = 0;
                // Waiting at camp: stay with the player. An outbound pull is left to pull(), which walks later this tick.
                if (!pullerOut(PChar) && distance(PChar->loc.p, player->loc.p) > 8.0f)
                {
                    walkTo(PChar, player->loc.p, 5.0f, timer::now(), "hunt help", &bot, &packets);
                }
            }
            return;
        }
        followHelp(bot, packets, PChar, player, help, together, tick);
        return;
    }

    // Two helpers on one camp split it: the lead guards the player, the other works the far placeholders.
    const auto helpers = std::ranges::count_if(gHelp, [&](const auto& row) { return row.second.playerId == help.playerId && !row.second.follow; });
    const bool pair    = helpers >= 2;
    const bool guard   = pair && help.lead;
    const auto camp    = survey(help, PChar, player, pair && !help.lead ? kGuardNear : 0.0f);
    if (huntHelpFixOn())
    {
        const bool inZone = PChar->loc.zone != nullptr && PChar->getZone() == static_cast<xi::ZoneId>(help.zone);
        const bool near   = camp.have && distance(PChar->loc.p, camp.pos) < kHuntCampNear;
        bool       engagedNm = false;
        bool       engagedPh = false;
        if (PChar->PAI != nullptr && PChar->PAI->IsEngaged())
        {
            if (const auto* target = PChar->GetBattleTarget(); target != nullptr)
            {
                if (camp.fight != 0 && target->id == camp.fight)
                {
                    if (camp.nm)
                    {
                        engagedNm = true;
                    }
                    else
                    {
                        engagedPh = true;
                    }
                }
                else if (camp.have && target->loc.zone != nullptr && target->loc.zone == PChar->loc.zone &&
                         placeholderFight(help.nmName, target) && distance(target->loc.p, camp.pos) < kHuntCampNear)
                {
                    engagedPh = true;
                }
            }
        }
        const bool nmUp = camp.nm || camp.nmHere;
        const auto at   = huntCampAt(inZone, nmUp, engagedPh, engagedNm, near);
        help.nmLive     = at.nm;
        help.phCamp     = at.ph;
    }
    // The lead calls the pop, once, the way a player would: party chat when grouped, else a tell.
    if (help.lead && camp.nm && !help.popSaid)
    {
        help.popSaid    = true;
        const auto line = fmt::format("{} is up!", prettyName(help.nmName));
        if (together)
        {
            partySay(bot, line);
        }
        else
        {
            tell(bot, help.playerName, line);
        }
        ShowInfoFmt("bots: {} calls the pop of {} for {}", bot.name, help.nmName, help.playerName);
    }
    else if (!camp.nm && camp.have)
    {
        help.popSaid = false;
    }
    if (together && player->PAI != nullptr && player->PAI->IsEngaged() && player->loc.zone != nullptr && player->getZone() == PChar->getZone())
    {
        if (auto* mob = dynamic_cast<CMobEntity*>(player->GetBattleTarget()); liveMob(mob) && !otherCamper(PChar, mob, player))
        {
            bot.focusTarget = mob->id;
            return;
        }
    }
    if (guard && together && player->loc.zone != nullptr && PChar->loc.zone != nullptr && player->getZone() == PChar->getZone() &&
        player->getZone() == static_cast<xi::ZoneId>(help.zone))
    {
        if (camp.fight != 0 && !camp.blocked && (camp.nm || camp.fightAway <= kGuardNear))
        {
            bot.focusTarget = camp.fight;
            return;
        }
        if (PChar->PAI->IsEngaged())
        {
            return; // a mob on the guard: the ordinary fight finishes it
        }
        if (distance(PChar->loc.p, player->loc.p) > 6.0f)
        {
            walkTo(PChar, player->loc.p, 4.0f, timer::now(), "hunt help", &bot, &packets);
        }
        return;
    }
    const auto walkZone = [&](const position_t& at) -> void
    {
        if (help.routeAfter != timer::time_point{} && timer::now() < help.routeAfter)
        {
            return;
        }
        const auto step = routeToZone(PChar, static_cast<xi::ZoneId>(help.zone), tick, "hunt help", &bot, &packets, at);
        if (step == RouteMove::Failed)
        {
            help.routeAfter = timer::now() + std::chrono::seconds(60);
        }
    };
    if (!camp.have)
    {
        if (PChar->loc.zone != nullptr && PChar->getZone() != static_cast<xi::ZoneId>(help.zone))
        {
            walkZone({});
        }
        return;
    }
    if (PChar->loc.zone == nullptr || PChar->getZone() != static_cast<xi::ZoneId>(help.zone))
    {
        walkZone(camp.pos);
        return;
    }
    if (routeNamed(PChar->id, "hunt help"))
    {
        endRoute(PChar->id);
    }

    const bool playerHere = player->loc.zone != nullptr && player->getZone() == PChar->getZone();
    const bool close      = together && playerHere && (distance(player->loc.p, camp.pos) < kTogether || distance(PChar->loc.p, player->loc.p) < kTogether);
    if (camp.fight != 0 && close && distance(PChar->loc.p, camp.pos) < kEngage)
    {
        bot.focusTarget = camp.fight;
        return;
    }
    if (camp.blocked)
    {
        bot.focusTarget = 0;
        if (PChar->PAI->IsEngaged())
        {
            disengage(bot, packets);
        }
        const float leeway = std::max(15.0f, static_cast<float>(settingOr<uint32>("bots.PLAYER_LEEWAY", 40)));
        if (distance(PChar->loc.p, camp.pos) < leeway)
        {
            float dx = PChar->loc.p.x - camp.pos.x;
            float dz = PChar->loc.p.z - camp.pos.z;
            if (std::fabs(dx) < 0.5f && std::fabs(dz) < 0.5f)
            {
                dx = 1.0f;
                dz = 0.0f;
            }
            const float len = std::sqrt(dx * dx + dz * dz);
            position_t  out = PChar->loc.p;
            out.x           = camp.pos.x + dx / len * (leeway + 2.0f);
            out.z           = camp.pos.z + dz / len * (leeway + 2.0f);
            walkTo(PChar, out, 4.0f, timer::now(), "hunt help", &bot, &packets);
        }
        return;
    }
    if (distance(PChar->loc.p, camp.pos) > 8.0f)
    {
        walkTo(PChar, camp.pos, 6.0f, timer::now(), "hunt help", &bot, &packets);
    }
}

void passHuntLoot(Bot& bot, PacketSystem& packets, CCharEntity* PChar)
{
    if (!huntHelpActive(bot.charId) || PChar == nullptr || PChar->PTreasurePool == nullptr || PChar->isInEvent())
    {
        return;
    }
    const auto it = gHelp.find(bot.charId);
    if (it == gHelp.end())
    {
        return;
    }
    auto* pool = PChar->PTreasurePool;
    bool  real = false;
    for (const auto* member : pool->getMembers())
    {
        if (member != nullptr && member->objtype == TYPE_PC && !isPoolChar(member->id))
        {
            real = true;
            break;
        }
    }
    if (!real)
    {
        return;
    }
    const auto& items = pool->getItems();
    for (uint8 slot = 0; slot < TREASUREPOOL_SIZE; ++slot)
    {
        const auto id = items[slot].ID;
        if (id == 0 || pool->hasLottedItem(PChar, slot) || pool->hasPassedItem(PChar, slot))
        {
            continue;
        }
        // One loot answer a tick (PX3): stop if something already answered this think, and record this one.
        if (answeredLoot(PChar->id))
        {
            return;
        }
        auto packet = makePacket<GP_CLI_COMMAND_TROPHY_ABSENCE>();
        packet->as<GP_CLI_COMMAND_TROPHY_ABSENCE>()->TrophyItemIndex = slot;
        send(bot, packets, *packet);
        markLootAnswered(PChar->id);
        if (!pool->hasPassedItem(PChar, slot) && items[slot].ID == id)
        {
            return;
        }
        const auto* item = xi::items::lookup(id);
        const auto  name = item != nullptr && !item->getName().empty() ? prettyName(item->getName()) : std::to_string(id);
        ShowInfoFmt("bots: {} passes {} for {}", bot.name, name, it->second.playerName);
        return;
    }
}

auto huntFollowRelevant(const std::vector<OrderPlan>& plans) -> bool
{
    for (const auto& plan : plans)
    {
        if (plan.order && (plan.order->kind == OrderKind::Camp || plan.order->kind == OrderKind::Pull || plan.order->kind == OrderKind::StopPull ||
                           plan.order->kind == OrderKind::Follow))
        {
            return true;
        }
        if (plan.note.find("told to pull only") != std::string::npos || plan.note.find("pull monsters back to camp") != std::string::npos)
        {
            return true;
        }
    }
    return false;
}

auto lineNames(const std::string& text, const std::string& name) -> bool
{
    if (name.empty())
    {
        return false;
    }
    return hasWord(fold(text), fold(name));
}

auto onlyBotInParty(const CCharEntity* helper) -> bool
{
    if (helper == nullptr || helper->PParty == nullptr)
    {
        return false;
    }
    int bots = 0;
    for (const auto* member : helper->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && isPoolChar(member->id))
        {
            ++bots;
        }
    }
    return bots == 1;
}

auto helperLabel(const std::vector<OrderPlan>& plans, const uint32 id, const CCharEntity* helper) -> std::string
{
    if (helper != nullptr)
    {
        return helper->getName();
    }
    if (const auto* bot = missionBot(id); bot != nullptr)
    {
        return bot->name;
    }
    for (const auto& plan : plans)
    {
        if (plan.bot != nullptr && plan.bot->charId == id)
        {
            return plan.bot->name;
        }
    }
    return {};
}

auto otherPoolBots(const CCharEntity* player, const uint32 helperId) -> bool
{
    if (player == nullptr || player->PParty == nullptr)
    {
        return false;
    }
    for (const auto* member : player->PParty->members)
    {
        if (member != nullptr && member->objtype == TYPE_PC && isPoolChar(member->id) && member->id != helperId)
        {
            return true;
        }
    }
    return false;
}

// The player's own party keeps the order unless it names this helper, or this helper is the only bot.
// A zoning helper (no entity) is still named from the bot, and is the only bot when the party has no other.
auto orderAddressesHelper(const CCharEntity* helper, const std::string& helperName, const std::string& text, const CCharEntity* player, const uint32 helperId) -> bool
{
    const bool names = !helperName.empty() && lineNames(text, helperName);
    if (helper != nullptr)
    {
        return orderAddressesFollowHelper(onlyBotInParty(helper), names);
    }
    const bool onlyBot = player != nullptr && player->PParty != nullptr && !otherPoolBots(player, helperId);
    return orderAddressesFollowHelper(onlyBot, names);
}

// "Kost pull" names Kost. The follow helper does not take that job.
auto namedOtherPuller(const std::vector<OrderPlan>& plans, const uint32 helperId, const std::string& text) -> bool
{
    for (const auto& plan : plans)
    {
        if (plan.bot == nullptr || plan.bot->charId == helperId || !plan.order || plan.order->kind != OrderKind::Pull)
        {
            continue;
        }
        if (lineNames(text, plan.bot->name))
        {
            return true;
        }
    }
    return false;
}

auto huntFollowGate(const std::vector<OrderPlan>& plans, const Heard& heard) -> std::optional<std::string>
{
    if (!huntHelpFixOn() || !huntFollowRelevant(plans))
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto* player = zoneutils::GetCharByName(heard.from);
    if (player == nullptr || isPoolChar(player->id))
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto pullerId = huntFollowFor(player->id);
    for (const auto& plan : plans)
    {
        if (!plan.order || plan.order->kind != OrderKind::Pull || plan.bot == nullptr)
        {
            continue;
        }
        const auto it = gHelp.find(plan.bot->charId);
        if (it != gHelp.end() && it->second.follow && it->second.playerId == player->id && helpOn(it->second))
        {
            pullerId = plan.bot->charId;
        }
    }
    if (pullerId == 0)
    {
        commitPullChoice();
        return std::nullopt;
    }
    auto* helper = zoneutils::GetChar(pullerId);
    const auto name = helperLabel(plans, pullerId, helper);
    const bool addressed = orderAddressesHelper(helper, name, heard.text, player, pullerId);
    if (!addressed || namedOtherPuller(plans, pullerId, heard.text))
    {
        commitPullChoice();
        return std::nullopt;
    }
    if (absentHelperHoldsOrder(helper != nullptr, addressed))
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    bool stop   = false;
    bool follow = false;
    for (const auto& plan : plans)
    {
        if (!plan.order)
        {
            continue;
        }
        if (plan.order->kind == OrderKind::StopPull)
        {
            stop = true;
        }
        if (plan.order->kind == OrderKind::Follow)
        {
            follow = true;
        }
    }
    auto* leader = helper->PParty != nullptr ? helper->PParty->GetLeader() : nullptr;
    const bool sameParty = leader != nullptr && player->PParty != nullptr && helper->PParty == player->PParty;
    const bool wasPuller = pullerOf(helper) == helper->id;
    if (follow || stop)
    {
        if (follow && followOrderBreaksCamp(sameParty))
        {
            breakCamp(leader);
        }
        else if (stop && leader != nullptr && wasPuller)
        {
            stopPulling(leader);
        }
        commitPullChoice();
        if (follow)
        {
            return std::string("following");
        }
        if (stopPullClaimsStopped(wasPuller && leader != nullptr))
        {
            return std::string("stopped pulling");
        }
        return std::string();
    }
    if (helper->loc.zone == nullptr || player->loc.zone == nullptr || helper->getZone() != player->getZone() || helper->PParty == nullptr ||
        helper->PParty != player->PParty || leader == nullptr)
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    const auto hold = followHoldSay(helper, player->loc.p);
    if (!hold.empty())
    {
        rollbackPullChoice();
        return hold;
    }
    const auto reach  = huntFollowReach(static_cast<float>(playerLeeway()));
    const auto family = pullOnlyList(helper);
    const auto block  = huntFollowBlock(helper, player->loc.p, reach, !family.empty());
    const auto plan   = huntFollowPlan(block, family);
    if (!plan.place)
    {
        rollbackPullChoice();
        if (plan.say.empty())
        {
            return std::string("nothing in range");
        }
        return plan.say;
    }
    if (!placeFollowCamp(leader, player->loc.p, pullerId, reach))
    {
        rollbackPullChoice();
        return std::string("still on the way");
    }
    commitPullChoice();
    markFollowCampPlaced(leader->id);
    return std::nullopt;
}

} // namespace bots
