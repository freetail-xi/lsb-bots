//
// Operator panel outbox. PANEL_CHAT false: this file does not read the table.
//
//   A row in bot_panel_say is spoken by that online pool bot, through sendPanelLine
//   (the same client chat packet say() sends for a model reply). The table itself
//   is created in ensureSchema. One indexed read per page. A name that is not on
//   this map gets one more lookup, so another map can still send the line.
//   A page this map leaves entirely queued is followed by the next ids, and a row
//   older than 120 seconds is refused.
//

#include "bots.h"

#include "common/database.h"
#include "common/earth_time.h"
#include "common/logging.h"
#include "common/sjis.h"
#include "common/utils.h"

#include "data/enums/zone_misc.h"

#include "map/entities/char_entity.h"
#include "map/enums/packet_c2s.h"
#include "map/linkshell.h"
#include "map/packet_system.h"
#include "map/utils/jailutils.h"
#include "map/zone.h"

#include <cctype>
#include <chrono>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace bots
{

namespace
{

// GP_CLI_COMMAND_CHAT_STD::Str is 128 bytes. say() keeps one for the NUL.
constexpr std::size_t kChatBytes = 127;

// network.lua PACKET_RATE_LIMITS. The duration lives inside PacketRateLimiter, which is private,
// so this mirrors the core default. isLimited() is not called here: it records the send, and the
// real packet would then be the one the limiter drops.
constexpr uint16 kChatStd = static_cast<uint16>(PacketC2S::GP_CLI_COMMAND_CHAT_STD);
constexpr auto   kChatGap = std::chrono::milliseconds(200);

// A queued row older than this is refused, so a stuck head cannot sit on the outbox.
constexpr uint32 kRowAgeSec = 120;

// One page. A page this map leaves entirely queued is followed by the next id, a few times.
constexpr std::size_t kPollRows = 16;
constexpr int         kMaxPages = 4;

struct Row
{
    uint32      id{};
    uint32      created{}; // unix time; 0 when the column could not be read
    std::string speaker;
    std::string channel;
    std::string lsname;
    std::string text;
};

auto lowerCopy(std::string text) -> std::string
{
    for (char& c : text)
    {
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    }
    return text;
}

auto sameName(const std::string_view a, const std::string_view b) -> bool
{
    if (a.size() != b.size())
    {
        return false;
    }
    for (std::size_t i = 0; i < a.size(); ++i)
    {
        if (std::tolower(static_cast<unsigned char>(a[i])) != std::tolower(static_cast<unsigned char>(b[i])))
        {
            return false;
        }
    }
    return true;
}

// True when CP932 can carry this code point. A surrogate makes utf8::next throw; an emoji and
// anything else the table leaves at 0 cannot be shown, so they are dropped before the claim.
auto shiftJisHolds(const uint32 cp) -> bool
{
    if (cp == 0 || cp > 0xFFFF || (cp >= 0xD800 && cp <= 0xDFFF))
    {
        return false;
    }
    return encoding::UnicodeToSjis[cp] != 0;
}

// Drop C0/C1 controls, a broken UTF-8 byte, and a code point Shift-JIS cannot hold. Clip on a
// character boundary. What remains is safe for utf8ToShiftJis, and ASCII is unchanged by it.
auto cleanText(const std::string& text) -> std::string
{
    std::string out;
    out.reserve(std::min(text.size(), kChatBytes));
    for (std::size_t i = 0; i < text.size();)
    {
        const auto     lead = static_cast<unsigned char>(text[i]);
        std::size_t    len  = 0;
        uint32_t       cp   = 0;
        const auto     bad  = [&]() { ++i; };
        if (lead < 0x80)
        {
            len = 1;
            cp  = lead;
        }
        else if ((lead & 0xE0) == 0xC0 && i + 1 < text.size())
        {
            len = 2;
            cp  = (static_cast<uint32_t>(lead & 0x1F) << 6) | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
            if (cp < 0x80)
            {
                bad();
                continue;
            }
        }
        else if ((lead & 0xF0) == 0xE0 && i + 2 < text.size())
        {
            len = 3;
            cp  = (static_cast<uint32_t>(lead & 0x0F) << 12) | (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6) |
                  (static_cast<unsigned char>(text[i + 2]) & 0x3F);
            if (cp < 0x800)
            {
                bad();
                continue;
            }
        }
        else if ((lead & 0xF8) == 0xF0 && i + 3 < text.size())
        {
            len = 4;
            cp  = (static_cast<uint32_t>(lead & 0x07) << 18) | (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 1]) & 0x3F) << 12) |
                  (static_cast<uint32_t>(static_cast<unsigned char>(text[i + 2]) & 0x3F) << 6) | (static_cast<unsigned char>(text[i + 3]) & 0x3F);
            if (cp < 0x10000 || cp > 0x10FFFF)
            {
                bad();
                continue;
            }
        }
        else
        {
            bad();
            continue;
        }

        bool ok = true;
        for (std::size_t j = 1; j < len; ++j)
        {
            if ((static_cast<unsigned char>(text[i + j]) & 0xC0) != 0x80)
            {
                ok = false;
                break;
            }
        }
        if (!ok || cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F) || !shiftJisHolds(cp))
        {
            i += ok ? len : 1;
            continue;
        }
        if (out.size() + len > kChatBytes)
        {
            break;
        }
        out.append(text, i, len);
        i += len;
    }
    return out;
}

