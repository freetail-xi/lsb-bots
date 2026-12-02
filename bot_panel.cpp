//
// Operator panel outbox. PANEL_CHAT false: this file does not read the table.
//
//   A row in bot_panel_say is spoken by that online pool bot, through sendPanelLine
//   (the same client chat packet say() sends for a model reply). The table itself
//   is created in ensureSchema. One indexed read per poll. A name that is not on
//   this map gets one more lookup, so another map can still send the line.
//

#include "bots.h"

#include "common/database.h"
#include "common/earth_time.h"
#include "common/logging.h"
#include "common/utils.h"

#include "data/enums/zone_misc.h"

#include "map/entities/char_entity.h"
#include "map/linkshell.h"
#include "map/packet_system.h"
#include "map/utils/jailutils.h"
#include "map/zone.h"

#include <cctype>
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

struct Row
{
    uint32      id{};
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

// Drop C0/C1 controls and a broken UTF-8 byte. Clip on a character boundary.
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
        if (!ok || cp < 0x20 || cp == 0x7F || (cp >= 0x80 && cp <= 0x9F))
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

auto loadQueued() -> std::vector<Row>
{
    std::vector<Row> rows;
    const auto       rset = [&]()
    {
        BotDbTimer t;
        return db::preparedStmt("SELECT id, speaker, channel, lsname, text FROM bot_panel_say "
                                "WHERE status = 'queued' ORDER BY id LIMIT 5");
    }();
    if (!rset)
    {
        return rows;
    }
    while (rset->next())
    {
        Row row;
        row.id      = rset->get<uint32>("id");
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

    const auto slot = shellSlot(PChar, lsname);
    if (slot == 0)
    {
        return { false, 0, lsname.empty() ? std::string("not wearing") : fmt::format("not wearing {}", lsname) };
    }
    return { true, static_cast<uint8>(slot == 1 ? MESSAGE_LINKSHELL : MESSAGE_LINKSHELL2), {} };
}

void handleRow(std::vector<Bot>& online, PacketSystem& packets, const Row& row, std::set<uint32>& spoke)
{
    const auto channel = lowerCopy(row.channel);
    if (!knownChannel(channel))
    {
        refuse(row, channel, "bad channel");
        return;
    }

    const auto text = cleanText(row.text);
    if (text.empty())
    {
        refuse(row, channel, "empty");
        return;
    }
    // The chat packet treats a leading ! as a command and # as a GM broadcast.
    if (text[0] == '!' || text[0] == '#')
    {
        refuse(row, channel, "not chat");
        return;
    }

    auto* bot = findNamed(online, row.speaker);
    if (bot == nullptr)
    {
        if (!leaveQueued(row.speaker))
        {
            refuse(row, channel, "not an online bot");
        }
        return;
    }
    if (!isPoolChar(bot->charId))
    {
        refuse(row, channel, "not an online bot");
        return;
    }

    auto* PChar = bot->entity();
    if (PChar == nullptr)
    {
        refuse(row, channel, "not an online bot");
        return;
    }
    if (PChar->loc.zone == nullptr)
    {
        return;
    }

    const auto decision = decide(PChar, channel, row.lsname);
    if (!decision.send)
    {
        refuse(row, channel, decision.reason);
        return;
    }

    // One chat packet per character per 200 ms. A second line in this poll, or a reply
    // deliverChat is about to send, stays queued for the next poll.
    const auto charId = bot->charId;
    if (spoke.contains(charId) || chatReplyDue(charId))
    {
        return;
    }

    // Claim before the packet, so two maps cannot both speak the row.
    if (!claim(row.id, "sent", {}))
    {
        return;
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
        return;
    }
    spoke.insert(charId);
    logLine(row.speaker, channel, true, {});
}

} // namespace

void pollPanelChat(std::vector<Bot>& online, PacketSystem& packets)
{
    if (!panelChatOn())
    {
        return;
    }
    std::set<uint32> spoke;
    for (const auto& row : loadQueued())
    {
        handleRow(online, packets, row, spoke);
    }
}

} // namespace bots
