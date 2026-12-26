//
// Bot chat through a local LLM (llama.cpp's llama-server, OpenAI-style API).
//
//   Tells always get an answer. Party and linkshell lines get one from a bot that's
//   named, or else one bot picked at random. Say, shout and yell from a real player
//   are answered by any bot that's named; otherwise a couple of the bots that heard
//   it may join in, and the model decides from the bot's personality whether to.
//   An unnamed say within 6 yalms of exactly one bot party (or one free bot), with no
//   other real player nearer, is answered by the nearest of them. A congratulation
//   within a minute of a level-up is for the bot who just levelled.
//   A player's shout is answered by tell, unless this bot is shouting back about a
//   party invite. A say, shout, or yell from another bot is not answered.
//
//   Requests run on a worker thread; replies are sent from the main thread after a
//   typing delay, through the same chat packets a client sends.
//

#include "bots.h"
#include "bot_chat_guard.h"
#include "bot_route.h"

#include "common/database.h"
#include "common/logging.h"
#include "common/settings.h"
#include "common/sjis.h"
#include "common/utils.h"
#include "common/xirand.h"

#include "map/ai/ai_container.h"
#include "map/entities/char_entity.h"
#include "map/entities/mob_entity.h"
#include "map/status_effect_container.h"
#include "map/enums/chat_message_type.h"
#include "map/packets/c2s/0x0b5_chat_std.h"
#include "map/packets/c2s/0x0b6_chat_name.h"
#include "map/party.h"
#include "map/spell.h"
#include "map/utils/zoneutils.h"
#include "map/zone.h"


#include <algorithm>
#include <array>
#include <cctype>
#include <cstdlib>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <exception>
#include <map>
#include <mutex>
#include <optional>
#include <random>
#include <set>
#include <thread>

namespace bots
{

namespace
{

constexpr std::size_t kMemoryLines   = 12;
constexpr std::size_t kMaxPending    = 8;
constexpr std::size_t kMaxReplyChars = 110;

// Marks the bot's own lines in its memory.
constexpr std::string_view kOwnPrefix = "\x01";

struct Request
{
    uint32      charId{};
    uint8       kind{};
    std::string to; // who to answer: the sender, for tells
    bool        optional{};
    std::string body; // JSON for /v1/chat/completions
    std::string name; // the bot's, to strip it if the model signs its line
    uint32      stamp{}; // 0 for lines that aren't an answer; a newer answer cancels an older one
    bool        japanese{}; // JP bot: keep UTF-8, and don't send a reply that isn't Japanese
    uint8       jpSituation{}; // 0 chat, 1 an invite is coming, 2 every party is full. Picks the fallback line.
    bool        huntParse{};   // the reply is a monster name for hunt help, not a line to say
};

struct HuntNote
{
    uint32      stamp{};
    std::string text;
};

struct Reply
{
    uint32            charId{};
    uint8             kind{};
    std::string       to;
    std::string       text;
    timer::time_point sendAt{};
    bool              callout{}; // a macro-style announcement, not conversation
    bool              canned{};  // partyShout: its own timer, not the model shout cap
    uint32            stamp{};
    bool              panel{}; // operator line: the text they typed, not a model reply
};

struct Shared
{
    std::mutex              mutex;
    std::condition_variable wake;
    std::deque<Request>     requests;
    std::vector<Reply>      replies;
    std::vector<HuntNote>   huntNotes;
    std::map<uint32, timer::time_point> dropped; // answer stamps superseded while the worker still has them
};

// Never destroyed: the worker waits on it for the life of the process, and destroying a condition
// variable that still has a waiter blocks, which hung xi_map at exit.
Shared& shared = *new Shared;
std::map<uint32, std::deque<std::string>> memory; // per bot, the chat it has seen and said (main thread only)
std::map<uint32, std::string>      personalities; // main thread only
std::map<uint32, uint8>            chattiness;    // main thread only, 0-100

// Main thread only: who each player last talked with, runs of bot-only lines per channel, bots asked to be quiet.
std::map<std::string, std::pair<uint32, timer::time_point>> partners;
std::map<std::string, int>                                   botRuns;
std::map<uint32, timer::time_point>                          quietUntil;
std::set<uint32>                                             inviteRefused; // told a bot "no invites"; kept until the process ends
std::map<uint32, timer::time_point>                          jpOnlyAt;      // real player char id -> when "jp only" was last said
std::map<uint32, timer::time_point>                          saleTold;      // real player char id -> "sell me" / "trade" quiet until
std::map<uint32, timer::time_point>                          jpOkUntil;     // real player char id -> Japanese ask expires
std::map<uint32, std::set<std::string>>                      jpOutgoing;    // leader char id -> real players waiting on a JP invite
std::map<uint32, std::string>                                jpRoomFor;     // leader char id -> player to kick a bot for
std::map<uint32, timer::time_point>                          jpRoomSince;   // leader char id -> when that kick went out
std::map<uint32, uint8>                                      jpReplyKind;   // asked bot -> 1 invite coming, 2 party full

struct JpInvitePlan
{
    bool invite{}; // a JP leader will send it
    bool full{};   // nowhere to put them, and no bot to drop
};

auto queueJpInvite(std::vector<Bot>& online, Bot& asked, const std::string& player) -> JpInvitePlan;

constexpr auto kConversationWindow = std::chrono::seconds(90);
constexpr int  kMaxBotRun          = 3;
constexpr auto kQuietTime          = std::chrono::minutes(20);
constexpr auto kSameSpeaker        = std::chrono::seconds(5); // a second line from the same person replaces the first
constexpr auto  kLevelCheer = std::chrono::seconds(60); // a "grats" still means this ding
constexpr float kSayRange   = 50.0f;                    // a /say travels CHAR_INRANGE, 50 yalms
constexpr float kCloseSay   = 6.0f;                     // an unnamed say this close is meant for the bots standing there

// Main thread only. One handleChat call is one tick. The newest answer for a bot replaces an older one from
// that tick, or from the same speaker inside kSameSpeaker, while it is still queued or unsent.
struct Asked
{
    timer::time_point tick{};
    timer::time_point at{};
    std::string       speaker;
    uint32            stamp{};
};

std::map<uint32, Asked>             asked;
uint32                              askStamp = 1;
timer::time_point                   chatTick{};
std::map<uint32, timer::time_point> lastModelShout; // when say() last sent a model shout, per bot

// Main thread only: party chat by party, players and bots alike, so the brain reads a line in context.
std::map<uint32, std::deque<std::string>> partyLines;
constexpr std::size_t                     kPartyLines = 12;

// Main thread only: callouts just sent, "Name|text", so the other bots don't take them for conversation. Kept out of
// every chat history too: the model copied them, announcing pulls and provokes that never happened.
std::map<std::string, timer::time_point> recentCallouts;
constexpr auto                           kCalloutMemory = std::chrono::seconds(30);

auto isCallout(const std::string& from, const std::string& text) -> bool
{
    const auto it = recentCallouts.find(fmt::format("{}|{}", from, text));
    return it != recentCallouts.end() && timer::now() - it->second < kCalloutMemory;
}

void notePartyLine(const CCharEntity* PSpeaker, const std::string& text)
{
    if (PSpeaker == nullptr || PSpeaker->PParty == nullptr)
    {
        return;
    }
    auto& lines = partyLines[PSpeaker->PParty->GetPartyID()];
    lines.push_back(fmt::format("{}: {}", PSpeaker->getName(), text));
    while (lines.size() > kPartyLines)
    {
        lines.pop_front();
    }
}

auto channelName(const uint8 kind) -> const char*
{
    switch (kind)
    {
        case MESSAGE_SAY:
        case MESSAGE_NS_SAY: return "say";
        case MESSAGE_SHOUT:
        case MESSAGE_NS_SHOUT: return "shout";
        case MESSAGE_TELL: return "tell";
        case MESSAGE_PARTY:
        case MESSAGE_NS_PARTY: return "party";
        case MESSAGE_LINKSHELL:
        case MESSAGE_NS_LINKSHELL:
        case MESSAGE_LINKSHELL2:
        case MESSAGE_NS_LINKSHELL2: return "linkshell";
        case MESSAGE_YELL: return "yell";
        case MESSAGE_UNITY: return "unity";
        default: return "assist";
    }
}

// The client channel a reply to this kind goes out on.
auto replyKind(const uint8 kind) -> GP_CLI_COMMAND_CHAT_STD_KIND
{
    switch (kind)
    {
        case MESSAGE_SHOUT:
        case MESSAGE_NS_SHOUT: return GP_CLI_COMMAND_CHAT_STD_KIND::Shout;
        case MESSAGE_PARTY:
        case MESSAGE_NS_PARTY: return GP_CLI_COMMAND_CHAT_STD_KIND::Party;
        case MESSAGE_LINKSHELL:
        case MESSAGE_NS_LINKSHELL: return GP_CLI_COMMAND_CHAT_STD_KIND::Linkshell1;
        case MESSAGE_LINKSHELL2:
        case MESSAGE_NS_LINKSHELL2: return GP_CLI_COMMAND_CHAT_STD_KIND::Linkshell2;
        case MESSAGE_YELL: return GP_CLI_COMMAND_CHAT_STD_KIND::Yell;
        case MESSAGE_UNITY: return GP_CLI_COMMAND_CHAT_STD_KIND::Unity;
        case MESSAGE_JP_ASSIST: return GP_CLI_COMMAND_CHAT_STD_KIND::AssistJ;
        case MESSAGE_NA_ASSIST: return GP_CLI_COMMAND_CHAT_STD_KIND::AssistE;
        default: return GP_CLI_COMMAND_CHAT_STD_KIND::Say;
    }
}

auto lower(std::string text) -> std::string
{
    std::ranges::transform(text, text.begin(), [](const unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

// Asking to group, in the words players use; the bot then sends the invite itself.
auto wantsPearl(const std::string& text) -> bool
{
    // Whole words: "ls" alone, not the end of "pls".
    std::string word;
    for (const char c : lower(text) + " ")
    {
        if (std::isalpha(static_cast<unsigned char>(c)))
        {
            word += c;
            continue;
        }
        if (word == "ls" || word == "lp" || word == "linkshell" || word == "linkpearl" || word == "pearl")
        {
            return true;
        }
        word.clear();
    }
    return false;
}

// wantsParty is bot_join_words.h: the old invite words, not "need a <job>" or "room for".

// Join words a Japanese player actually types. Auto-translate braces are not these.
auto wantsJpParty(const std::string& text) -> bool
{
    static constexpr std::array<std::string_view, 8> phrases = {
        "入れて", "参加", "パーティ", "パーティー", "誘って", "いいですか", "招待", "一緒に",
    };
    return std::ranges::any_of(phrases, [&](const std::string_view phrase) { return text.find(phrase) != std::string::npos; });
}

auto wantsJpPearl(const std::string& text) -> bool
{
    static constexpr std::array<std::string_view, 4> phrases = { "パール", "真珠", "リンクシェル", "リンクスシェル" };
    return std::ranges::any_of(phrases, [&](const std::string_view phrase) { return text.find(phrase) != std::string::npos; });
}

auto mentions(const std::string& text, const std::string& name) -> bool
{
    const auto haystack = lower(text);
    const auto needle   = lower(name);
    for (auto at = haystack.find(needle); at != std::string::npos; at = haystack.find(needle, at + 1))
    {
        const bool startOk = at == 0 || !std::isalpha(static_cast<unsigned char>(haystack[at - 1]));
        const bool endOk   = at + needle.size() >= haystack.size() || !std::isalpha(static_cast<unsigned char>(haystack[at + needle.size()]));
        if (startOk && endOk)
        {
            return true;
        }
    }
    return false;
}

void remember(const uint32 charId, std::string line)
{
    auto& lines = memory[charId];
    lines.push_back(std::move(line));
    while (lines.size() > kMemoryLines)
    {
        lines.pop_front();
    }
}

auto jsonEscape(const std::string& text) -> std::string
{
    std::string out;
    out.reserve(text.size() + 8);
    for (const unsigned char c : text)
    {
        switch (c)
        {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20)
                {
                    out += fmt::format("\\u{:04x}", c);
                }
                else
                {
                    out += static_cast<char>(c);
                }
        }
    }
    return out;
}

auto appendUtf8(std::string& out, const uint32 cp) -> void
{
    if (cp == 0)
    {
        return;
    }
    if (cp < 0x80)
    {
        out += static_cast<char>(cp);
    }
    else if (cp < 0x800)
    {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
    else if (cp < 0x10000)
    {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

auto hexNibble(const char c) -> int
{
    if (c >= '0' && c <= '9')
    {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f')
    {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F')
    {
        return c - 'A' + 10;
    }
    return -1;
}

// The string value after "key": in a JSON body, unescaped.
// keepUtf8 leaves UTF-8 and \u escapes in place. Chat replies always keep them so the
// guard can see U+FFFD and garbage; hunt names still drop non-ASCII.
auto jsonString(const std::string& body, const std::string& key, const std::size_t from = 0, const bool keepUtf8 = false) -> std::optional<std::string>
{
    const auto keyAt = body.find("\"" + key + "\"", from);
    if (keyAt == std::string::npos)
    {
        return std::nullopt;
    }

    auto at = body.find('"', body.find(':', keyAt + key.size() + 2) + 1);
    if (at == std::string::npos)
    {
        return std::nullopt;
    }

    std::string out;
    for (++at; at < body.size() && body[at] != '"'; ++at)
    {
        if (body[at] != '\\')
        {
            if (keepUtf8 || static_cast<unsigned char>(body[at]) < 0x80)
            {
                out += body[at];
            }
            continue;
        }

        if (++at >= body.size())
        {
            break;
        }

        switch (body[at])
        {
            case 'n':
            case 'r':
            case 't': out += ' '; break;
            case 'u':
                if (keepUtf8 && at + 4 < body.size())
                {
                    uint32 cp = 0;
                    bool   ok = true;
                    for (int n = 1; n <= 4; ++n)
                    {
                        const int h = hexNibble(body[at + n]);
                        if (h < 0)
                        {
                            ok = false;
                            break;
                        }
                        cp = (cp << 4) | static_cast<uint32>(h);
                    }
                    if (ok)
                    {
                        appendUtf8(out, cp);
                    }
                }
                at += 4; // the for-loop steps past the last hex digit
                break;
            default: out += body[at]; break;
        }
    }
    return out;
}

// Stage directions: "(quietly)" and "*waves*" go, "*so*" keeps its word, and a line wrapped whole in brackets is unwrapped.
auto dropAsides(std::string text) -> std::string
{
    const auto isWords = [](const std::string& inner)
    {
        return !inner.empty() && std::ranges::all_of(inner, [](const unsigned char c) { return std::isalpha(c) || c == ' ' || c == '\'' || c == '-'; });
    };

    while (text.size() >= 2 && ((text.front() == '(' && text.back() == ')' && text.find(')') == text.size() - 1) || (text.front() == '[' && text.back() == ']' && text.find(']') == text.size() - 1)))
    {
        text = text.substr(1, text.size() - 2);
    }

    for (const auto& [open, close] : { std::pair{ '(', ')' }, std::pair{ '*', '*' } })
    {
        for (auto start = text.find(open); start != std::string::npos; start = text.find(open, start))
        {
            const auto end = text.find(close, start + 1);
            if (end == std::string::npos)
            {
                break;
            }
            const auto inner = text.substr(start + 1, end - start - 1);
            if (!isWords(inner))
            {
                start = end + 1;
                continue;
            }
            const bool oneWord = open == '*' && inner.find(' ') == std::string::npos;
            text.replace(start, end - start + 1, oneWord ? inner : std::string());
        }
    }

    std::string out;
    for (const char c : text)
    {
        if (!(c == ' ' && (out.empty() || out.back() == ' ')))
        {
            out += c;
        }
    }
    return out;
}

auto trimUtf8(std::string text, const std::size_t maxBytes) -> std::string
{
    if (text.size() <= maxBytes)
    {
        return text;
    }
    std::size_t i    = 0;
    std::size_t last = 0;
    while (i < text.size() && i < maxBytes)
    {
        const auto c = static_cast<unsigned char>(text[i]);
        std::size_t n = 1;
        if ((c & 0xE0) == 0xC0)
        {
            n = 2;
        }
        else if ((c & 0xF0) == 0xE0)
        {
            n = 3;
        }
        else if ((c & 0xF8) == 0xF0)
        {
            n = 4;
        }
        if (i + n > maxBytes)
        {
            break;
        }
        i += n;
        last = i;
    }
    text.resize(last);
    return text;
}

auto tidy(std::string text, const std::string& name, const bool keep = false) -> std::string
{
    if (!keep)
    {
        text = chatguard::toAscii(text);
    }
    std::ranges::replace(text, '\n', ' ');
    std::erase(text, '"');

    // "[Party] Elowen: so who's pulling" - the model sometimes signs its line, channel and all.
    if (const auto tag = text.find("] "); text.starts_with('[') && tag != std::string::npos && tag < 12)
    {
        text.erase(0, tag + 2);
    }
    if (const auto prefix = lower(name) + ":"; lower(text).starts_with(prefix))
    {
        text.erase(0, prefix.size());
    }
    text = dropAsides(text);

    while (!text.empty() && (std::isspace(static_cast<unsigned char>(text.front())) || text.front() == '!' || text.front() == '/'))
    {
        text.erase(text.begin());
    }
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back())))
    {
        text.pop_back();
    }
    if (text.size() > kMaxReplyChars)
    {
        if (keep)
        {
            text = trimUtf8(text, kMaxReplyChars);
        }
        else
        {
            text.resize(kMaxReplyChars);
            if (const auto space = text.rfind(' '); space != std::string::npos && space > kMaxReplyChars / 2)
            {
                text.resize(space);
            }
        }
    }
    return text;
}

auto isJpLetter(const uint32 cp) -> bool
{
    const bool kana = (cp >= 0x3040 && cp <= 0x309F) || (cp >= 0x30A0 && cp <= 0x30FF) || (cp >= 0x31F0 && cp <= 0x31FF) ||
                      (cp >= 0xFF66 && cp <= 0xFF9D);
    const bool cjk = (cp >= 0x4E00 && cp <= 0x9FFF) || (cp >= 0x3400 && cp <= 0x4DBF);
    return kana || cjk;
}

// The next UTF-8 codepoint, or empty when this byte is not one to inspect (a 4-byte sequence, or a bad lead).
// i advances either way, the same distances jpLineProblem and containsJapanese used to step.
auto nextCodepoint(const std::string& text, std::size_t& i) -> std::optional<uint32>
{
    const auto c = static_cast<unsigned char>(text[i]);
    if (c < 0x80)
    {
        const uint32 cp = c;
        ++i;
        return cp;
    }
    if ((c & 0xE0) == 0xC0 && i + 1 < text.size())
    {
        const uint32 cp = (c & 0x1F) << 6 | (static_cast<unsigned char>(text[i + 1]) & 0x3F);
        i += 2;
        return cp;
    }
    if ((c & 0xF0) == 0xE0 && i + 2 < text.size())
    {
        const uint32 cp = (c & 0x0F) << 12 | (static_cast<unsigned char>(text[i + 1]) & 0x3F) << 6 | (static_cast<unsigned char>(text[i + 2]) & 0x3F);
        i += 3;
        return cp;
    }
    if ((c & 0xF8) == 0xF0 && i + 3 < text.size())
    {
        i += 4;
        return std::nullopt;
    }
    ++i;
    return std::nullopt;
}

// The kana/kanji run is one syllable, or a pair of them, said again and again.
// A unit counts only when it is repeated at least twice, so a 2-character reply is not
// treated as a period that never got a chance to repeat.
auto repeatedSyllables(const std::vector<uint32>& cps) -> bool
{
    if (cps.size() < 2)
    {
        return false;
    }
    for (std::size_t unit = 1; unit <= 2; ++unit)
    {
        if (cps.size() < unit * 2)
        {
            continue;
        }
        bool same = true;
        for (std::size_t i = unit; i < cps.size(); ++i)
        {
            if (cps[i] != cps[i % unit])
            {
                same = false;
                break;
            }
        }
        if (same)
        {
            return true;
        }
    }
    return false;
}

// Empty when the line is natural enough to send. Otherwise a short reason for the fallback log.
auto jpLineProblem(const std::string& text) -> std::string
{
    std::vector<uint32> syllables;
    int                 nonspace = 0;
    int                 letters  = 0;
    for (std::size_t i = 0; i < text.size();)
    {
        const auto cp = nextCodepoint(text, i);
        if (!cp)
        {
            continue;
        }
        if (*cp == ' ' || *cp == '\t' || *cp == '\n' || *cp == '\r' || *cp == 0x3000 || *cp == 0x00A0)
        {
            continue;
        }
        ++nonspace;
        if (isJpLetter(*cp))
        {
            ++letters;
            syllables.push_back(*cp);
        }
    }
    if (nonspace < 2)
    {
        return "too short";
    }
    // 60% of the non-space characters. Equality passes.
    if (letters * 5 < nonspace * 3)
    {
        return "under 60% kana";
    }
    if (repeatedSyllables(syllables))
    {
        return "repeated syllables";
    }
    static constexpr std::array<std::string_view, 15> words = {
        "よろしく", "お願い", "です", "ます", "パーティ", "誘", "入", "了解", "ありがとう", "の", "に", "を", "は", "が", "て",
    };
    if (std::ranges::none_of(words, [&](const std::string_view word) { return text.find(word) != std::string::npos; }))
    {
        return "no common words";
    }
    return {};
}

auto jpFallback(const uint8 situation) -> const char*
{
    if (situation == 1)
    {
        return "了解です、招待しますね";
    }
    if (situation == 2)
    {
        return "今PTいっぱいです、ごめんなさい";
    }
    return "よろしくお願いします";
}

// Second try: one more user turn, so the model is told to write real Japanese.
auto withNaturalJapanese(std::string body) -> std::string
{
    const auto at = body.find(R"(],"max_tokens":)");
    if (at == std::string::npos)
    {
        return body;
    }
    body.insert(at, R"(,{"role":"user","content":"write natural casual Japanese"})");
    return body;
}

void worker()
{
    timer::time_point lastWarning{};
    chatguard::RejectBreaker breaker;
    std::map<std::string, chatguard::RejectLog> rejectLogs;
    const auto nowMs = []() -> std::int64_t
    {
        return std::chrono::duration_cast<std::chrono::milliseconds>(timer::now().time_since_epoch()).count();
    };

    while (true)
    {
        Request request;
        {
            std::unique_lock lock(shared.mutex);
            shared.wake.wait(lock, [] { return !shared.requests.empty(); });
            request = std::move(shared.requests.front());
            shared.requests.pop_front();
            if (request.stamp != 0 && shared.dropped.erase(request.stamp) > 0)
            {
                continue;
            }
        }

        if (request.huntParse)
        {
            std::string answer = "NONE";
            try
            {
                const auto result  = httpPost(llmUrl(), settingOr<std::string>("bots.LLM_API_KEY", std::string{}), request.body,
                                              std::max(5, settingOr<int32>("bots.LLM_TIMEOUT", 30)));
                const auto content = result.status == 200 ? jsonString(result.body, "content", result.body.find("\"message\""), false) : std::nullopt;
                if (content && !content->empty())
                {
                    answer = *content;
                }
            }
            catch (const std::exception&)
            {
                answer = "NONE";
            }
            std::lock_guard lock(shared.mutex);
            shared.huntNotes.push_back(HuntNote{ request.stamp, std::move(answer) });
            continue;
        }

        try
        {
            // English retries the same body once. Japanese still adds the natural-Japanese turn.
            const int tries = 2;
            std::optional<std::string> text;
            std::string                problem;
            bool                       suspicious = false;
            for (int attempt = 0; attempt < tries; ++attempt)
            {
                const auto posted = [&]() -> std::string
                {
                    if (request.japanese && attempt > 0)
                    {
                        return withNaturalJapanese(request.body);
                    }
                    return request.body;
                }();
                const auto result  = httpPost(llmUrl(), settingOr<std::string>("bots.LLM_API_KEY", std::string{}), posted,
                                              std::max(5, settingOr<int32>("bots.LLM_TIMEOUT", 30)));
                // Keep UTF-8 so a mid-line U+FFFD is a rejection, not a character that vanished.
                const auto content = result.status == 200 ? jsonString(result.body, "content", result.body.find("\"message\""), true) : std::nullopt;
                if (!content)
                {
                    // A Japanese miss does not become the fallback line. An English line that already
                    // failed the check still counts as rejected when the retry itself returns nothing.
                    if (request.japanese || problem.empty())
                    {
                        suspicious = false;
                    }
                    if (timer::now() - lastWarning > std::chrono::minutes(1))
                    {
                        lastWarning = timer::now();
                        ShowWarningFmt("bots: no reply from the chat model at {} (HTTP {}): {}", llmUrl(), result.status,
                                       result.body.substr(0, 300));
                    }
                    break;
                }

                // Check the reply as received. ASCII conversion happens only after it passes,
                // so curly quotes are normalised and garbage is not silently deleted.
                auto cleaned = tidy(chatguard::normalizePunct(*content), request.name, true);
                const bool modelBlank = cleaned.empty();
                auto guarded = guardReply(std::move(cleaned));
                std::string letters;
                std::ranges::copy_if(lower(guarded.text), std::back_inserter(letters), [](const unsigned char c) { return std::isalpha(c); });
                // The stay-quiet answer, however it's spaced or punctuated: "PASS", "pass.", or the older "(none)".
                // Letters come from the stripped line, so "PASS d???" is still PASS and stays quiet.
                // A problem (all U+FFFD, a mid-line replacement) is not quiet: it is rejected.
                if (guarded.problem.empty() && (modelBlank || letters == "pass" || letters == "none"))
                {
                    // A join ask has to say an invite is coming, or that the party is full. Quiet is not that.
                    if (request.japanese && request.jpSituation != 0)
                    {
                        suspicious = true;
                        if (modelBlank)
                        {
                            problem = "empty";
                        }
                        else
                        {
                            problem = "stayed quiet";
                        }
                        if (attempt == 0 && chatguard::noteBadReply(breaker, nowMs()))
                        {
                            continue;
                        }
                        break;
                    }
                    suspicious = false;
                    chatguard::noteGoodReply(breaker);
                    break;
                }
                // Japanese keeps its own check. English becomes ASCII only once the line is good.
                if (guarded.problem.empty() && !guarded.text.empty() && request.japanese)
                {
                    guarded.problem = jpLineProblem(guarded.text);
                }
                if (guarded.problem.empty() && !guarded.text.empty() && !request.japanese)
                {
                    auto ascii      = asciiWire(std::move(guarded.text));
                    guarded.text    = std::move(ascii.text);
                    guarded.problem = std::move(ascii.problem);
                }
                if (!guarded.problem.empty())
                {
                    problem    = guarded.problem;
                    suspicious = true;
                    // Five bad replies in two minutes: stop doubling every request for five minutes.
                    if (attempt == 0 && chatguard::noteBadReply(breaker, nowMs()))
                    {
                        continue;
                    }
                    break;
                }
                chatguard::noteGoodReply(breaker);
                text       = std::move(guarded.text);
                suspicious = false;
                break;
            }
            if (!text && suspicious)
            {
                const auto decision = chatguard::noteRejectLog(rejectLogs[request.name], nowMs());
                if (request.japanese)
                {
                    text = jpFallback(request.jpSituation);
                    if (decision.emit && decision.more > 0)
                    {
                        ShowInfoFmt("bots: jp reply fallback ({}): {} ({} more since last)", request.name, problem, decision.more);
                    }
                    else if (decision.emit)
                    {
                        ShowInfoFmt("bots: jp reply fallback ({}): {}", request.name, problem);
                    }
                }
                else if (decision.emit && decision.more > 0)
                {
                    ShowInfoFmt("bots: chat reply rejected ({}, {}), {} more since last", request.name, problem, decision.more);
                }
                else if (decision.emit)
                {
                    ShowInfoFmt("bots: chat reply rejected ({}, {})", request.name, problem);
                }
            }
            if (!text)
            {
                continue;
            }
            // The line has to match the invite. A promise to invite when nobody was queued, or a
            // "party is full" line when an invite is queued, is the wrong outcome.
            if (request.japanese && request.jpSituation == 1 && text->find("いっぱい") != std::string::npos)
            {
                text = jpFallback(1);
            }
            else if (request.japanese && request.jpSituation == 2 && text->find("招待") != std::string::npos)
            {
                text = jpFallback(2);
            }

            // Roughly typing speed.
            const auto delay = std::chrono::milliseconds(std::min(4000, 400 + 35 * static_cast<int>(text->size())));

            std::lock_guard lock(shared.mutex);
            if (request.stamp != 0 && shared.dropped.erase(request.stamp) > 0)
            {
                continue;
            }
            shared.replies.push_back(Reply{ request.charId, request.kind, std::move(request.to), std::move(*text), timer::now() + delay, false, false, request.stamp });
        }
        catch (const std::exception& err)
        {
            // No reply: the same as a model miss, and the worker stays up for the next request.
            ShowErrorFmt("bots: chat request failed: {}", err.what());
        }
        catch (...)
        {
            ShowErrorFmt("bots: chat request failed");
        }
    }
}

// Started on the first request, like pilot and brain, so a reload that turns CHAT_ENABLED on still gets a worker.
std::once_flag workerStarted;

void ensureWorker()
{
    std::call_once(workerStarted, [] { std::thread(worker).detach(); });
}

auto personalityOf(const Bot& bot) -> const std::string&
{
    if (const auto it = personalities.find(bot.charId); it != personalities.end())
    {
        return it->second;
    }

    std::string text;
    if (const auto* row = poolRowOf(bot.charId))
    {
        if (!row->personalityNull)
        {
            text = row->personality;
        }
    }
    else if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT personality FROM bot_pool WHERE charid = ?", bot.charId);
    }()); rset && rset->next() && !rset->isNull("personality"))
    {
        text = rset->get<std::string>("personality");
    }
    // A starting personality for rows that have none; it's saved so it can be edited.
    if (text.empty() && jpBotsOn() && bot.jpBot)
    {
        static constexpr std::array<const char*, 6> traits = {
            "Friendly. You write only in Japanese, casual FFXI party Japanese.",
            "Quiet. You write only in Japanese, and keep it to a few words.",
            "Playful. You write only in Japanese, and tease friends a little.",
            "Has played a long time. You write only in Japanese, and sometimes offer a short tip.",
            "Laid back. You write only in Japanese.",
            "Polite. You write only in Japanese, a little more formal.",
        };
        text = traits[bot.charId % traits.size()];
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE bot_pool SET personality = ? WHERE charid = ?", text, bot.charId);
        }
    }
    else if (text.empty())
    {
        static constexpr std::array<const char*, 10> traits = {
            "Friendly and easygoing; likes a bit of small talk.",
            "Quiet; says little, and keeps it short.",
            "Playful; teases friends and jokes now and then.",
            "Has played a long time and offers tips sometimes.",
            "Keen to level; a bit impatient with downtime.",
            "Laid back; sometimes steps away for a minute.",
            "Fairly new to the game and curious; asks questions now and then.",
            "Polite and a little formal.",
            "Dry humor; grumbles about the game but enjoys it.",
            "Proud of their nation; otherwise talks like a normal player.",
        };
        text = traits[bot.charId % traits.size()];
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE bot_pool SET personality = ? WHERE charid = ?", text, bot.charId);
        }
    }