auto shellName(CLinkshell* shell) -> std::string
{
    if (shell == nullptr)
    {
        return {};
    }
    char decoded[DecodeStringLength]{};
    DecodeStringLinkshell(shell->getName(), decoded);
    return decoded;
}

// 1 or 2 when that slot's shell decodes to lsname. 0 when it is not worn.
auto shellSlot(CCharEntity* PChar, const std::string& want) -> int
{
    if (want.empty())
    {
        return 0;
    }
    if (sameName(shellName(PChar->PLinkshell1), want))
    {
        return 1;
    }
    if (sameName(shellName(PChar->PLinkshell2), want))
    {
        return 2;
    }
    return 0;
}

auto knownChannel(const std::string& channel) -> bool
{
    return channel == "say" || channel == "shout" || channel == "yell" || channel == "linkshell" || channel == "linkshell2" || channel == "party";
}

auto findNamed(std::vector<Bot>& online, const std::string& name) -> Bot*
{
    Bot* folded = nullptr;
    for (auto& bot : online)
    {
        if (bot.name == name)
        {
            return &bot;
        }
        if (folded == nullptr && sameName(bot.name, name))
        {
            folded = &bot;
        }
    }
    return folded;
}

auto findId(std::vector<Bot>& online, const uint32 charId) -> Bot*
{
    for (auto& bot : online)
    {
        if (bot.charId == charId)
        {
            return &bot;
        }
    }
    return nullptr;
}

// LIMIT matches kPollRows. CheckedQuery wants a literal, so the two are kept in step by hand.
auto loadQueued(const uint32 afterId) -> std::vector<Row>
{
    std::vector<Row> rows;
    const auto       rset = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT id, UNIX_TIMESTAMP(created) AS created_at, speaker, channel, lsname, text "
                                "FROM bot_panel_say WHERE status = 'queued' AND id > ? ORDER BY id LIMIT 16",
                                afterId);
    }();
    if (!rset)
    {
        return rows;
    }
    while (rset->next())
    {
        Row row;
        row.id = rset->get<uint32>("id");
        if (!rset->isNull("created_at"))
        {
            const auto created = rset->get<int64>("created_at");
            if (created > 0)
            {
                row.created = static_cast<uint32>(created);
            }
        }
        row.speaker = rset->get<std::string>("speaker");
        row.channel = rset->get<std::string>("channel");
        if (!rset->isNull("lsname"))
        {
            row.lsname = rset->get<std::string>("lsname");
        }
        row.text = rset->get<std::string>("text");
        rows.push_back(std::move(row));
    }
    return rows;
}

