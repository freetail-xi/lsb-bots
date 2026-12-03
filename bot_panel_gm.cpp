//
// Operator panel GM queue. PANEL_GM false: this file does not read the table.
//
//   A row in bot_panel_gm is run as that character, through CCommandHandler::call, the same
//   call a typed "!cmd" makes. The character's GM level is not changed. A row older than
//   120 seconds is refused. A character on another live map is left queued. At most two
//   commands per second run for one character.
//

#include "bots.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/lua.h"
#include "common/settings.h"
#include "common/timer.h"

#include "map/command_handler.h"
#include "map/entities/char_entity.h"
#include "map/enums/packet_s2c.h"
#include "map/map_session.h"
#include "map/packets/basic.h"
#include "map/packets/s2c/0x017_chat_std.h"
#include "map/packets/s2c/base.h"
#include "map/utils/jailutils.h"
#include "map/utils/zoneutils.h"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <set>
#include <string>
#include <unordered_map>
#include <vector>

namespace bots
{

namespace
{

// The column holds the line without the leading !. A longer body is refused.
constexpr std::size_t kCommandBytes = 200;

// result is varchar(500). Lines past this are dropped on a character boundary.
constexpr std::size_t kResultBytes = 500;

// A queued row older than this is refused, so a stuck head cannot sit on the queue.
constexpr uint32 kRowAgeSec = 120;

// One page. A page this map leaves entirely queued is followed by the next id, a few times.
constexpr std::size_t kPollRows = 16;
constexpr int         kMaxPages = 4;

// At most two commands a second for one character. A third row stays queued.
constexpr int kRateMax = 2;

// Same window the map beat uses: a port that has not beaten is not running.
constexpr uint32 kBeatStaleSec = 30;

// printToPlayer pushes GP_SERV_COMMAND_CHAT_STD. Mes follows the 4-byte header and PacketData's name.
constexpr uint16      kChatPacket = static_cast<uint16>(PacketS2C::GP_SERV_COMMAND_CHAT_STD);
constexpr std::size_t kChatMes    = sizeof(GP_SERV_HEADER) + offsetof(GP_SERV_COMMAND_CHAT_STD::PacketData, Mes);

static_assert(sizeof(GP_SERV_HEADER) == 4);
static_assert(offsetof(GP_SERV_COMMAND_CHAT_STD::PacketData, Mes) == 19);

struct Row
{
    uint32      id{};
    uint32      created{};
    std::string charname;
    std::string command;
};

// Addresses of the packets already queued, stored as integers. The command may clearPacketList
// (!zone, !homepoint), which frees those packets, and the next push reuses the address.
// Nothing here is dereferenced after the call.
struct PacketMark
{
    std::vector<uintptr_t> ids;
};

// Pushes during the one command repliesAfter is measuring. A matching address that was pushed
// is a new packet sitting on a freed slot, not a survivor. Idle the rest of the time.
struct PanelWatch
{
    uint32                 charId{ 0 };
    std::vector<uintptr_t> pushed;
};

PanelWatch gPanelWatch;

auto pushedDuring(const uintptr_t id) -> bool
{
    return std::ranges::find(gPanelWatch.pushed, id) != gPanelWatch.pushed.end();
}

struct WatchScope
{
    explicit WatchScope(const uint32 id)
    {
        gPanelWatch.charId = id;
        gPanelWatch.pushed.clear();
    }

    ~WatchScope()
    {
        gPanelWatch.charId = 0;
        gPanelWatch.pushed.clear();
    }

