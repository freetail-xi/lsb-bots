//
// A full bot-led party makes one bot leave so a real player can take the slot.
// PARTY_MAKE_ROOM defaults off. The player asks (tell, or /say /party within 30 yalms)
// or stands within 40 with Seek Party on. The bot who leaves matches the player's job,
// says so, and walks somewhere else. The leader invites once. 60 seconds with no accept
// and the party may fill from bots again.
//

#include "bots.h"
#include "bot_route.h"

#include "common/logging.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/party.h"
#include "map/utils/charutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace bots
{

namespace
{

constexpr auto  kOfferFor     = std::chrono::minutes(15);
constexpr auto  kDeclineSoon  = std::chrono::minutes(2); // a /say or /party "no" after this is not the offer. A tell has no limit.
constexpr auto  kSkipFor     = std::chrono::minutes(15);
constexpr auto  kAcceptFor   = std::chrono::seconds(60);
constexpr auto kLeaveFor   = std::chrono::seconds(30);
constexpr auto kRouteRetry = std::chrono::seconds(20);
constexpr float kAskRange    = 30.0f;
constexpr float kSeekRange   = 40.0f;
constexpr float kArrive      = 25.0f;
constexpr int   kXpGap       = 7;

enum class Role : uint8
{
    Tank,
    Healer,
    Support,
    Melee,
    Ranged,
    Nuker,
};

struct Asker
{
    uint32      id{};
    std::string name;
    uint8       job{};
};

struct Active
{
    Asker             asker;
    uint32            leaverId{};
    std::string       leaverName;
    bool              said{};
    bool              left{};
    bool              invited{};
    timer::time_point leftAt{};
    timer::time_point invitedAt{};
};

struct Room
{
    std::deque<Asker>     wait;
    std::optional<Active> active;
};

struct Offer
{
    uint32            leaderId{};
    timer::time_point until{};
    bool              open{ true };
    timer::time_point at{}; // when the offer was made; a /say "no" only counts soon after this
};

struct SkipRow
{
    uint32            leaderId{};
    timer::time_point until{};
};

struct Away
{
    uint32            leaderId{};
    xi::ZoneId        from{};
    Place             spot{};
    bool              haveSpot{};
    bool              logged{};
    bool              gaveUp{};
    int               fails{};
    timer::time_point leftAt{};
    timer::time_point nextTry{};
    timer::time_point until{};
};

struct XpWindow
{
    bool ok{};
    int  level{};
    int  lo{ 1 };
    int  hi{ 1 };
};

std::map<uint32, Room>    rooms;
std::map<uint32, Offer>   offers;
std::map<uint32, SkipRow> skips;
std::map<uint32, Away>    away;

auto findBot(std::vector<Bot>& online, const uint32 id) -> Bot*
{
    const auto it = std::ranges::find(online, id, &Bot::charId);
    return it == online.end() ? nullptr : &*it;
}

auto jobAbbr(const uint8 job) -> const char*
{
    static constexpr std::array<const char*, 23> names = {
        "??", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    return job < names.size() ? names[job] : "??";
}

auto roleOf(const xi::Job job) -> Role
{
    switch (job)
    {
        case xi::Job::WHM:
        case xi::Job::RDM:
        case xi::Job::SCH:
            return Role::Healer;
        case xi::Job::PLD:
        case xi::Job::NIN:
        case xi::Job::RUN:
        case xi::Job::WAR:
            return Role::Tank;
        case xi::Job::BRD:
        case xi::Job::COR:
        case xi::Job::GEO:
            return Role::Support;
        case xi::Job::RNG:
            return Role::Ranged;
        case xi::Job::BLM:
        case xi::Job::SMN:
            return Role::Nuker;
        default:
            return Role::Melee;
    }
}

auto wordsOf(const std::string& text) -> std::vector<std::string>
{
    std::vector<std::string> words;
    std::string              word;
    const auto               flush = [&]()
    {
        if (!word.empty())
        {
            words.push_back(std::move(word));
            word.clear();
        }
    };
    for (const unsigned char c : lowerCase(text))
    {
        if (std::isalpha(c) || c == '\'')
        {
            word.push_back(static_cast<char>(c));
        }
        else
        {
            flush();
        }
    }
    flush();
    return words;
}

// "need a whm", "need whm". "need a cure" is not a job.
// war, run, pup, and cor are also ordinary words, so those count only in capitals (WAR).
auto needsJob(const std::string& text) -> bool
{
    static constexpr std::array<std::string_view, 22> abbrs = {
        "war", "mnk", "whm", "blm", "rdm", "thf", "pld", "drk", "bst", "brd", "rng",
        "sam", "nin", "drg", "smn", "blu", "cor", "pup", "dnc", "sch", "geo", "run",
    };
    struct Word
    {
        std::string lower;
        bool        caps{};
    };
    std::vector<Word> words;
    std::string       lower;
    bool              caps = true;
    const auto        flush = [&]()
    {
        if (!lower.empty())
        {
            words.push_back(Word{ lower, caps });
        }
        lower.clear();
        caps = true;
    };
    for (const unsigned char c : text)
    {
        if (std::isalpha(c) || c == '\'')
        {
            lower.push_back(static_cast<char>(std::tolower(c)));
            if (std::isalpha(c) && std::islower(c))
            {
                caps = false;
            }
        }
        else
        {
            flush();
        }
    }
    flush();
    const auto ordinary = [](const std::string_view word)
    {
        return word == "war" || word == "run" || word == "pup" || word == "cor";
    };
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (words[i].lower != "need")
        {
            continue;
        }
        for (std::size_t j = i + 1; j < words.size() && j <= i + 4; ++j)
        {
            const auto& word = words[j];
            if (word.lower == "a" || word.lower == "an" || word.lower == "the" || word.lower == "one" || word.lower == "some")
            {
                continue;
            }
            if (std::ranges::find(abbrs, std::string_view(word.lower)) == abbrs.end() || (ordinary(word.lower) && !word.caps))
            {
                break;
            }
            return true;
        }
    }
    return false;
}

auto saysNo(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        const auto& word = words[i];
        if (word == "no" && i + 1 < words.size() && (words[i + 1] == "problem" || words[i + 1] == "worries"))
        {
            continue;
        }
        if (word == "no" || word == "nope" || word == "nah")
        {
            return true;
        }
    }
    return false;
}

// A reply to the offer, not a sentence that happens to contain "no". "no thanks" counts. "no idea" does not.
auto bareNo(const std::vector<std::string>& words) -> bool
{
    if (words.empty() || words.size() > 3 || !saysNo(words))
    {
        return false;
    }
    for (const auto& word : words)
    {
        if (word != "no" && word != "nope" && word != "nah" && word != "thanks" && word != "thank" && word != "ty")
        {
            return false;
        }
    }
    return true;
}

auto saysYes(const std::vector<std::string>& words) -> bool
{
    for (std::size_t i = 0; i < words.size(); ++i)
    {
        if (i > 0)
        {
            const auto& prev = words[i - 1];
            if (prev == "not" || prev == "no" || prev == "never" || prev == "dont" || prev == "don't" || prev == "see")
            {
                continue;
            }
        }
        const auto& word = words[i];
        if (word == "yes" || word == "yeah" || word == "yep" || word == "yup" || word == "yea" || word == "ya" || word == "sure" || word == "ok" || word == "okay")
        {
            return true;
        }
        const auto two = [&](const char* a, const char* b)
        {
            return word == a && i + 1 < words.size() && words[i + 1] == b;
        };
        if (two("i'm", "in") || two("im", "in") || two("i'll", "come") || two("ill", "come"))
        {
            return true;
        }
        if (word == "count" && i + 2 < words.size() && words[i + 1] == "me" && words[i + 2] == "in")
        {
            return true;
        }
    }
    return false;
}

auto partyFull(const CParty* party) -> bool
{
    return party != nullptr && (party->IsFull() || party->members.size() >= 6);
}

// Both ways: the player is within 7 of the party's highest, and not more than 7 above its lowest.
// That is the server's exp cut (experience_points.lua), applied to the player and to the party.
auto xpWindow(CParty* party, CCharEntity* player) -> XpWindow
{
    XpWindow out;
    if (party == nullptr || player == nullptr)
    {
        return out;
    }
    int  low  = 255;
    int  high = 0;
    bool any  = false;
    for (auto* member : party->members)
    {
        if (member == nullptr)
        {
            continue;
        }
        const int lv = static_cast<int>(charutils::GetExpLevel(member));
        low          = std::min(low, lv);
        high         = std::max(high, lv);
        any          = true;
    }
    if (!any)
    {
        return out;
    }
    out.level     = static_cast<int>(charutils::GetExpLevel(player));
    const int lo  = std::max(1, high - kXpGap);
    const int hi  = low + kXpGap;
    if (lo <= hi)
    {
        out.lo = lo;
        out.hi = hi;
        out.ok = out.level >= lo && out.level <= hi;
    }
    else
    {
        out.lo = low;
        out.hi = high;
        out.ok = false;
    }
    return out;
}

void declineLevel(const Bot& bot, const std::string& name, const XpWindow& span)
{
    ShowInfoFmt("bots: {} declines {}: level {} outside {}-{}", bot.name, name, span.level, span.lo, span.hi);
    tell(bot, name, fmt::format("You're outside our level range, {}-{}.", span.lo, span.hi));
}

auto onPlayerOrder(const Bot& bot) -> bool
{
    return bot.order.has_value() || !bot.queued.empty() || bot.stay || bot.restNow || bot.orderedFocus != 0;
}

auto helperRole(const Bot& bot) -> bool
{
    return sageBot(bot) || sageFull(bot) || huntHelpActive(bot.charId) || bot.helpMob != 0;
}

auto hasErrand(const Bot& bot) -> bool
{
    return bot.mission.has_value() || bot.hourglass.has_value() || bot.bag.has_value() || bot.shop.has_value();
}

auto spreadFits(CCharEntity* member, const int playerLevel) -> bool
{
    if (member == nullptr)
    {
        return false;
    }
    int center = static_cast<int>(member->GetMLevel());
    if (const auto* rec = recruitByLeader(member->id); rec != nullptr)
    {
        center = static_cast<int>(rec->center);
    }
    else if (member->PParty != nullptr)
    {
        if (const auto* lead = member->PParty->GetLeader(); lead != nullptr)
        {
            if (const auto* rec = recruitByLeader(lead->id); rec != nullptr)
            {
                center = static_cast<int>(rec->center);
            }
        }
    }
    if (member->PParty == nullptr)
    {
        return fitsBand(center, center, center, playerLevel);
    }
    int lo = 255;
    int hi = 0;
    for (const auto* other : member->PParty->members)
    {
        if (other == nullptr)
        {
            continue;
        }
        lo = std::min(lo, static_cast<int>(other->GetMLevel()));
        hi = std::max(hi, static_cast<int>(other->GetMLevel()));
    }
    if (lo > hi)
    {
        return fitsBand(center, center, center, playerLevel);
    }
    return fitsBand(center, lo, hi, playerLevel);
}

// JP and the Harem already drop a bot of their own. A farm party is not an exp party.
// The bot passed in is the party leader. Full is not required: a yes can arrive after a slot opened.
auto roomLeader(Bot& bot) -> CCharEntity*
{
    auto* leader = bot.entity();
    if (leader == nullptr || !isPoolChar(leader->id) || leader->PParty == nullptr || leader->PParty->GetLeader() != leader)
    {
        return nullptr;
    }
    if (bot.leaving || bot.citizen || bot.egFarm || (jpBotsOn() && bot.jpBot) || (haremOn() && bot.haremBot))
    {
        return nullptr;
    }
    if (const auto* rec = recruitByLeader(leader->id); rec != nullptr && rec->farm)
    {
        return nullptr;
    }
    return leader;
}

auto canMakeRoom(Bot& bot) -> CCharEntity*
{
    auto* leader = roomLeader(bot);
    if (leader == nullptr || !partyFull(leader->PParty))
    {
        return nullptr;
    }
    return leader;
}

auto queued(const Room& room, const uint32 id) -> bool
{
    if (room.active.has_value() && room.active->asker.id == id)
    {
        return true;
    }
    return std::ranges::any_of(room.wait, [&](const Asker& ask) { return ask.id == id; });
}

void enqueue(const uint32 leaderId, Asker asker)
{
    auto& room = rooms[leaderId];
    if (queued(room, asker.id))
    {
        return;
    }
    room.wait.push_back(std::move(asker));
}

auto alreadyQueued(const uint32 leaderId, const uint32 playerId) -> bool
{
    const auto it = rooms.find(leaderId);
    return it != rooms.end() && queued(it->second, playerId);
}

auto pickLeaver(std::vector<Bot>& online, CCharEntity* leader, const uint8 playerJob) -> Bot*
{
    auto* party = leader->PParty;
    if (party == nullptr)
    {
        return nullptr;
    }
    const auto want     = static_cast<xi::Job>(playerJob);
    const auto wantRole = roleOf(want);
    int        healers  = 0;
    for (auto* member : party->members)
    {
        auto* who = dynamic_cast<CCharEntity*>(member);
        if (who == nullptr || who->PAI == nullptr || who->isDead())
        {
            continue;
        }
        if (roleOf(who->GetMJob()) == Role::Healer)
        {
            ++healers;
        }
    }
    const auto puller = pullerOf(leader);
    Bot*       best   = nullptr;
    int        bestScore = 0;
    bool       any    = false;
    std::size_t index = 0;
    for (auto* member : party->members)
    {
        const auto at  = index++;
        auto*      who = dynamic_cast<CCharEntity*>(member);
        if (who == nullptr || who->id == leader->id || !isPoolChar(who->id))
        {
            continue;
        }
        if (who->PAI == nullptr || who->isDead() || charZoning(who))
        {
            continue;
        }
        auto* bot = findBot(online, who->id);
        if (bot == nullptr || bot->leaving || bot->citizen || bot->egFarm || away.contains(who->id))
        {
            continue;
        }
        if (onPlayerOrder(*bot) || helperRole(*bot))
        {
            continue;
        }
        const auto job  = who->GetMJob();
        const auto role = roleOf(job);
        if (healers == 1 && role == Role::Healer && wantRole != Role::Healer)
        {
            continue;
        }
        int same = 0;
        for (auto* other : party->members)
        {
            auto* mate = dynamic_cast<CCharEntity*>(other);
            if (mate == nullptr || mate->id == who->id || mate->PAI == nullptr || mate->isDead())
            {
                continue;
            }
            if (roleOf(mate->GetMJob()) == role)
            {
                ++same;
            }
        }
        int score = 0;
        if (job == want)
        {
            score += 100000;
        }
        else if (role == wantRole)
        {
            score += 10000;
        }
        if (hasErrand(*bot))
        {
            score += 200;
        }
        if (same > 0 || role == wantRole)
        {
            score += 100;
        }
        else
        {
            score -= 300;
        }
        if (puller == who->id)
        {
            score -= 40;
        }
        score -= static_cast<int>(who->GetMLevel());
        score += static_cast<int>(at);
        if (!any || score > bestScore)
        {
            any       = true;
            best      = bot;
            bestScore = score;
        }
    }
    return best;
}

auto leaveLine() -> const char*
{
    static constexpr std::array<const char*, 4> lines = {
        "Ah, sorry all, something came up, gotta run!",
        "Oh, I have to head out, sorry!",
        "Something came up, I'll catch you all later!",
        "Gotta run, sorry everyone!",
    };
    return lines[xirand::GetRandomNumber<std::size_t>(lines.size())];
}

auto welcomeLine() -> const char*
{
    static constexpr std::array<const char*, 3> lines = {
        "welcome in",
        "glad you're here",
        "hop in",
    };
    return lines[xirand::GetRandomNumber<std::size_t>(lines.size())];
}

auto zoneLabel(const xi::ZoneId zone) -> std::string
{
    if (auto* PZone = zoneutils::GetZone(zone); PZone != nullptr)
    {
        return prettyName(PZone->getName());
    }
    return fmt::format("{}", static_cast<uint16>(zone));
}

auto pickAway(CCharEntity* PChar, const xi::ZoneId avoid) -> std::optional<Place>
{
    if (PChar == nullptr)
    {
        return std::nullopt;
    }
    const auto level = static_cast<uint8>(PChar->GetMLevel());
    auto       camps = findCamps(level);
    std::vector<Place> other;
    for (const auto& camp : camps)
    {
        if (camp.zone != avoid && camp.zone != PChar->getZone() && static_cast<uint16>(camp.zone) != 0)
        {
            other.push_back(camp);
        }
    }
    if (!other.empty())
    {
        return other[xirand::GetRandomNumber<std::size_t>(other.size())];
    }
    const auto nation = static_cast<uint8>(static_cast<std::size_t>(PChar->profile.nation));
    const auto meet   = partyMeetFor(level, nation, xi::ZoneId{});
    if (static_cast<uint16>(meet.town) != 0 && meet.town != avoid && meet.town != PChar->getZone())
    {
        return meet.spot;
    }
    return std::nullopt;
}

auto playerIn(const CParty* party, const uint32 id) -> bool
{
    if (party == nullptr)
    {
        return false;
    }
    for (const auto* member : party->members)
    {
        if (member != nullptr && member->id == id)
        {
            return true;
        }
    }
    return false;
}

auto slotOpen(CCharEntity* leader, const uint32 leaverId) -> bool
{
    auto* party = leader->PParty;
    if (party == nullptr || party->IsFull() || party->members.size() >= 6)
    {
        return false;
    }
    if (leaverId != 0 && playerIn(party, leaverId))
    {
        return false;
    }
    return true;
}

auto askerReady(CCharEntity* player) -> bool
{
    return player != nullptr && player->PAI != nullptr && !player->isDead() && !charZoning(player) && player->PParty == nullptr &&
           player->status == xi::Status::Normal;
}

void noteSkip(const uint32 leaverId, const uint32 leaderId, const timer::time_point now)
{
    skips[leaverId] = SkipRow{ leaderId, now + kSkipFor };
}

void noteAway(Bot& leaver, CCharEntity* PLeaver, const uint32 leaderId, const timer::time_point now)
{
    Away row;
    row.leaderId = leaderId;
    row.from     = PLeaver->loc.zone != nullptr ? PLeaver->getZone() : xi::ZoneId{};
    row.leftAt   = now;
    row.until    = now + kSkipFor;
    if (!hasErrand(leaver))
    {
        if (const auto spot = pickAway(PLeaver, row.from); spot.has_value())
        {
            row.spot     = *spot;
            row.haveSpot = true;
            row.logged   = true;
            ShowInfoFmt("bots: {} heads off to {}", leaver.name, zoneLabel(spot->zone));
        }
    }
    leaver.focusTarget = 0;
    if (!hasErrand(leaver) && leaver.activity != Activity::None)
    {
        stopActivity(leaver, now, "making room");
    }
    away[leaver.charId] = std::move(row);
}

void sendInvite(Bot& leader, PacketSystem& packets, CCharEntity* PLeader, CCharEntity* player)
{
    const auto targ = player->loc.zone != nullptr && PLeader->loc.zone != nullptr && player->getZone() == PLeader->getZone() ? player->targid : static_cast<uint16>(0);
    inviteChar(leader, packets, player->id, targ);
}

// True when this room is finished and should be dropped.
auto advance(Room& room, Bot& leader, CCharEntity* PLeader, PacketSystem& packets, std::vector<Bot>& online, const timer::time_point now) -> bool
{
    if (PLeader->PParty == nullptr || PLeader->PParty->GetLeader() != PLeader)
    {
        if (room.active.has_value())
        {
            ShowInfoFmt("bots: {} room for {} dropped (no longer leading)", leader.name, room.active->asker.name);
        }
        room.active.reset();
        room.wait.clear();
        return true;
    }

    auto startNext = [&]() -> bool
    {
        while (!room.wait.empty())
        {
            auto asker = std::move(room.wait.front());
            room.wait.pop_front();
            auto* player = zoneutils::GetChar(asker.id);
            if (!askerReady(player))
            {
                ShowInfoFmt("bots: {} room for {} dropped (not here)", leader.name, asker.name);
                continue;
            }
            if (playerIn(PLeader->PParty, asker.id))
            {
                partySay(leader, welcomeLine());
                ShowInfoFmt("bots: {} welcomes {}", leader.name, asker.name);
                continue;
            }
            const auto span = xpWindow(PLeader->PParty, player);
            if (!span.ok)
            {
                declineLevel(leader, asker.name, span);
                continue;
            }
            if (!partyFull(PLeader->PParty))
            {
                sendInvite(leader, packets, PLeader, player);
                Active active;
                active.asker      = std::move(asker);
                active.said       = true;
                active.left       = true;
                active.invited    = true;
                active.invitedAt  = now;
                room.active       = std::move(active);
                ShowInfoFmt("bots: {} invites {} into the open slot", leader.name, room.active->asker.name);
                return false;
            }
            auto* leaver = pickLeaver(online, PLeader, asker.job);
            if (leaver == nullptr || leaver->entity() == nullptr)
            {
                ShowInfoFmt("bots: {} cannot make room for {}", leader.name, asker.name);
                tell(leader, asker.name, "Sorry, I can't make room right now.");
                continue;
            }
            Active active;
            active.asker      = std::move(asker);
            active.leaverId   = leaver->charId;
            active.leaverName = leaver->name;
            partySay(*leaver, leaveLine());
            active.said = true;
            room.active = std::move(active);
            return false;
        }
        return !room.active.has_value();
    };

    if (!room.active.has_value())
    {
        return startNext();
    }

    auto& active = *room.active;
    if (playerIn(PLeader->PParty, active.asker.id))
    {
        partySay(leader, welcomeLine());
        ShowInfoFmt("bots: {} welcomes {}", leader.name, active.asker.name);
        room.active.reset();
        return startNext();
    }

    if (!active.left)
    {
        auto* leaver = findBot(online, active.leaverId);
        auto* PLeave = leaver != nullptr ? leaver->entity() : nullptr;
        if (leaver == nullptr || PLeave == nullptr || PLeave->PAI == nullptr || PLeave->isDead() || PLeave->PParty != PLeader->PParty)
        {
            ShowInfoFmt("bots: {} cannot make room for {}", leader.name, active.asker.name);
            tell(leader, active.asker.name, "Sorry, I can't make room right now.");
            room.active.reset();
            return startNext();
        }
        if (PLeave->PAI->IsEngaged())
        {
            disengage(*leaver, packets);
        }
        leaveParty(*leaver, packets);
        active.left   = true;
        active.leftAt = now;
        noteSkip(leaver->charId, leader.charId, now);
        noteAway(*leaver, PLeave, leader.charId, now);
        ShowInfoFmt("bots: {} makes room for {} ({}): {} leaves", leader.name, active.asker.name, jobAbbr(active.asker.job), leaver->name);
        return false;
    }

    if (!active.invited)
    {
        if (now >= active.leftAt + kLeaveFor)
        {
            ShowInfoFmt("bots: {} room for {} expired", leader.name, active.asker.name);
            room.active.reset();
            return startNext();
        }
        if (!slotOpen(PLeader, active.leaverId))
        {
            return false;
        }
        auto* player = zoneutils::GetChar(active.asker.id);
        if (!askerReady(player))
        {
            ShowInfoFmt("bots: {} room for {} dropped (not here)", leader.name, active.asker.name);
            room.active.reset();
            return startNext();
        }
        const auto span = xpWindow(PLeader->PParty, player);
        if (!span.ok)
        {
            declineLevel(leader, active.asker.name, span);
            room.active.reset();
            return startNext();
        }
        sendInvite(leader, packets, PLeader, player);
        active.invited   = true;
        active.invitedAt = now;
        return false;
    }

    if (now >= active.invitedAt + kAcceptFor)
    {
        ShowInfoFmt("bots: {} room for {} expired", leader.name, active.asker.name);
        room.active.reset();
        return startNext();
    }
    return false;
}

auto nearPoint(CCharEntity* player, const xi::ZoneId zone, const position_t& pos, const float range) -> bool
{
    return player->loc.zone != nullptr && player->getZone() == zone && static_cast<uint16>(zone) != 0 && distance(player->loc.p, pos, true) <= range;
}

void clearFeature(std::vector<Bot>& online)
{
    (void)online;
    for (const auto& [id, row] : away)
    {
        (void)row;
        endRoute(id);
    }
    away.clear();
    rooms.clear();
    offers.clear();
    skips.clear();
}

auto hearsLeader(const std::vector<Bot*>& heard, CCharEntity* speaker, const uint8 kind, const uint32 leaderId) -> bool
{
    for (const auto* bot : heard)
    {
        if (bot == nullptr)
        {
            continue;
        }
        auto* PChar = bot->entity();
        if (PChar == nullptr)
        {
            continue;
        }
        const bool theirs = bot->charId == leaderId || (PChar->PParty != nullptr && PChar->PParty->GetLeader() != nullptr && PChar->PParty->GetLeader()->id == leaderId);
        if (!theirs)
        {
            continue;
        }
        if (isTell(kind))
        {
            return true;
        }
        if (!(isSay(kind) || isParty(kind)) || speaker->loc.zone == nullptr || PChar->loc.zone == nullptr || speaker->getZone() != PChar->getZone())
        {
            continue;
        }
        if (distance(speaker->loc.p, PChar->loc.p, true) <= kAskRange)
        {
            return true;
        }
    }
    return false;
}

} // namespace