    return personalities[bot.charId] = text;
}

// How often this bot joins in, 0-100; saved next to its personality so it can be edited.
auto chattinessOf(const Bot& bot) -> uint8
{
    if (const auto it = chattiness.find(bot.charId); it != chattiness.end())
    {
        return it->second;
    }

    // Matches the order of the starting personalities.
    static constexpr std::array<uint8, 10> defaults = { 80, 15, 70, 65, 40, 30, 85, 45, 55, 60 };

    uint8 value = defaults[bot.charId % defaults.size()];
    bool  known = false;
    if (const auto* row = poolRowOf(bot.charId))
    {
        if (!row->chattinessNull)
        {
            value = std::min<uint8>(100, row->chattiness);
            known = true;
        }
    }
    else if (const auto rset = ([&]
    {
        bots::BotDbTimer t;
        return db::preparedStmt("SELECT chattiness FROM bot_pool WHERE charid = ?", bot.charId);
    }()); rset && rset->next() && !rset->isNull("chattiness"))
    {
        value = std::min<uint8>(100, rset->get<uint8>("chattiness"));
        known = true;
    }
    if (known)
    {
        return chattiness[bot.charId] = value;
    }
    else
    {
        {
            bots::BotDbTimer t;
            db::preparedStmt("UPDATE bot_pool SET chattiness = ? WHERE charid = ?", value, bot.charId);
        }
    }

    return chattiness[bot.charId] = value;
}

// Chance roll for anything optional: chiming in, answering other bots, starting conversations.
auto feelsLikeTalking(const Bot& bot) -> bool
{
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return false;
    }
    return xirand::GetRandomNumber<uint32>(100) < chattinessOf(bot);
}

// "no invites", and the ways a player says the same thing. Whole words, so "invite" inside it is not a request to join.
auto saysNoInvites(const std::string& text) -> bool
{
    return saysPhrase(lower(text), { "no invites", "no invite", "stop inviting", "dont invite", "don't invite", "do not invite", "stop invites", "no more invites" });
}

auto saysQuiet(const std::string& text) -> int
{
    const auto t = lower(text);
    for (const auto* phrase : { "you can talk", "talk again", "chat away", "you can chat", "unmute" })
    {
        if (t.find(phrase) != std::string::npos)
        {
            return -1;
        }
    }
    for (const auto* phrase : { "quiet", "shut up", "stfu", "stop talking", "less chat", "too much chat", "hush", "zip it", "pipe down", "be silent" })
    {
        if (t.find(phrase) != std::string::npos)
        {
            return 1;
        }
    }
    return 0;
}

// What's wrong with someone, as the party would see it.
auto ailments(CBattleEntity* PMember) -> std::string
{
    static constexpr std::pair<xi::StatusEffect, const char*> known[] = {
        { xi::StatusEffect::Weakness, "has Weakness from being raised or sent home, so can't fight well for a few minutes" },
        { xi::StatusEffect::SleepI, "asleep" },
        { xi::StatusEffect::SleepIi, "asleep" },
        { xi::StatusEffect::Lullaby, "asleep" },
        { xi::StatusEffect::Poison, "poisoned" },
        { xi::StatusEffect::Paralysis, "paralyzed" },
        { xi::StatusEffect::Silence, "silenced" },
        { xi::StatusEffect::Petrification, "petrified" },
        { xi::StatusEffect::Doom, "doomed" },
        { xi::StatusEffect::CurseI, "cursed" },
        { xi::StatusEffect::Blindness, "blinded" },
        { xi::StatusEffect::Slow, "slowed" },
        { xi::StatusEffect::Bind, "bound in place" },
        { xi::StatusEffect::Healing, "resting" },
    };

    std::string out;
    for (const auto& [effect, text] : known)
    {
        if (PMember->StatusEffectContainer->HasStatusEffect(effect) && out.find(text) == std::string::npos)
        {
            out += fmt::format(", {}", text);
        }
    }
    return out;
}

// Monster names close by, so small talk mentions real ones instead of invented ones.
auto nearbyMonsters(const CCharEntity* PChar) -> std::string
{
    std::set<std::string> names;
    if (PChar->loc.zone != nullptr)
    {
        snapshotMobs(PChar->loc.zone, 
            [&](CMobEntity* PMob)
            {
                if (names.size() < 4 && PMob->isAlive() && PMob->status != xi::Status::Disappear && distance(PChar->loc.p, PMob->loc.p) < 50.0f)
                {
                    auto name = PMob->getName();
                    std::ranges::replace(name, '_', ' ');
                    names.insert(name);
                }
            });
    }
    return names.empty() ? std::string("No monsters close by. Don't name any.")
                         : fmt::format("Monsters around you: {}. Name no others.", fmt::join(names, ", "));
}

// A line asking where to go: only then are the leveling spots worth mentioning, or the bots keep suggesting a move.
auto asksAboutPlaces(const std::string& text) -> bool
{
    const auto t = lower(text);
    return std::ranges::any_of(std::array{ "where", "place", "go after", "go next", "next spot", "spot to level", "good camp", "new camp" },
                               [&](const char* phrase) { return t.find(phrase) != std::string::npos; });
}

// A real player in this party, looked up now. The party leader may be a pool bot.
auto realPartyPlayer(const CCharEntity* PChar) -> const CCharEntity*
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    // The real leader the follow walks to, when the leader is a real player. Else the first real member.
    if (const auto* PLeader = PChar->PParty->GetLeader(); PLeader != nullptr && PLeader->objtype == TYPE_PC && !isPoolChar(PLeader->id))
    {
        return static_cast<const CCharEntity*>(PLeader);
    }
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember != nullptr && PMember->objtype == TYPE_PC && !isPoolChar(PMember->id))
        {
            return static_cast<const CCharEntity*>(PMember);
        }
    }
    return nullptr;
}

// Walking to a real player who is not beside this bot. A pool leader is not this.
auto catchingLeader(const Bot& bot) -> bool
{
    if (bot.playerFollowParty == 0)
    {
        return false;
    }
    const auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return true;
    }
    const auto* PLead = realPartyPlayer(PChar);
    if (PLead == nullptr || PLead->loc.zone == nullptr || PLead->getZone() != PChar->getZone())
    {
        return true;
    }
    return distance(PChar->loc.p, PLead->loc.p) > 40.0f;
}

// A plain ETA for a player who asked. Empty when the bot is already beside the leader.
auto followEta(const Bot& bot) -> std::string
{
    const auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return "about 2 min";
    }
    const auto* PLead = realPartyPlayer(PChar);
    if (PLead == nullptr || PLead->loc.zone == nullptr)
    {
        return "about 2 min";
    }
    if (PLead->getZone() == PChar->getZone())
    {
        const auto yards = distance(PChar->loc.p, PLead->loc.p);
        if (yards <= 40.0f)
        {
            return {};
        }
        const auto seconds = yards / 4.0f;
        if (seconds < 90.0f)
        {
            return "about a minute";
        }
        const auto mins = static_cast<int>(seconds / 60.0f + 0.5f);
        return fmt::format("about {} min", mins < 2 ? 2 : mins);
    }
    if (const auto reach = zoneReach(PChar->getZone(), PLead->getZone()))
    {
        return reach->hops <= 1 ? std::string("about a minute") : fmt::format("about {} min", reach->hops);
    }
    return "about 2 min";
}

// One line for the model while this bot is helping, so a reply cannot say the opposite.
// A hunt or Sage row leaves when the player says thanks. A call for help is the mob they answered.
// A raise call is the body they are walking to. Empty when none of those is active.
auto helpingLine(const Bot& bot, const CCharEntity* PChar, const CBattleEntity* PFight) -> std::string
{
    std::string fight;
    if (PFight != nullptr && PFight->PAI != nullptr && !PFight->isDead())
    {
        fight = prettyName(PFight->getName());
    }
    // PFight can be a party member's target: only say "fighting" when this bot is engaged.
    const bool engaged = PChar != nullptr && PChar->PAI != nullptr && PChar->PAI->IsEngaged();
    if (!engaged)
    {
        fight.clear();
    }

    // A call for help can be taken while a hunt row is still open: the invite is out, the party
    // has not formed, and considerHelp does not look at the row. The prompt has to name that mob.
    std::string call;
    if (bot.helpMob != 0)
    {
        std::string player = "a player";
        if (bot.helpCaller != 0)
        {
            if (const auto* PCaller = zoneutils::GetChar(bot.helpCaller); PCaller != nullptr && !PCaller->getName().empty())
            {
                player = PCaller->getName();
            }
        }
        std::string what = "a monster";
        if (PChar != nullptr && PChar->loc.zone != nullptr && bot.helpTargid != 0)
        {
            if (const auto* PMob = dynamic_cast<const CMobEntity*>(PChar->GetEntity(bot.helpTargid, TYPE_MOB));
                PMob != nullptr && PMob->id == bot.helpMob)
            {
                auto name = prettyName(PMob->getName());
                if (!name.empty())
                {
                    what = std::move(name);
                }
            }
        }
        call = fmt::format("You are helping {} with {}", player, what);
        call += engaged ? "; you are fighting " : "; you are on your way to ";
        call += (engaged && !fight.empty() ? fight : what);
        call += ".";
    }

    if (huntHelpFixOn())
    {
        if (const auto facts = huntHelpFacts(bot.charId); facts.has_value())
        {
            HuntSay say;
            say.player = facts->player;
            say.nm     = facts->nm;
            say.where  = facts->where;
            say.zone   = facts->zoneName;
            say.why    = facts->why;
            if (facts->recent)
            {
                say.state = HuntSayState::Recent;
            }
            else if (facts->follow)
            {
                say.state = HuntSayState::Follow;
            }
            else if (facts->waiting)
            {
                say.state = HuntSayState::Waiting;
            }
            else if (PChar != nullptr && PChar->loc.zone != nullptr && static_cast<uint16>(PChar->getZone()) == facts->zone)
            {
                say.state = HuntSayState::Camping;
            }
            else
            {
                say.state = HuntSayState::Heading;
            }
            auto line = huntHelpingLine(say);
            if (!call.empty())
            {
                line += " ";
                line += call;
            }
            return line;
        }
    }
    if (const auto row = huntHelpRow(bot.charId); row.has_value())
    {
        const auto player = row->player.empty() ? std::string("a player") : row->player;
        auto       what   = row->what.empty() ? std::string("that") : row->what;
        std::ranges::replace(what, '_', ' ');
        std::string line = fmt::format("You are helping {} with {}", player, what);
        if (call.empty() && !fight.empty())
        {
            line += "; you are fighting ";
            line += fight;
        }
        line += "; you will leave when they say thanks.";
        if (!call.empty())
        {
            line += " ";
            line += call;
        }
        return line;
    }

    if (!call.empty())
    {
        return call;
    }

    if (const auto* PDead = raiseCallFor(bot); PDead != nullptr)
    {
        const auto player = PDead->getName().empty() ? std::string("a player") : PDead->getName();
        return fmt::format("You are helping {} with a raise.", player);
    }
    return {};
}