    WatchScope(const WatchScope&)            = delete;
    auto operator=(const WatchScope&) -> WatchScope& = delete;
};

// Real unix seconds. earth_time::timestamp() includes the !addtime offset, and both this table
// and bot_map_beat.beat are written from the system clock (noteMapBeat uses that clock).
auto unixNow() -> uint32
{
    return static_cast<uint32>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count());
}

// The line the handler sees: one leading ! removed, matching the chat packet path.
auto commandBody(const std::string& command) -> std::string
{
    std::size_t i = 0;
    while (i < command.size() && (command[i] == ' ' || command[i] == '\t'))
    {
        ++i;
    }
    if (i < command.size() && command[i] == '!')
    {
        ++i;
    }
    while (i < command.size() && (command[i] == ' ' || command[i] == '\t'))
    {
        ++i;
    }
    return command.substr(i);
}

// First token, capped, lower case. This is the only part of the line that is logged.
auto commandName(const std::string& body) -> std::string
{
    std::string name;
    for (const char c : body)
    {
        const auto u = static_cast<unsigned char>(c);
        if (u <= ' ' || name.size() >= 32)
        {
            break;
        }
        name.push_back(static_cast<char>(std::tolower(u)));
    }
    if (name.empty())
    {
        return "?";
    }
    return name;
}

// Account ids from xi.settings.bots.PANEL_GM_ACCOUNTS. The settings map only keeps scalars,
// so the array stays in the lua table. A reload bumps settings::detail::generation.
auto allowedAccounts() -> std::set<uint32>
{
    static bool             ready = false;
    static uint64           seen  = 0;
    static std::set<uint32> cached;

    const auto gen = settings::detail::generation.load();
    if (ready && seen == gen)
    {
        return cached;
    }

    std::set<uint32> ids;
    const sol::object xiObj = ::lua["xi"];
    if (xiObj.is<sol::table>())
    {
        const sol::object settingsObj = xiObj.as<sol::table>()["settings"];
        if (settingsObj.is<sol::table>())
        {
            const sol::object botsObj = settingsObj.as<sol::table>()["bots"];
            if (botsObj.is<sol::table>())
            {
                const sol::object tableObj = botsObj.as<sol::table>()["PANEL_GM_ACCOUNTS"];
                if (tableObj.is<sol::table>())
                {
                    for (const auto& [key, value] : tableObj.as<sol::table>())
                    {
                        (void)key;
                        if (!value.valid() || value.get_type() != sol::type::number)
                        {
                            continue;
                        }
                        const auto n = value.as<double>();
                        if (n < 1.0 || n > 4294967295.0)
                        {
                            continue;
                        }
                        const auto id = static_cast<uint32>(n);
                        if (static_cast<double>(id) != n)
                        {
                            continue;
                        }
                        ids.insert(id);
                    }
                }
            }
        }
    }

    cached = std::move(ids);
    ready  = true;
    seen   = gen;
    return cached;
}

auto rateStamps() -> std::unordered_map<uint32, std::deque<timer::time_point>>&
{
    static std::unordered_map<uint32, std::deque<timer::time_point>> stamps;
    return stamps;
}

// True when this character has run fewer than kRateMax commands in the last second.
auto rateAllows(const uint32 charId, const timer::time_point now) -> bool
{
    auto&      all = rateStamps();
    const auto it  = all.find(charId);
    if (it == all.end())
    {
        return true;
    }
    auto& stamps = it->second;
    while (!stamps.empty() && now - stamps.front() >= std::chrono::seconds(1))
    {
        stamps.pop_front();
    }
    if (stamps.empty())
    {
        all.erase(it);
        return true;
    }
    return stamps.size() < static_cast<std::size_t>(kRateMax);
}

void rateNote(const uint32 charId, const timer::time_point now)
{
    rateStamps()[charId].push_back(now);
}

// LIMIT matches kPollRows. CheckedQuery wants a literal, so the two are kept in step by hand.
auto loadQueued(const uint32 afterId) -> std::vector<Row>
{
    std::vector<Row> rows;
    const auto       rset = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT id, created, charname, command "
                                "FROM bot_panel_gm WHERE status = 'queued' AND id > ? ORDER BY id LIMIT 16",
                                afterId);
    }();
    if (!rset)
    {
        return rows;
    }
    while (rset->next())
    {
        Row row;
        row.id       = rset->get<uint32>("id");
        row.created  = rset->get<uint32>("created");
        row.charname = rset->get<std::string>("charname");
        row.command  = rset->get<std::string>("command");
        rows.push_back(std::move(row));
    }
    return rows;
}