auto partyMakeRoomOn() -> bool
{
    struct Tag;
    return tickMemo<Tag, bool>([] { return settingOr<bool>("bots.PARTY_MAKE_ROOM", false); });
}

// The old join words only. wantsParty (the generic invite paths) uses this, so a recruiting shout
// ("need a WHM", "room for one more") never makes a free bot invite the recruiter, switch on or off.
auto asksToJoinPlain(const std::string& text) -> bool
{
    const auto lowered = lowerCase(text);
    static constexpr std::array<std::string_view, 11> words = {
        "party", "pt", "group", "grp", "invite", "inv", "join", "team", "lfp", "lfg", "duo",
    };
    for (const auto word : words)
    {
        for (auto at = lowered.find(word); at != std::string::npos; at = lowered.find(word, at + 1))
        {
            const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(lowered[at - 1]));
            const auto end     = at + word.size();
            const bool endOk   = end >= lowered.size() || !std::isalpha(static_cast<unsigned char>(lowered[end]));
            if (startOk && endOk)
            {
                return true;
            }
        }
    }
    return false;
}

// Make-room only: the old words plus "room for" / "need a <job>" while PARTY_MAKE_ROOM is on.
auto asksToJoin(const std::string& text) -> bool
{
    if (partyMakeRoomOn() && (saysPhrase(lowerCase(text), { "room for" }) || needsJob(text)))
    {
        return true;
    }
    return asksToJoinPlain(text);
}