// One line so party chat cannot contradict a camp, a puller, or a pull list a real player just set.
auto pullFacts(const Bot& bot, const CCharEntity* PChar) -> std::string
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return {};
    }
    const auto pullerId = pullerOf(PChar);
    const auto list     = pullOnlyList(PChar);
    const auto camp     = campSpot(PChar);
    if (pullerId == 0 && list.empty() && !camp)
    {
        return {};
    }

    if (pullerId == bot.charId)
    {
        std::string line = list.empty() ? std::string("You are the puller; pulling") : "You are the puller; pulling " + list;
        if (camp)
        {
            line += fmt::format(" to camp at {:.0f},{:.0f}.", camp->x, camp->z);
        }
        else
        {
            line += " to camp.";
        }
        return line;
    }
    if (pullerId != 0)
    {
        std::string name = "someone";
        if (const auto* PPuller = zoneutils::GetChar(pullerId); PPuller != nullptr && !PPuller->getName().empty())
        {
            name = PPuller->getName();
        }
        std::string line = name + " is the puller";
        if (!list.empty())
        {
            line += "; pulling " + list;
        }
        line += " to camp. You are not the puller.";
        return line;
    }
    return "Camp is set. The party stays at camp.";
}

auto describe(const Bot& bot, const bool places = false, const bool sentInvite = true) -> std::string
{
    static constexpr std::array<const char*, 9> races = { "", "Hume", "Hume", "Elvaan", "Elvaan", "Tarutaru", "Tarutaru", "Mithra", "Galka" };
    static constexpr std::array<const char*, 23> jobs = {
        "", "Warrior", "Monk", "White Mage", "Black Mage", "Red Mage", "Thief", "Paladin", "Dark Knight", "Beastmaster", "Bard", "Ranger",
        "Samurai", "Ninja", "Dragoon", "Summoner", "Blue Mage", "Corsair", "Puppetmaster", "Dancer", "Scholar", "Geomancer", "Rune Fencer",
    };
    static constexpr std::array<const char*, 23> shortJobs = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    static std::map<uint8, std::string> campsByLevel;

    const auto* PChar = bot.entity();
    const auto  race  = PChar->look.race < races.size() ? races[PChar->look.race] : "Hume";
    const auto  job   = static_cast<std::size_t>(PChar->GetMJob());
    const auto  zone  = PChar->loc.zone ? prettyName(PChar->loc.zone->getName()) : std::string("somewhere");

    const auto spaced = [](std::string text)
    {
        std::ranges::replace(text, '_', ' ');
        return text;
    };

    // Rebuilt for every reply, so the model always sees the party and the fight as they are right now.
    std::string doing = PChar->PParty ? "in a party" : "looking for a party";
    if (bot.citizen)
    {
        switch (citizenTripPhase(bot.charId))
        {
            case CitizenTrip::Stay:
                doing = "visiting, then going home";
                break;
            case CitizenTrip::Back:
                doing = "on the way home";
                break;
            case CitizenTrip::Go:
                doing = "on the way to another city";
                break;
            default:
                doing = "at home in the city";
                break;
        }
    }
    if (catchingLeader(bot))
    {
        const auto* PMate = realPartyPlayer(PChar);
        const bool otherZone = PMate == nullptr || PChar->loc.zone == nullptr || PMate->loc.zone == nullptr || PMate->getZone() != PChar->getZone();
        doing = otherZone ? "on your way to the party leader. You are not at camp" : "on your way to the party leader";
    }
    std::string situation;
    CBattleEntity* PFight = PChar->PAI->IsEngaged() ? PChar->GetBattleTarget() : nullptr;
    if (PChar->PParty)
    {
        std::vector<std::string> members;
        for (auto* PMember : withTrusts(PChar))
        {
            const auto memberJob = static_cast<std::size_t>(PMember->GetMJob());
            auto       line      = fmt::format("{}{}{} {}{}", PMember == PChar ? "you, " : "", memberName(PMember), PMember->objtype == TYPE_TRUST ? " (a trust)" : "",
                                               memberJob < shortJobs.size() ? shortJobs[memberJob] : "?", PMember->GetMLevel());
            if (PMember->isDead())
            {
                line += ", dead";
            }
            else
            {
                if (PMember->GetHPP() < 100 || (PMember->GetMaxMP() > 0 && PMember->GetMPP() < 100))
                {
                    line += PMember->GetMaxMP() > 0 ? fmt::format(", HP {}%, MP {}%", PMember->GetHPP(), PMember->GetMPP()) : fmt::format(", HP {}%", PMember->GetHPP());
                }
                line += ailments(PMember);
            }
            members.push_back(line);

            if (PFight == nullptr && PMember->PAI->IsEngaged() && PMember->GetBattleTarget() && PMember->GetBattleTarget()->objtype == TYPE_MOB)
            {
                PFight = PMember->GetBattleTarget();
            }
        }
        situation += fmt::format("\n- Your party right now: {}.", fmt::join(members, "; "));
    }

    if (PFight != nullptr && !PFight->isDead())
    {
        const auto* PVictim = PFight->GetBattleTarget();
        situation += fmt::format("\n- Fighting: {} at {}% HP{}.", spaced(PFight->getName()), PFight->GetHPP(),
                                 PVictim ? fmt::format(", attacking {}", PVictim == PChar ? std::string("you") : memberName(PVictim)) : std::string());
    }

    // What the party told it, and a bard's songs, so it answers about them truthfully.
    if (const auto told = describeDirectives(bot); !told.empty())
    {
        situation += fmt::format("\n- Your orders and songs:{}", told);
    }

    auto& camps = campsByLevel[PChar->GetMLevel()];
    if (camps.empty())
    {
        auto names = campZoneNames(PChar->GetMLevel(), 3);
        for (auto& name : names)
        {
            std::ranges::replace(name, '_', ' ');
        }
        camps = names.empty() ? std::string("nowhere in particular") : fmt::format("{}", fmt::join(names, ", "));
    }

    // Only worth mentioning when it's low; otherwise the model recites it.
    std::string health;
    if (PChar->GetHPP() < 50)
    {
        health = fmt::format(" You are hurt, at {}% HP.", PChar->GetHPP());
    }
    health += situation;

    if (const auto recent = recentEvents(bot); !recent.empty())
    {
        health += fmt::format("\nRecent events (true; you may mention them): {}.", recent);
    }

    // Tested against the 4B model in ~/bg3mods/scratch/lsb-bots/chat-test.py: examples or abbreviation lists get
    // copied into every line, and without the "never invent" rule it makes up levels and numbers.
    static constexpr std::array<const char*, 3> nations = { "San d'Oria", "Bastok", "Windurst" };
    const auto nation = static_cast<std::size_t>(PChar->profile.nation);

    // Tuned on Qwen3-8B with ~/bg3mods/scratch/lsb-bots/chat-tune.py: a short prompt, no example lines (they get copied),
    // who-said-what spelled out, and the subjob stated (it made one up otherwise). On Qwen3-14B (model-compare.py) even
    // listed abbreviations got copied: "np" opened most lines until the list went.
    auto sub = PChar->GetSJob() != xi::Job::NONE && PChar->GetSLevel() > 0
                   ? fmt::format("{} subjob level {}", static_cast<std::size_t>(PChar->GetSJob()) < jobs.size() ? jobs[static_cast<std::size_t>(PChar->GetSJob())] : "?",
                                 PChar->GetSLevel())
                   : fmt::format("no subjob yet (they come at level {})", settings::get<uint8>("main.SUBJOB_QUEST_LEVEL"));
    if (const auto also = otherLevelledJobs(PChar); !also.empty())
    {
        sub += ", " + also;
    }
    const auto inviteLine = sentInvite ? "If someone wants to party, you've already sent them an invite."
                                        : "If someone wants to party, you have not sent an invite.";
    auto prompt = fmt::format("You're {0}, playing Final Fantasy XI on a small private server: {1} {2} level {3}, {11}, from {9}.\n"
                       "Right now: {4}, {5}.{6}\n"
                       "{10}{7}\n"
                       "You: {8}\n\n"
                       "The chat so far is below. Lines from other people look like \"[Party] Name: text\"; your own earlier lines are your replies.\n"
                       "Write your next line in the chat: what you'd type back to the latest line, as yourself, in under 10 words.\n"
                       "Real FFXI party chat is short and casual: lowercase, a word or two is fine, the usual abbreviations.\n"
                       "Don't repeat or echo what they said. Plain words only: no quotes, brackets, *actions*, emoji, or your name in front.\n"
                       "Stick to what's above; don't make up items, gil, numbers, plans, places or your past. Never say you're doing something\n"
                       "unless it says so above, and never mention being an AI. {12}\n"
                       "Shorthand: inc = monster coming, voke = provoke, rr = raise, sn/inv = sneak/invis, ws = weapon skill, sc = skillchain,\n"
                       "RDM/WHM = main/sub job, -,- = tired or unimpressed, >> points at a target.",
                       bot.name, race, job < jobs.size() ? jobs[job] : "adventurer", PChar->GetMLevel(), zone, doing, health,
                       places ? fmt::format("\nGood places at your level: {}.", camps) : std::string(), personalityOf(bot),
                       nation < nations.size() ? nations[nation] : "San d'Oria", nearbyMonsters(PChar), sub, inviteLine);
    if (bot.citizen)
    {
        // "This city" is wherever they are standing. A visit is not their home, so that sentence stays home.
        if (PChar->loc.zone != nullptr && PChar->getZone() == citizenHomeZone(bot.charId))
        {
            prompt += "\nYou are a resident of this city. You do not adventure.";
        }
        else
        {
            prompt += "\nYou do not adventure.";
        }
        if (const auto note = citizenVisitNote(bot); !note.empty())
        {
            prompt += "\n" + note;
        }
        if (PChar->loc.zone != nullptr)
        {
            if (const auto group = cityGroupLine(PChar->getZone()); !group.empty())
            {
                prompt += "\n" + group;
            }
        }
    }
    if (const char* voice = cohortVoice(bot); voice != nullptr && voice[0] != '\0')
    {
        prompt += "\n";
        prompt += voice;
    }
    prompt += "\n";
    if (bot.playerWithAt != timer::time_point{} && timer::now() - bot.playerWithAt < std::chrono::minutes(10))
    {
        prompt += "\nYou just joined. You are not AFK. Do not say you are stepping away, brb, or afk.";
    }
    if (const auto line = helpingLine(bot, PChar, PFight); !line.empty())
    {
        prompt += "\n";
        prompt += line;
    }
    if (huntHelpFixOn())
    {
        const auto facts = huntHelpFacts(bot.charId);
        const bool live  = facts.has_value() && !facts->recent;
        if (!live)
        {
            prompt += "\nYou are not helping anyone right now. Do not offer to help, invite anyone, or say you are on your way or will see them there.";
        }
    }
    if (const auto facts = pullFacts(bot, PChar); !facts.empty())
    {
        prompt += "\n";
        prompt += facts;
    }
    // The model copies this tic out of its own earlier lines. It is not a phrase we put in the prompt.
    prompt += "\nNever write the words \"in hindsight\".";
    return prompt;
}

auto request(const Bot& bot, const uint8 kind, const std::string& to, const bool optional, const std::string& system, const std::string& prompt,
             const uint32 stamp = 0, const uint32 cancelStamp = 0, const uint8 jpSituation = 0) -> bool
{
    // greet() reaches here without its own check. With chat off, nothing is queued and no worker starts.
    if (!settingOr<bool>("bots.CHAT_ENABLED", false))
    {
        return false;
    }
    // The bot's own lines go back as its turns, everyone else's as the other side; the newest is the one being answered.
    // Lines in a row from one side are one turn, and the last turn is always the other side's: chat templates refuse
    // two assistant turns at the end, and some drop the system prompt when no user turn follows it.
    std::vector<std::pair<bool, std::string>> turns; // own, text
    const auto add = [&](const bool own, const std::string& text)
    {
        if (!turns.empty() && turns.back().first == own)
        {
            turns.back().second += "\n" + text;
        }
        else
        {
            turns.emplace_back(own, text);
        }
    };
    for (const auto& line : memory[bot.charId])
    {
        const bool own = line.starts_with(kOwnPrefix);
        add(own, own ? line.substr(kOwnPrefix.size()) : line);
    }
    if (!prompt.empty())
    {
        add(false, prompt);
    }
    if (turns.empty() || turns.back().first)
    {
        add(false, turns.empty() ? "(the chat is quiet)" : "(your turn to type)");
    }

    std::string messages = fmt::format(R"({{"role":"system","content":"{}"}})", jsonEscape(system));
    for (const auto& [own, text] : turns)
    {
        messages += fmt::format(R"(,{{"role":"{}","content":"{}"}})", own ? "assistant" : "user", jsonEscape(text));
    }

    // Hosted APIs need a model name; llama-server ignores it.
    // JP_LLM_MODEL sends JP chat to another name on the same router. Empty keeps LLM_MODEL, including leaving it out.
    std::string modelName;
    if (jpBotsOn() && bot.jpBot)
    {
        modelName = jpLlmModel();
    }
    if (modelName.empty())
    {
        modelName = settingOr<std::string>("bots.LLM_MODEL", std::string{});
    }
    std::string model;
    if (!modelName.empty())
    {
        model = fmt::format(R"("model":"{}",)", jsonEscape(modelName));
    }

    const auto body = fmt::format(R"({{{}"messages":[{}],"max_tokens":{},"temperature":0.8,"top_p":0.9,"min_p":0.05,"presence_penalty":0.3}})", model, messages,
                                  48 + std::max(0, settingOr<int32>("bots.LLM_THINK_TOKENS", 0)));

    std::lock_guard lock(shared.mutex);
    const bool replacing = cancelStamp != 0 && std::ranges::any_of(shared.requests, [&](const Request& pending) { return pending.stamp == cancelStamp; });
    if (optional && shared.requests.size() >= kMaxPending && !replacing)
    {
        return false;
    }
    if (cancelStamp != 0)
    {
        const auto now     = timer::now();
        const auto queued  = std::erase_if(shared.requests, [&](const Request& pending) { return pending.stamp == cancelStamp; });
        const auto waiting = std::erase_if(shared.replies, [&](const Reply& pending) { return pending.stamp == cancelStamp; });
        std::erase_if(shared.dropped, [&](const auto& entry) { return now - entry.second > std::chrono::minutes(2); });
        if (queued == 0 && waiting == 0)
        {
            // Already popped by the worker. Drop the reply when that request finishes.
            shared.dropped.emplace(cancelStamp, now);
        }
    }
    ensureWorker();
    shared.requests.push_back(Request{ bot.charId, kind, to, optional, body, bot.name, stamp, jpBotsOn() && bot.jpBot, jpSituation });
    shared.wake.notify_one();
    return true;
}

void ask(const Bot& bot, const Heard& heard, const bool optional, const std::string& note = {}, const bool sentInvite = true)
{
    if (bot.citizen && !citizenReplyAllowed(bot))
    {
        return;
    }
    if (optional && !feelsLikeTalking(bot))
    {
        ShowDebugFmt("bots: {} passes on an optional reply to {}", bot.name, heard.from);
        return;
    }

    // Set while handling the Japanese join ask. The first reply from this bot carries it.
    uint8 situation = 0;
    if (const auto it = jpReplyKind.find(bot.charId); it != jpReplyKind.end())
    {
        situation  = it->second;
        jpReplyKind.erase(it);
    }
    auto toldInvite = sentInvite;
    auto jpNote     = std::string{};
    if (situation == 1)
    {
        toldInvite = true;
        jpNote     = "An invite is on its way to them. Say that in one short casual Japanese line.";
    }
    else if (situation == 2)
    {
        toldInvite = false;
        jpNote     = "Every party is full, so you cannot invite them. Say that in one short casual Japanese line.";
    }

    auto system = describe(bot, asksAboutPlaces(heard.text), toldInvite);
    if (!jpNote.empty())
    {
        system += "\n" + jpNote;
    }
    if (!note.empty())
    {
        system += "\n" + note;
    }
    if (optional)
    {
        system += "\nThat wasn't said to you; chime in only if you'd naturally say something, otherwise reply PASS.";
    }

    // Two answers for one bot in this tick, or a second line from the same speaker a few seconds later: keep the newest.
    const auto now         = timer::now();
    auto&      prior       = asked[bot.charId];
    const bool sameTick    = prior.stamp != 0 && chatTick != timer::time_point{} && prior.tick == chatTick;
    const bool sameSpeaker = prior.stamp != 0 && !heard.from.empty() && prior.speaker == heard.from && now - prior.at < kSameSpeaker;
    const auto cancel      = sameTick || sameSpeaker ? prior.stamp : 0;
    const auto stamp       = askStamp++;
    if (askStamp == 0)
    {
        askStamp = 1;
    }
    if (request(bot, heard.kind, heard.from, optional, system, {}, stamp, cancel, situation))
    {
        if (bot.citizen)
        {
            citizenReplyUsed(bot);
        }
        prior = Asked{ chatTick, now, heard.from, stamp };
    }
}

// A line the bot starts itself, in the given channel.
void speakUp(const Bot& bot, const uint8 kind, const std::string& what)
{
    if (!feelsLikeTalking(bot))
    {
        return;
    }

    request(bot, kind, {}, true, fmt::format("{}\nNobody is talking right now. {}", describe(bot), what), {});
}