// True when this process won the row. A second map that read the same queue loses.
auto claim(const uint32 id, const char* status, const std::string& result) -> bool
{
    const auto done = unixNow();
    const auto updated = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("UPDATE bot_panel_gm SET status = ?, result = NULLIF(?, ''), done = ? "
                                "WHERE id = ? AND status = 'queued'",
                                status, result, done, id);
    }();
    return updated && updated->rowsAffected() > 0;
}

void finish(const uint32 id, const char* status, const std::string& result)
{
    const auto done = unixNow();
    BotDbTimer t;
    db::preparedStmt("UPDATE bot_panel_gm SET status = ?, result = NULLIF(?, ''), done = ? "
                     "WHERE id = ? AND status = 'sent'",
                     status, result, done, id);
}

// charname, the command name, and the status. Never the args. A name containing "pass"
// (setpassword and the like) is still only the name: the args are not formatted in.
void logLine(const std::string& charname, const std::string& name, const char* status)
{
    ShowInfoFmt("bots: panel gm {} {} {}", charname, name, status);
}

void refuse(const Row& row, const std::string& name, const char* reason)
{
    if (claim(row.id, "refused", reason))
    {
        logLine(row.charname, name, "refused");
    }
}

// Where the character's session is, when they are not in a zone this process serves.
struct Presence
{
    bool   readFailed{};
    bool   found{};
    uint32 charId{};
    uint32 accId{};
    bool   hasSession{};
    uint16 port{};
    bool   beatFresh{};
};

auto presence(const std::string& name) -> Presence
{
    Presence   out;
    const auto now   = unixNow();
    const auto fresh = now >= kBeatStaleSec ? now - kBeatStaleSec : 0;
    const auto rset  = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT c.charid AS charid, c.accid AS accid, s.server_port AS port, m.beat AS beat "
                                "FROM chars c "
                                "LEFT JOIN accounts_sessions s ON s.charid = c.charid "
                                "LEFT JOIN bot_map_beat m ON m.port = s.server_port "
                                "WHERE c.charname = ? LIMIT 1",
                                name);
    }();
    // A failed read must not refuse a character another map is about to run for.
    if (!rset)
    {
        out.readFailed = true;
        return out;
    }
    if (!rset->next())
    {
        return out;
    }
    out.found  = true;
    out.charId = rset->get<uint32>("charid");
    out.accId  = rset->get<uint32>("accid");
    if (!rset->isNull("port"))
    {
        out.hasSession = true;
        out.port       = rset->get<uint16>("port");
    }
    if (out.hasSession && !rset->isNull("beat"))
    {
        out.beatFresh = rset->get<uint32>("beat") >= fresh;
    }
    return out;
}

// Keep whole UTF-8 characters. ASCII is copied unchanged. A byte that is not UTF-8 is dropped
// so the varchar write is not rejected.
void appendResult(std::string& out, const std::string& line)
{
    if (line.empty() || out.size() >= kResultBytes)
    {
        return;
    }
    if (!out.empty())
    {
        if (out.size() + 1 >= kResultBytes)
        {
            return;
        }
        out.push_back('\n');
    }
    for (std::size_t i = 0; i < line.size();)
    {
        const auto  lead = static_cast<unsigned char>(line[i]);
        std::size_t len  = 1;
        if (lead < 0x80)
        {
            len = 1;
        }
        else if ((lead & 0xE0) == 0xC0 && i + 1 < line.size())
        {
            len = 2;
        }
        else if ((lead & 0xF0) == 0xE0 && i + 2 < line.size())
        {
            len = 3;
        }
        else if ((lead & 0xF8) == 0xF0 && i + 3 < line.size())
        {
            len = 4;
        }
        else
        {
            ++i;
            continue;
        }
        bool ok = true;
        for (std::size_t j = 1; j < len; ++j)
        {
            if ((static_cast<unsigned char>(line[i + j]) & 0xC0) != 0x80)
            {
                ok = false;
                break;
            }
        }
        if (!ok)
        {
            ++i;
            continue;
        }
        if (out.size() + len > kResultBytes)
        {
            return;
        }
        out.append(line, i, len);
        i += len;
    }
}

