//
// Pop notices and drop reservations for the hunt crew's kings (HNM_CAMP).
//
//   HNM_CAMP false: hnmTick returns, hnmChat answers nothing, and no drop counts as reserved.
//
//   A real player tells a Harem bot (or says on its pearl) "tell me when Fafnir's up",
//   "notify me for kings", "stop notifying me". The crew then sends one tell when that
//   king's window opens and one when it pops, only while the player is online.
//
//   "reserve Ridill" puts the player in a first-come line for that item, checked against
//   the king's own drop list. At a crew kill the first one in line who is in the treasure
//   pool gets it: every bot passes it. Bots never lot a reserved item. A place lasts
//   3 missed pops or 14 days. One reservation per player per king.
//
//   Rows live in bot_hnm_requests, read once on the first tick and written on each change.
//
#include "bots.h"

#include "bot_harem_data.h"

#include "common/database.h"
#include "common/earth_time.h"
#include "common/logging.h"

#include "map/alliance.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/items.h"
#include "map/items/item.h"
#include "map/party.h"
#include "map/treasure_pool.h"
#include "map/utils/itemutils.h"
#include "map/utils/serverutils.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"

#include <algorithm>
#include <chrono>
#include <iterator>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace bots
{

namespace
{

constexpr uint8  kNotice       = 0;
constexpr uint8  kReserve      = 1;
constexpr uint8  kMaxMisses    = 3;
constexpr uint32 kReserveDays  = 14;
constexpr auto   kHeldFor      = std::chrono::minutes(5); // a drop handed to the one in line, for the pool's life

struct Row
{
    uint32 charId{};
    uint8  kind{};
    std::string king; // the group's NQ name: "Fafnir", "Adamantoise", "Behemoth"
    uint16 item{};
    uint32 queuedAt{};
    uint8  misses{};
};

// One window shared by the NQ and HQ forms (one server var).
struct King
{
    std::string           name;   // NQ
    std::string           hqName; // HQ, or empty
    std::string           var;
    uint16                zone{};
    const char*           where{};
    std::vector<uint16>   drops;
    bool                  wasUp{};
    uint32                windowTold{}; // the pop time a window tell went out for
    std::set<uint32>      present;      // reservers seen with the crew while it was up
};

std::vector<Row>                         gRows;
std::vector<King>                        gKings;
bool                                     gLoaded{};
timer::time_point                        gNext{};
std::map<std::pair<uint16, uint16>, timer::time_point> gHeld; // (king zone, item) -> until, after the one in line got the pass

auto zoneTitle(const uint16 zone) -> const char*
{
    switch (zone)
    {
        case 154:
            return "Dragon's Aery";
        case 128:
            return "the Valley of Sorrows";
        case 127:
            return "Behemoth's Dominion";
        default:
            return "the camp";
    }
}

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

void buildKings()
{
    if (!gKings.empty())
    {
        return;
    }
    for (const auto& nm : harem::kNms)
    {
        if (nm.kind != 2 || nm.serverVar == nullptr)
        {
            continue;
        }
        auto it = std::ranges::find_if(gKings, [&](const King& king) { return king.var == nm.serverVar; });
        if (it == gKings.end())
        {
            gKings.push_back(King{});
            it        = std::prev(gKings.end());
            it->var   = nm.serverVar;
            it->zone  = nm.zone;
            it->where = zoneTitle(nm.zone);
        }
        if (nm.which == 0)
        {
            it->name = nm.name;
        }
        else
        {
            it->hqName = nm.name;
        }
    }
}

auto kingByName(const std::string& name) -> King*
{
    for (auto& king : gKings)
    {
        if (king.name == name)
        {
            return &king;
        }
    }
    return nullptr;
}

// Live mobs of this king (either form) in its zone, and the first one's drop list.
auto findMobs(King& king, bool& up) -> void
{
    up        = false;
    auto* zone = zoneutils::GetZone(static_cast<xi::ZoneId>(king.zone));
    if (zone == nullptr)
    {
        return;
    }
    // Every mob entity in the zone, spawned or not. The bots' snapshot only lists mobs that are out, so a king
    // that was down had no drop list and "reserve Ridill" always answered "can't check that drop list".
    const auto nq = fold(king.name);
    const auto hq = fold(king.hqName);
    std::set<uint32> lists;
    zone->ForEachMob(
        [&](CMobEntity* mob)
        {
            if (mob == nullptr)
            {
                return;
            }
            const auto name = fold(mob->getName());
            if (name != nq && (hq.empty() || name != hq))
            {
                return;
            }
            if (mob->status != xi::Status::Disappear && mob->PAI != nullptr && mob->isAlive())
            {
                up = true;
            }
            if (king.drops.empty() && mob->m_DropID != 0)
            {
                lists.insert(mob->m_DropID);
            }
        });
    for (const auto id : lists)
    {
        const auto* list = itemutils::GetDropList(static_cast<uint16>(id));
        if (list == nullptr)
        {
            continue;
        }
        for (const auto& item : list->Items)
        {
            king.drops.push_back(item.ItemID);
        }
        for (const auto& group : list->Groups)
        {
            for (const auto& item : group.Items)
            {
                king.drops.push_back(item.ItemID);
            }
        }
    }
}

auto itemWords(const uint16 id) -> std::string
{
    const auto* PItem = xi::items::lookup(id);
    return PItem != nullptr ? fold(PItem->getName()) : std::string{};
}

auto itemTitle(const uint16 id) -> std::string
{
    const auto* PItem = xi::items::lookup(id);
    return PItem != nullptr && !PItem->getName().empty() ? prettyName(PItem->getName()) : std::to_string(id);
}

void saveRow(const Row& row)
{
    BotDbTimer t;
    db::preparedStmt("REPLACE INTO bot_hnm_requests (charid, kind, mob, item, queued_at, misses) VALUES (?, ?, ?, ?, ?, ?)",
                     row.charId, row.kind, row.king, row.item, row.queuedAt, row.misses);
}

void dropRow(const Row& row)
{
    BotDbTimer t;
    db::preparedStmt("DELETE FROM bot_hnm_requests WHERE charid = ? AND kind = ? AND mob = ?", row.charId, row.kind, row.king);
}

void load()
{
    if (gLoaded)
    {
        return;
    }
    gLoaded = true;
    {
        BotDbTimer t;
        db::preparedStmt("CREATE TABLE IF NOT EXISTS bot_hnm_requests ("
                         "charid int(10) unsigned NOT NULL, "
                         "kind tinyint(1) unsigned NOT NULL DEFAULT 0, "
                         "mob varchar(32) NOT NULL, "
                         "item smallint(5) unsigned NOT NULL DEFAULT 0, "
                         "queued_at int(10) unsigned NOT NULL DEFAULT 0, "
                         "misses tinyint(3) unsigned NOT NULL DEFAULT 0, "
                         "PRIMARY KEY (charid, kind, mob)"
                         ") ENGINE=InnoDB DEFAULT CHARSET=utf8mb4 COLLATE=utf8mb4_general_ci");
    }
    const auto rset = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT charid, kind, mob, item, queued_at, misses FROM bot_hnm_requests");
    }();
    if (!rset)
    {
        return;
    }
    while (rset->next())
    {
        Row row;
        row.charId   = rset->get<uint32>("charid");
        row.kind     = rset->get<uint8>("kind");
        row.king     = rset->get<std::string>("mob");
        row.item     = rset->get<uint16>("item");
        row.queuedAt = rset->get<uint32>("queued_at");
        row.misses   = rset->get<uint8>("misses");
        if (kingByName(row.king) != nullptr)
        {
            gRows.push_back(row);
        }
    }
    ShowInfoFmt("bots: hnm requests loaded ({})", gRows.size());
}

auto findRow(const uint32 charId, const uint8 kind, const std::string& king) -> Row*
{
    for (auto& row : gRows)
    {
        if (row.charId == charId && row.kind == kind && row.king == king)
        {
            return &row;
        }
    }
    return nullptr;
}

void eraseRow(const Row& row)
{
    dropRow(row);
    const Row copy = row;
    std::erase_if(gRows, [&](const Row& one) { return one.charId == copy.charId && one.kind == copy.kind && one.king == copy.king; });
}

// The reservations for this item, oldest first.
auto lineFor(const uint16 item) -> std::vector<Row*>
{
    std::vector<Row*> line;
    for (auto& row : gRows)
    {
        if (row.kind == kReserve && row.item == item)
        {
            line.push_back(&row);
        }
    }
    std::ranges::sort(line, [](const Row* a, const Row* b) { return a->queuedAt != b->queuedAt ? a->queuedAt < b->queuedAt : a->charId < b->charId; });
    return line;
}

auto withCrew(CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto crewIn = [&](CParty* PParty)
    {
        if (PParty == nullptr)
        {
            return false;
        }
        for (auto* member : PParty->members)
        {
            if (member != nullptr && member != PChar && isPoolChar(member->id) && poolCohort(member->id) == 4)
            {
                return true;
            }
        }
        return false;
    };
    if (auto* PAlliance = PChar->PParty->m_PAlliance; PAlliance != nullptr)
    {
        for (auto* PParty : PAlliance->partyList)
        {
            if (crewIn(PParty))
            {
                return true;
            }
        }
        return false;
    }
    return crewIn(PChar->PParty);
}

// Any online Harem bot sends the tell.
auto crewVoice(std::vector<Bot>& online) -> Bot*
{
    for (auto& bot : online)
    {
        if (!bot.leaving && botCohort(bot) == 4 && bot.entity() != nullptr)
        {
            return &bot;
        }
    }
    return nullptr;
}

void tellSubscribers(std::vector<Bot>& online, const King& king, const std::string& text)
{
    auto* voice = crewVoice(online);
    if (voice == nullptr)
    {
        return;
    }
    for (const auto& row : gRows)
    {
        if (row.kind != kNotice || row.king != king.name)
        {
            continue;
        }
        auto* PChar = zoneutils::GetChar(row.charId);
        if (PChar == nullptr)
        {
            continue;
        }
        tell(*voice, PChar->getName(), text);
    }
}

auto kingsNamed(const std::string& lower) -> std::vector<King*>
{
    std::vector<King*> named;
    const bool all = saysPhrase(lower, { "kings", "hnms", "all the kings", "every king" });
    for (auto& king : gKings)
    {
        if (all || saysPhrase(lower, { fold(king.name) }) || (!king.hqName.empty() && saysPhrase(lower, { fold(king.hqName) })))
        {
            named.push_back(&king);
        }
    }
    return named;
}

// A field NM or long-respawn NM from the crew's table, which the pop list does not cover.
auto otherNmNamed(const std::string& lower) -> bool
{
    for (const auto& nm : harem::kNms)
    {
        if (nm.kind != 2 && saysPhrase(lower, { fold(nm.name) }))
        {
            return true;
        }
    }
    return saysPhrase(lower, { "absolute virtue", "kirin", "tiamat", "jormungand", "vrtra", "ouryu", "king arthro", "simurgh", "serket" });
}

auto names(const std::vector<King*>& kings) -> std::string
{
    std::string text;
    for (std::size_t i = 0; i < kings.size(); ++i)
    {
        if (i > 0)
        {
            text += i + 1 == kings.size() ? " and " : ", ";
        }
        text += kings[i]->name;
    }
    return text;
}

auto statusLine(King& king) -> std::string
{
    bool up = false;
    findMobs(king, up);
    if (up)
    {
        return fmt::format("{} is up right now in {}.", king.name, king.where);
    }
    const auto pop = static_cast<int64>(serverutils::GetServerVar(king.var));
    const auto now = static_cast<int64>(earth_time::timestamp());
    if (pop <= 0)
    {
        return fmt::format("Nobody has a time of death on {} yet.", king.name);
    }
    if (pop <= now)
    {
        return fmt::format("{}'s window is open, we're camping {}.", king.name, king.where);
    }
    const auto hours = (pop - now + 1800) / 3600;
    if (hours == 0)
    {
        return fmt::format("{}'s window opens within the hour.", king.name);
    }
    return fmt::format("{}'s window opens in about {} hour{}.", king.name, hours, hours == 1 ? "" : "s");
}

auto reserveLine(const uint32 charId, std::vector<King*> kings, const std::string& lower) -> std::string
{
    if (kings.empty())
    {
        for (auto& king : gKings)
        {
            kings.push_back(&king);
        }
    }
    King*       best     = nullptr;
    uint16      bestItem = 0;
    std::size_t bestLen  = 0;
    bool        listed   = false;
    for (auto* king : kings)
    {
        bool up = false;
        findMobs(*king, up);
        listed = listed || !king->drops.empty();
        for (const auto id : king->drops)
        {
            const auto words = itemWords(id);
            if (!words.empty() && words.size() > bestLen && saysPhrase(lower, { words }))
            {
                best     = king;
                bestItem = id;
                bestLen  = words.size();
            }
        }
    }
    if (!listed)
    {
        return "I can't check that drop list right now, ask me again in a bit.";
    }
    if (best == nullptr)
    {
        if (kings.size() == 1)
        {
            return fmt::format("{} doesn't drop that.", kings.front()->name);
        }
        return "Which king's drop? Say \"reserve\" and the item's name, like \"reserve Ridill\".";
    }
    if (const auto* mine = findRow(charId, kReserve, best->name); mine != nullptr)
    {
        return fmt::format("You already have {} reserved from {}. Say \"cancel my reservation\" first.", itemTitle(mine->item), best->name);
    }
    Row row;
    row.charId   = charId;
    row.kind     = kReserve;
    row.king     = best->name;
    row.item     = bestItem;
    row.queuedAt = static_cast<uint32>(earth_time::timestamp());
    gRows.push_back(row);
    saveRow(row);
    const auto line = lineFor(bestItem);
    const auto place = std::ranges::find_if(line, [&](const Row* one) { return one->charId == charId; }) - line.begin() + 1;
    ShowInfoFmt("bots: hnm reserve {} for {} (place {})", itemTitle(bestItem), charId, place);
    return fmt::format("You're #{} in line for {} from {}. Be in our party or alliance at the kill and we'll pass it to you. "
                       "Your place lasts {} pops you miss, or {} days.",
                       place, itemTitle(bestItem), best->name, kMaxMisses, kReserveDays);
}

auto placesLine(const uint32 charId) -> std::string
{
    std::string text;
    for (const auto& row : gRows)
    {
        if (row.charId != charId || row.kind != kReserve)
        {
            continue;
        }
        const auto line  = lineFor(row.item);
        const auto place = std::ranges::find_if(line, [&](const Row* one) { return one->charId == charId; }) - line.begin() + 1;
        if (!text.empty())
        {
            text += " ";
        }
        text += fmt::format("You're #{} for {} from {}.", place, itemTitle(row.item), row.king);
    }
    return text.empty() ? "You don't have anything reserved." : text;
}

} // namespace