auto partySwapHolds(const uint32 leaderId, const timer::time_point now) -> bool
{
    if (!partyMakeRoomOn())
    {
        return false;
    }
    const auto it = rooms.find(leaderId);
    if (it == rooms.end() || !it->second.active.has_value())
    {
        return false;
    }
    const auto& active = *it->second.active;
    if (active.invited && active.invitedAt != timer::time_point{} && now >= active.invitedAt + kAcceptFor)
    {
        return false;
    }
    return true;
}

auto partySwapSkips(const uint32 charId, const uint32 leaderId, const timer::time_point now) -> bool
{
    if (!partyMakeRoomOn())
    {
        return false;
    }
    const auto it = skips.find(charId);
    if (it == skips.end())
    {
        return false;
    }
    if (now >= it->second.until)
    {
        skips.erase(it);
        return false;
    }
    return it->second.leaderId == leaderId;
}

// One line, one make-room result. An open offer is first: yes accepts, a tell "no" declines
// with no time limit, and a short bare no soon after declines a say or party line.
// replyOwned blocks a new join, and a join phrase used as the yes, when a Harem or JP reply
// already owns the line. A line that is none of those, and asks to join, is a new request.
enum class RoomLine : uint8
{
    None,
    Join,
    Accept,
    Decline,
};