auto say(Bot& bot, PacketSystem& packets, const Reply& reply) -> bool
{
    // partyShout keeps nextChatter. This only limits lines the model wrote.
    if (isShout(reply.kind) && !reply.canned)
    {
        const auto minutes = settingOr<uint32>("bots.CHAT_SHOUT_MINUTES", 10);
        if (minutes > 0)
        {
            const auto now = timer::now();
            if (const auto last = lastModelShout.find(bot.charId); last != lastModelShout.end() && now - last->second < std::chrono::minutes(minutes))
            {
                ShowDebugFmt("bots: {} drops a shout, one model shout per {} minutes: {}", bot.name, minutes, reply.text);
                return false;
            }
            lastModelShout[bot.charId] = now;
        }
    }

    // JP bots speak Japanese. "jp only" is the one ASCII line they send. Anything else that isn't
    // Japanese is dropped. The wire bytes are Shift-JIS, which is what the client packet carries.
    // An operator line is exempt from that language gate: they typed it. Panel text always goes
    // out as Shift-JIS, or a non-ASCII character reaches the client as UTF-8 and shows as
    // mojibake. ASCII is the same in both encodings.
    std::string text = reply.text;
    if (huntHelpFixOn() && !reply.canned)
    {
        const auto facts = huntHelpFacts(bot.charId);
        bool       helpingThem = facts.has_value() && !facts->recent;
        if (helpingThem && !reply.to.empty() && reply.to != facts->player)
        {
            helpingThem = false;
        }
        const auto safe = huntModelChat(false, text, helpingThem);
        if (safe.empty())
        {
            ShowInfoFmt("bots: {} drops a help promise with no row", bot.name);
            return false;
        }
        text = safe;
    }
    std::string wire = text;
    const bool  jpWire = (jpBotsOn() && bot.jpBot) || reply.panel;
    if (jpBotsOn() && bot.jpBot && !reply.panel)
    {
        // The event line is the one other ASCII sentence, so a player can read the night.
        const bool eventLine = reply.canned && (reply.text.find("meet in") != std::string::npos || reply.text.find("Nothing on the schedule") != std::string::npos);
        if (text != "jp only" && !eventLine && !containsJapanese(text))
        {
            return false;
        }
    }
    if (jpWire)
    {
        try
        {
            wire = encoding::utf8ToShiftJis(text);
        }
        catch (const std::exception&)
        {
            return false;
        }
    }

    const auto where = isTell(reply.kind) ? fmt::format("tell to {}", reply.to) : std::string(channelName(reply.kind));
    if (bot.citizen && (reply.kind == MESSAGE_SAY || reply.kind == MESSAGE_NS_SAY))
    {
        ShowInfoFmt("bots: {} (citizen) says: {}", bot.name, text);
    }
    else
    {
        ShowInfoFmt("bots: {} says ({}): {}", bot.name, where, text);
    }

    if (isTell(reply.kind))
    {
        auto  packet       = makePacket<GP_CLI_COMMAND_CHAT_NAME>();
        auto* tell         = packet->as<GP_CLI_COMMAND_CHAT_NAME>();
        tell->unknown04    = 3;
        std::memcpy(tell->sName, reply.to.data(), std::min(reply.to.size(), sizeof(tell->sName) - 1));
        std::memcpy(tell->Mes, wire.data(), std::min(wire.size(), sizeof(tell->Mes) - 1));
        send(bot, packets, *packet);
    }
    else
    {
        auto  packet = makePacket<GP_CLI_COMMAND_CHAT_STD>();
        auto* chat   = packet->as<GP_CLI_COMMAND_CHAT_STD>();
        chat->Kind   = static_cast<uint8_t>(replyKind(reply.kind));
        std::memcpy(chat->Str, wire.data(), std::min(wire.size(), sizeof(chat->Str) - 1));
        send(bot, packets, *packet);
        if (reply.callout)
        {
            const auto now = timer::now();
            std::erase_if(recentCallouts, [&](const auto& entry) { return now - entry.second >= kCalloutMemory; });
            recentCallouts[fmt::format("{}|{}", bot.name, text)] = now;
            return true;
        }
        if (isParty(reply.kind) && !reply.panel)
        {
            notePartyLine(bot.entity(), text);
        }
    }

    // Operator text is not something the bot said. It must not land in its own memory or the
    // party history the brain reads back.
    if (!reply.panel)
    {
        remember(bot.charId, fmt::format("{}{}", kOwnPrefix, text));
    }
    return true;
}

struct Listener
{
    Bot*  bot;
    Heard heard;
};

// Main thread only: party lines waiting on the brain, by request, with who heard them.
std::map<uint64, std::vector<std::pair<uint32, Heard>>> waiting;

void respond(std::vector<Listener>& listeners);
auto congratulate(std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> bool;
void carryOut(const std::vector<OrderPlan>& plans, const Heard& heard);

// Who answers a change to what gets pulled: the puller, or a bot the line names to pull, who takes over.
auto choicePlans(const std::string& note, const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& hearing) -> std::vector<OrderPlan>
{
    // Nothing in the zone by that name. Don't also hand someone the pull job.
    if (note.find("isn't in this zone") != std::string::npos)
    {
        return { OrderPlan{ .bot = hearing.front(), .note = note } };
    }
    const auto puller = pullerOf(PSpeaker);
    const auto named  = std::ranges::find_if(hearing, [&](const Bot* bot) { return mentions(text, bot->name); });
    if (named != hearing.end() && (*named)->charId != puller && (puller == 0 || saysPhrase(lowerCase(text), { "pull", "pulls", "pulling" })))
    {
        return { OrderPlan{ .bot   = *named,
                            .order = Order{ .kind = OrderKind::Pull, .speakerId = PSpeaker->id, .expires = timer::now() + std::chrono::seconds(20) },
                            .note  = note + " You're the party's puller now." } };
    }
    if (const auto it = std::ranges::find(hearing, puller, &Bot::charId); it != hearing.end())
    {
        return { OrderPlan{ .bot = *it, .note = note } };
    }
    return { OrderPlan{ .bot = hearing.front(), .note = note + " Nobody is pulling for the party right now, though." } };
}

// A line about pulling that changes nothing ("you're not pulling!") is answered by the puller, with what it's really doing.
auto pullerAnswer(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& hearing) -> std::vector<OrderPlan>
{
    const auto puller = PSpeaker != nullptr ? pullerOf(PSpeaker) : 0;
    const auto it     = std::ranges::find(hearing, puller, &Bot::charId);
    if (puller == 0 || it == hearing.end() || (*it)->entity() == nullptr ||
        !(mentions(text, (*it)->name) || saysPhrase(lowerCase(text), { "pull", "pulls", "pulling", "puller" })))
    {
        return {};
    }
    return { OrderPlan{ .bot = *it, .note = pullReport((*it)->entity()) } };
}

// S415 R44 (PARTY_LOCAL_FIRST; owner, Valkurm 2026-12-06: "why are you not healing Kokotori?" got "no whm in party yet"
// and nobody went looking): a real player's party line about healing, in a party with no healer (or only low ones and the
// line names a healer: partycomp::healAnswerDue), gets one line saying what the party does about it
// (partycomp::healReplyText): a bot leader recruiting with a free seat looks for one now (its next recruit pass runs at
// once; formParties hunts a healer first), a full one asks for a seat, otherwise the party asks the player to invite one.
// Once a minute per party.
auto answerHealAsk(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& hearing, const bool ordered) -> bool
{
    // R44b: a line the order parser reads as an order ("heal up", "rest", "Kost cure me") is the order's, not this.
    if (ordered || !partyLocalFirstOn() || PSpeaker == nullptr || isPoolChar(PSpeaker->id) || PSpeaker->PParty == nullptr || hearing.empty())
    {
        return false;
    }
    const auto comp     = partyComp(PSpeaker);
    const bool namesBot = std::ranges::any_of(hearing, [&](const Bot* one) { return one != nullptr && mentions(text, one->name); });
    if (!partycomp::healAnswerDue(comp, partycomp::healAsk(lowerCase(text), namesBot)))
    {
        return false;
    }
    const auto* PLead  = PSpeaker->PParty->GetLeader();
    const auto  leadId = PLead != nullptr ? PLead->id : PSpeaker->id;
    static std::map<uint32, timer::time_point> saidAt;
    const auto  now    = timer::now();
    if (const auto it = saidAt.find(leadId); it != saidAt.end() && now - it->second < std::chrono::minutes(1))
    {
        return false; // R44b: answered a moment ago: the line goes on as ordinary chat
    }
    saidAt[leadId] = now;
    std::erase_if(saidAt, [&](const auto& one) { return now - one.second > std::chrono::minutes(10); });

    // R44b: the answer says what will actually run (partycomp::healReplyFor).
    auto*                 rec = PLead != nullptr && isPoolChar(PLead->id) ? recruitByLeader(PLead->id) : nullptr;
    partycomp::HealFacts  f;
    f.botLeads = PLead != nullptr && isPoolChar(PLead->id);
    f.recruits = rec != nullptr && !rec->farm;
    f.members  = static_cast<int>(PSpeaker->PParty->members.size());
    f.waived   = playerWaivedCap(PSpeaker);
    if (f.recruits)
    {
        int lo = 255;
        int hi = 0;
        for (const auto* PMember : PSpeaker->PParty->members)
        {
            lo = std::min(lo, static_cast<int>(PMember->GetMLevel()));
            hi = std::max(hi, static_cast<int>(PMember->GetMLevel()));
        }
        f.huntUseful = partycomp::healerHuntUseful(comp, partycomp::healerBandTop(static_cast<int>(rec->center), lo, hi, partySpread()));
    }
    const auto reply = partycomp::healReplyFor(f);
    if (reply == partycomp::HealReply::Hunt && rec->nextInvite > now)
    {
        rec->nextInvite = now; // the leader's next recruit pass runs now (formParties: healer first)
    }
    const auto it   = std::ranges::find(hearing, leadId, &Bot::charId);
    Bot*       who  = it != hearing.end() ? *it : hearing.front();
    const auto line = partycomp::healReplyText(reply, comp, f.waived);
    ShowInfoFmt("bots: {} asks about healing ({}): {} says: {}", PSpeaker->getName(), comp.healer ? "low healer" : "no healer", who->name, line);
    partySay(*who, line);
    return true;
}

// S415 R44b: "swap for a healer" from a real player in a full party led by a recruiting bot with no healer (or only low
// ones): the leader takes one non-healer bot out on its next tick (bot_ai.cpp watchHealerSwap) and hunts a healer.
auto answerHealerSwap(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& hearing) -> bool
{
    if (!partyLocalFirstOn() || PSpeaker == nullptr || isPoolChar(PSpeaker->id) || PSpeaker->PParty == nullptr || hearing.empty() ||
        !partycomp::asksHealerSwap(lowerCase(text)))
    {
        return false;
    }
    const auto* PLead = PSpeaker->PParty->GetLeader();
    const auto* rec   = PLead != nullptr && isPoolChar(PLead->id) ? recruitByLeader(PLead->id) : nullptr;
    const auto comp = partyComp(PSpeaker);
    if (rec == nullptr || rec->farm || PSpeaker->PParty->members.size() < static_cast<std::size_t>(partycomp::kFullParty) || !partycomp::healerFirst(comp))
    {
        return false;
    }
    const auto it  = std::ranges::find(hearing, PLead->id, &Bot::charId);
    Bot*       who = it != hearing.end() ? *it : hearing.front();
    // R44c: no swap when the hunt cannot find a better healer in the band (healerHuntUseful).
    int lo = 255;
    int hi = 0;
    for (const auto* PMember : PSpeaker->PParty->members)
    {
        lo = std::min(lo, static_cast<int>(PMember->GetMLevel()));
        hi = std::max(hi, static_cast<int>(PMember->GetMLevel()));
    }
    if (!partycomp::healerHuntUseful(comp, partycomp::healerBandTop(static_cast<int>(rec->center), lo, hi, partySpread())))
    {
        partySay(*who, partycomp::healReplyText(partycomp::HealReply::NoneNear, comp, playerWaivedCap(PSpeaker)));
        return true;
    }
    askHealerSwap(PLead->id);
    ShowInfoFmt("bots: {} asks {}'s party to swap a bot for a healer", PSpeaker->getName(), PLead->getName());
    partySay(*who, "OK - one of us will step out for a healer.");
    return true;
}

// "Who will pull mobs to camp?" Names the current puller, or the best-suited bot volunteers and is assigned.
auto answerWhoPulls(const std::string& text, CCharEntity* PSpeaker, const std::vector<Bot*>& hearing) -> bool
{
    if (PSpeaker == nullptr || isPoolChar(PSpeaker->id) || PSpeaker->PParty == nullptr || hearing.empty())
    {
        return false;
    }
    const auto said = lowerCase(text);
    if (saysPhrase(said, { "hate", "aggro" }))
    {
        return false;
    }
    if (!saysPhrase(said, { "who will pull", "who's pulling", "whos pulling", "who is pulling", "who pulls", "who's the puller", "whos the puller",
                            "who is the puller" }))
    {
        return false;
    }

    const auto sayFrom = [&](Bot* bot, const std::string& line)
    {
        if (bot != nullptr)
        {
            partySay(*bot, line);
        }
    };

    const auto id = pullerOf(PSpeaker);
    if (id != 0)
    {
        std::string name = "someone";
        if (const auto* PPuller = zoneutils::GetChar(id); PPuller != nullptr && !PPuller->getName().empty())
        {
            name = PPuller->getName();
        }
        Bot* who = hearing.front();
        for (auto* bot : hearing)
        {
            if (bot != nullptr && bot->charId == id)
            {
                who = bot;
                break;
            }
        }
        sayFrom(who, fmt::format("{} is pulling", name));
        return true;
    }

    Bot* best = nullptr;
    int  rank = 1000;
    for (auto* bot : hearing)
    {
        auto* PChar = bot != nullptr ? bot->entity() : nullptr;
        if (PChar == nullptr || PChar->PParty != PSpeaker->PParty)
        {
            continue;
        }
        const int r = pullerRank(PChar->GetMJob(), PChar->GetMLevel());
        if (best == nullptr || r < rank)
        {
            best = bot;
            rank = r;
        }
    }
    if (best == nullptr || best->entity() == nullptr || best->entity()->PParty == nullptr)
    {
        return false;
    }
    // A camp already in this zone (not a city, not a pull for somewhere else): name the puller.
    // With no camp, setPuller would pitch one where the party is standing, including town.
    const bool camped = hasPull(best->entity()) && (campSpot(best->entity()).has_value() || campPlace(best->entity()).has_value());
    if (!camped)
    {
        sayFrom(best, fmt::format("{} will pull once we're camped", best->name));
        return true;
    }
    setPuller(best->entity()->PParty->GetLeader(), best->charId);
    const auto list = pullOnlyList(best->entity());
    sayFrom(best, list.empty() ? fmt::format("{} pulling", best->name) : fmt::format("{} pulling: {}", best->name, list));
    return true;
}

} // namespace

void refuseInvites(const uint32 charId)
{
    inviteRefused.insert(charId);
}

auto invitesRefused(const uint32 charId) -> bool
{
    return inviteRefused.contains(charId);
}

void startChat()
{
    if (settingOr<bool>("bots.CHAT_ENABLED", false))
    {
        ensureWorker();
    }
}

auto partyChat(const uint32 partyId) -> std::vector<std::string>
{
    const auto it = partyLines.find(partyId);
    return it != partyLines.end() ? std::vector<std::string>(it->second.begin(), it->second.end()) : std::vector<std::string>{};
}

// "sell me" or "trade", whole words. A published bazaar is the shop. Anything else has nothing for sale.
auto asksSale(const std::string& text) -> bool
{
    // A request to buy, not any line with "trade" in it ("trade quest", "I'll trade you after", "WTS ... trade").
    const auto t = lowerCase(text);
    if (saysPhrase(t, { "wts", "selling", "trade quest", "trade you", "trade it", "trade them", "i'll trade", "ill trade" }))
    {
        return false;
    }
    return saysPhrase(t, { "sell me", "can i buy", "what are you selling", "anything for sale", "do you have any", "trade me" });
}

auto saleListener(const std::vector<Listener>& listeners, const uint8 kind, const std::string& text) -> const Listener*
{
    if (listeners.empty())
    {
        return nullptr;
    }
    if (isTell(kind))
    {
        return &listeners.front();
    }
    for (const auto& listener : listeners)
    {
        if (mentions(text, listener.bot->name))
        {
            return &listener;
        }
    }
    for (const auto& listener : listeners)
    {
        const auto* PChar = listener.bot->entity();
        if (PChar != nullptr && PChar->hasBazaar())
        {
            return &listener;
        }
    }
    for (const auto& listener : listeners)
    {
        if (!listener.bot->citizen)
        {
            return &listener;
        }
    }
    return &listeners.front();
}

// One tell per player per 10 minutes. True when the line was a sale ask, whether or not a tell went out.
auto answerSale(const std::vector<Listener>& listeners, const uint8 kind, CCharEntity* PSpeaker) -> bool
{
    if (PSpeaker == nullptr || isPoolChar(PSpeaker->id) || listeners.empty())
    {
        return false;
    }
    const auto& text = listeners.front().heard.text;
    if (!(isSay(kind) || isShout(kind) || isTell(kind) || isParty(kind)) || !asksSale(text))
    {
        return false;
    }
    const auto now = timer::now();
    // Only consume the line when a tell actually goes out: otherwise the order, invite and brain handlers still see it.
    if (const auto it = saleTold.find(PSpeaker->id); it != saleTold.end() && now < it->second)
    {
        return false;
    }
    const auto* listener = saleListener(listeners, kind, text);
    if (listener == nullptr || listener->bot == nullptr)
    {
        return false;
    }
    saleTold[PSpeaker->id] = now + std::chrono::minutes(10);
    const auto* PChar = listener->bot->entity();
    std::string line  = "I have nothing for sale.";
    if (PChar != nullptr && PChar->hasBazaar())
    {
        const auto where = PChar->loc.zone != nullptr ? prettyName(PChar->loc.zone->getName()) : std::string("this zone");
        line             = fmt::format("My bazaar is open in {}.", where);
    }
    tell(*listener->bot, PSpeaker->getName(), line);
    return true;
}

// A fixed line in the channel it was asked on. say() logs it. No model call.
void queueFixed(const Bot& bot, const uint8 kind, const std::string& to, const std::string& text)
{
    if (text.empty())
    {
        return;
    }
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, kind, to, text, timer::now(), false, true });
}

// Zone the character is actually in. No distance: a stale or other-map row would only be a guess.
auto placeLine(CCharEntity* PWho, CCharEntity* PSpeaker) -> std::string
{
    if (PWho == nullptr || PWho->loc.zone == nullptr)
    {
        return "not sure where";
    }
    const auto zone = prettyName(PWho->loc.zone->getName());
    const bool same = PSpeaker != nullptr && PSpeaker->loc.zone != nullptr && PWho->getZone() == PSpeaker->getZone();
    // Follow stops around 3 yalms; 6 is still "with you", not a made-up distance.
    if (same && distance(PWho->loc.p, PSpeaker->loc.p) <= 6.0f)
    {
        return fmt::format("{}, with you", zone);
    }
    return zone;
}