void hnmTick(std::vector<Bot>& online, const timer::time_point tick)
{
    if (!hnmCampOn())
    {
        return;
    }
    if (gNext != timer::time_point{} && tick < gNext)
    {
        return;
    }
    gNext = tick + std::chrono::seconds(15);
    buildKings();
    load();

    const auto now = static_cast<uint32>(earth_time::timestamp());
    for (auto it = gRows.begin(); it != gRows.end();)
    {
        if (it->kind == kReserve && now > it->queuedAt + kReserveDays * 24 * 3600)
        {
            ShowInfoFmt("bots: hnm reservation {} for {} expires (14 days)", itemTitle(it->item), it->charId);
            dropRow(*it);
            it = gRows.erase(it);
            continue;
        }
        ++it;
    }
    std::erase_if(gHeld, [&](const auto& held) { return tick >= held.second; });

    for (auto& king : gKings)
    {
        bool up = false;
        findMobs(king, up);
        const auto pop = static_cast<int64>(serverutils::GetServerVar(king.var));
        if (!up && pop > 0 && pop <= static_cast<int64>(now) && king.windowTold != static_cast<uint32>(pop))
        {
            king.windowTold = static_cast<uint32>(pop);
            ShowInfoFmt("bots: hnm {} window opens", king.name);
            tellSubscribers(online, king, fmt::format("{} window's open, we're camping in {}.", king.name, king.where));
        }
        if (up && !king.wasUp)
        {
            king.present.clear();
            ShowInfoFmt("bots: hnm {} pops", king.name);
            tellSubscribers(online, king, fmt::format("{} up! Come to {}.", king.name, king.where));
        }
        if (up)
        {
            for (const auto& row : gRows)
            {
                if (row.kind != kReserve || row.king != king.name)
                {
                    continue;
                }
                auto* PChar = zoneutils::GetChar(row.charId);
                if (PChar != nullptr && PChar->loc.zone != nullptr && static_cast<uint16>(PChar->getZone()) == king.zone && withCrew(PChar))
                {
                    king.present.insert(row.charId);
                }
            }
        }
        if (!up && king.wasUp)
        {
            // A pop came and went. Everyone in this king's lines who was not with the crew misses one.
            for (auto it = gRows.begin(); it != gRows.end();)
            {
                if (it->kind != kReserve || it->king != king.name || king.present.contains(it->charId))
                {
                    ++it;
                    continue;
                }
                ++it->misses;
                if (it->misses >= kMaxMisses)
                {
                    ShowInfoFmt("bots: hnm reservation {} for {} expires (3 missed pops)", itemTitle(it->item), it->charId);
                    dropRow(*it);
                    it = gRows.erase(it);
                    continue;
                }
                saveRow(*it);
                ++it;
            }
            king.present.clear();
        }
        king.wasUp = up;
    }
}