auto decideRoomLine(const std::vector<Bot*>& heard, CCharEntity* PSpeaker, const uint8 kind, const std::string& text, const bool replyOwned) -> RoomLine
{
    if (PSpeaker == nullptr)
    {
        return RoomLine::None;
    }
    const auto words = wordsOf(text);
    if (const auto offered = offers.find(PSpeaker->id); offered != offers.end())
    {
        if (timer::now() >= offered->second.until)
        {
            offers.erase(offered);
        }
        else if (offered->second.open && hearsLeader(heard, PSpeaker, kind, offered->second.leaderId))
        {
            // A yes wins, so "yeah no problem" accepts, even when a hunt reply is queued.
            // A join phrase is that yes only when nothing else already owns the line.
            const bool yes = saysYes(words);
            if (yes || (!replyOwned && asksToJoin(text)))
            {
                return RoomLine::Accept;
            }
            // A tell declines on "no" / "nah" / "no thanks" with no clock, including "no thanks, I'm fine".
            // A say or party line declines only on a short bare no soon after the offer, so
            // "no idea where the moogle is" said nearby is not this.
            const bool decline = isTell(kind) ? saysNo(words) : timer::now() <= offered->second.at + kDeclineSoon && bareNo(words);
            if (decline)
            {
                return RoomLine::Decline;
            }
            return RoomLine::None;
        }
    }
    if (replyOwned || !asksToJoin(text) || !(isTell(kind) || isSay(kind) || isParty(kind)))
    {
        return RoomLine::None;
    }
    return RoomLine::Join;
}