// "where are you" / "where is <bot>" from a party member. One canned reply, from one bot. Not a follow.
auto answerPlace(const std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> bool
{
    if (PSpeaker == nullptr || PSpeaker->PParty == nullptr || isPoolChar(PSpeaker->id) || listeners.empty())
    {
        return false;
    }
    const auto& heard = listeners.front().heard;
    if (!isParty(heard.kind) && !isSay(heard.kind) && !isShout(heard.kind) && !isTell(heard.kind))
    {
        return false;
    }

    const auto t = lowerCase(heard.text);
    if (saysPhrase(t, { "where are you from", "where're you from", "where you from" }))
    {
        return false;
    }

    const auto inParty = [&](const Listener& listener)
    {
        auto* PChar = listener.bot->entity();
        return PChar != nullptr && !listener.bot->citizen && PChar->PParty == PSpeaker->PParty;
    };

    const Listener* speaker = nullptr;
    CCharEntity*    PWho    = nullptr;
    if (saysPhrase(t, { "where are you", "where're you", "where you at", "where ya at" }))
    {
        for (const auto& listener : listeners)
        {
            if (inParty(listener) && mentions(heard.text, listener.bot->name))
            {
                speaker = &listener;
                PWho    = listener.bot->entity();
                break;
            }
        }
        // "Ysolde, where are you?" names one member. If she didn't hear it, another bot must not answer
        // with its own place; leave the line to the normal reply.
        const bool namesMember = std::ranges::any_of(PSpeaker->PParty->members, [&](const CBattleEntity* PMember)
                                                     {
                                                         return PMember != nullptr && PMember != PSpeaker && mentions(heard.text, PMember->getName());
                                                     });
        if (speaker == nullptr && namesMember)
        {
            return false;
        }
        if (speaker == nullptr)
        {
            for (const auto& listener : listeners)
            {
                if (inParty(listener))
                {
                    speaker = &listener;
                    PWho    = listener.bot->entity();
                    break;
                }
            }
        }
    }
    else if (saysPhrase(t, { "where is", "where's", "wheres" }))
    {
        for (const auto& listener : listeners)
        {
            if (inParty(listener) && mentions(heard.text, listener.bot->name))
            {
                speaker = &listener;
                PWho    = listener.bot->entity();
                break;
            }
        }
        // The named bot didn't hear it. One party bot who did answers for them, from the zone that bot is in.
        if (speaker == nullptr)
        {
            for (auto* PMember : PSpeaker->PParty->members)
            {
                if (PMember->objtype != TYPE_PC || !isPoolChar(PMember->id) || !mentions(heard.text, PMember->getName()))
                {
                    continue;
                }
                for (const auto& listener : listeners)
                {
                    if (!inParty(listener))
                    {
                        continue;
                    }
                    speaker = &listener;
                    PWho    = static_cast<CCharEntity*>(PMember);
                    break;
                }
                break;
            }
        }
    }
    if (speaker == nullptr || PWho == nullptr)
    {
        return false;
    }

    const auto to = isTell(heard.kind) ? heard.from : std::string{};
    queueFixed(*speaker->bot, heard.kind, to, placeLine(PWho, PSpeaker));
    return true;
}

// Picks who answers what, across all bots, from what each heard this tick.
void handleChat(std::vector<Bot>& online, const std::set<std::string>& botNames)
{
    tickprof::Span chat(tickprof::Part::Chat);
    // Before the chat switch. A help shout is a request even when bots are not chatting.
    // The Sages read the players' linkshell and their tells first, so HH does not answer a tell to a Sage.
    noteSageChat(online, botNames);
    noteCrafterChat(online);
    noteHuntChat(online, botNames);
    if (!settingOr<bool>("bots.CHAT_ENABLED", false))
    {
        for (auto& bot : online)
        {
            bot.heard.clear();
        }
        return;
    }

    chatTick = timer::now();

    std::map<std::string, std::vector<Listener>> byMessage;

    // Lines the brain has decided on: carry out the orders, or answer them like any other line.
    for (auto& outcome : brainOutcomes(online))
    {
        const auto line = waiting.find(outcome.id);
        if (line == waiting.end())
        {
            continue;
        }

        std::vector<Listener> listeners;
        for (const auto& [charId, heard] : line->second)
        {
            if (const auto bot = std::ranges::find(online, charId, &Bot::charId); bot != online.end() && !bot->leaving && bot->entity() != nullptr)
            {
                listeners.push_back(Listener{ &*bot, heard });
            }
        }
        waiting.erase(line);
        if (listeners.empty())
        {
            continue;
        }

        std::vector<Bot*> hearing;
        for (const auto& listener : listeners)
        {
            hearing.push_back(listener.bot);
        }
        auto*       PSpeaker = zoneutils::GetCharByName(listeners.front().heard.from);
        auto        plans    = outcome.plans;
        const auto& phrase   = listeners.front().heard.text;
        // Handled in code. A brain cast of Raise, or assign_puller for "who will pull", does not run.
        if (answerWhoPulls(phrase, PSpeaker, hearing))
        {
            continue;
        }
        if (raiseAsked(phrase, PSpeaker))
        {
            takePartyRaise(hearing, PSpeaker);
            continue;
        }
        if (const auto note = pullChoice(phrase, PSpeaker))
        {
            carryOut(choicePlans(*note, phrase, PSpeaker, hearing), listeners.front().heard);
            continue;
        }
        {
            // A negated follow or stay, and "where are you from", are not those orders even if the brain said so.
            const auto t        = lowerCase(phrase);
            const bool noFollow = suppressOrderFallback(phrase);
            const bool noStay   = saysPhrase(t, { "don't stay", "dont stay", "do not stay", "don't wait", "dont wait", "do not wait" });
            if (noFollow || noStay)
            {
                std::erase_if(plans, [&](const OrderPlan& plan)
                              {
                                  return plan.order.has_value() && ((noFollow && plan.order->kind == OrderKind::Follow) ||
                                                                    (noStay && plan.order->kind == OrderKind::Stay));
                              });
            }
        }
        // The brain returned no orders (no_action, or it never answered). The keyword parser still runs.
        // parse() already refuses a negated follow and does not treat "where are you from" as one, so a line
        // that also asks for a cure still gets that cure. "help" does not become a hunt: it doesn't parse.
        // A Stop from that parser wins over a brain Attack ("don't attack"), and it is not logged.
        const bool anyOrder = std::ranges::any_of(plans, [](const OrderPlan& plan) { return plan.order.has_value(); });
        if (auto keyword = planOrder(phrase, PSpeaker, hearing); !keyword.empty())
        {
            // A real Stop among the keyword plans, and nothing else that is an order. Plans with no order
            // (nobody could do what parse() matched) are not a Stop.
            const bool keywordStop = std::ranges::any_of(keyword, [](const OrderPlan& plan) { return plan.order.has_value() && plan.order->kind == OrderKind::Stop; }) &&
                                     std::ranges::all_of(keyword, [](const OrderPlan& plan)
                                                         { return !plan.order.has_value() || plan.order->kind == OrderKind::Stop; });
            const bool brainAttack = std::ranges::any_of(plans, [](const OrderPlan& plan)
                                                         { return plan.order.has_value() && plan.order->kind == OrderKind::Attack; });
            if (keywordStop && (!anyOrder || brainAttack))
            {
                plans = std::move(keyword);
            }
            else if (!anyOrder)
            {
                const bool huntRow = huntHelpFixOn() && PSpeaker != nullptr && std::ranges::any_of(hearing, [&](const Bot* who)
                {
                    if (who == nullptr || !huntHelpActive(who->charId))
                    {
                        return false;
                    }
                    const auto facts = huntHelpFacts(who->charId);
                    return facts.has_value() && !facts->recent && facts->player == PSpeaker->getName();
                });
                if (huntRow)
                {
                    const auto jobs = static_cast<int>(std::ranges::count_if(keyword, [](const OrderPlan& plan) { return plan.order.has_value(); }));
                    if (jobs == 0)
                    {
                        std::string note;
                        Bot*        who = nullptr;
                        for (const auto& plan : keyword)
                        {
                            if (who == nullptr)
                            {
                                who = plan.bot;
                            }
                            if (note.empty())
                            {
                                note = plan.note;
                            }
                        }
                        const auto say = huntZeroJobSay(jobs, note);
                        if (who != nullptr && !say.empty())
                        {
                            partySay(*who, say);
                            ShowInfoFmt("bots: {} cannot do that ({})", who->name, say);
                        }
                        continue;
                    }
                }
                if (outcome.answered)
                {
                    ShowInfoFmt("bots: order fallback {}", phrase);
                }
                plans = std::move(keyword);
            }
        }
        // The model treats "are you coming here?" as a question and calls no_action, then chat says
        // the bot is on its way. These lines are a follow even when the model did nothing.
        // Bare "follow" and "come on" are not. "don't follow me" and "where are you from" are not.
        else if (const auto lower = lowerCase(listeners.front().heard.text);
                 plans.empty() && !followLineNegated(lower) && !whereAreYouFrom(lower) &&
                     saysPhrase(lower, { "follow me", "come here", "come to me", "coming here", "where are you" }))
        {
            plans = planOrder(listeners.front().heard.text, PSpeaker, hearing);
        }
        if (plans.empty())
        {
            plans = pullerAnswer(listeners.front().heard.text, PSpeaker, hearing);
        }

        if (plans.empty())
        {
            respond(listeners);
        }
        else
        {
            carryOut(plans, listeners.front().heard);
        }
    }

    for (auto& bot : online)
    {
        // respond() and describe() use the listener's entity unchecked.
        if (bot.leaving || bot.entity() == nullptr)
        {
            bot.heard.clear();
            continue;
        }
        for (auto& heard : bot.heard)
        {
            if (heard.from.empty() || heard.from == bot.name || isCallout(heard.from, heard.text))
            {
                continue;
            }
            // An AFK town mood does not answer say, shout, tell, or linkshell. Party lines still carry orders.
            if (townAfk(bot) && !isParty(heard.kind))
            {
                continue;
            }

            // The same shout can sit on the packet list twice. One copy is enough.
            auto& bucket = byMessage[fmt::format("{}|{}|{}", heard.kind, heard.from, heard.text)];
            if (std::ranges::any_of(bucket, [&](const Listener& listener) { return listener.bot->charId == bot.charId; }))
            {
                continue;
            }

            remember(bot.charId, fmt::format("[{}] {}: {}", channelName(heard.kind), heard.from, heard.text));
            bucket.push_back(Listener{ &bot, heard });
        }
        bot.heard.clear();
    }

    for (auto& [key, listeners] : byMessage)
    {
        std::ranges::shuffle(listeners, std::mt19937{ xirand::GetRandomNumber<uint32>(std::numeric_limits<uint32>::max()) });

        const auto  kind    = listeners.front().heard.kind;
        const auto& from    = listeners.front().heard.from;
        auto*       PSender = zoneutils::GetCharByName(from);
        if (isParty(kind) && !botNames.contains(from))
        {
            notePartyLine(PSender, listeners.front().heard.text);
        }

        // A say, shout, or yell from a pool bot is not a conversation. Name or character id,
        // so a chat name that misses the pool name set still counts. Party and linkshell between bots are unchanged.
        if (isBroadcast(kind) && (botNames.contains(from) || (PSender != nullptr && isPoolChar(PSender->id))))
        {
            continue;
        }

        // A dead player calling for a raise in say, shout or yell: one free raiser in the zone answers and walks over.
        if (isBroadcast(kind) && PSender != nullptr && !isPoolChar(PSender->id) && PSender->PAI != nullptr && PSender->isDead() && raiseShout(lowerCase(listeners.front().heard.text)) &&
            noteRaiseShout(online, PSender))
        {
            continue;
        }

        // The next event, in plain words. Linkshell members and anyone who asks a bot in that group.
        if (eventScheduleOn() && PSender != nullptr && !isPoolChar(PSender->id) && eventAsk(listeners.front().heard.text))
        {
            uint8 cohort = 0;
            if (isGroup(kind))
            {
                // Keystone first, then Yamato, Famiglia, the Harem. The first pearl worn wins.
                for (uint8 c = 1; c <= 4; ++c)
                {
                    if (wearsCohortShell(PSender, c))
                    {
                        cohort = c;
                        break;
                    }
                }
            }
            const Listener* who = nullptr;
            for (const auto& listener : listeners)
            {
                const auto theirs = botCohort(*listener.bot);
                if (theirs == 0)
                {
                    continue;
                }
                const bool asked = isTell(kind) || mentions(listeners.front().heard.text, listener.bot->name);
                if (cohort == 0 && asked)
                {
                    cohort = theirs;
                }
                if (cohort != 0 && theirs == cohort && (who == nullptr || asked))
                {
                    who = &listener;
                }
            }
            // A shout with no name is not one group's question. The pearl, a tell, or the named bot decides.
            if (who != nullptr && cohort != 0)
            {
                if (const auto line = eventNextLine(cohort); !line.empty())
                {
                    eventReply(*who->bot, kind, from, line);
                    continue;
                }
            }
        }

        // Pop notices and drop reservations for the kings: a tell to a Harem bot, or a line on its pearl or party.
        if (hnmCampOn() && PSender != nullptr && !isPoolChar(PSender->id) && (isTell(kind) || isGroup(kind)))
        {
            const Listener* crew = nullptr;
            for (const auto& listener : listeners)
            {
                if (botCohort(*listener.bot) == 4)
                {
                    crew = &listener;
                    break;
                }
            }
            if (crew != nullptr && hnmChat(*crew->bot, kind, from, PSender, listeners.front().heard.text))
            {
                continue;
            }
        }

        // A real player who asked a JP bot to join, in Japanese, is JP-ok for 30 minutes.
        // Their own party invites when it has room. A full party asks any other JP leader, then makes room.
        // A queued JP invite is not also a make-room on whatever other party heard the line.
        bool jpQueuedInvite = false;
        if (jpBotsOn() && PSender != nullptr && !isPoolChar(PSender->id) &&
            std::ranges::any_of(listeners, [](const Listener& listener) { return listener.bot->jpBot; }))
        {
            const auto& said = listeners.front().heard.text;
            if ((wantsJpParty(said) || wantsParty(said)) && !saysNoInvites(said))
            {
                const Listener* asked = nullptr;
                for (const auto& listener : listeners)
                {
                    if (!listener.bot->jpBot)
                    {
                        continue;
                    }
                    if (isTell(kind) || mentions(said, listener.bot->name))
                    {
                        asked = &listener;
                        break;
                    }
                    if (asked == nullptr)
                    {
                        asked = &listener;
                    }
                }
                if (asked != nullptr)
                {
                    markJpOk(PSender->id);
                    ShowInfoFmt("bots: jp {} asked to join ({})", from, asked->bot->name);
                    const auto plan = queueJpInvite(online, *asked->bot, from);
                    if (plan.invite)
                    {
                        jpReplyKind[asked->bot->charId] = 1;
                        jpQueuedInvite = true;
                    }
                    else if (plan.full)
                    {
                        jpReplyKind[asked->bot->charId] = 2;
                    }
                }
            }
        }

        // Bots answer each other too, but only now and then, one at a time, and a run of bot-only lines ends
        // after a few; a real player speaking starts the count over.
        const auto channel = PSender == nullptr ? std::string{}
                             : isParty(kind)    ? fmt::format("party {}", PSender->PParty != nullptr ? PSender->PParty->GetPartyID() : 0)
                             : isGroup(kind)    ? std::string("linkshell")
                                                : fmt::format("zone {}", PSender->getZone());
        // HUNTHELP_FIX: a bot's "jp only" is not a conversation. A real player saying it still is.
        const bool fromBot = botNames.contains(from) || (PSender != nullptr && isPoolChar(PSender->id));
        if (huntHelpFixOn() && huntIgnoreJpOnly(fromBot, listeners.front().heard.text))
        {
            continue;
        }
        if (botNames.contains(from))
        {
            // Not in a party with a real player: there the bots talk to the player, not over each other.
            const bool playerParty = isParty(kind) && PSender != nullptr && PSender->PParty != nullptr &&
                                     std::ranges::any_of(PSender->PParty->members, [&](const CBattleEntity* PMember)
                                                         { return PMember->objtype == TYPE_PC && !botNames.contains(PMember->getName()); });
            auto& run = botRuns[channel];
            if (isTell(kind) || run >= kMaxBotRun || playerParty)
            {
                continue;
            }
            ++run;

            const auto named = std::ranges::find_if(listeners, [&](const Listener& listener) { return mentions(listener.heard.text, listener.bot->name); });
            const auto& responder = named != listeners.end() ? *named : listeners.front();
            ask(*responder.bot, responder.heard, true);
            continue;
        }
        botRuns[channel] = 0;

        // "no invites" and the same kind of tell. Recorded before any reply, and it stays for this process.
        if (isTell(kind) && PSender != nullptr && !botNames.contains(from) && saysNoInvites(listeners.front().heard.text))
        {
            refuseInvites(PSender->id);
            ShowInfoFmt("bots: {} asked not to be invited", from);
        }

        // A reply to the leader who asked. A clear yes or no is local. Anything else is a normal tell.
        // This runs before make-room, so "sure inv" is the Harem's yes and not a second invite.
        auto huntReply = HaremHear::Miss;
        if (isTell(kind) && PSender != nullptr && !isPoolChar(PSender->id))
        {
            const auto& said = listeners.front().heard.text;
            for (const auto& listener : listeners)
            {
                const auto heard = haremHear(online, listener.bot->charId, from, said);
                if (heard == HaremHear::Taken)
                {
                    huntReply = HaremHear::Taken;
                    break;
                }
                if (heard == HaremHear::Queued)
                {
                    huntReply = HaremHear::Queued;
                }
            }
            if (huntReply == HaremHear::Taken)
            {
                continue;
            }
        }

        // A full bot party makes room for a real player. Off, or not this kind of ask: the old invite path.
        // A Harem or JP reply already owns the line. Make-room does not take it as well.
        if (PSender != nullptr && !isPoolChar(PSender->id) && partyMakeRoomOn())
        {
            std::vector<Bot*> heard;
            heard.reserve(listeners.size());
            for (const auto& listener : listeners)
            {
                if (listener.bot != nullptr)
                {
                    heard.push_back(listener.bot);
                }
            }
            const bool replyOwned = jpQueuedInvite || huntReply == HaremHear::Queued;
            if (partySwapChat(online, heard, PSender, kind, listeners.front().heard.text, replyOwned))
            {
                continue;
            }
        }

        if (const auto quiet = saysQuiet(listeners.front().heard.text); quiet != 0)
        {
            for (const auto& listener : listeners)
            {
                if (quiet > 0)
                {
                    quietUntil[listener.bot->charId] = timer::now() + kQuietTime;
                }
                else
                {
                    quietUntil.erase(listener.bot->charId);
                }
            }

            quietUntil.erase(listeners.front().bot->charId);
            ask(*listeners.front().bot, listeners.front().heard, false,
                quiet > 0 ? "You were all just told to quiet down. Acknowledge in two or three words at most; you'll stay quiet after this."
                          : "You were all just told you can chat again.");
            if (quiet > 0)
            {
                quietUntil[listeners.front().bot->charId] = timer::now() + kQuietTime;
            }
            continue;
        }

        // A congratulation right after a level-up is for that bot, not an order for the brain.
        if ((isParty(kind) || isTell(kind)) && PSender != nullptr && !isPoolChar(PSender->id) && congratulate(listeners, PSender))
        {
            continue;
        }

        // "sell me" or "trade". One tell, not a model line, and not a new shop.
        if (PSender != nullptr && !isPoolChar(PSender->id) && answerSale(listeners, kind, PSender))
        {
            continue;
        }

        // "where are you" is a place, not a follow. One bot answers. No model call, and it does not break camp.
        // "where are you from" is chat. A stranger's "where are you" is not a location and not an order.
        const auto& said      = listeners.front().heard.text;
        const auto  saidLow   = lowerCase(said);
        const bool  whereFrom = saysPhrase(saidLow, { "where are you from", "where're you from", "where you from" });
        const bool  whereYou  = !whereFrom && saysPhrase(saidLow, { "where are you", "where're you", "where you at", "where ya at" });
        // A line that is also an order ("where are you? come here", "where are you, cure me") keeps the order.
        // "where are you going?" to a puller is the recall order (bot_pull.cpp), not a place question.
        const bool  recall    = saysPhrase(saidLow, { "where are you going", "where you going", "where're you going" });
        // The same party names planOrder uses, so "Krok kill that" is an order here and not a place question.
        std::vector<std::string> partyNames;
        if (PSender != nullptr && PSender->PParty != nullptr)
        {
            for (const auto& listener : listeners)
            {
                auto* PMember = listener.bot->entity();
                if (PMember != nullptr && PMember->PParty == PSender->PParty)
                {
                    partyNames.push_back(lowerCase(listener.bot->name));
                }
            }
        }
        const auto* orderNames = partyNames.empty() ? nullptr : &partyNames;
        const bool  ordered    = parsesOrder(said, orderNames) || recall;
        if (whereFrom && !ordered)
        {
            respond(listeners);
            continue;
        }
        if (!ordered && answerPlace(listeners, PSender))
        {
            continue;
        }
        if (whereYou && !ordered)
        {
            respond(listeners);
            continue;
        }

        // A request from a party member ("protect please", "provoke that") is carried out, and only the bot doing it answers.
        // Party lines go to the brain and are answered once it decides; tells, and party lines when it's off, use the keyword parser.
        // Say and shout from a real player in this party are the same. Yell and linkshell stay chat.
        // "help with ..." on say or shout is not an order. A tell to a citizen is only conversation.
        const bool citizenTell = isTell(kind) && std::ranges::all_of(listeners, [](const Listener& listener) { return listener.bot->citizen; });
        const bool helpWith    = saysPhrase(saidLow, { "help with" });
        // Only an order (or a line naming a bot) from say or shout goes this way; ordinary /say chat stays chat,
        // so it costs no brain call and free bots nearby can still answer or invite.
        // Naming a bot in the speaker's own party. A free bot named on /say keeps the normal reply and invite path.
        const bool namesBot    = PSender != nullptr && PSender->PParty != nullptr &&
                              std::ranges::any_of(listeners, [&](const Listener& listener)
                                                  {
                                                      auto* PChar = listener.bot->entity();
                                                      return PChar != nullptr && PChar->PParty == PSender->PParty && mentions(said, listener.bot->name);
                                                  });
        const bool partyVoice  = !helpWith && (isSay(kind) || isShout(kind)) && PSender != nullptr && PSender->PParty != nullptr &&
                                !isPoolChar(PSender->id) && (parsesOrder(said, orderNames) || namesBot) &&
                                std::ranges::any_of(listeners, [&](const Listener& listener)
                                                    {
                                                        auto* PChar = listener.bot->entity();
                                                        return PChar != nullptr && PChar->PParty == PSender->PParty;
                                                    });
        if ((isParty(kind) || isTell(kind) || partyVoice) && !citizenTell)
        {
            std::vector<Bot*> hearing;
            std::vector<Listener> partyListeners;
            for (const auto& listener : listeners)
            {
                auto* PChar = listener.bot->entity();
                if (partyVoice && (PChar == nullptr || PChar->PParty != PSender->PParty))
                {
                    continue;
                }
                hearing.push_back(listener.bot);
                partyListeners.push_back(listener);
            }
            if (hearing.empty())
            {
                respond(listeners);
                continue;
            }

            // A tell from someone in the bot's own party is an order for that bot, read the same way.
            // Say and shout from that same player are too. An unnamed say from outside the party never gets here.
            const bool partyTell = isTell(kind) && PSender != nullptr && PSender->PParty != nullptr &&
                                   listeners.front().bot->entity() != nullptr && listeners.front().bot->entity()->PParty == PSender->PParty;
            if (isParty(kind) || partyTell || partyVoice)
            {
                // "come back" and "wrong way" are for the puller, unless the line names another bot.
                const auto& text       = said;
                const auto  puller     = PSender != nullptr ? pullerOf(PSender) : 0;
                const bool  otherNamed = std::ranges::any_of(hearing, [&](const Bot* bot) { return bot->charId != puller && mentions(text, bot->name); });
                // "let's go" / "move" accepts a camp the leader already offered. Otherwise "let's go" stays follow.
                if (PSender != nullptr && !isPoolChar(PSender->id) && takeMoveOffer(text, PSender))
                {
                    continue;
                }
                // "head out" / "ready": the keyword order, not the model. The model treats "head out" as breaking camp to follow.
                if (PSender != nullptr && !isPoolChar(PSender->id) && isHeadOutLine(text))
                {
                    auto plans = planOrder(text, PSender, hearing);
                    if (!plans.empty())
                    {
                        carryOut(plans, listeners.front().heard);
                        continue;
                    }
                }
                if (partyVoice && parsesOrder(text, orderNames))
                {
                    ShowInfoFmt("bots: order {} {}", channelName(kind), text);
                }
                if (const auto note = otherNamed ? std::nullopt : recallPuller(text, PSender))
                {
                    carryOut(choicePlans(*note, text, PSender, hearing), listeners.front().heard);
                    continue;
                }
                // S415 R44b: "who pulls?" before "pull anyway" (a question is never the waiver).
                if (answerWhoPulls(text, PSender, hearing))
                {
                    continue;
                }
                if (const auto note = pullAnyway(text, PSender))
                {
                    carryOut(choicePlans(*note, text, PSender, hearing), listeners.front().heard);
                    continue;
                }
                if (isParty(kind) && answerHealerSwap(text, PSender, hearing)) // S415 R44b
                {
                    continue;
                }
                if (isParty(kind) && answerHealAsk(text, PSender, hearing, ordered)) // S415 R44
                {
                    continue;
                }
                if (raiseAsked(text, PSender))
                {
                    takePartyRaise(hearing, PSender);
                    continue;
                }
                if (const auto note = pullChoice(text, PSender))
                {
                    carryOut(choicePlans(*note, text, PSender, hearing), listeners.front().heard);
                    continue;
                }
                // "eta" while a bot is still walking over. "how long until you pull" stays an order.
                const auto asked = lowerCase(text);
                // Only a question about arriving: "eta", or "how long/how far/when will you" with a word about coming.
                const bool aboutComing = saysPhrase(asked, { "here", "coming", "arrive", "get here", "be here", "there", "you at", "away" });
                const bool arrival     = (saysPhrase(asked, { "eta" }) || (saysPhrase(asked, { "how long", "how far", "when will you" }) && aboutComing)) &&
                                     !saysPhrase(asked, { "pull", "camp", "attack", "heal", "cure", "provoke", "voke" });
                if (PSender != nullptr && !isPoolChar(PSender->id) && arrival)
                {
                    const auto walking = std::ranges::find_if(hearing, [](const Bot* hearingBot) { return hearingBot != nullptr && catchingLeader(*hearingBot); });
                    if (walking != hearing.end())
                    {
                        const auto eta = followEta(**walking);
                        partySay(**walking, eta.empty() ? std::string("on my way") : fmt::format("on my way, {}", eta));
                        continue;
                    }
                }
                if (const auto id = askBrain(listeners.front().heard.text, PSender, hearing); id != 0)
                {
                    auto& line = waiting[id];
                    for (const auto& listener : partyListeners)
                    {
                        line.emplace_back(listener.bot->charId, listener.heard);
                    }
                    continue;
                }
            }

            auto plans = planOrder(listeners.front().heard.text, PSender, hearing);
            if (plans.empty() && isParty(kind))
            {
                plans = pullerAnswer(listeners.front().heard.text, PSender, hearing);
            }
            if (!plans.empty())
            {
                carryOut(plans, listeners.front().heard);
                continue;
            }
        }

        respond(listeners);
    }

    jpReplyKind.clear();
}

namespace
{

// "grats", "nice ding", and the same idea. Whole words, so "ding" inside another word is not one.
auto isCongrats(const std::string& text) -> bool
{
    return saysPhrase(lower(text), { "grats", "gratz", "gz", "congrats", "congratulations", "nice ding", "ding" });
}

// In say range of the bot, or standing in its party (party chat and a shout from a party member count from anywhere).
auto hearsLevel(const CCharEntity* PSpeaker, const CCharEntity* PChar) -> bool
{
    if (PSpeaker == nullptr || PChar == nullptr)
    {
        return false;
    }
    if (PSpeaker->PParty != nullptr && PSpeaker->PParty == PChar->PParty)
    {
        return true;
    }
    // Height ignored: a dune slope is still beside the party, and a 3D check rejects that.
    return PSpeaker->loc.zone != nullptr && PChar->getZone() == PSpeaker->getZone() && distance(PSpeaker->loc.p, PChar->loc.p, true) <= kSayRange;
}

// The bot a congratulation is for: whoever levelled most recently, inside the last minute. Citizens stay on their own rules.
auto congratsTarget(const std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> const Listener*
{
    const Listener* best = nullptr;
    for (const auto& listener : listeners)
    {
        auto* PChar = listener.bot->entity();
        if (listener.bot->citizen || PChar == nullptr || listener.bot->leveledAt == timer::time_point{} || timer::now() - listener.bot->leveledAt > kLevelCheer ||
            !hearsLevel(PSpeaker, PChar))
        {
            continue;
        }
        if (best == nullptr || listener.bot->leveledAt > best->bot->leveledAt)
        {
            best = &listener;
        }
    }
    return best;
}

// One other party member who heard the line may chime in. Listeners were shuffled, so the first is enough.
auto congratsChime(const std::vector<Listener>& listeners, const Listener* target) -> const Listener*
{
    auto* PChar = target->bot->entity();
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return nullptr;
    }
    for (const auto& listener : listeners)
    {
        auto* POther = listener.bot->entity();
        if (listener.bot == target->bot || listener.bot->citizen || POther == nullptr || POther->PParty != PChar->PParty)
        {
            continue;
        }
        return &listener;
    }
    return nullptr;
}

// True when the line was a congratulation and a bot who just levelled will answer it.
auto congratulate(std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> bool
{
    if (listeners.empty() || !isCongrats(listeners.front().heard.text))
    {
        return false;
    }
    const auto* who = congratsTarget(listeners, PSpeaker);
    if (who == nullptr)
    {
        return false;
    }

    const auto level = static_cast<int>(who->bot->levelSeen);
    const auto note  = fmt::format("They're congratulating you on reaching level {}.", level);
    ShowDebugFmt("bots: {} replies to {} ({}) by level-up congrats, level {}", who->bot->name, who->heard.from, channelName(who->heard.kind), level);

    const auto send = [](const Listener& listener, const bool optional, const std::string& note)
    {
        auto heard = listener.heard;
        if (isShout(heard.kind))
        {
            heard.kind = MESSAGE_TELL;
        }
        ask(*listener.bot, heard, optional, note);
    };
    send(*who, false, note);

    if (const auto* chime = congratsChime(listeners, who))
    {
        ShowDebugFmt("bots: {} may reply to {} ({}) by level-up congrats, party chime", chime->bot->name, chime->heard.from, channelName(chime->heard.kind));
        send(*chime, true, "");
    }
    return true;
}

// Unnamed say: one citizen within 6 yalms, if the line isn't aimed at someone else. Same rule as before.
auto answerNearbyCitizen(const std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> bool
{
    if (PSpeaker == nullptr || PSpeaker->loc.zone == nullptr || sayAddressedToOther(PSpeaker, listeners.front().heard.text))
    {
        return false;
    }

    const Listener* near = nullptr;
    float           best = 7.0f;
    for (const auto& listener : listeners)
    {
        auto* PChar = listener.bot->entity();
        if (!listener.bot->citizen || PChar == nullptr || PChar->isDead() || PChar->getZone() != PSpeaker->getZone() || !citizenReplyAllowed(*listener.bot))
        {
            continue;
        }
        const float away = distance(PChar->loc.p, PSpeaker->loc.p);
        if (away <= kCloseSay && away < best)
        {
            near = &listener;
            best = away;
        }
    }
    if (near == nullptr)
    {
        return false;
    }
    ShowDebugFmt("bots: {} replies to {} (say) by citizen", near->bot->name, near->heard.from);
    ask(*near->bot, near->heard, false, {}, false);
    return true;
}

// Unnamed say within 6 yalms of exactly one bot party, or one free bot, and no other real player closer to them.
auto closeSay(const std::vector<Listener>& listeners, CCharEntity* PSpeaker) -> const Listener*
{
    if (PSpeaker == nullptr || PSpeaker->loc.zone == nullptr || listeners.empty() || sayAddressedToOther(PSpeaker, listeners.front().heard.text))
    {
        return nullptr;
    }

    struct Near
    {
        const CParty*   party{};
        uint32          freeId{};
        const Listener* listener{};
        float           away{};
    };
    std::vector<Near> groups;

    for (const auto& listener : listeners)
    {
        auto* PChar = listener.bot->entity();
        if (listener.bot->citizen || PChar == nullptr || PChar->loc.zone == nullptr || PChar->getZone() != PSpeaker->getZone())
        {
            continue;
        }
        const float away = distance(PChar->loc.p, PSpeaker->loc.p, true);
        if (away > kCloseSay)
        {
            continue;
        }

        const auto* party  = PChar->PParty;
        const auto  freeId = party == nullptr ? listener.bot->charId : 0;
        auto        it     = std::ranges::find_if(groups, [&](const Near& group) { return party != nullptr ? group.party == party : group.freeId == freeId; });
        if (it == groups.end())
        {
            groups.push_back(Near{ party, freeId, &listener, away });
        }
        else if (away < it->away)
        {
            it->listener = &listener;
            it->away     = away;
        }
    }
    if (groups.size() != 1)
    {
        return nullptr;
    }

    const auto* party  = groups.front().party;
    const auto  freeId = groups.front().freeId;
    bool        nearer = false;
    PSpeaker->loc.zone->ForEachChar(
        [&](CCharEntity* POther)
        {
            if (nearer || POther == PSpeaker || isPoolChar(POther->id))
            {
                return;
            }
            for (const auto& listener : listeners)
            {
                auto* PChar = listener.bot->entity();
                if (PChar == nullptr || PChar->getZone() != PSpeaker->getZone())
                {
                    continue;
                }
                const bool same = party != nullptr ? PChar->PParty == party : listener.bot->charId == freeId;
                if (!same)
                {
                    continue;
                }
                const float fromSpeaker = distance(PChar->loc.p, PSpeaker->loc.p, true);
                if (fromSpeaker <= kCloseSay && distance(PChar->loc.p, POther->loc.p, true) < fromSpeaker)
                {
                    nearer = true;
                }
            }
        });
    return nearer ? nullptr : groups.front().listener;
}

// The band fitsBand uses, and the levels a player has to be inside. Unknown when the player is not online.
struct BandSpan
{
    bool known{ false };
    bool inside{ true };
    int  level{};
    int  lo{ 1 };
    int  hi{ 1 };
};

auto bandSpan(const CCharEntity* PChar, const std::string& name) -> BandSpan
{
    BandSpan span;
    if (PChar == nullptr)
    {
        span.inside = false;
        return span;
    }
    const auto* PPlayer = zoneutils::GetCharByName(name);
    if (PPlayer == nullptr)
    {
        return span;
    }
    span.known = true;
    span.level = static_cast<int>(PPlayer->GetMLevel());
    int lo     = static_cast<int>(PChar->GetMLevel());
    int hi     = lo;
    int center = lo;
    if (const auto* rec = recruitFor(PChar))
    {
        center = static_cast<int>(rec->center);
    }
    if (PChar->PParty != nullptr)
    {
        lo = 255;
        hi = 0;
        int counted = 0;
        for (const auto* PMember : PChar->PParty->members)
        {
            const auto level = memberBandLevel(PMember);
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
            lo = center;
            hi = center;
        }
    }
    span.inside      = fitsBand(center, lo, hi, span.level);
    const int spread = partySpread();
    if (lo > hi)
    {
        span.lo = center - spread;
        span.hi = center + spread;
    }
    else
    {
        span.lo = std::max(center - spread, hi - spread * 2);
        span.hi = std::min(center + spread, lo + spread * 2);
    }
    if (span.lo < 1)
    {
        span.lo = 1;
    }
    if (span.hi < span.lo)
    {
        span.hi = span.lo;
    }
    return span;
}

// Inside the party band. A player who isn't online to check is not blocked. No party yet: within PARTY_LEVEL_SPREAD of this bot.
auto levelNear(const CCharEntity* PChar, const std::string& name) -> bool
{
    if (PChar == nullptr)
    {
        return false;
    }
    return bandSpan(PChar, name).inside;
}

void declineOutside(const Bot& bot, const std::string& player, const BandSpan& span)
{
    ShowInfoFmt("bots: {} declines {}: level {} outside {}-{}", bot.name, player, span.level, span.lo, span.hi);
    tell(bot, player, fmt::format("You're outside our level range, {}-{}.", span.lo, span.hi));
}

// AL's spare: some pool character in the party who is not the leader. A real player is never that.
auto hasSpareBot(const CCharEntity* PChar) -> bool
{
    if (PChar == nullptr || PChar->PParty == nullptr)
    {
        return false;
    }
    const auto* leader = PChar->PParty->GetLeader();
    for (const auto* PMember : PChar->PParty->members)
    {
        if (PMember == nullptr || PMember == leader || PMember->objtype != TYPE_PC || !isPoolChar(PMember->id))
        {
            continue;
        }
        return true;
    }
    return false;
}

auto findOnlineBot(std::vector<Bot>& online, const uint32 charId) -> Bot*
{
    const auto it = std::ranges::find_if(online, [&](const Bot& bot) { return bot.charId == charId; });
    return it == online.end() ? nullptr : &*it;
}

// Real players go to the front of that leader's invite list. One leader only.
void queueOn(std::vector<Bot>& online, Bot& leader, const std::string& player, const bool makeRoom)
{
    for (auto& bot : online)
    {
        if (bot.charId == leader.charId)
        {
            continue;
        }
        const auto queued = jpOutgoing.find(bot.charId);
        if (queued == jpOutgoing.end() || queued->second.find(player) == queued->second.end())
        {
            continue;
        }
        if (const auto at = std::ranges::find(bot.invites, player); at != bot.invites.end())
        {
            bot.invites.erase(at);
            noteInvitesChanged();
        }
        queued->second.erase(player);
        if (const auto room = jpRoomFor.find(bot.charId); room != jpRoomFor.end() && room->second == player)
        {
            jpRoomFor.erase(room);
        }
    }
    if (const auto at = std::ranges::find(leader.invites, player); at != leader.invites.end())
    {
        leader.invites.erase(at);
        noteInvitesChanged();
    }
    leader.invites.insert(leader.invites.begin(), player);
    noteInvitesChanged();
    jpOutgoing[leader.charId].insert(player);
    if (makeRoom)
    {
        jpRoomFor[leader.charId] = player;
        // The 10s wait starts when this kick goes out, not from an earlier one.
        jpRoomSince.erase(leader.charId);
    }
    else if (const auto room = jpRoomFor.find(leader.charId); room != jpRoomFor.end() && room->second == player)
    {
        jpRoomFor.erase(room);
        jpRoomSince.erase(leader.charId);
    }
}

// The asked party invites when it has a slot. Otherwise any JP leader with room, any zone on this
// process. When every party is full, the asked leader drops a bot and then invites. A real player
// who asked in Japanese is not held to PARTY_LEVEL_SPREAD: the tester is 99 and these bots are 75.
auto queueJpInvite(std::vector<Bot>& online, Bot& asked, const std::string& player) -> JpInvitePlan
{
    if (const auto* PPlayer = zoneutils::GetCharByName(player); PPlayer != nullptr && PPlayer->PParty != nullptr)
    {
        ShowInfoFmt("bots: jp no invite for {}: already in a party", player);
        return {};
    }

    auto* PAsked      = asked.entity();
    Bot*  askedLeader = &asked;
    if (PAsked != nullptr && PAsked->PParty != nullptr)
    {
        askedLeader = nullptr;
        if (const auto* PLead = dynamic_cast<CCharEntity*>(PAsked->PParty->GetLeader()))
        {
            if (auto* found = findOnlineBot(online, PLead->id); found != nullptr && found->jpBot)
            {
                askedLeader = found;
            }
        }
    }

    // Own party first, when it has a free slot. Zoning still does not count. An event zone does:
    // only a handoff target is skipped for standing in one.
    if (askedLeader != nullptr && !askedLeader->leaving && jpOpenSlots(*askedLeader, true) > 0)
    {
        queueOn(online, *askedLeader, player, false);
        return JpInvitePlan{ true, false };
    }

    Bot* best  = nullptr;
    int  slots = 0;
    for (auto& bot : online)
    {
        if (bot.leaving || (askedLeader != nullptr && bot.charId == askedLeader->charId))
        {
            continue;
        }
        const int open = jpOpenSlots(bot);
        if (open > slots)
        {
            slots = open;
            best  = &bot;
        }
    }
    if (best != nullptr)
    {
        queueOn(online, *best, player, false);
        ShowInfoFmt("bots: jp {} handed to {}", player, best->name);
        return JpInvitePlan{ true, false };
    }

    auto* PLead = askedLeader != nullptr ? askedLeader->entity() : nullptr;
    if (askedLeader != nullptr && PLead != nullptr && !charZoning(PLead) && hasSpareBot(PLead))
    {
        queueOn(online, *askedLeader, player, true);
        return JpInvitePlan{ true, false };
    }

    const char* reason = "every jp party is full";
    if (askedLeader == nullptr || PLead == nullptr)
    {
        reason = "leader not here";
    }
    else if (charZoning(PLead))
    {
        reason = "leader is zoning";
    }
    else if (!hasSpareBot(PLead))
    {
        reason = "no bot to drop";
    }
    ShowInfoFmt("bots: jp no invite for {}: {}", player, reason);
    return JpInvitePlan{ false, true };
}

// The usual answer to a line nobody gave an order in.
void respond(std::vector<Listener>& listeners)
{
    const auto kind = listeners.front().heard.kind;

    // Named or not: a broadcast from a pool bot gets no model line. handleChat skips these too;
    // this covers a line that arrived through the brain.
    if (isBroadcast(kind))
    {
        if (const auto* PSender = zoneutils::GetCharByName(listeners.front().heard.from); PSender != nullptr && isPoolChar(PSender->id))
        {
            return;
        }
    }

    auto*       PSpeaker       = zoneutils::GetCharByName(listeners.front().heard.from);
    const bool  mentionsBot    = std::ranges::any_of(listeners, [&](const Listener& listener) { return mentions(listener.heard.text, listener.bot->name); });
    const bool  mentionsCitizen = std::ranges::any_of(listeners, [&](const Listener& listener)
                                                      { return listener.bot->citizen && mentions(listener.heard.text, listener.bot->name); });

    // Unnamed say: a citizen within 6 yalms still answers, before a level-up or a close party does.
    if (isSay(kind) && !mentionsBot && answerNearbyCitizen(listeners, PSpeaker))
    {
        return;
    }

    // Say and shout. Party and tell are decided in handleChat, before the order parser.
    // A line that names a citizen stays on the citizen rules.
    if (PSpeaker != nullptr && !isPoolChar(PSpeaker->id) && !mentionsCitizen && (isSay(kind) || isShout(kind)) && congratulate(listeners, PSpeaker))
    {
        return;
    }

    // A player's shout is a tell, unless this answer is the party-invite shout.
    const auto answer = [&](const Listener& listener, const bool optional, const std::string& note, const bool sentInvite, const bool shoutBack)
    {
        auto heard = listener.heard;
        if (isShout(heard.kind) && !shoutBack)
        {
            heard.kind = MESSAGE_TELL;
        }
        ask(*listener.bot, heard, optional, note, sentInvite);
    };

    bool named = false;
    std::set<uint32> answered;
    const Listener* citizenSay = nullptr;
    std::size_t     citizenAt  = std::string::npos;
    for (const auto& listener : listeners)
    {
        if (isTell(kind) || mentions(listener.heard.text, listener.bot->name))
        {
            if (!answered.insert(listener.bot->charId).second)
            {
                continue;
            }
            named = true;
            if (listener.bot->citizen && isSay(kind))
            {
                if (citizenReplyAllowed(*listener.bot))
                {
                    const auto at = lower(listener.heard.text).find(lower(listener.bot->name));
                    if (citizenSay == nullptr || at < citizenAt)
                    {
                        citizenSay = &listener;
                        citizenAt  = at;
                    }
                }
                continue;
            }
            if (isTell(kind) && (wantsPearl(listener.heard.text) || (jpBotsOn() && listener.bot->jpBot && wantsJpPearl(listener.heard.text))))
            {
                // A JP bot gives Yamato, a key bot gives Keystone. Anyone else still gives Wanderers.
                bool inShell = offersPearls(*listener.bot);
                for (uint8 cohort = 1; cohort <= 4 && !inShell; ++cohort)
                {
                    inShell = offersCohort(*listener.bot, cohort);
                }
                if (inShell)
                {
                    listener.bot->pearlFor.push_back(listener.heard.from);
                    ask(*listener.bot, listener.heard, false, "They asked to join your linkshell. You're giving them a linkpearl now; it's in their inventory to equip.");
                }
                else
                {
                    ask(*listener.bot, listener.heard, false, "They asked about your linkshell, but you aren't in one.");
                }
                continue;
            }
            if (listener.bot->citizen)
            {
                answer(listener, false, "", false, false);
                continue;
            }
            // A JP bot's invite was already queued above, onto a leader with room. Don't also invite from this listener.
            // A Harem yes and a key-alliance spot never reach this check. Someone already in the party is not declined.
            const bool party   = !(jpBotsOn() && listener.bot->jpBot) && wantsParty(listener.heard.text) && !saysNoInvites(listener.heard.text);
            auto*      PBot    = listener.bot->entity();
            const bool already = PSpeaker != nullptr && PBot != nullptr && PBot->PParty != nullptr && PSpeaker->PParty == PBot->PParty;
            const auto span    = bandSpan(PBot, listener.heard.from);
            const bool realAsk = PSpeaker != nullptr && !isPoolChar(PSpeaker->id);
            if (party && realAsk && !already && span.known && !span.inside)
            {
                declineOutside(*listener.bot, listener.heard.from, span);
                continue;
            }
            const bool invite = party && !already && span.inside;
            answer(listener, false, already ? "They are already in your party." : (party && !invite ? "You have not sent them an invite." : ""), !party || invite, party);
            if (invite)
            {
                listener.bot->invites.push_back(listener.heard.from);
            }
        }
    }

    if (citizenSay != nullptr)
    {
        ask(*citizenSay->bot, citizenSay->heard, false, {}, false);
    }

    // A follow-up ("thank you") goes to the bot the speaker was just talking to.
    const auto partner = partners.find(listeners.front().heard.from);
    const auto talking = partner == partners.end() || timer::now() - partner->second.second > kConversationWindow
                             ? listeners.end()
                             : std::ranges::find_if(listeners, [&](const Listener& listener) { return listener.bot->charId == partner->second.first; });

    // Unaddressed party chat: a question gets an answer; anything else only if a bot has something to say.
    // Party small talk while helping is the optional chime. A question still goes out, with helpingLine in the prompt.
    const auto partyHelping = [&](const Bot& who) { return isParty(kind) && (huntHelpActive(who.charId) || who.helpMob != 0); };
    if (isGroup(kind) && !named && talking != listeners.end())
    {
        ask(*talking->bot, talking->heard, false);
    }
    else if (isGroup(kind) && !named)
    {
        const bool question = listeners.front().heard.text.find('?') != std::string::npos;
        if (question || !partyHelping(*listeners.front().bot))
        {
            ask(*listeners.front().bot, listeners.front().heard, !question);
        }
        if (listeners.size() > 1 && listeners[1].bot->charId != listeners.front().bot->charId && !partyHelping(*listeners[1].bot))
        {
            ask(*listeners[1].bot, listeners[1].heard, true);
        }
    }
    else if (isBroadcast(kind) && !named)
    {
        // Someone looking for a group out loud gets one invite, from a bot without a party whose level is in the band.
        // A bot outside PARTY_LEVEL_SPREAD does not take that invite, and does not block one who is close enough.
        const bool party   = !(jpBotsOn() && std::ranges::any_of(listeners, [](const Listener& listener) { return listener.bot->jpBot; })) &&
                           wantsParty(listeners.front().heard.text) && !saysNoInvites(listeners.front().heard.text);
        auto       free    = listeners.end();
        bool       anyFree = false;
        if (party)
        {
            for (auto it = listeners.begin(); it != listeners.end(); ++it)
            {
                if (it->bot->citizen || it->bot->entity()->PParty != nullptr)
                {
                    continue;
                }
                anyFree = true;
                if (free == listeners.end() && levelNear(it->bot->entity(), it->heard.from))
                {
                    free = it;
                }
            }
        }
        const bool invite  = free != listeners.end();
        const bool skipped = anyFree && !invite;
        // Out of band, and they asked. One tell with the range. No invite, and no model line that says nothing.
        // A free bot answers first; otherwise a bot party's leader with room does, so a player shouting
        // "lfp" next to only partied bots still hears why nobody invites.
        if (party && !invite && PSpeaker != nullptr && !isPoolChar(PSpeaker->id))
        {
            for (int pass = 0; pass < 2; ++pass)
            for (const auto& listener : listeners)
            {
                auto* PChar = listener.bot->entity();
                if (listener.bot->citizen || PChar == nullptr)
                {
                    continue;
                }
                const bool free = PChar->PParty == nullptr;
                const bool leadsRoom = PChar->PParty != nullptr && PChar->PParty->GetLeader() == PChar && PChar->PParty->members.size() < 6;
                if ((pass == 0 && !free) || (pass == 1 && !leadsRoom))
                {
                    continue;
                }
                if (PSpeaker->PParty != nullptr && PSpeaker->PParty == PChar->PParty)
                {
                    continue;
                }
                const auto span = bandSpan(PChar, listener.heard.from);
                if (span.known && !span.inside)
                {
                    declineOutside(*listener.bot, listener.heard.from, span);
                    return;
                }
            }
        }
        // Within 6 yalms of one party, or one free bot: the nearest answers. The invite above still goes out.
        if (isSay(kind))
        {
            if (const auto* close = closeSay(listeners, PSpeaker))
            {
                ShowDebugFmt("bots: {} replies to {} (say) by close range", close->bot->name, close->heard.from);
                answer(*close, false, skipped ? "You have not sent them an invite." : "", !skipped, party);
                if (invite)
                {
                    free->bot->invites.push_back(free->heard.from);
                }
                return;
            }
        }
        // Further away, or more than one party that close: the same optional replies as before.
        // One reply per bot. A party shout stays a shout; any other shout goes out as a tell.
        for (std::size_t i = 0; i < listeners.size() && answered.size() < 2; ++i)
        {
            if (listeners[i].bot->citizen)
            {
                continue;
            }
            if (!answered.insert(listeners[i].bot->charId).second)
            {
                continue;
            }
            ShowDebugFmt("bots: {} may reply to {} ({}) by optional", listeners[i].bot->name, listeners[i].heard.from, channelName(kind));
            answer(listeners[i], true, skipped ? "You have not sent them an invite." : "", !skipped, party);
        }
        if (invite)
        {
            free->bot->invites.push_back(free->heard.from);
        }
    }
}

// One short party line for an order the party will actually do. Empty when the bot is only explaining why it can't.
auto confirmLine(const Order& order, Bot& bot) -> std::string
{
    switch (order.kind)
    {
        case OrderKind::Camp: return "camp set here";
        case OrderKind::StopPull: return "stopped pulling";
        case OrderKind::Pull:
        {
            const auto list = bot.entity() != nullptr ? pullOnlyList(bot.entity()) : std::string{};
            return list.empty() ? fmt::format("{} pulling", bot.name) : fmt::format("{} pulling: {}", bot.name, list);
        }
        case OrderKind::Cast:
        {
            bool        cure = false;
            std::string spell;
            if (!order.spells.empty())
            {
                if (auto* PSpell = spell::GetSpell(order.spells.front()); PSpell != nullptr)
                {
                    spell = prettyName(PSpell->getName());
                    const auto family = familyName(spell);
                    cure              = family == "cure" || family == "curaga";
                }
            }
            if (cure)
            {
                std::string who = "you";
                if (order.targets.size() > 1)
                {
                    who = "everyone";
                }
                else if (!order.targets.empty())
                {
                    if (const auto* PTo = zoneutils::GetChar(order.targets.front()); PTo != nullptr && !PTo->getName().empty())
                    {
                        who = PTo->getName();
                    }
                }
                return fmt::format("on it, healing {}", who);
            }
            if (!spell.empty())
            {
                return fmt::format("on it, {}", lowerCase(spell));
            }
            return "on it";
        }
        case OrderKind::Rest: return "resting";
        case OrderKind::Stay: return "staying here";
        case OrderKind::Follow: return "following";
        case OrderKind::Attack: return "on it";
        case OrderKind::Stop: return "stopping";
        case OrderKind::Provoke: return "provoking";
        case OrderKind::Assist: return "assisting";
        case OrderKind::HeadOut: return "heading out";
        case OrderKind::Charm: return "charming";
        case OrderKind::Ability: return "on it";
        default: return {};
    }
}

// A pull-list or recall note, already applied. One canned line instead of a model reply.
auto confirmNote(const std::string& note, Bot& bot) -> std::string
{
    if (note.find("isn't in this zone") != std::string::npos)
    {
        return "don't see that here";
    }
    if (note.find("told to pull anything") != std::string::npos)
    {
        return "pulling anything";
    }
    if (note.find("called back") != std::string::npos)
    {
        return "coming back";
    }
    if (note.find("pull anyway") != std::string::npos)
    {
        return "pulling now";
    }
    auto* PChar = bot.entity();
    if (note.find("told not to pull") != std::string::npos && PChar != nullptr)
    {
        const auto text = pullChoiceText(PChar);
        const auto at   = text.find("Not pulling ");
        if (at != std::string::npos)
        {
            auto rest = text.substr(at + std::string("Not pulling ").size());
            if (!rest.empty() && rest.back() == '.')
            {
                rest.pop_back();
            }
            return "not pulling " + rest;
        }
        return "not pulling that";
    }
    if (note.find("told to pull only") != std::string::npos && PChar != nullptr)
    {
        const auto list = pullOnlyList(PChar);
        const auto id   = pullerOf(PChar);
        std::string line;
        if (id == 0)
        {
            // The line named what to pull. It did not name a puller, so the confirm must not invent one.
            line = list.empty() ? std::string("pulling anything") : "pulling only " + list;
        }
        else
        {
            std::string name = bot.name;
            if (const auto* PPuller = zoneutils::GetChar(id); PPuller != nullptr && !PPuller->getName().empty())
            {
                name = PPuller->getName();
            }
            line = list.empty() ? fmt::format("{} pulling", name) : fmt::format("{} pulling: {}", name, list);
        }
        if (const auto at = note.find("They're level"); at != std::string::npos)
        {
            line += ". ";
            line += note.substr(at);
        }
        return line;
    }
    return {};
}

// Orders from one line: a bot given more than one does them in turn, and answers once with all of them in mind.
void carryOut(const std::vector<OrderPlan>& plans, const Heard& heard)
{
    const auto honest = huntFollowGate(plans, heard);
    const auto placed = takeFollowCampPlaced();
    if (honest.has_value())
    {
        if (placed != 0)
        {
            undoPlacedFollowCamp(placed);
        }
        Bot* who = nullptr;
        for (const auto& plan : plans)
        {
            if (plan.bot != nullptr && !plan.quiet)
            {
                who = plan.bot;
                break;
            }
        }
        if (who == nullptr && !plans.empty())
        {
            who = plans.front().bot;
        }
        if (who != nullptr && !honest->empty())
        {
            partySay(*who, *honest);
            ShowInfoFmt("bots: {} tells the party {}", who->name, *honest);
        }
        return;
    }

    std::map<Bot*, std::string> notes;
    std::vector<Bot*>           answering;
    for (const auto& plan : plans)
    {
        if (plan.order)
        {
            if (notes.contains(plan.bot) && plan.bot->order)
            {
                plan.bot->queued.push_back(*plan.order);
            }
            else
            {
                plan.bot->order = plan.order;
                plan.bot->queued.clear();
            }
        }
        if (plan.quiet)
        {
            notes.try_emplace(plan.bot);
            continue;
        }
        auto& note = notes[plan.bot];
        if (note.empty())
        {
            answering.push_back(plan.bot);
        }
        note += (note.empty() ? "" : " ") + plan.note;

        // Told to pull with nothing there to pull: it says so instead of "pulling now".
        if (plan.order && plan.order->kind == OrderKind::Pull && plan.bot->entity() != nullptr)
        {
            if (const auto outlook = pullOutlook(plan.bot->entity()); !outlook.empty())
            {
                note += " " + outlook;
            }
        }
    }

    // One canned line from one bot, so the player sees what was understood. The model reply is the
    // one that contradicted the order. A "can't" note still goes to the model.
    std::string canned;
    Bot*        who = nullptr;
    for (const auto& plan : plans)
    {
        if (plan.quiet || plan.bot == nullptr)
        {
            continue;
        }
        if (plan.order)
        {
            // pullOutlook was appended so the model would not claim a pull. A success line would say that anyway.
            if (plan.order->kind == OrderKind::Pull)
            {
                const auto told = notes.find(plan.bot);
                if (told != notes.end() && told->second.find("don't say you're pulling") != std::string::npos)
                {
                    const auto at = told->second.find("right now: ");
                    if (at != std::string::npos)
                    {
                        auto why = told->second.substr(at + std::string("right now: ").size());
                        const auto stop = why.find(". Say so");
                        if (stop != std::string::npos)
                        {
                            why.resize(stop);
                        }
                        canned = "nothing to pull: " + why;
                    }
                    else
                    {
                        canned = "nothing to pull right now";
                    }
                    if (placed != 0)
                    {
                        undoPlacedFollowCamp(placed);
                    }
                    who = plan.bot;
                    break;
                }
            }
            canned = confirmLine(*plan.order, *plan.bot);
            if (!canned.empty())
            {
                who = plan.bot;
                break;
            }
        }
    }
    if (canned.empty())
    {
        for (const auto& plan : plans)
        {
            if (plan.quiet || plan.bot == nullptr)
            {
                continue;
            }
            canned = confirmNote(plan.note, *plan.bot);
            if (!canned.empty())
            {
                who = plan.bot;
                break;
            }
        }
    }
    if (!canned.empty() && who != nullptr)
    {
        partySay(*who, canned);
    }

    // The canned line is one bot. A plan with no order, or an order that had no canned line, is still
    // a "can't": that bot asks, and the conversation remembers who answered.
    const auto planHasCanned = [&](const OrderPlan& plan) -> bool
    {
        if (plan.bot == nullptr)
        {
            return false;
        }
        if (!plan.order)
        {
            return !plan.note.empty() && !confirmNote(plan.note, *plan.bot).empty();
        }
        if (plan.order->kind == OrderKind::Pull)
        {
            const auto told = notes.find(plan.bot);
            if (told != notes.end() && told->second.find("don't say you're pulling") != std::string::npos)
            {
                return true;
            }
        }
        return !confirmLine(*plan.order, *plan.bot).empty() || !confirmNote(plan.note, *plan.bot).empty();
    };
    for (auto* bot : answering)
    {
        if (bot == nullptr)
        {
            continue;
        }
        if (!canned.empty())
        {
            const bool needs = std::ranges::any_of(plans, [&](const OrderPlan& plan)
                                                   {
                                                       return plan.bot == bot && !plan.quiet && !planHasCanned(plan);
                                                   });
            // who already said the canned line. Asking them too is the reply that used to contradict the order.
            if (!needs || bot == who)
            {
                continue;
            }
        }
        ask(*bot, heard, false, notes[bot]);
        partners[heard.from] = { bot->charId, timer::now() };
    }

    // The gate already placed or removed the follow camp. A Camp or Pull order left here
    // would run setCamp or setPuller next, and a leader in another zone would replace it.
    if (placed != 0)
    {
        for (const auto& plan : plans)
        {
            if (plan.bot == nullptr)
            {
                continue;
            }
            if (plan.bot->order && (plan.bot->order->kind == OrderKind::Camp || plan.bot->order->kind == OrderKind::Pull))
            {
                plan.bot->order.reset();
            }
            std::erase_if(plan.bot->queued, [](const Order& order)
                          {
                              return order.kind == OrderKind::Camp || order.kind == OrderKind::Pull;
                          });
        }
    }
}

// Job, main level, and the zone the bot is standing in. A few era phrasings; the zone name is getName() as the
// module shows it (underscores as spaces). There is no short-name table.
auto partyShout(const CCharEntity* PChar) -> std::string
{
    static constexpr std::array<const char*, 23> jobs = {
        "", "WAR", "MNK", "WHM", "BLM", "RDM", "THF", "PLD", "DRK", "BST", "BRD", "RNG",
        "SAM", "NIN", "DRG", "SMN", "BLU", "COR", "PUP", "DNC", "SCH", "GEO", "RUN",
    };
    const auto index = static_cast<std::size_t>(PChar->GetMJob());
    const auto abbr  = index < jobs.size() && jobs[index][0] != '\0' ? std::string(jobs[index]) : std::string("ADV");
    const auto level = static_cast<int>(PChar->GetMLevel());
    const auto zone  = prettyName(PChar->loc.zone->getName()); // "Southern San d'Oria", as !bots shows it

    switch (xirand::GetRandomNumber<uint32>(4))
    {
        case 0: return fmt::format("lfp {} {}, {}", level, lower(abbr), lower(zone));
        case 1: return fmt::format("LFP {}{} @ {}", abbr, level, zone);
        case 2: return fmt::format("{}{} lf pt in {}", level, lower(abbr), lower(zone));
        default: return fmt::format("lfp {}{} {}", lower(abbr), level, lower(zone));
    }
}

} // namespace

// Bots that start conversations: party small talk now and then (more likely after a fight),
// and bots without a party shouting for one where real players can hear.
void chatter(std::vector<Bot>& online, const std::set<std::string>& botNames, const timer::time_point tick)
{
    if (!settingOr<bool>("bots.CHAT_ENABLED", false))
    {
        return;
    }

    const auto partyMinutes = settingOr<uint32>("bots.CHAT_PARTY_MINUTES", 4);
    const auto shoutMinutes = settingOr<uint32>("bots.CHAT_SHOUT_MINUTES", 10);
    const auto jitter       = [](const uint32 minutes)
    {
        return std::chrono::seconds(xirand::GetRandomNumber<uint32>(minutes * 30, minutes * 90 + 1));
    };

    static std::map<uint32, timer::time_point> partyQuietUntil;

    // Now and then someone in a linkshell says something, while a real player is in that shell.
    // One timer per shell, so Wanderers and Keystone do not both speak off the same tick.
    static constexpr std::array<const char*, 8> lsTopics = {
        "what you're doing right now and where",
        "a drop or some gil you just got, or one you're hoping for",
        "asking if anyone wants to group up",
        "a question about a quest, mission or job",
        "a real-life aside: food, being tired, work or school tomorrow",
        "something funny or annoying that just happened in game",
        "levelling: what level you just hit or are close to",
        "greeting the linkshell",
    };
    static constexpr std::array<const char*, 4> yamatoTopics = {
        "今いる場所",
        "一緒にやりたいこと",
        "さっきあったこと",
        "リンクシェルへの挨拶",
    };
    static constexpr std::array<const char*, 4> haremTopics = {
        "a notorious monster you heard is up, and where",
        "a claim the crew just took",
        "a spawn window you are watching",
        "whether anyone in the shell is free to hunt",
    };
    // Wanderers, Keystone and Famiglia share lsTopics and skip a bot who is helping.
    // Yamato and the Harem keep their own topics, and they still speak while helping.
    // Only Wanderers records the speaker. The other shells skip that bot. Wanderers always uses slot 1.
    struct ShellTalk
    {
        uint8              cohort{};
        bool               skipHelpers{};
        bool               secondSlot{};
        bool               claimSpoke{};
        bool               japanese{};
        const char* const* topics{};
        std::size_t        topicCount{};
    };
    const std::array<ShellTalk, 5> shells{ {
        { 0, true, false, true, false, lsTopics.data(), lsTopics.size() },
        { 1, true, true, false, false, lsTopics.data(), lsTopics.size() },
        { 2, false, true, false, true, yamatoTopics.data(), yamatoTopics.size() },
        { 3, true, true, false, false, lsTopics.data(), lsTopics.size() },
        { 4, false, true, false, false, haremTopics.data(), haremTopics.size() },
    } };
    const auto sayInShell = [&](std::vector<Bot*> wearers, const ShellTalk& shell, const uint32 skipId) -> uint32
    {
        std::erase_if(wearers, [&](const Bot* bot)
        {
            return bot->charId == skipId || (shell.skipHelpers && (bot->helpMob != 0 || huntHelpActive(bot->charId)));
        });
        if (wearers.empty())
        {
            return 0;
        }
        auto*      speaker = wearers[xirand::GetRandomNumber<std::size_t>(wearers.size())];
        const auto topic   = shell.topics[xirand::GetRandomNumber<std::size_t>(shell.topicCount)];
        const auto kind    = static_cast<uint8>(shell.secondSlot && cohortSecondSlot(speaker->entity(), shell.cohort) ? MESSAGE_LINKSHELL2 : MESSAGE_LINKSHELL);
        const auto line    = shell.japanese ? fmt::format("リンクシェルで短く話して。話題は{}。", topic)
                                            : fmt::format("Say something in linkshell chat about {}.", topic);
        speakUp(*speaker, kind, line);
        return speaker->charId;
    };

    // Index is the cohort id. 0 is Wanderers.
    static std::array<timer::time_point, 5> nextShell{};
    uint32                                   spoke = 0;
    for (const auto& shell : shells)
    {
        if (shell.cohort != 0 && !cohortOn(shell.cohort))
        {
            continue;
        }
        if (const auto lsMinutes = settingOr<uint32>("bots.CHAT_LINKSHELL_MINUTES", 6); lsMinutes > 0 && tick >= nextShell[shell.cohort])
        {
            if (nextShell[shell.cohort] != timer::time_point{} && cohortHasPlayers(shell.cohort))
            {
                std::vector<Bot*> wearers;
                for (auto& bot : online)
                {
                    const bool offers = shell.cohort == 0 ? offersPearls(bot) : offersCohort(bot, shell.cohort);
                    if (offers && !bot.leaving && !bot.citizen && bot.entity() != nullptr && !bot.entity()->isDead())
                    {
                        wearers.push_back(&bot);
                    }
                }
                const auto said = sayInShell(wearers, shell, shell.claimSpoke ? 0u : spoke);
                if (shell.claimSpoke)
                {
                    spoke = said;
                }
            }
            nextShell[shell.cohort] = tick + jitter(lsMinutes);
        }
    }

    for (auto& bot : online)
    {
        auto* PChar = bot.entity();
        if (bot.leaving || PChar == nullptr || PChar->loc.zone == nullptr || PChar->isDead() || bot.citizen)
        {
            continue;
        }

        if (bot.nextChatter == timer::time_point{})
        {
            // The interval for what this bot will do: a party's small talk, or a shout when it has no party.
            bot.nextChatter = tick + jitter(PChar->PParty != nullptr ? partyMinutes : shoutMinutes);
            continue;
        }

        // A short party's leader shouts the band and the open slots, on the same timer as an unpartied LFP.
        const auto* rec = recruitFor(PChar);
        const bool helping = huntHelpActive(bot.charId) || bot.helpMob != 0;
        const bool leadingShort = !helping && rec != nullptr && (PChar->PParty == nullptr || (PChar->PParty->GetLeader() == PChar && PChar->PParty->members.size() < 6));
        if (leadingShort && shoutMinutes > 0 && tick >= bot.nextChatter)
        {
            bot.nextChatter = tick + jitter(shoutMinutes);

            bool heard = false;
            PChar->loc.zone->ForEachChar(
                [&](CCharEntity* POther)
                {
                    heard = heard || !botNames.contains(POther->getName());
                });
            // Starter fields, the nations' cities, and anywhere that is not this band's gathering spot or camp stay quiet.
            if (heard && (partyStrangerZone(PChar, PChar->getZone()) || partyAtOwnCamp(PChar)))
            {
                if (const auto quiet = quietUntil.find(bot.charId); quiet == quietUntil.end() || timer::now() >= quiet->second)
                {
                    auto line = lfmLine(PChar, static_cast<uint8>(std::min(75, partyBandCenter(PChar))));
                    if (!line.empty())
                    {
                        std::lock_guard lock(shared.mutex);
                        shared.replies.push_back({ bot.charId, MESSAGE_SHOUT, {}, std::move(line), timer::now(), false, true });
                    }
                }
            }
        }
        else if (PChar->PParty != nullptr && bot.withPlayer && partyMinutes > 0)
        {
            // Still in another zone. A model line here said "camping here". Same-zone small talk stays.
            if (bot.playerFollowParty != 0)
            {
                const auto* PMate = realPartyPlayer(PChar);
                if (PMate == nullptr || PMate->loc.zone == nullptr || PMate->getZone() != PChar->getZone())
                {
                    continue;
                }
            }
            // A hunt or Sage row, or a call for help: don't start party small talk. Slide this bot's
            // timer only, so the party's quiet window stays for anyone who is not helping.
            if (huntHelpActive(bot.charId) || bot.helpMob != 0)
            {
                if (tick >= bot.nextChatter)
                {
                    bot.nextChatter = tick + jitter(partyMinutes);
                }
                continue;
            }
            auto& quiet         = partyQuietUntil[PChar->PParty->GetPartyID()];
            const bool afterFight = bot.foughtAt != timer::time_point{} && tick - bot.foughtAt < std::chrono::seconds(10) && !PChar->PAI->IsEngaged();
            if (tick < quiet || (tick < bot.nextChatter && !(afterFight && xirand::GetRandomNumber<uint32>(100) < 2)))
            {
                continue;
            }

            quiet           = tick + jitter(partyMinutes) / 2;
            bot.nextChatter = tick + jitter(partyMinutes);
            static constexpr std::array<const char*, 8> topics = {
                "how the exp is going",
                "your job or subjob, or a question about someone else's",
                "gear you're saving up for",
                "where the party could go after this camp",
                "a real-life aside: food, being tired, work or school tomorrow",
                "a joke about the monsters here",
                "the pulls or the party's pace",
                "something about the party members or how the group is doing",
            };
            auto which = xirand::GetRandomNumber<std::size_t>(topics.size());
            // The first 10 minutes with a real player: the aside is the "stepping away" line.
            if (bot.playerWithAt != timer::time_point{} && tick - bot.playerWithAt < std::chrono::minutes(10) && which == 4)
            {
                which = 0;
            }
            speakUp(bot, MESSAGE_PARTY,
                    afterFight ? std::string("You just finished a fight with your party. React to it the way a player would in party chat.")
                               : fmt::format("Start a conversation in party chat about {}.", topics[which]));
        }
        // A level-75 Sage is not looking for a party; it answers the Waypoint shell instead.
        else if (PChar->PParty == nullptr && shoutMinutes > 0 && tick >= bot.nextChatter && !sageFull(bot) && !crafterBot(bot) && !fillerBot(bot) && !subhelpBot(bot) && !subhelpTaken(bot.charId) && PChar->GetMLevel() >= 10 && bot.helpMob == 0 && !huntHelpActive(bot.charId))
        {
            bot.nextChatter = tick + jitter(shoutMinutes);

            bool heard = false;
            PChar->loc.zone->ForEachChar(
                [&](CCharEntity* POther)
                {
                    heard = heard || !botNames.contains(POther->getName());
                });
            if (heard)
            {
                // Canned, like tell and callout: the model was inventing the zone. "Quiet down" still holds.
                if (const auto quiet = quietUntil.find(bot.charId); quiet == quietUntil.end() || timer::now() >= quiet->second)
                {
                    auto line = partyShout(PChar);
                    std::lock_guard lock(shared.mutex);
                    shared.replies.push_back({ bot.charId, MESSAGE_SHOUT, {}, std::move(line), timer::now(), false, true });
                }
            }
        }
    }
}

void deliverChat(std::vector<Bot>& online, PacketSystem& packets)
{
    std::vector<Reply> due;
    {
        std::lock_guard lock(shared.mutex);
        const auto      now = timer::now();
        for (auto it = shared.replies.begin(); it != shared.replies.end();)
        {
            if (it->sendAt <= now)
            {
                due.push_back(std::move(*it));
                it = shared.replies.erase(it);
            }
            else
            {
                ++it;
            }
        }
    }

    for (const auto& reply : due)
    {
        const auto bot = std::ranges::find(online, reply.charId, &Bot::charId);
        if (bot != online.end() && !bot->leaving && bot->entity() != nullptr && bot->entity()->loc.zone != nullptr)
        {
            if (say(*bot, packets, reply) && !reply.to.empty())
            {
                partners[reply.to] = { reply.charId, timer::now() };
            }
        }
    }
}

// Party announcements, like a player's macros: raises and two-hours from everyone, weapon skills and provokes only from the talkative.
void partySay(const Bot& bot, const std::string& text)
{
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, MESSAGE_PARTY, {}, text, timer::now(), true, true });
}

// S415 R44b: true when the line was queued (false: no player in the bot's party, a quiet macro, or "quiet down").
auto callout(const Bot& bot, const std::string& text, const bool macro) -> bool
{
    constexpr uint8 kMacroChattiness = 40;
    if (!bot.withPlayer || (macro && chattinessOf(bot) < kMacroChattiness))
    {
        return false;
    }
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return false;
    }

    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, MESSAGE_PARTY, {}, text, timer::now(), true, true });
    return true;
}