// True when this process won the row. A second map that read the same queue loses.
auto claim(const uint32 id, const char* status, const std::string& reason) -> bool
{
    const auto updated = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("UPDATE bot_panel_say SET status = ?, reason = NULLIF(?, ''), handled = NOW() "
                                "WHERE id = ? AND status = 'queued'",
                                status, reason, id);
    }();
    return updated && updated->rowsAffected() > 0;
}

void logLine(const std::string& speaker, const std::string& channel, const bool sent, const std::string& reason)
{
    if (sent)
    {
        ShowInfoFmt("bots: panel line for {} ({}) sent", speaker, channel);
    }
    else
    {
        ShowInfoFmt("bots: panel line for {} ({}) refused: {}", speaker, channel, reason);
    }
}

void refuse(const Row& row, const std::string& channel, const std::string& reason)
{
    if (claim(row.id, "refused", reason))
    {
        logLine(row.speaker, channel, false, reason);
    }
}

// The name is not in this process's online list. True: leave the row queued.
// False: it is not an online pool bot, so refuse it.
auto leaveQueued(const std::string& name) -> bool
{
    if (!splitMode())
    {
        return false;
    }

    // Same window as the map beat: a port that has not beaten is not running.
    const auto now   = earth_time::timestamp();
    const auto fresh = now >= 30 ? now - 30 : 0;
    const auto rset  = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT s.server_port AS port, m.beat AS beat "
                                "FROM bot_pool b "
                                "LEFT JOIN accounts_sessions s ON s.charid = b.charid "
                                "LEFT JOIN bot_map_beat m ON m.port = s.server_port "
                                "WHERE b.name = ? LIMIT 1",
                                name);
    }();
    // A failed read must not refuse a bot another map is about to speak for.
    if (!rset)
    {
        return true;
    }
    if (!rset->next() || rset->isNull("port") || rset->isNull("beat"))
    {
        return false;
    }
    // This process would already have them in the online list. A session here is not a speaker.
    if (rset->get<uint16>("port") == mapPort())
    {
        return false;
    }
    return rset->get<uint32>("beat") >= fresh;
}

// kind is set when the line may be sent. reason is set when it may not.
struct Decision
{
    bool        send{};
    uint8       kind{};
    std::string reason;
};

auto decide(CCharEntity* PChar, const std::string& channel, const std::string& lsname) -> Decision
{
    if (jailutils::InPrison(PChar) && channel != "say")
    {
        return { false, 0, "cannot here" };
    }
    if (channel == "say")
    {
        return { true, MESSAGE_SAY, {} };
    }
    if (channel == "shout")
    {
        return { true, MESSAGE_SHOUT, {} };
    }
    if (channel == "yell")
    {
        if (PChar->loc.zone == nullptr || !PChar->loc.zone->CanUseMisc(xi::ZoneMisc::Yell))
        {
            return { false, 0, "yell not allowed here" };
        }
        if (PChar->getCharVar("[YELL]Banned") == 1)
        {
            return { false, 0, "yell banned" };
        }
        if (PChar->getCharVar("[YELL]Cooldown") == 1)
        {
            return { false, 0, "yell cooldown" };
        }
        return { true, MESSAGE_YELL, {} };
    }
    if (channel == "party")
    {
        if (PChar->PParty == nullptr)
        {
            return { false, 0, "not in a party" };
        }
        return { true, MESSAGE_PARTY, {} };
    }

    // An empty lsname means the channel's own slot. A name still wins over the channel word:
    // linkshell and linkshell2 both search either slot.
    if (lsname.empty())
    {
        const bool second = channel == "linkshell2";
        if ((second ? PChar->PLinkshell2 : PChar->PLinkshell1) == nullptr)
        {
            return { false, 0, "not wearing" };
        }
        return { true, static_cast<uint8>(second ? MESSAGE_LINKSHELL2 : MESSAGE_LINKSHELL), {} };
    }

    const auto slot = shellSlot(PChar, lsname);
    if (slot == 0)
    {
        return { false, 0, fmt::format("not wearing {}", lsname) };
    }
    return { true, static_cast<uint8>(slot == 1 ? MESSAGE_LINKSHELL : MESSAGE_LINKSHELL2), {} };
}