auto partySwapChat(std::vector<Bot>& online, const std::vector<Bot*>& heard, CCharEntity* PSpeaker, const uint8 kind, const std::string& text, const bool replyOwned) -> bool
{
    if (!partyMakeRoomOn() || PSpeaker == nullptr || isPoolChar(PSpeaker->id) || invitesRefused(PSpeaker->id))
    {
        return false;
    }

    const auto line = decideRoomLine(heard, PSpeaker, kind, text, replyOwned);
    if (line == RoomLine::None)
    {
        return false;
    }
    if (line == RoomLine::Accept || line == RoomLine::Decline)
    {
        const auto offered = offers.find(PSpeaker->id);
        if (offered == offers.end() || !offered->second.open)
        {
            return false;
        }
        offered->second.open = false;
        if (line == RoomLine::Decline)
        {
            if (auto* leader = findBot(online, offered->second.leaderId); leader != nullptr)
            {
                tell(*leader, PSpeaker->getName(), "Alright.");
            }
            return true;
        }
        auto* leader = findBot(online, offered->second.leaderId);
        auto* PLead  = leader != nullptr ? roomLeader(*leader) : nullptr;
        if (leader == nullptr || PLead == nullptr)
        {
            return true;
        }
        if (PSpeaker->PParty != nullptr)
        {
            tell(*leader, PSpeaker->getName(), "You're already in a party.");
            return true;
        }
        const auto span = xpWindow(PLead->PParty, PSpeaker);
        if (!span.ok)
        {
            declineLevel(*leader, PSpeaker->getName(), span);
            return true;
        }
        if (!alreadyQueued(leader->charId, PSpeaker->id))
        {
            enqueue(leader->charId, Asker{ PSpeaker->id, PSpeaker->getName(), static_cast<uint8>(PSpeaker->GetMJob()) });
            if (partyFull(PLead->PParty))
            {
                tell(*leader, PSpeaker->getName(), "We're full, I'll make room.");
            }
        }
        return true;
    }

    const int playerLevel = static_cast<int>(PSpeaker->GetMLevel());
    bool      defer       = false;
    Bot*      bestBot     = nullptr;
    float     bestDist    = kAskRange + 1.0f;
    for (auto* bot : heard)
    {
        if (bot == nullptr)
        {
            continue;
        }
        auto* PChar = bot->entity();
        if (PChar == nullptr || PChar->loc.zone == nullptr)
        {
            continue;
        }
        float awayDist = 0.0f;
        if (!isTell(kind))
        {
            if (PSpeaker->loc.zone == nullptr || PSpeaker->getZone() != PChar->getZone())
            {
                continue;
            }
            awayDist = distance(PSpeaker->loc.p, PChar->loc.p, true);
            if (awayDist > kAskRange)
            {
                continue;
            }
        }
        if (PChar->PParty == nullptr)
        {
            if (spreadFits(PChar, playerLevel))
            {
                defer = true;
            }
            continue;
        }
        auto* lead = dynamic_cast<CCharEntity*>(PChar->PParty->GetLeader());
        if (lead == nullptr || !isPoolChar(lead->id))
        {
            continue;
        }
        if (!partyFull(PChar->PParty))
        {
            if (spreadFits(PChar, playerLevel))
            {
                defer = true;
            }
            continue;
        }
        if (auto* leadBot = findBot(online, lead->id); leadBot == nullptr || canMakeRoom(*leadBot) == nullptr)
        {
            continue;
        }
        if (isTell(kind) || awayDist < bestDist)
        {
            bestBot  = bot;
            bestDist = isTell(kind) ? 0.0f : awayDist;
            if (isTell(kind))
            {
                break;
            }
        }
    }
    if (bestBot == nullptr)
    {
        return false;
    }
    if (defer && !isTell(kind))
    {
        return false;
    }

    auto* PMember = bestBot->entity();
    auto* lead    = PMember != nullptr && PMember->PParty != nullptr ? dynamic_cast<CCharEntity*>(PMember->PParty->GetLeader()) : nullptr;
    auto* leader = lead != nullptr ? findBot(online, lead->id) : nullptr;
    if (leader == nullptr || lead == nullptr || canMakeRoom(*leader) == nullptr)
    {
        return false;
    }
    if (PSpeaker->PParty != nullptr)
    {
        tell(*leader, PSpeaker->getName(), "You're already in a party.");
        return true;
    }
    const auto span = xpWindow(lead->PParty, PSpeaker);
    if (!span.ok)
    {
        declineLevel(*leader, PSpeaker->getName(), span);
        return true;
    }
    if (!alreadyQueued(leader->charId, PSpeaker->id))
    {
        enqueue(leader->charId, Asker{ PSpeaker->id, PSpeaker->getName(), static_cast<uint8>(PSpeaker->GetMJob()) });
        tell(*leader, PSpeaker->getName(), "We're full, I'll make room.");
    }
    return true;
}