// A hello on joining a party with a real player; not left to chattiness, but "quiet down" still holds.
void greet(const Bot& bot)
{
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return;
    }
    // The model hello ran before the follow existed, and it invented a pet. A bot still walking says so.
    if (catchingLeader(bot))
    {
        partySay(bot, "on my way");
        return;
    }
    request(bot, MESSAGE_PARTY, {}, false,
            fmt::format("{}\nNobody is talking right now. You just joined this party. Say hello in party chat the way a player does on joining: short, maybe your job.", describe(bot)), {});
}

auto shiftJisToUtf8(const std::string& text) -> std::string
{
    // Inverse of encoding::UnicodeToSjis (CP932). Built once. 0 stays unmapped.
    static const auto rev = []
    {
        std::array<uint16_t, 65536> table{};
        for (uint32 cp = 1; cp < 65536; ++cp)
        {
            const auto sj = encoding::UnicodeToSjis[cp];
            if (sj != 0 && table[sj] == 0)
            {
                table[sj] = static_cast<uint16_t>(cp);
            }
        }
        return table;
    }();

    std::string out;
    out.reserve(text.size());
    for (std::size_t i = 0; i < text.size();)
    {
        const auto b1   = static_cast<unsigned char>(text[i]);
        const bool lead = (b1 >= 0x81 && b1 <= 0x9F) || (b1 >= 0xE0 && b1 <= 0xFC);
        if (lead && i + 1 < text.size())
        {
            const auto b2 = static_cast<unsigned char>(text[i + 1]);
            const auto cp = rev[(static_cast<uint16_t>(b1) << 8) | b2];
            if (cp != 0)
            {
                appendUtf8(out, cp);
            }
            i += 2;
            continue;
        }
        const auto cp = rev[b1];
        appendUtf8(out, cp != 0 ? cp : b1);
        ++i;
    }
    return out;
}