auto hnmReservedPass(CCharEntity* PChar, const uint16 itemId) -> bool
{
    if (!hnmCampOn() || itemId == 0 || PChar == nullptr || PChar->PTreasurePool == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }
    // Only a crew kill of that king: its own zone, and a Harem bot in this pool. Other pools are left alone.
    buildKings();
    const auto zone = static_cast<uint16>(PChar->getZone());
    King*      king = nullptr;
    for (auto& one : gKings)
    {
        if (one.zone == zone)
        {
            king = &one;
        }
    }
    if (king == nullptr)
    {
        return false;
    }
    const bool crew = std::ranges::any_of(PChar->PTreasurePool->getMembers(), [](const CCharEntity* PMember) { return PMember != nullptr && isPoolChar(PMember->id) && poolCohort(PMember->id) == 4; });
    if (!crew)
    {
        return false;
    }
    if (gHeld.contains({ zone, itemId }))
    {
        return true;
    }
    const bool reserved = std::ranges::any_of(gRows, [&](const Row& row) { return row.kind == kReserve && row.item == itemId && row.king == king->name; });
    if (!reserved)
    {
        return false;
    }
    // The first one in line who is in this pool gets it. The rest keep their places.
    std::set<uint32> inPool;
    for (const auto* PMember : PChar->PTreasurePool->getMembers())
    {
        if (PMember != nullptr && !isPoolChar(PMember->id))
        {
            inPool.insert(PMember->id);
        }
    }
    for (auto* row : lineFor(itemId))
    {
        if (row->king != king->name || !inPool.contains(row->charId))
        {
            continue;
        }
        gHeld[{ zone, itemId }] = timer::now() + kHeldFor;
        ShowInfoFmt("bots: hnm reservation {} goes to {}", itemTitle(itemId), row->charId);
        eraseRow(*row);
        break;
    }
    return true;
}