// The core drops a second 0x0B5 inside kChatGap. Read the stamp; do not call isLimited.
auto chatLimited(CCharEntity* PChar) -> bool
{
    const auto it = PChar->m_PacketRateLimits.find(kChatStd);
    if (it == PChar->m_PacketRateLimits.end())
    {
        return false;
    }
    return timer::now() < it->second.lastHandled + kChatGap;
}

// False leaves the row queued. True means it was sent or refused (or another map claimed it).
auto handleRow(std::vector<Bot>& online, PacketSystem& packets, const Row& row, std::set<uint32>& spoke) -> bool
{
    const auto channel = lowerCopy(row.channel);
    if (row.created != 0)
    {
        const auto now = earth_time::timestamp();
        if (now > row.created && now - row.created > kRowAgeSec)
        {
            refuse(row, channel, "timed out");
            return true;
        }
    }
    if (!knownChannel(channel))
    {
        refuse(row, channel, "bad channel");
        return true;
    }

    const auto text = cleanText(row.text);
    if (text.empty())
    {
        refuse(row, channel, "empty");
        return true;
    }
    // A leading ! is a command for anyone. A leading # is a GM broadcast only when m_GMlevel > 0,
    // so that check waits until the character is in hand.
    if (text[0] == '!')
    {
        refuse(row, channel, "not chat");
        return true;
    }

    auto* bot = findNamed(online, row.speaker);
    if (bot == nullptr)
    {
        if (!leaveQueued(row.speaker))
        {
            refuse(row, channel, "not an online bot");
            return true;
        }
        return false;
    }
    if (!isPoolChar(bot->charId))
    {
        refuse(row, channel, "not an online bot");
        return true;
    }
    if (bot->leaving)
    {
        refuse(row, channel, "leaving");
        return true;
    }

    auto* PChar = bot->entity();
    if (PChar == nullptr)
    {
        refuse(row, channel, "not an online bot");
        return true;
    }
    if (PChar->loc.zone == nullptr)
    {
        return false;
    }
    if (text[0] == '#' && PChar->m_GMlevel > 0)
    {
        refuse(row, channel, "not chat");
        return true;
    }

    const auto decision = decide(PChar, channel, row.lsname);
    if (!decision.send)
    {
        refuse(row, channel, decision.reason);
        return true;
    }

    // One 0x0B5 per character per 200 ms. A second line in this poll, a reply deliverChat is
    // about to send, or a chat packet still inside the limiter window stays queued.
    const auto charId = bot->charId;
    if (spoke.contains(charId) || chatReplyDue(charId) || chatLimited(PChar))
    {
        return false;
    }

    // Claim before the packet, so two maps cannot both speak the row.
    if (!claim(row.id, "sent", {}))
    {
        return true;
    }

    auto* again = findId(online, charId);
    if (again == nullptr || !sendPanelLine(*again, packets, decision.kind, text))
    {
        {
            BotDbTimer t;
            db::preparedStmt("UPDATE bot_panel_say SET status = 'refused', reason = ? WHERE id = ? AND status = 'sent'",
                             std::string("could not send"), row.id);
        }
        logLine(row.speaker, channel, false, "could not send");
        return true;
    }
    spoke.insert(charId);
    // The send stamped the limiter. A model reply still waiting would be the packet it drops.
    if (auto* live = again->entity(); live != nullptr)
    {
        const auto it = live->m_PacketRateLimits.find(kChatStd);
        if (it != live->m_PacketRateLimits.end())
        {
            holdChatReplies(charId, it->second.lastHandled + kChatGap);
        }
    }
    logLine(row.speaker, channel, true, {});
    return true;
}

} // namespace

void pollPanelChat(std::vector<Bot>& online, PacketSystem& packets)
{
    if (!panelChatOn())
    {
        return;
    }
    std::set<uint32> spoke;
    uint32           afterId = 0;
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
            if (handleRow(online, packets, row, spoke))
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