void partySwapMaintain(std::vector<Bot>& online, PacketSystem& packets, const timer::time_point now)
{
    if (!partyMakeRoomOn())
    {
        if (!rooms.empty() || !away.empty() || !offers.empty() || !skips.empty())
        {
            clearFeature(online);
        }
        return;
    }

    std::erase_if(offers, [&](const auto& item) { return now >= item.second.until; });
    std::erase_if(skips, [&](const auto& item) { return now >= item.second.until; });

    for (auto it = rooms.begin(); it != rooms.end();)
    {
        auto* leader = findBot(online, it->first);
        auto* PLead  = leader != nullptr ? leader->entity() : nullptr;
        if (leader == nullptr || PLead == nullptr || leader->leaving)
        {
            if (it->second.active.has_value())
            {
                ShowInfoFmt("bots: room for {} dropped (leader gone)", it->second.active->asker.name);
            }
            it = rooms.erase(it);
            continue;
        }
        if (advance(it->second, *leader, PLead, packets, online, now))
        {
            it = rooms.erase(it);
        }
        else
        {
            ++it;
        }
    }
}

void partySwapSeek(std::vector<Bot>& online, const timer::time_point now)
{
    if (!partyMakeRoomOn())
    {
        return;
    }

    struct Pair
    {
        Bot*         leader{};
        CCharEntity* player{};
        float        away{ kSeekRange + 1.0f };
    };
    Pair best;
    for (auto& bot : online)
    {
        auto* PLeader = canMakeRoom(bot);
        if (PLeader == nullptr || PLeader->loc.zone == nullptr)
        {
            continue;
        }
        const auto consider = [&](CCharEntity* player)
        {
            if (player == nullptr || isPoolChar(player->id) || player->PParty != nullptr || player->inMogHouse() || !player->isSeekingParty() ||
                invitesRefused(player->id) || player->PAI == nullptr || player->isDead() || player->status != xi::Status::Normal || charZoning(player))
            {
                return;
            }
            if (player->PAI->IsEngaged())
            {
                return;
            }
            if (const auto offered = offers.find(player->id); offered != offers.end() && now < offered->second.until)
            {
                return;
            }
            if (alreadyQueued(bot.charId, player->id))
            {
                return;
            }
            const auto span = xpWindow(PLeader->PParty, player);
            if (!span.ok)
            {
                return;
            }
            float here = kSeekRange + 1.0f;
            if (nearPoint(player, PLeader->getZone(), PLeader->loc.p, kSeekRange))
            {
                here = distance(player->loc.p, PLeader->loc.p, true);
            }
            if (const auto camp = campPlace(PLeader); camp.has_value() && nearPoint(player, camp->zone, camp->pos, kSeekRange))
            {
                here = std::min(here, distance(player->loc.p, camp->pos, true));
            }
            if (const auto* rec = recruitByLeader(PLeader->id); rec != nullptr && rec->atCamp && nearPoint(player, rec->zone, rec->spot, kSeekRange))
            {
                here = std::min(here, distance(player->loc.p, rec->spot, true));
            }
            if (here <= kSeekRange && here < best.away)
            {
                best = Pair{ &bot, player, here };
            }
        };

        PLeader->loc.zone->ForEachChar(consider);
        if (const auto* rec = recruitByLeader(PLeader->id); rec != nullptr && rec->zone != PLeader->getZone())
        {
            if (auto* PZone = zoneutils::GetZone(rec->zone); PZone != nullptr)
            {
                PZone->ForEachChar(consider);
            }
        }
    }
    if (best.leader == nullptr || best.player == nullptr)
    {
        return;
    }
    const auto line = std::string("We're full but I can make room for you, want in?");
    tell(*best.leader, best.player->getName(), line);
    offers[best.player->id] = Offer{ best.leader->charId, now + kOfferFor, true, now };
    ShowInfoFmt("bots: {} offers {} a slot (full)", best.leader->name, best.player->getName());
}