auto hnmChat(const Bot& bot, const uint8 kind, const std::string& from, CCharEntity* PSender, const std::string& text) -> bool
{
    if (!hnmCampOn() || PSender == nullptr || isPoolChar(PSender->id) || text.empty())
    {
        return false;
    }
    buildKings();
    load();
    const auto lower  = lowerCase(text);
    const auto kings  = kingsNamed(lower);
    const auto charId = PSender->id;
    const auto answer = [&](const std::string& line)
    {
        eventReply(bot, kind, from, line);
        return true;
    };

    const bool notices = saysPhrase(lower, { "notify", "notifying", "notices", "notice", "tells", "tell me", "let me know", "ping me" });
    if (saysPhrase(lower, { "stop", "unsubscribe", "no more" }) && notices)
    {
        int dropped = 0;
        for (auto& king : gKings)
        {
            if (!kings.empty() && std::ranges::find(kings, &king) == kings.end())
            {
                continue;
            }
            if (auto* row = findRow(charId, kNotice, king.name); row != nullptr)
            {
                eraseRow(*row);
                ++dropped;
            }
        }
        return answer(dropped > 0 ? "Okay, no more pop tells." : "You weren't on the pop list.");
    }

    if (saysPhrase(lower, { "cancel", "drop", "remove" }) && saysPhrase(lower, { "reservation", "reserve", "reserved", "spot", "place" }))
    {
        int dropped = 0;
        // An item named: only that one. Else a king named: that king's. Else all of them.
        const auto saysItem = [&](const Row& row)
        {
            const auto words = row.item != 0 ? itemWords(row.item) : std::string{};
            return !words.empty() && saysPhrase(lower, { words });
        };
        const bool anyItem = std::ranges::any_of(gRows, [&](const Row& row) { return row.charId == charId && row.kind == kReserve && saysItem(row); });
        for (auto it = gRows.begin(); it != gRows.end();)
        {
            const bool king  = std::ranges::any_of(kings, [&](const King* one) { return one->name == it->king; });
            const bool match = anyItem ? saysItem(*it) : (kings.empty() || king);
            if (it->charId == charId && it->kind == kReserve && match)
            {
                dropRow(*it);
                it = gRows.erase(it);
                ++dropped;
                continue;
            }
            ++it;
        }
        return answer(dropped > 0 ? "Done, your reservation is cancelled." : "You don't have anything reserved.");
    }

    if (saysPhrase(lower, { "in line", "line for", "my place", "my spot", "queue" }) && saysPhrase(lower, { "where", "what", "which", "how far" }))
    {
        return answer(placesLine(charId));
    }

    const bool reserve = saysPhrase(lower, { "reserve", "dibs", "put me down for", "i want the", "i'd like the", "id like the" });
    const bool notify  = !reserve && saysPhrase(lower, { "tell me when", "notify me", "let me know when", "ping me", "send me a tell", "notify" });
    // A king by name, and a clear time-of-death or window question. "tod", "time of death", and "last killed"
    // used to miss this list and fall through to the model. A line that names no king is not this, and stays ordinary chat.
    const bool when    = !reserve && !notify && !kings.empty() &&
                      saysPhrase(lower, { "when", "window", "up yet", "is up", "pop", "popped", "tod", "time of death", "last killed" });
    if (!reserve && !notify && !when)
    {
        return false;
    }
    if (kings.empty() && !reserve)
    {
        if (otherNmNamed(lower))
        {
            return answer("We're not camping that one.");
        }
        return false;
    }
    if (reserve)
    {
        if (kings.empty() && otherNmNamed(lower))
        {
            return answer("We're not camping that one.");
        }
        return answer(reserveLine(charId, kings, lower));
    }
    if (notify)
    {
        for (auto* king : kings)
        {
            if (findRow(charId, kNotice, king->name) == nullptr)
            {
                Row row;
                row.charId   = charId;
                row.kind     = kNotice;
                row.king     = king->name;
                row.queuedAt = static_cast<uint32>(earth_time::timestamp());
                gRows.push_back(row);
                saveRow(row);
            }
        }
        ShowInfoFmt("bots: hnm notices for {}: {}", PSender->getName(), names(kings));
        if (kings.size() == 1)
        {
            return answer(fmt::format("Sure, I'll send you a tell when {}'s window opens and when it pops.", kings.front()->name));
        }
        return answer(fmt::format("Sure, I'll send you a tell when {} open their windows and when they pop.", names(kings)));
    }
    return answer(statusLine(*kings.front()));
}

} // namespace bots