auto packetMark(CCharEntity* PChar) -> PacketMark
{
    PacketMark mark;
    const auto& list = PChar->getPacketList();
    mark.ids.reserve(list.size());
    for (const auto& packet : list)
    {
        mark.ids.push_back(reinterpret_cast<uintptr_t>(packet.get()));
    }
    return mark;
}

// popPacket takes the front. What is left of the marked queue is a suffix of the mark and a
// prefix of the list. Anything after that prefix was pushed during the call. A freed address
// reused for that new packet was pushed, so it is not part of the suffix and the reply is kept.
// The same test runs when the list grew: a popped front plus new pushes is not a full prefix.
auto survivingPrefix(const std::deque<std::unique_ptr<CBasicPacket>>& list, const std::vector<uintptr_t>& ids) -> std::size_t
{
    const auto n     = list.size();
    const auto m     = ids.size();
    const auto limit = std::min(n, m);
    std::size_t best = 0;
    for (std::size_t k = 1; k <= limit; ++k)
    {
        bool same = true;
        for (std::size_t i = 0; i < k; ++i)
        {
            const auto& packet = list[i];
            const auto  id     = packet != nullptr ? reinterpret_cast<uintptr_t>(packet.get()) : 0;
            if (packet == nullptr || id != ids[m - k + i] || pushedDuring(id))
            {
                same = false;
                break;
            }
        }
        if (same)
        {
            best = k;
        }
    }
    return best;
}

// Chat lines pushed during the call. printToPlayer is a 0x017. The longest prefix of the list
// that is still a suffix of the mark, and was not pushed during the call, is the old queue.
// Lines after it are new. A clear that reuses a freed address has no such prefix.
auto repliesAfter(CCharEntity* PChar, const PacketMark& mark) -> std::string
{
    const auto& list  = PChar->getPacketList();
    const auto  start = mark.ids.empty() ? std::size_t{ 0 } : survivingPrefix(list, mark.ids);

    std::string out;
    std::size_t index = 0;
    for (const auto& packet : list)
    {
        if (index++ < start || packet == nullptr)
        {
            continue;
        }
        if (packet->getType() != kChatPacket)
        {
            continue;
        }
        const auto size = packet->getSize();
        if (size <= kChatMes || kChatMes >= PACKET_SIZE)
        {
            continue;
        }
        const auto avail = std::min(size - kChatMes, std::size_t{ 150 });
        const auto* mes  = reinterpret_cast<const char*>(&packet->ref<uint8>(kChatMes));
        std::string line;
        line.reserve(avail);
        for (std::size_t i = 0; i < avail; ++i)
        {
            if (mes[i] == '\0')
            {
                break;
            }
            line.push_back(mes[i]);
        }
        appendResult(out, line);
        if (out.size() >= kResultBytes)
        {
            break;
        }
    }
    return out;
}