auto containsJapanese(const std::string& text) -> bool
{
    for (std::size_t i = 0; i < text.size();)
    {
        const auto cp = nextCodepoint(text, i);
        if (cp && isJpLetter(*cp))
        {
            return true;
        }
    }
    return false;
}

auto noteJpOnly(const uint32 charId) -> bool
{
    const auto now = timer::now();
    if (const auto it = jpOnlyAt.find(charId); it != jpOnlyAt.end() && now - it->second < std::chrono::minutes(jpOnlyMinutes()))
    {
        return false;
    }
    jpOnlyAt[charId] = now;
    return true;
}

auto jpInviteQueued(const uint32 charId, const std::string& name) -> bool
{
    const auto it = jpOutgoing.find(charId);
    return it != jpOutgoing.end() && it->second.find(name) != it->second.end();
}

auto jpRoomPending(const uint32 charId, const std::string& name) -> bool
{
    const auto it = jpRoomFor.find(charId);
    return it != jpRoomFor.end() && it->second == name;
}

auto jpTakeRoom(const uint32 charId, const std::string& name) -> bool
{
    const auto it = jpRoomFor.find(charId);
    if (it == jpRoomFor.end() || it->second != name)
    {
        return false;
    }
    jpRoomFor.erase(it);
    return true;
}