auto partySwapTick(Bot& bot, PacketSystem& packets, CCharEntity* PChar, const timer::time_point tick) -> bool
{
    if (!partyMakeRoomOn() || away.empty())
    {
        return false;
    }
    const auto it = away.find(bot.charId);
    if (it == away.end())
    {
        return false;
    }
    if (PChar == nullptr || PChar->PAI == nullptr || PChar->isDead() || PChar->isInEvent() || charZoning(PChar) || PChar->status != xi::Status::Normal)
    {
        return false;
    }
    auto& row = it->second;
    if (tick >= row.until)
    {
        endRoute(bot.charId);
        away.erase(it);
        return false;
    }
    // Shop, mission, hourglass, and bag keep running. Their steps are later in this tick
    // (and some only start once the party leave has landed). A zone change means the errand left.
    if (hasErrand(bot))
    {
        if (PChar->loc.zone != nullptr && PChar->getZone() != row.from && static_cast<uint16>(row.from) != 0)
        {
            endRoute(bot.charId);
            away.erase(it);
        }
        return false;
    }
    // The leave packet may still be in flight. Only the party just left counts; a new party,
    // including a real player's, is left alone. A mob already on the bot is fought.
    if (PChar->PParty != nullptr)
    {
        const auto* lead     = PChar->PParty->GetLeader();
        const bool  oldParty = lead != nullptr && lead->id == row.leaderId;
        if (!oldParty || tick >= row.leftAt + kLeaveFor || underAttack(PChar))
        {
            if (!oldParty || tick >= row.leftAt + kLeaveFor)
            {
                endRoute(bot.charId);
                away.erase(it);
            }
            return false;
        }
        return true;
    }
    if (underAttack(PChar))
    {
        return false;
    }
    if (!row.haveSpot)
    {
        if (const auto spot = pickAway(PChar, row.from); spot.has_value())
        {
            row.spot     = *spot;
            row.haveSpot = true;
            if (!row.logged)
            {
                row.logged = true;
                ShowInfoFmt("bots: {} heads off to {}", bot.name, zoneLabel(spot->zone));
            }
        }
        else
        {
            if (!row.logged)
            {
                row.logged = true;
                ShowInfoFmt("bots: {} has nowhere else to go", bot.name);
            }
            row.gaveUp = true;
            away.erase(it);
            return false;
        }
    }
    if (PChar->loc.zone != nullptr && PChar->getZone() == row.spot.zone && distance(PChar->loc.p, row.spot.pos, true) <= kArrive)
    {
        endRoute(bot.charId);
        away.erase(it);
        return false;
    }
    if (row.nextTry != timer::time_point{} && tick < row.nextTry)
    {
        return true;
    }
    if (PChar->getZone() == row.spot.zone)
    {
        walkTo(PChar, row.spot.pos, kArrive, tick, "solo");
        return true;
    }
    const auto step = routeFree(PChar, row.spot.zone, row.spot.pos, "solo", tick, &bot, &packets);
    if (step == RouteMove::Failed)
    {
        ++row.fails;
        row.nextTry = tick + kRouteRetry;
        if (row.fails >= 3)
        {
            ShowInfoFmt("bots: {} gave up the walk off", bot.name);
            endRoute(bot.charId);
            away.erase(it);
            return false;
        }
    }
    return true;
}

} // namespace bots