// False leaves the row queued. True means it was sent, refused, failed, or another map claimed it.
auto handleRow(const Row& row, const std::set<uint32>& allowed, std::set<uint32>& held, std::unordered_map<std::string, Presence>& away) -> bool
{
    const auto body = commandBody(row.command);
    const auto name = commandName(body);
    const auto nowSec = unixNow();
    if (row.created == 0 || (nowSec > row.created && nowSec - row.created > kRowAgeSec))
    {
        refuse(row, name, "too old");
        return true;
    }
    if (body.empty())
    {
        refuse(row, name, "empty");
        return true;
    }
    if (body.size() > kCommandBytes)
    {
        refuse(row, name, "too long");
        return true;
    }

    auto* PChar = zoneutils::GetCharByName(row.charname);
    if (PChar == nullptr)
    {
        const auto cached = away.find(row.charname);
        const auto where  = cached != away.end() ? cached->second : presence(row.charname);
        if (cached == away.end())
        {
            away.emplace(row.charname, where);
        }
        if (where.readFailed)
        {
            return false;
        }
        if (!where.found)
        {
            refuse(row, name, "offline");
            return true;
        }
        if (isPoolChar(where.charId))
        {
            refuse(row, name, "pool bot");
            return true;
        }
        if (!allowed.contains(where.accId))
        {
            refuse(row, name, "not allowed");
            return true;
        }
        // On this process, but not in a zone yet. A zone change looks the same. Leave it.
        if (where.hasSession && mapPort() != 0 && where.port == mapPort())
        {
            return false;
        }
        // Another map that is still up. One map has nowhere else to send the row.
        if (splitMode() && where.hasSession && where.port != mapPort() && where.beatFresh)
        {
            return false;
        }
        refuse(row, name, "offline");
        return true;
    }

    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (isPoolChar(PChar->id))
    {
        refuse(row, name, "pool bot");
        return true;
    }
    if (!allowed.contains(PChar->accid))
    {
        refuse(row, name, "not allowed");
        return true;
    }
    // The chat packet path drops !commands in jail before the handler sees them.
    if (jailutils::InPrison(PChar))
    {
        refuse(row, name, "jailed");
        return true;
    }
    if (PChar->PSession == nullptr || PChar->PSession->scheduler == nullptr || PChar->PSession->shuttingDown != 0)
    {
        return false;
    }

    const auto charId = PChar->id;
    if (held.contains(charId))
    {
        return false;
    }
    const auto now = timer::now();
    if (!rateAllows(charId, now))
    {
        held.insert(charId);
        return false;
    }

    // Claim before the call, so two maps cannot both run the row.
    if (!claim(row.id, "sent", {}))
    {
        return true;
    }

    // The claim is a query. Look the character up again rather than keeping the earlier pointer.
    auto* live = zoneutils::GetCharByName(row.charname);
    if (live == nullptr || live->id != charId || live->loc.zone == nullptr || live->PSession == nullptr || live->PSession->scheduler == nullptr)
    {
        finish(row.id, "failed", "offline");
        logLine(row.charname, name, "failed");
        return true;
    }

    rateNote(charId, timer::now());
    // The call can zone or drop the character. Look them up again before reading packets.
    std::string text;
    CommandResult ran = CommandResult::Failure;
    {
        [[maybe_unused]] const WatchScope watch(charId);
        const auto       mark = packetMark(live);
        ran                   = CCommandHandler::call(*live->PSession->scheduler, ::lua, live, body);
        if (auto* after = zoneutils::GetCharByName(row.charname); after != nullptr && after->id == charId && after->PSession != nullptr)
        {
            text = repliesAfter(after, mark);
        }
    }
    const auto* status = ran == CommandResult::Success ? "sent" : "failed";
    finish(row.id, status, text);
    logLine(row.charname, name, status);
    return true;
}

} // namespace

void notePanelPush(CCharEntity* PChar, const CBasicPacket* packet)
{
    if (PChar == nullptr || packet == nullptr || gPanelWatch.charId == 0 || PChar->id != gPanelWatch.charId)
    {
        return;
    }
    gPanelWatch.pushed.push_back(reinterpret_cast<uintptr_t>(packet));
}

void pollPanelGm()
{
    if (!panelGmOn())
    {
        return;
    }
    const auto                                allowed = allowedAccounts();
    std::set<uint32>                          held;
    std::unordered_map<std::string, Presence> away;
    uint32                                    afterId = 0;
    for (int page = 0; page < kMaxPages; ++page)
    {
        const auto rows = loadQueued(afterId);
        if (rows.empty())
        {
            return;
        }
        bool finished = false;
        bool deferred = false;
        for (const auto& row : rows)
        {
            if (handleRow(row, allowed, held, away))
            {
                finished = true;
            }
            else
            {
                deferred = true;
            }
        }
        // A short page is the end of the queue. A page that sent or refused a row already
        // reached past a deferred prefix. A full page left entirely queued is read past.
        if (rows.size() < kPollRows || finished || !deferred)
        {
            return;
        }
        afterId = rows.back().id;
    }
}

} // namespace bots