void jpHoldRoom(const uint32 charId, const std::string& name)
{
    jpRoomFor[charId]   = name;
    jpRoomSince[charId] = timer::now();
}

auto jpRoomWaiting(const uint32 charId, const std::string& name) -> bool
{
    return jpRoomSince.contains(charId) && jpRoomPending(charId, name);
}

auto jpRoomWaitOver(const uint32 charId) -> bool
{
    const auto it = jpRoomSince.find(charId);
    return it != jpRoomSince.end() && timer::now() - it->second >= std::chrono::seconds(10);
}

void jpEndRoomWait(const uint32 charId)
{
    jpRoomSince.erase(charId);
}

auto passJpInvite(std::vector<Bot>& online, Bot& from, const std::string& player) -> bool
{
    Bot* best  = nullptr;
    int  slots = 0;
    for (auto& bot : online)
    {
        if (bot.leaving || bot.charId == from.charId)
        {
            continue;
        }
        const int open = jpOpenSlots(bot);
        if (open > slots)
        {
            slots = open;
            best  = &bot;
        }
    }
    if (best == nullptr)
    {
        return false;
    }
    queueOn(online, *best, player, false);
    jpEndRoomWait(from.charId);
    ShowInfoFmt("bots: jp {} handed to {}", player, best->name);
    return true;
}

void jpClearInvite(const uint32 charId, const std::string& name)
{
    jpEndRoomWait(charId);
    if (const auto it = jpOutgoing.find(charId); it != jpOutgoing.end())
    {
        it->second.erase(name);
        if (it->second.empty())
        {
            jpOutgoing.erase(it);
        }
    }
    if (const auto it = jpRoomFor.find(charId); it != jpRoomFor.end() && it->second == name)
    {
        jpRoomFor.erase(it);
    }
}

void markJpOk(const uint32 charId)
{
    jpOkUntil[charId] = timer::now() + std::chrono::minutes(30);
}

auto jpOk(const uint32 charId) -> bool
{
    const auto it = jpOkUntil.find(charId);
    if (it == jpOkUntil.end())
    {
        return false;
    }
    if (timer::now() >= it->second)
    {
        jpOkUntil.erase(it);
        return false;
    }
    return true;
}

// The operator panel. Same packet as a model reply (say), with the language gate off.
// False when the line could not be put on the wire.
auto sendPanelLine(Bot& bot, PacketSystem& packets, const uint8 kind, const std::string& text) -> bool
{
    if (text.empty())
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || PChar->loc.zone == nullptr)
    {
        return false;
    }

    Reply reply;
    reply.charId = bot.charId;
    reply.kind   = kind;
    reply.text   = text;
    reply.sendAt = timer::now();
    reply.canned = true; // not the model shout cap
    reply.panel  = true;
    return say(bot, packets, reply);
}

auto chatReplyDue(const uint32 charId) -> bool
{
    std::lock_guard lock(shared.mutex);
    const auto      now = timer::now();
    return std::ranges::any_of(shared.replies, [&](const Reply& reply) { return reply.charId == charId && reply.sendAt <= now; });
}

void holdChatReplies(const uint32 charId, const timer::time_point until)
{
    // The logic tick is 400 ms. Two lines 200 ms apart are still both due the next time
    // deliverChat runs, and the limiter drops the second after it has left the queue.
    constexpr auto kLogicTick = std::chrono::milliseconds(400);

    std::lock_guard lock(shared.mutex);
    std::vector<Reply*> pending;
    for (auto& reply : shared.replies)
    {
        // Tells go out as 0x0B6, which the chat limiter does not cover.
        if (reply.charId == charId && !isTell(reply.kind))
        {
            pending.push_back(&reply);
        }
    }
    std::ranges::sort(pending, [](const Reply* a, const Reply* b) { return a->sendAt < b->sendAt; });
    auto next = until;
    for (auto* reply : pending)
    {
        if (reply->sendAt < next)
        {
            reply->sendAt = next;
        }
        next = reply->sendAt + kLogicTick;
    }
}

void eventReply(const Bot& bot, const uint8 kind, const std::string& to, const std::string& text)
{
    if (text.empty())
    {
        return;
    }
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back(Reply{ bot.charId, kind, isTell(kind) ? to : std::string{}, text, timer::now(), false, true });
}

void replyJpOnly(const Bot& bot, const uint8 kind, const std::string& to)
{
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back(Reply{ bot.charId, kind, isTell(kind) ? to : std::string{}, "jp only", timer::now(), false, true });
}

auto askHuntParse(const Bot& bot, const std::string& line) -> uint32
{
    if (!settingOr<bool>("bots.CHAT_ENABLED", false) || llmUrl().empty() || line.empty())
    {
        return 0;
    }
    // Hunt parses use their own stamp range, so the chat answer stamps (askStamp, from 1) can't collide
    // with them in shared.dropped or the cancel step.
    static uint32 stamp = 0x80000000u;
    const auto    mine  = stamp++;
    if (stamp == 0)
    {
        stamp = 0x80000000u;
    }
    const auto system = "The player said a line. If they are asking for help killing a monster, reply with only that monster's name. Otherwise reply NONE. No other words.";
    std::string model;
    if (const auto modelName = settingOr<std::string>("bots.LLM_MODEL", std::string{}); !modelName.empty())
    {
        model = fmt::format(R"("model":"{}",)", jsonEscape(modelName));
    }
    const auto messages = fmt::format(R"({{"role":"system","content":"{}"}},{{"role":"user","content":"{}"}})", jsonEscape(system), jsonEscape(line));
    const auto body     = fmt::format(R"({{{}"messages":[{}],"max_tokens":24,"temperature":0}})", model, messages);
    std::lock_guard lock(shared.mutex);
    if (shared.requests.size() >= kMaxPending)
    {
        return 0;
    }
    ensureWorker();
    shared.requests.push_back(Request{ bot.charId, MESSAGE_TELL, {}, true, body, bot.name, mine, false, 0, true });
    shared.wake.notify_one();
    return mine;
}

auto takeHuntParses() -> std::vector<std::pair<uint32, std::string>>
{
    std::lock_guard lock(shared.mutex);
    std::vector<std::pair<uint32, std::string>> out;
    out.reserve(shared.huntNotes.size());
    for (auto& note : shared.huntNotes)
    {
        out.emplace_back(note.stamp, std::move(note.text));
    }
    shared.huntNotes.clear();
    return out;
}

// A fixed line by tell, for things that shouldn't wait on the model.
void tell(const Bot& bot, const std::string& to, const std::string& text)
{
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, MESSAGE_TELL, to, text, timer::now(), false, true });
}

// A fixed /shout. say() logs it. The model shout cap does not apply.
void shoutFixed(const Bot& bot, const std::string& text)
{
    if (text.empty())
    {
        return;
    }
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, MESSAGE_SHOUT, {}, text, timer::now(), false, true });
}

auto linkshellSay(const Bot& bot, const std::string& text) -> bool
{
    if (text.empty())
    {
        return false;
    }
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return false;
    }
    auto* PChar = bot.entity();
    if (PChar == nullptr || (PChar->PLinkshell1 == nullptr && PChar->PLinkshell2 == nullptr))
    {
        return false;
    }
    const auto kind = PChar->PLinkshell1 != nullptr ? static_cast<uint8>(MESSAGE_LINKSHELL) : static_cast<uint8>(MESSAGE_LINKSHELL2);
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, kind, {}, text, timer::now(), false, true });
    return true;
}

// A fixed linkshell line (SG). The kind is the slot the bot wears that shell in. Quiet-down still holds.
void shellSay(const Bot& bot, const uint8 kind, const std::string& text)
{
    if (text.empty() || (kind != MESSAGE_LINKSHELL && kind != MESSAGE_LINKSHELL2))
    {
        return;
    }
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return;
    }
    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, kind, {}, text, timer::now(), false, true });
}

// A fixed /say. say() logs it. Quiet-down still holds. False when it was not queued.
auto sayCanned(const Bot& bot, const std::string& text) -> bool
{
    if (text.empty())
    {
        return false;
    }
    if (const auto quiet = quietUntil.find(bot.charId); quiet != quietUntil.end() && timer::now() < quiet->second)
    {
        return false;
    }

    std::lock_guard lock(shared.mutex);
    shared.replies.push_back({ bot.charId, MESSAGE_SAY, {}, text, timer::now(), false, true });
    return true;
}

} // namespace bots
